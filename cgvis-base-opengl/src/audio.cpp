// ============================================================================
// audio.cpp - Som do motor do ônibus "Branquinho"
//
// Arquitetura:
//   Thread principal (Update, a cada quadro, com Delta T):
//     estado do motor (desligado / partida / ligado / desligando), câmbio
//     automático virtual, RPM, carga e posição do som em relação à câmera.
//     O resultado é publicado em variáveis atômicas.
//   Thread de áudio (DataCallback, chamada pelo miniaudio):
//     lê os parâmetros, escolhe as amostras de RPM vizinhas, reamostra cada uma
//     para o pitch exato (interpolação linear) e mistura tudo, com rampas de
//     ganho por bloco para evitar estalos.
//
// Amostras (data/branquinho_v2/sound):
//   engine_rpm_1..14_{loaded,unloaded}.wav : loops do motor em RPM crescente
//   engine_start.wav / engine_stop.wav     : partida e desligamento
//   (engine_rpm_1_unloaded.wav é idêntico a D_2566UHx@575.wav: marcha lenta = 575 rpm)
// ============================================================================

#include "audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include <GLFW/glfw3.h>

#include "miniaudio.h"
#include "bus.h"

BusAudio g_Audio;

// Som decodificado em memória (fora do namespace anônimo porque é membro de BusAudio::Impl)
struct BusAudioClip
{
    std::vector<float> data; // mono, float
    float rate = 48000.0f;
    bool  Empty() const { return data.empty(); }
    float Duration() const { return data.empty() ? 0.0f : (float)data.size() / rate; }
};

namespace
{
    const float kPi = 3.14159265f;

    // ------------------------------------------------------------------------
    // Motor e amostras
    // ------------------------------------------------------------------------
    const int   kNumRpmSamples = 14;
    const float kIdleRpm       = 575.0f;   // marcha lenta (= RPM de engine_rpm_1)
    const float kMaxRpm        = 2000.0f;  // rotação máxima (governador)
    // RPM de referência de engine_rpm_14. As amostras intermediárias seguem uma
    // progressão geométrica entre kIdleRpm e este valor (passo ~8,5% de pitch),
    // estimada por análise espectral dos arquivos. Ajuste aqui se o pitch soar errado.
    const float kTopSampleRpm  = 1650.0f;

    const float kLoopCrossfade = 0.25f;    // s: emenda suave no fim de cada loop
    const float kLoopRms       = 0.25f;    // RMS alvo de todos os loops (normalização)

    // ------------------------------------------------------------------------
    // Câmbio automático virtual (só para o som: a física do ônibus usa potência constante)
    // ------------------------------------------------------------------------
    const int   kNumGears = 5;
    const float kGearTopSpeed[kNumGears] = { 6.0f, 10.5f, 16.0f, 23.0f, 32.0f }; // m/s em kMaxRpm
    // Os limiares comparam o giro das RODAS na marcha atual; acelerando, o motor gira um pouco
    // acima disso (deslizamento do conversor: +12% nas marchas 1-2, +4% nas demais).
    // Ao subir de marcha, o giro cai para 57%-72% do anterior (razão entre kGearTopSpeed vizinhas).
    // Para não oscilar entre marchas, respeite:
    //   kDownshiftRpm   < 0.57 * min(kUpshiftRpmThrottle, kUpshiftRpmCoast)
    //   kKickdownMaxRpm < kUpshiftRpmThrottle
    const float kUpshiftRpmThrottle = 1300.0f;  // sobe de marcha acelerando (motor em ~1350-1450 rpm)
    const float kUpshiftRpmCoast    = 1250.0f;  // sobe de marcha sem acelerar
    const float kDownshiftRpm       = 640.0f;   // reduz a marcha
    const float kKickdownRpm        = 1000.0f;  // acelerando abaixo deste giro, tenta reduzir...
    const float kKickdownMaxRpm     = 1200.0f;  // ...se na marcha de baixo o giro ficar abaixo disto
    const float kStallRpm           = 1100.0f;  // conversor de torque: RPM acelerando parado
    const float kMinShiftInterval   = 0.8f;     // s entre trocas de marcha
    const float kShiftDipTime       = 0.3f;     // s com carga reduzida durante a troca

    // ------------------------------------------------------------------------
    // Partida / desligamento (tempos medidos no envelope dos arquivos)
    // ------------------------------------------------------------------------
    const float kStartCatchTime = 1.1f;   // s: o motor "pega" em engine_start.wav
    const float kStartLoopFade  = 0.9f;   // s: loop de marcha lenta entra sob o fim da partida
    const float kStopLoopFade   = 0.35f;  // s: loop sai ao desligar (engine_stop assume)

    // ------------------------------------------------------------------------
    // Mixagem e espacialização
    // ------------------------------------------------------------------------
    const float kMasterVolume  = 0.5f;
    const float kRefDistance   = 12.0f;   // m: até aqui, volume cheio (= distância padrão da câmera Orbit)
    const float kMaxDistance   = 800.0f;  // m: além disso, silêncio
    const float kMaxPan        = 0.7f;
    const float kOneShotLevel  = 1.0f;    // nível de partida/desligamento após a normalização (1 = igual aos loops)
    const float kOneShotWindow = 1.0f;    // s: janela usada para medir o volume dos one-shots
    const float kOneShotHighPass = 45.0f; // Hz: remove o ronco subgrave (inaudível) dos one-shots
    const float kOneShotMaxPeak  = 0.95f; // pico máximo dos one-shots na saída (folga contra clipping)
    const int   kMixBlock      = 256;     // quadros por bloco de mixagem (rampas de ganho)

    typedef BusAudioClip Clip;

    // Decodifica um .wav para float mono na taxa original
    bool LoadClip(const std::string& path, Clip& clip)
    {
        ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 1, 0);
        ma_decoder dec;
        if (ma_decoder_init_file(path.c_str(), &cfg, &dec) != MA_SUCCESS)
        {
            fprintf(stderr, "Audio: nao foi possivel abrir \"%s\"\n", path.c_str());
            return false;
        }

        clip.rate = (float)dec.outputSampleRate;
        clip.data.clear();
        float buf[4096];
        for (;;)
        {
            ma_uint64 read = 0;
            ma_decoder_read_pcm_frames(&dec, buf, 4096, &read);
            if (read == 0) break;
            clip.data.insert(clip.data.end(), buf, buf + read);
        }
        ma_decoder_uninit(&dec);
        return !clip.data.empty();
    }

    // Transforma uma gravação em um loop sem emenda: os últimos N quadros são
    // misturados (crossfade de potência constante) com os N primeiros e removidos.
    // Também normaliza o volume (RMS) para que todas as amostras tenham o mesmo nível.
    void MakeSeamlessLoop(Clip& clip)
    {
        const size_t len = clip.data.size();
        const size_t n   = std::min((size_t)(kLoopCrossfade * clip.rate), len / 3);
        if (n > 0)
        {
            const size_t out_len = len - n;
            for (size_t i = 0; i < n; ++i)
            {
                const float t = ((float)i + 0.5f) / (float)n;
                clip.data[i] = clip.data[i] * std::sqrt(t) + clip.data[out_len + i] * std::sqrt(1.0f - t);
            }
            clip.data.resize(out_len);
        }

        double sum = 0.0;
        for (float s : clip.data) sum += (double)s * s;
        const float rms = (float)std::sqrt(sum / std::max<size_t>(1, clip.data.size()));
        if (rms > 1e-5f)
        {
            const float g = kLoopRms / rms;
            for (float& s : clip.data) s *= g;
        }
    }

    // Filtro biquad (fórmulas do "Audio EQ Cookbook", R. Bristow-Johnson), forma direta I
    struct Biquad
    {
        double b0, b1, b2, a1, a2;
        double x1, x2, y1, y2;

        static Biquad HighPass(double f0, double q, double rate)
        {
            const double w = 2.0 * 3.14159265358979 * f0 / rate;
            const double alpha = std::sin(w) / (2.0 * q), c = std::cos(w), a0 = 1.0 + alpha;
            Biquad bq = { (1.0 + c) / 2.0 / a0, -(1.0 + c) / a0, (1.0 + c) / 2.0 / a0,
                          -2.0 * c / a0, (1.0 - alpha) / a0, 0, 0, 0, 0 };
            return bq;
        }
        static Biquad HighShelf(double f0, double gain_db, double q, double rate)
        {
            const double A = std::pow(10.0, gain_db / 40.0);
            const double w = 2.0 * 3.14159265358979 * f0 / rate;
            const double alpha = std::sin(w) / (2.0 * q), c = std::cos(w), sA = 2.0 * std::sqrt(A) * alpha;
            const double a0 = (A + 1) - (A - 1) * c + sA;
            Biquad bq = { A * ((A + 1) + (A - 1) * c + sA) / a0, -2.0 * A * ((A - 1) + (A + 1) * c) / a0,
                          A * ((A + 1) + (A - 1) * c - sA) / a0,  2.0 * ((A - 1) - (A + 1) * c) / a0,
                          ((A + 1) - (A - 1) * c - sA) / a0, 0, 0, 0, 0 };
            return bq;
        }
        float Process(float x)
        {
            const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return (float)y;
        }
    };

    // Normaliza um som curto (partida/desligamento) para o mesmo volume percebido dos loops.
    //   1. Passa-altas em kOneShotHighPass Hz (4ª ordem): engine_start/engine_stop têm ~90% da
    //      energia entre 5 e 40 Hz (quase infrassom), inaudível mas responsável pelos picos.
    //      Sem esse ronco, sobra margem para aumentar o volume do que realmente se ouve.
    //   2. Loudness com ponderação K (aproximação da ITU-R BS.1770, base do LUFS): shelf de +4 dB
    //      acima de ~1,7 kHz e passa-altas em 38 Hz, medida na janela de kOneShotWindow s mais alta
    //      (silêncios no início/fim não distorcem a medida). Nos loops, essa medida ~ RMS simples.
    //   3. Ganho limitado para que o pico, com o volume mestre, não passe de kOneShotMaxPeak (sem clipping).
    void NormalizeOneShot(Clip& clip)
    {
        const size_t len = clip.data.size();
        if (len == 0) return;
        const double rate = clip.rate;

        // 1. Remove o subgrave
        Biquad hp1 = Biquad::HighPass(kOneShotHighPass, 0.5412, rate); // Butterworth 4ª ordem =
        Biquad hp2 = Biquad::HighPass(kOneShotHighPass, 1.3066, rate); // 2 biquads com estes Q
        for (float& s : clip.data) s = hp2.Process(hp1.Process(s));

        // 2. Loudness ponderada K na janela mais alta (soma móvel dos quadrados)
        Biquad shelf = Biquad::HighShelf(1681.0, 4.0, 0.7071, rate);
        Biquad rlb   = Biquad::HighPass(38.0, 0.5, rate);
        std::vector<float> k(len);
        for (size_t i = 0; i < len; ++i) k[i] = rlb.Process(shelf.Process(clip.data[i]));

        const size_t win = std::max<size_t>(1, std::min(len, (size_t)(kOneShotWindow * rate)));
        double sum = 0.0, best = 0.0;
        float  peak = 0.0f;
        for (size_t i = 0; i < len; ++i)
        {
            sum += (double)k[i] * k[i];
            if (i >= win) sum -= (double)k[i - win] * k[i - win];
            if (i + 1 >= win) best = std::max(best, sum);
            peak = std::max(peak, std::abs(clip.data[i]));
        }
        const float loudness = (float)std::sqrt(best / (double)win);
        if (loudness < 1e-5f) return;

        // 3. Ganho até o nível dos loops, sem clipping
        float g = kOneShotLevel * kLoopRms / loudness;
        if (peak > 1e-5f) g = std::min(g, kOneShotMaxPeak / (peak * kMasterVolume));
        for (float& s : clip.data) s *= g;
        printf("Audio: one-shot normalizado (loudness K %.3f -> %.3f, ganho %.2f%s)\n",
               loudness, loudness * g, g, (g * peak * kMasterVolume >= kOneShotMaxPeak * 0.999f) ? ", limitado pelo pico" : "");
    }

    // Leitura com interpolação linear; avança a posição e trata o fim (loop ou parada)
    inline float SampleAt(const Clip& clip, double pos)
    {
        const size_t len = clip.data.size();
        const size_t i0  = (size_t)pos;
        const size_t i1  = (i0 + 1 < len) ? i0 + 1 : 0;
        const float  f   = (float)(pos - (double)i0);
        return clip.data[i0] + (clip.data[i1] - clip.data[i0]) * f;
    }

    // Aproximação exponencial dependente de Delta T (independe do FPS)
    inline float Approach(float x, float target, float tau, float dt)
    {
        return x + (target - x) * (1.0f - std::exp(-dt / std::max(1e-4f, tau)));
    }
}

// ============================================================================
// Estado compartilhado com a thread de áudio
// ============================================================================
struct BusAudio::Impl
{
    ma_device device;

    Clip  loops[2][kNumRpmSamples];   // [0] = unloaded, [1] = loaded
    float ref_rpm[kNumRpmSamples];
    float log_step;                   // ln(razão de RPM entre amostras vizinhas)
    Clip  start_clip, stop_clip;
    float dev_rate;

    // Parâmetros publicados pela thread principal
    std::atomic<float> p_rpm, p_load, p_level, p_gain_l, p_gain_r;
    std::atomic<int>   p_start_req, p_stop_req;

    // Estado exclusivo da thread de áudio
    double loop_pos[2][kNumRpmSamples];
    float  loop_gain[2][kNumRpmSamples];
    float  gain_l, gain_r;
    int    seen_start, seen_stop;
    bool   start_playing, stop_playing;
    double start_pos, stop_pos;
    float  start_gain;                // < 1 quando a partida é interrompida (fade-out)
    bool   start_cancel;

    Impl()
        : log_step(0.0f), dev_rate(48000.0f),
          p_rpm(kIdleRpm), p_load(0.0f), p_level(0.0f), p_gain_l(0.0f), p_gain_r(0.0f),
          p_start_req(0), p_stop_req(0),
          gain_l(0.0f), gain_r(0.0f), seen_start(0), seen_stop(0),
          start_playing(false), stop_playing(false), start_pos(0.0), stop_pos(0.0),
          start_gain(1.0f), start_cancel(false)
    {
        std::memset(loop_pos, 0, sizeof(loop_pos));
        std::memset(loop_gain, 0, sizeof(loop_gain));
        std::memset(&device, 0, sizeof(device));
        for (int i = 0; i < kNumRpmSamples; ++i) ref_rpm[i] = kIdleRpm;
    }

    void MixBlock(float* out, ma_uint32 frames);
};

// Mistura um bloco de até kMixBlock quadros (estéreo intercalado)
void BusAudio::Impl::MixBlock(float* out, ma_uint32 frames)
{
    float mono[kMixBlock];
    std::fill(mono, mono + frames, 0.0f);
    const float inv_frames = 1.0f / (float)frames;

    // --- Disparos de partida / desligamento ---
    const int start_req = p_start_req.load(std::memory_order_relaxed);
    if (start_req != seen_start)
    {
        seen_start    = start_req;
        start_playing = !start_clip.Empty();
        start_pos     = 0.0;
        start_gain    = 1.0f;
        start_cancel  = false;
        stop_playing  = false;
    }
    const int stop_req = p_stop_req.load(std::memory_order_relaxed);
    if (stop_req != seen_stop)
    {
        seen_stop    = stop_req;
        stop_playing = !stop_clip.Empty();
        stop_pos     = 0.0;
        start_cancel = true;   // se ainda estava dando partida, a partida some rápido
    }

    // --- Ganho alvo de cada loop: 2 amostras vizinhas de RPM x 2 cargas ---
    const float rpm   = p_rpm.load(std::memory_order_relaxed);
    const float load  = std::min(1.0f, std::max(0.0f, p_load.load(std::memory_order_relaxed)));
    const float level = p_level.load(std::memory_order_relaxed);

    float target[2][kNumRpmSamples];
    std::memset(target, 0, sizeof(target));
    if (level > 0.0f && log_step > 0.0f)
    {
        float x = std::log(std::max(rpm, 1.0f) / ref_rpm[0]) / log_step;
        x = std::min((float)(kNumRpmSamples - 1), std::max(0.0f, x));
        const int   i0 = (int)x;
        const int   i1 = std::min(i0 + 1, kNumRpmSamples - 1);
        const float f  = x - (float)i0;
        const float w_rpm0 = std::cos(f * 0.5f * kPi), w_rpm1 = std::sin(f * 0.5f * kPi);
        const float w_load[2] = { std::cos(load * 0.5f * kPi), std::sin(load * 0.5f * kPi) };
        for (int l = 0; l < 2; ++l)
        {
            target[l][i0] += level * w_load[l] * w_rpm0;
            target[l][i1] += level * w_load[l] * w_rpm1;
        }
    }

    // --- Loops do motor, reamostrados para o pitch do RPM atual ---
    for (int l = 0; l < 2; ++l)
    {
        for (int i = 0; i < kNumRpmSamples; ++i)
        {
            const Clip& clip = loops[l][i];
            const float g0 = loop_gain[l][i];
            const float g1 = target[l][i];
            if ((g0 < 1e-5f && g1 < 1e-5f) || clip.Empty())
            {
                loop_gain[l][i] = 0.0f;
                continue;
            }

            const double len  = (double)clip.data.size();
            const double step = (double)(clip.rate / dev_rate) * (double)(rpm / ref_rpm[i]);
            const float  dg   = (g1 - g0) * inv_frames;
            double pos = loop_pos[l][i];
            for (ma_uint32 n = 0; n < frames; ++n)
            {
                mono[n] += SampleAt(clip, pos) * (g0 + dg * (float)n);
                pos += step;
                if (pos >= len) pos -= len;
            }
            loop_pos[l][i]  = pos;
            loop_gain[l][i] = g1;
        }
    }

    // --- One-shots (pitch original) ---
    if (start_playing)
    {
        const double step = (double)(start_clip.rate / dev_rate);
        const double len  = (double)start_clip.data.size();
        const float  fade = start_cancel ? (float)frames / (0.12f * dev_rate) : 0.0f;
        for (ma_uint32 n = 0; n < frames && start_pos < len - 1.0; ++n)
        {
            mono[n] += SampleAt(start_clip, start_pos) * start_gain;
            start_pos += step;
        }
        start_gain = std::max(0.0f, start_gain - fade);
        if (start_pos >= len - 1.0 || start_gain <= 0.0f) start_playing = false;
    }
    if (stop_playing)
    {
        const double step = (double)(stop_clip.rate / dev_rate);
        const double len  = (double)stop_clip.data.size();
        for (ma_uint32 n = 0; n < frames && stop_pos < len - 1.0; ++n)
        {
            mono[n] += SampleAt(stop_clip, stop_pos);
            stop_pos += step;
        }
        if (stop_pos >= len - 1.0) stop_playing = false;
    }

    // --- Volume (distância/mudo) e panorâmica estéreo com rampa ---
    const float gl1 = p_gain_l.load(std::memory_order_relaxed);
    const float gr1 = p_gain_r.load(std::memory_order_relaxed);
    const float dgl = (gl1 - gain_l) * inv_frames;
    const float dgr = (gr1 - gain_r) * inv_frames;
    for (ma_uint32 n = 0; n < frames; ++n)
    {
        const float gl = gain_l + dgl * (float)n;
        const float gr = gain_r + dgr * (float)n;
        out[2 * n + 0] = std::max(-1.0f, std::min(1.0f, mono[n] * gl));
        out[2 * n + 1] = std::max(-1.0f, std::min(1.0f, mono[n] * gr));
    }
    gain_l = gl1;
    gain_r = gr1;
}

// Callback do miniaudio (thread de áudio): divide o pedido em blocos de mixagem
static void DataCallback(ma_device* device, void* output, const void* input, ma_uint32 frame_count)
{
    (void)input;
    BusAudio::Impl* impl = (BusAudio::Impl*)device->pUserData;
    float* out = (float*)output;
    while (frame_count > 0)
    {
        const ma_uint32 n = std::min<ma_uint32>(frame_count, kMixBlock);
        impl->MixBlock(out, n);
        out         += 2 * n;
        frame_count -= n;
    }
}

// ============================================================================
// BusAudio (thread principal)
// ============================================================================
BusAudio::BusAudio()
    : impl(nullptr), device_ok(false), muted(false), state(Off), state_time(0.0f),
      rpm(kIdleRpm), load(0.0f), loop_level(0.0f), master_gain(0.0f),
      auto_gear(1), shift_timer(0.0f)
{
}

BusAudio::~BusAudio()
{
    Shutdown();
}

bool BusAudio::Init(const std::string& sound_dir)
{
    Shutdown();
    impl = new Impl();

    // RPM de referência das amostras: progressão geométrica de kIdleRpm a kTopSampleRpm
    impl->log_step = std::log(kTopSampleRpm / kIdleRpm) / (float)(kNumRpmSamples - 1);
    for (int i = 0; i < kNumRpmSamples; ++i)
        impl->ref_rpm[i] = kIdleRpm * std::exp(impl->log_step * (float)i);

    bool ok = true;
    const char* load_names[2] = { "unloaded", "loaded" };
    for (int l = 0; l < 2; ++l)
    {
        for (int i = 0; i < kNumRpmSamples; ++i)
        {
            char name[64];
            snprintf(name, sizeof(name), "engine_rpm_%d_%s.wav", i + 1, load_names[l]);
            if (LoadClip(sound_dir + name, impl->loops[l][i]))
                MakeSeamlessLoop(impl->loops[l][i]);
            else
                ok = false;
        }
    }
    if (LoadClip(sound_dir + "engine_start.wav", impl->start_clip)) NormalizeOneShot(impl->start_clip);
    if (LoadClip(sound_dir + "engine_stop.wav",  impl->stop_clip))  NormalizeOneShot(impl->stop_clip);

    if (!ok)
    {
        fprintf(stderr, "Audio: amostras do motor ausentes em \"%s\". Simulador seguira sem som.\n", sound_dir.c_str());
        delete impl;
        impl = nullptr;
        return false;
    }

    // Dispositivo de saída: float estéreo na taxa nativa do sistema
    ma_device_config cfg   = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format    = ma_format_f32;
    cfg.playback.channels  = 2;
    cfg.sampleRate         = 0;
    cfg.dataCallback       = DataCallback;
    cfg.pUserData          = impl;

    if (ma_device_init(NULL, &cfg, &impl->device) != MA_SUCCESS)
    {
        fprintf(stderr, "Audio: nenhum dispositivo de saida disponivel. Simulador seguira sem som.\n");
        delete impl;
        impl = nullptr;
        return false;
    }
    impl->dev_rate = (float)impl->device.sampleRate;

    if (ma_device_start(&impl->device) != MA_SUCCESS)
    {
        fprintf(stderr, "Audio: falha ao iniciar o dispositivo de saida.\n");
        ma_device_uninit(&impl->device);
        delete impl;
        impl = nullptr;
        return false;
    }

    device_ok = true;
    printf("Audio: %s, %u Hz. Motor: E (liga/desliga), Som: M (mudo)\n",
           impl->device.playback.name, impl->device.sampleRate);
    return true;
}

void BusAudio::Shutdown()
{
    if (impl)
    {
        if (device_ok)
            ma_device_uninit(&impl->device);
        delete impl;
        impl = nullptr;
    }
    device_ok = false;
}

void BusAudio::StartEngine()
{
    if (state == Running || state == Cranking)
        return;
    state      = Cranking;
    state_time = 0.0f;
    rpm        = kIdleRpm;
    auto_gear  = 1;
    if (impl) impl->p_start_req.fetch_add(1);
    printf("Motor (E): DANDO PARTIDA\n");
}

void BusAudio::StopEngine()
{
    if (state == Off || state == Stopping)
        return;
    state      = Stopping;
    state_time = 0.0f;
    if (impl) impl->p_stop_req.fetch_add(1);
    printf("Motor (E): DESLIGADO\n");
}

void BusAudio::OnKey(int key, int action)
{
    if (action != GLFW_PRESS)
        return;

    if (key == GLFW_KEY_E)
    {
        if (state == Running || state == Cranking) StopEngine();
        else                                       StartEngine();
    }
    else if (key == GLFW_KEY_M)
    {
        muted = !muted;
        printf("Som (M): %s\n", muted ? "MUDO" : "LIGADO");
    }
}

void BusAudio::Update(double deltaT, const Bus& bus, const glm::mat4& view)
{
    // Delta T limitado: travadas longas (ex.: arrastar a janela) não geram saltos
    const float dt = std::min(0.1f, std::max(0.0f, (float)deltaT));
    state_time  += dt;
    shift_timer += dt;

    // --- Máquina de estados do motor ---
    const float stop_duration = (impl && !impl->stop_clip.Empty()) ? impl->stop_clip.Duration() : 2.0f;
    if (state == Cranking && state_time >= kStartCatchTime)
    {
        state      = Running;
        state_time = 0.0f;
    }
    else if (state == Stopping && state_time >= stop_duration)
    {
        state      = Off;
        state_time = 0.0f;
    }

    // Envelope do loop: entra sob o fim da partida, sai rápido ao desligar
    if (state == Running) loop_level = std::min(1.0f, loop_level + dt / kStartLoopFade);
    else                  loop_level = std::max(0.0f, loop_level - dt / kStopLoopFade);

    // --- Câmbio automático virtual ---
    const bool  throttle = (state == Running) && bus.throttle_active;
    const float v        = std::abs(bus.speed);
    if (bus.gear < 0) auto_gear = 1; // ré usa a relação da 1ª

    float wheel_rpm = v / kGearTopSpeed[auto_gear - 1] * kMaxRpm;
    if (bus.gear > 0 && shift_timer >= kMinShiftInterval)
    {
        const float upshift = throttle ? kUpshiftRpmThrottle : kUpshiftRpmCoast;
        if (auto_gear < kNumGears && wheel_rpm > upshift)
        {
            ++auto_gear;
            shift_timer = 0.0f;
        }
        else if (auto_gear > 1 &&
                 (wheel_rpm < kDownshiftRpm ||
                  // Kick-down: acelerando com giro baixo, reduz se a marcha de baixo não passar do limite
                  (throttle && wheel_rpm < kKickdownRpm &&
                   v / kGearTopSpeed[auto_gear - 2] * kMaxRpm < kKickdownMaxRpm)))
        {
            --auto_gear;
            shift_timer = 0.0f;
        }
        wheel_rpm = v / kGearTopSpeed[auto_gear - 1] * kMaxRpm;
    }

    // --- RPM alvo ---
    float target_rpm = kIdleRpm;
    if (state == Running)
    {
        if (throttle)
        {
            // Conversor de torque: patina nas marchas baixas e permite subir o giro parado
            const float slip = (auto_gear <= 2) ? 0.12f : 0.04f;
            target_rpm = std::max(wheel_rpm * (1.0f + slip), kStallRpm);
        }
        else
        {
            // Sem acelerar: o giro acompanha as rodas (freio motor) até a marcha lenta
            target_rpm = std::max(wheel_rpm, kIdleRpm);
        }
    }
    else if (state == Stopping || state == Off)
    {
        target_rpm = 0.6f * kIdleRpm; // o giro cai enquanto o loop some
    }
    target_rpm = std::min(target_rpm, kMaxRpm);

    const float rpm_tau = (target_rpm > rpm) ? (throttle ? 0.45f : 0.3f) : 0.35f;
    rpm = Approach(rpm, target_rpm, (state == Stopping) ? 0.25f : rpm_tau, dt);

    // --- Carga: acelerando = loaded; alivia durante a troca de marcha ---
    float target_load = throttle ? 1.0f : 0.0f;
    if (throttle && shift_timer < kShiftDipTime)
        target_load = 0.25f;
    load = Approach(load, target_load, 0.12f, dt);

    // Volume do motor cresce com o giro e com a carga
    const float rpm_n      = std::min(1.0f, std::max(0.0f, (rpm - kIdleRpm) / (kMaxRpm - kIdleRpm)));
    const float engine_vol = (0.6f + 0.4f * rpm_n) * (0.85f + 0.3f * load);

    // --- Espacialização: posição da câmera e vetor "direita" a partir da matriz View ---
    //   View = [R | t]  =>  câmera = -R^T t;  direita = 1ª linha de R
    const glm::vec3 t(view[3][0], view[3][1], view[3][2]);
    const glm::vec3 cam(-(view[0][0] * t.x + view[0][1] * t.y + view[0][2] * t.z),
                        -(view[1][0] * t.x + view[1][1] * t.y + view[1][2] * t.z),
                        -(view[2][0] * t.x + view[2][1] * t.y + view[2][2] * t.z));
    const glm::vec3 right(view[0][0], view[1][0], view[2][0]);

    const glm::vec4 src4 = bus.GetCenterGlobal();
    const glm::vec3 to_src(src4.x - cam.x, src4.y - cam.y, src4.z - cam.z);
    const float dist = std::sqrt(to_src.x * to_src.x + to_src.y * to_src.y + to_src.z * to_src.z);

    float dist_gain = kRefDistance / std::max(dist, kRefDistance);
    if (dist > kMaxDistance) dist_gain = 0.0f;

    float pan = 0.0f;
    if (dist > 1e-3f)
    {
        const float side   = (to_src.x * right.x + to_src.y * right.y + to_src.z * right.z) / dist;
        const float s      = std::min(1.0f, std::max(0.0f, (dist - 1.0f) / 5.0f));
        const float spread = s * s * (3.0f - 2.0f * s); // perto do ônibus, som centralizado
        pan = std::min(1.0f, std::max(-1.0f, side)) * kMaxPan * spread;
    }
    const float angle  = (pan + 1.0f) * 0.25f * kPi;
    const float pan_l  = std::min(1.0f, std::cos(angle) * 1.41421356f);
    const float pan_r  = std::min(1.0f, std::sin(angle) * 1.41421356f);

    master_gain = Approach(master_gain, muted ? 0.0f : kMasterVolume * dist_gain, 0.08f, dt);

    // --- Publica para a thread de áudio ---
    if (impl)
    {
        impl->p_rpm.store(rpm, std::memory_order_relaxed);
        impl->p_load.store(load, std::memory_order_relaxed);
        impl->p_level.store(loop_level * engine_vol, std::memory_order_relaxed);
        impl->p_gain_l.store(master_gain * pan_l, std::memory_order_relaxed);
        impl->p_gain_r.store(master_gain * pan_r, std::memory_order_relaxed);
    }
}
