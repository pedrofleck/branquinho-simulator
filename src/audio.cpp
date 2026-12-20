// ============================================================================
// audio.cpp - Som do motor do ônibus "Branquinho"
//
// Arquitetura:
//   Thread principal (Update, a cada quadro, com Delta T):
//     estado do motor (desligado / partida / ligado / desligando), RPM e carga
//     (lidos do motor simulado em bus_drivetrain.cpp) e posição do som em
//     relação à câmera.
//     O resultado é publicado em variáveis atômicas.
//   Thread de áudio (StreamCallback, chamada pela SDL quando o dispositivo pede amostras):
//     lê os parâmetros, escolhe as amostras de RPM vizinhas, reamostra cada uma
//     para o pitch exato (interpolação linear) e mistura tudo, com rampas de
//     ganho por bloco para evitar estalos.
//
// Amostras (data/branquinho/sound):
//   engine_rpm_N_{loaded,unloaded}.wav     : loops do motor em RPM crescente (N = 1..9, 12, 14)
//   engine_start.wav / engine_stop.wav     : partida e desligamento
//   (rotação de cada amostra em kSampleRpm, do .cfg de som original do OMSI)
//
// Efeitos (canais SfxChannel, mixados junto com o motor; ver kSfxInfo):
//   pt1_abre / pt1_fecha       : porta dianteira abrindo / fechando
//   pt2_abre / pt2_fecha       : porta traseira abrindo / fechando
//   freando                    : loop enquanto o pedal de freio está pressionado em movimento
//   freiosolta                 : ao soltar o freio; toque curto => mais curto e mais baixo
//   reverse                    : loop (bipe) com a marcha à ré engatada
//   freiodemao_on / _off       : ao puxar / soltar o freio de mão
//   balao                      : descarga do secador de ar, de 1 a 4 min, com o ônibus parado
//
// Espacialização: cada som sai de um emissor preso ao ônibus (ver Emitter). Para cada
// emissor, a thread principal calcula volume (distância) e panorâmica (lado em relação
// à câmera) a partir da sua posição no mundo; a thread de áudio mistura cada fonte
// com os ganhos do seu emissor.
// ============================================================================

#include "audio.h"

#include <algorithm>
#include <cstdint>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include <SDL3/SDL.h>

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
    // Amostras usadas e rotação de cada uma. Fonte: o som original do ônibus no OMSI
    // (Sound_17.230\17.210OD.cfg, seção 17.230_ext): o autor tocou cada engine_rpm_N no
    // pitch original nas rotações 575, 700, 800, 900, 1100, 1300, 1500, 1700, 1900, 2100
    // (N = 12) e 2300 (N = 14), e não usou as amostras 10, 11 e 13. A rotação "engine_n"
    // do OMSI é a do motor simulado lá (corte em 2720 rpm, como o MWM), mas com marcha
    // lenta em ~575-590 rpm; aqui a escala é esticada para a lenta do MWM (750 rpm, que é
    // também a frequência de ignição medida em engine_rpm_1), mantendo o topo:
    //   rpm = 750 + (engine_n - 575) * (2300 - 750) / (2300 - 575)
    const int   kNumRpmSamples = 11;
    const int   kSampleFile[kNumRpmSamples] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 14 };
    constexpr float OmsiToRpm(float engine_n) { return 750.0f + (engine_n - 575.0f) * (1550.0f / 1725.0f); }
    const float kSampleRpm[kNumRpmSamples] = {
        OmsiToRpm( 575.0f), OmsiToRpm( 700.0f), OmsiToRpm( 800.0f), OmsiToRpm( 900.0f),
        OmsiToRpm(1100.0f), OmsiToRpm(1300.0f), OmsiToRpm(1500.0f), OmsiToRpm(1700.0f),
        OmsiToRpm(1900.0f), OmsiToRpm(2100.0f), OmsiToRpm(2300.0f),
    };
    const float kIdleRpm = kSampleRpm[0];   // 750 rpm, marcha lenta do MWM 6.12 TCE

    // Amostras usadas em cada carga ([0] = motor aliviado, "unloaded"; [1] = motor puxando,
    // "loaded"). As "loaded" 6 e 7 são bem mais abafadas que as vizinhas (centroide espectral
    // ~400 Hz contra ~1 kHz) e soam como motor girando solto; por isso o som com carga não as
    // usa e, nessa faixa, estica as amostras 5 e 8. O som aliviado usa todas.
    const bool kSampleUsed[2][kNumRpmSamples] = {
        { true, true, true, true, true, true,  true,  true, true, true, true },
        { true, true, true, true, true, false, false, true, true, true, true },
    };

    const float kLoopCrossfade = 0.25f;    // s: emenda suave no fim de cada loop
    const float kLoopRms       = 0.25f;    // RMS alvo de todos os loops (normalização)

    // ------------------------------------------------------------------------
    // RPM e carga vêm do motor simulado (Bus::engine_rpm / engine_load, ver
    // bus_drivetrain.cpp): trocas de marcha, stall do conversor e lock-up já
    // aparecem no giro. Aqui só se suaviza o que a física (60 Hz) entrega.
    // ------------------------------------------------------------------------
    const float kRpmSmoothing   = 0.04f;   // s
    const float kLoadSmoothing  = 0.12f;   // s
    const float kMinPitchRpm    = 0.6f * kIdleRpm; // abaixo disso (partida/parada) o loop está saindo
    const float kLoudestRpm     = 2200.0f; // volume máximo do motor (potência máxima)
    // Combustível que o governador de marcha lenta injeta sem carga: abaixo disso, som "sem carga"
    const float kIdleLoad       = 0.15f;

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
    // Volume pela distância d ao emissor:
    //   d <= kRefDistance: (kRefDistance + kNearSoftness) / (d + kNearSoftness)
    //       (cresce suavemente ao se aproximar: ~1.35x colado na fonte, para que dentro
    //        do ônibus se perceba de onde vem cada som sem estourar o volume)
    //   d >  kRefDistance: kRefDistance / d  (queda 1/d)
    const float kRefDistance   = 12.0f;   // m: volume 1 (= distância padrão da câmera Orbit)
    const float kNearSoftness  = 30.0f;   // m: suavidade do ganho perto da fonte
    const float kMaxDistance   = 800.0f;  // m: além disso, silêncio
    const float kMaxPan        = 0.7f;
    const float kPanNearDist   = 0.3f;    // m: abaixo disto o emissor soa centralizado...
    const float kPanFullDist   = 1.8f;    // m: ...e a partir disto, com panorâmica total
    const float kEmitterSmooth = 0.08f;   // s: suavização dos ganhos (ex.: ao trocar de câmera)
    const float kOneShotLevel  = 1.0f;    // nível de partida/desligamento após a normalização (1 = igual aos loops)
    const float kOneShotWindow = 1.0f;    // s: janela usada para medir o volume dos one-shots
    const float kOneShotHighPass = 45.0f; // Hz: remove o ronco subgrave (inaudível) dos one-shots
    const float kOneShotMaxPeak  = 0.95f; // pico máximo dos one-shots na saída (folga contra clipping)
    const int   kMixBlock      = 256;     // quadros por bloco de mixagem (rampas de ganho)

    // ------------------------------------------------------------------------
    // Emissores: de onde sai cada som, no referencial do ônibus
    // (origem no eixo traseiro ao nível do chão, Y para cima, frente em -Z,
    //  +X = lado direito/portas; carroceria de z = -8.45 a z = +3.67, meio em z ~ -2.4)
    // ------------------------------------------------------------------------
    enum Emitter
    {
        EmEngine,                          // motor dianteiro, ao lado (à direita) do motorista
        EmFrontDoorLeafA, EmFrontDoorLeafB, // topo de cada folha da porta dianteira
        EmRearDoorLeafA,  EmRearDoorLeafB,  // topo de cada folha da porta traseira
        EmChassis,                         // freios, freio de mão e secador de ar
        EmReverse,                         // bipe de ré, na traseira
        kNumEmitters
    };
    // Posições fixas (as das portas vêm de Bus::GetDoorLeafTopLocal e seguem a abertura).
    // Motorista: olhos em (-0.73, 2.32, -6.88).
    const glm::vec4 kEngineLocal (0.05f, 1.00f, -6.90f, 1.0f);
    const glm::vec4 kChassisLocal(0.00f, 0.70f, -3.40f, 1.0f); // ~1 m à frente do meio, sob o assoalho
    const glm::vec4 kReverseLocal(0.00f, 1.00f,  3.55f, 1.0f); // para-choque traseiro

    // ------------------------------------------------------------------------
    // Efeitos sonoros (portas, freios, ré, secador de ar)
    // ------------------------------------------------------------------------
    enum SfxId
    {
        SfxFrontDoorOpen, SfxFrontDoorClose, SfxRearDoorOpen, SfxRearDoorClose,
        SfxBraking, SfxBrakeRelease, SfxReverse, SfxHandbrakeOn, SfxHandbrakeOff, SfxAirDryer,
        kNumSfx
    };
    struct SfxInfo
    {
        const char* file;
        bool        loop;     // loop contínuo (volume controlado a cada quadro) ou disparo único
        float       level;    // volume relativo após a normalização (1 = nível dos loops do motor)
        float       attack;   // s: rampa de entrada
        float       release;  // s: rampa de saída (ao parar o loop ou interromper o disparo)
        int         emitter0; // emissor de onde o som sai
        int         emitter1; // segundo emissor (-1 = nenhum); o som é dividido entre os dois
    };
    const SfxInfo kSfxInfo[kNumSfx] = {
        { "pt1_abre.wav",       false, 0.70f, 0.005f, 0.10f, EmFrontDoorLeafA, EmFrontDoorLeafB },
        { "pt1_fecha.wav",      false, 0.70f, 0.005f, 0.10f, EmFrontDoorLeafA, EmFrontDoorLeafB },
        { "pt2_abre.wav",       false, 0.70f, 0.005f, 0.10f, EmRearDoorLeafA,  EmRearDoorLeafB  },
        { "pt2_fecha.wav",      false, 0.70f, 0.005f, 0.10f, EmRearDoorLeafA,  EmRearDoorLeafB  },
        { "freando.wav",        true,  0.45f, 0.100f, 0.20f, EmChassis,        -1 },
        { "freiosolta.wav",     false, 0.80f, 0.005f, 0.05f, EmChassis,        -1 },
        { "reverse.wav",        true,  0.40f, 0.005f, 0.03f, EmReverse,        -1 },
        { "freiodemao_on.wav",  false, 0.75f, 0.005f, 0.05f, EmChassis,        -1 },
        { "freiodemao_off.wav", false, 0.50f, 0.005f, 0.05f, EmChassis,        -1 },
        { "balao.wav",          false, 0.95f, 0.005f, 0.05f, EmChassis,        -1 },
    };

    const float kBrakingFullSpeed     = 2.5f;   // m/s: abaixo disto o som de frenagem diminui até sumir ao parar
    const float kBrakeReleaseFullHold = 2.0f;   // s segurando o freio para freiosolta tocar inteiro e no volume normal
    const float kBrakeReleaseMinLevel = 0.35f;  // volume de freiosolta num toque rápido no freio
    const float kBrakeReleaseMinLen   = 0.30f;  // fração de freiosolta tocada num toque rápido
    const float kBrakeReleaseFadeFrac = 0.40f;  // fração final do trecho tocado que recebe fade-out
    const float kAirDryerMinInterval  = 60.0f;  // s entre descargas do secador de ar (balao)...
    const float kAirDryerMaxInterval  = 200.0f; // ...sorteado neste intervalo
    const float kAirDryerStoppedDelay = 4.0f;   // s parado antes da descarga

    typedef BusAudioClip Clip;

    // Decodifica um .wav para float mono na taxa original
    bool LoadClip(const std::string& path, Clip& clip)
    {
        SDL_AudioSpec spec;
        Uint8*        wav     = nullptr;
        Uint32        wav_len = 0;
        if (!SDL_LoadWAV(path.c_str(), &spec, &wav, &wav_len))
        {
            fprintf(stderr, "Audio: nao foi possivel abrir \"%s\" (%s)\n", path.c_str(), SDL_GetError());
            return false;
        }

        // Converte para float mono, mantendo a taxa do arquivo (a mixagem reamostra)
        const SDL_AudioSpec mono_spec = { SDL_AUDIO_F32, 1, spec.freq };
        Uint8* pcm     = nullptr;
        int    pcm_len = 0;
        const bool ok = SDL_ConvertAudioSamples(&spec, wav, (int)wav_len, &mono_spec, &pcm, &pcm_len);
        SDL_free(wav);
        if (!ok)
        {
            fprintf(stderr, "Audio: falha ao converter \"%s\" (%s)\n", path.c_str(), SDL_GetError());
            return false;
        }

        clip.rate = (float)spec.freq;
        const float* samples = (const float*)pcm;
        clip.data.assign(samples, samples + pcm_len / (int)sizeof(float));
        SDL_free(pcm);
        return !clip.data.empty();
    }

    // Emenda sem estalo: os últimos N quadros são misturados (crossfade de potência
    // constante) com os N primeiros e removidos.
    void CrossfadeLoopEnds(Clip& clip)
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
    }

    // Transforma uma gravação em um loop sem emenda e normaliza o volume (RMS)
    // para que todas as amostras do motor tenham o mesmo nível.
    void MakeSeamlessLoop(Clip& clip)
    {
        CrossfadeLoopEnds(clip);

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

// Canal de efeito sonoro: parâmetros publicados pela thread principal + estado da thread de áudio
struct BusAudioSfxChannel
{
    BusAudioClip clip;

    // Thread principal -> thread de áudio
    std::atomic<int>   p_trigger{0};   // incrementado para (re)iniciar o som
    std::atomic<float> p_level{0.0f};  // volume alvo (0 = parar com fade-out)
    std::atomic<float> p_length{1.0f}; // fração do som a tocar (disparos únicos)

    // Estado exclusivo da thread de áudio
    int    seen_trigger = 0;
    bool   playing      = false;
    double pos          = 0.0;
    double end          = 0.0;         // posição final (quadros) do trecho tocado
    double fade_len     = 0.0;         // quadros de fade-out antes de 'end' (som encurtado)
    float  gain         = 0.0f;
};

// ============================================================================
// Estado compartilhado com a thread de áudio
// ============================================================================
struct BusAudio::Impl
{
    SDL_AudioStream* stream = nullptr;  // dispositivo de saída (float estéreo na taxa do sistema)

    Clip  loops[2][kNumRpmSamples];   // [0] = motor aliviado ("unloaded"), [1] = motor puxando ("loaded")
    Clip  start_clip, stop_clip;
    float dev_rate;

    // Parâmetros publicados pela thread principal
    std::atomic<float> p_rpm, p_load, p_level;
    std::atomic<float> p_em_gain_l[kNumEmitters], p_em_gain_r[kNumEmitters]; // volume x panorâmica de cada emissor
    std::atomic<int>   p_start_req, p_stop_req;

    // Estado exclusivo da thread de áudio
    double loop_pos[2][kNumRpmSamples];
    float  loop_gain[2][kNumRpmSamples];
    float  em_gain_l[kNumEmitters], em_gain_r[kNumEmitters]; // ganhos aplicados no último bloco
    int    seen_start, seen_stop;
    bool   start_playing, stop_playing;
    double start_pos, stop_pos;
    float  start_gain;                // < 1 quando a partida é interrompida (fade-out)
    bool   start_cancel;

    // Efeitos sonoros
    BusAudioSfxChannel sfx[kNumSfx];

    // Estado da thread principal para disparar os efeitos (bordas de portas, freios, etc.)
    bool  fx_seeded;
    bool  prev_front_door, prev_rear_door, prev_handbrake, prev_brake, prev_braking, prev_reverse;
    float brake_time;                 // s com o pedal de freio pressionado
    float air_dryer_timer;            // s até a próxima descarga do secador de ar
    float stopped_time;               // s com o ônibus parado
    std::mt19937 rng;

    // Estado da thread principal: ganhos suavizados de cada emissor
    float main_em_l[kNumEmitters], main_em_r[kNumEmitters];

    Impl()
        : dev_rate(48000.0f),
          p_rpm(kIdleRpm), p_load(0.0f), p_level(0.0f),
          p_start_req(0), p_stop_req(0),
          seen_start(0), seen_stop(0),
          start_playing(false), stop_playing(false), start_pos(0.0), stop_pos(0.0),
          start_gain(1.0f), start_cancel(false),
          fx_seeded(false), prev_front_door(false), prev_rear_door(false), prev_handbrake(false),
          prev_brake(false), prev_braking(false), prev_reverse(false),
          brake_time(0.0f), air_dryer_timer(0.0f), stopped_time(0.0f), rng(std::random_device{}())
    {
        std::memset(loop_pos, 0, sizeof(loop_pos));
        std::memset(loop_gain, 0, sizeof(loop_gain));
        for (int e = 0; e < kNumEmitters; ++e)
        {
            p_em_gain_l[e].store(0.0f);
            p_em_gain_r[e].store(0.0f);
            em_gain_l[e] = em_gain_r[e] = 0.0f;
            main_em_l[e] = main_em_r[e] = 0.0f;
        }
    }

    // Rampa de ganho estéreo de cada emissor ao longo de um bloco de mixagem
    struct EmitterRamp { float l0, dl, r0, dr; };

    void MixBlock(float* out, std::uint32_t frames);
    void MixSfx(float* out, std::uint32_t frames, const EmitterRamp* ramps);
    void SilenceEmitters();

    // Thread principal: dispara / controla os efeitos a partir do estado do ônibus
    void UpdateEffects(float dt, const Bus& bus, BusAudio::EngineState engine);
    void PlaySfx(int id, float level = 1.0f, float length = 1.0f);
    void SetSfxLevel(int id, float level);
    float RandomRange(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
};

// Soma um buffer mono ao estéreo com a rampa de ganho de um emissor (peso w)
static void AddWithEmitter(float* out, const float* mono, std::uint32_t frames,
                           const BusAudio::Impl::EmitterRamp& ramp, float w)
{
    for (std::uint32_t n = 0; n < frames; ++n)
    {
        out[2 * n + 0] += mono[n] * w * (ramp.l0 + ramp.dl * (float)n);
        out[2 * n + 1] += mono[n] * w * (ramp.r0 + ramp.dr * (float)n);
    }
}

// Mistura os efeitos sonoros ativos (pitch original) no buffer estéreo, cada um
// a partir do(s) seu(s) emissor(es)
void BusAudio::Impl::MixSfx(float* out, std::uint32_t frames, const EmitterRamp* ramps)
{
    const float inv_frames = 1.0f / (float)frames;
    float mono[kMixBlock];
    for (int id = 0; id < kNumSfx; ++id)
    {
        BusAudioSfxChannel& ch   = sfx[id];
        const SfxInfo&      info = kSfxInfo[id];
        if (ch.clip.Empty())
            continue;

        const double len     = (double)ch.clip.data.size();
        const int    trigger = ch.p_trigger.load();
        if (trigger != ch.seen_trigger)
        {
            ch.seen_trigger = trigger;
            // Disparo único recomeça do início; loop já tocando (em fade-out) apenas continua
            if (!info.loop || !ch.playing)
            {
                ch.pos  = 0.0;
                ch.gain = 0.0f;
            }
            ch.playing = true;
            const float frac = std::min(1.0f, std::max(0.05f, ch.p_length.load()));
            ch.end      = info.loop ? len : std::max(2.0, len * (double)frac);
            ch.fade_len = (!info.loop && frac < 1.0f) ? ch.end * (double)kBrakeReleaseFadeFrac : 0.0;
        }
        if (!ch.playing)
            continue;

        // Rampa de volume por bloco (entrada / saída com tempos próprios)
        const float target   = ch.p_level.load();
        const float ramp     = (target > ch.gain) ? info.attack : info.release;
        const float max_step = (float)frames / (std::max(1e-3f, ramp) * dev_rate);
        const float g1       = ch.gain + std::min(max_step, std::max(-max_step, target - ch.gain));
        const float dg       = (g1 - ch.gain) * inv_frames;

        const double step = (double)(ch.clip.rate / dev_rate);
        double pos = ch.pos;
        std::fill(mono, mono + frames, 0.0f);
        for (std::uint32_t n = 0; n < frames; ++n)
        {
            float env = 1.0f;
            if (ch.fade_len > 0.0)
                env = (float)std::min(1.0, std::max(0.0, (ch.end - pos) / ch.fade_len));
            mono[n] += SampleAt(ch.clip, pos) * (ch.gain + dg * (float)n) * env;
            pos += step;
            if (info.loop)
            {
                if (pos >= len) pos -= len;
            }
            else if (pos >= ch.end - 1.0)
            {
                ch.playing = false;
                break;
            }
        }
        ch.pos  = pos;
        ch.gain = g1;
        if (target <= 0.0f && g1 <= 0.0f)
            ch.playing = false;

        // Dois emissores (folhas de uma porta): divide a potência igualmente entre eles
        if (info.emitter1 >= 0)
        {
            const float w = 0.70710678f;
            AddWithEmitter(out, mono, frames, ramps[info.emitter0], w);
            AddWithEmitter(out, mono, frames, ramps[info.emitter1], w);
        }
        else
            AddWithEmitter(out, mono, frames, ramps[info.emitter0], 1.0f);
    }
}

void BusAudio::Impl::PlaySfx(int id, float level, float length)
{
    sfx[id].p_level.store(level * kSfxInfo[id].level);
    sfx[id].p_length.store(length);
    sfx[id].p_trigger.fetch_add(1);
}

void BusAudio::Impl::SetSfxLevel(int id, float level)
{
    sfx[id].p_level.store(level * kSfxInfo[id].level);
}

void BusAudio::Impl::UpdateEffects(float dt, const Bus& bus, BusAudio::EngineState engine)
{
    const float v          = std::abs(bus.speed);
    const bool  electrical = (engine == BusAudio::Running || engine == BusAudio::Cranking);
    const bool  brake      = bus.brake_pedal_active;
    const bool  reverse    = (bus.gear < 0) && electrical; // bipe de ré precisa do sistema elétrico

    // Primeiro quadro: só registra o estado inicial (sem disparar sons de portas/freio de mão)
    if (!fx_seeded)
    {
        fx_seeded       = true;
        prev_front_door = bus.front_door_target;
        prev_rear_door  = bus.rear_door_target;
        prev_handbrake  = bus.handbrake_engaged;
        prev_brake      = brake;
        air_dryer_timer = RandomRange(kAirDryerMinInterval, kAirDryerMaxInterval);
    }

    // --- Portas: som ao mudar o alvo; o som do sentido oposto sai com fade ---
    if (bus.front_door_target != prev_front_door)
    {
        prev_front_door = bus.front_door_target;
        PlaySfx(prev_front_door ? SfxFrontDoorOpen : SfxFrontDoorClose);
        SetSfxLevel(prev_front_door ? SfxFrontDoorClose : SfxFrontDoorOpen, 0.0f);
    }
    if (bus.rear_door_target != prev_rear_door)
    {
        prev_rear_door = bus.rear_door_target;
        PlaySfx(prev_rear_door ? SfxRearDoorOpen : SfxRearDoorClose);
        SetSfxLevel(prev_rear_door ? SfxRearDoorClose : SfxRearDoorOpen, 0.0f);
    }

    // --- Frenagem: loop enquanto o pedal está pressionado com o ônibus em movimento ---
    const float braking_level = brake ? std::min(1.0f, v / kBrakingFullSpeed) : 0.0f;
    const bool  braking       = braking_level > 0.0f;
    if (braking && !prev_braking) PlaySfx(SfxBraking, braking_level);
    else                          SetSfxLevel(SfxBraking, braking_level);
    prev_braking = braking;

    // --- Soltura do freio: duração e volume proporcionais ao tempo segurando o pedal ---
    if (brake)
    {
        if (!prev_brake) brake_time = 0.0f;
        brake_time += dt;
    }
    else if (prev_brake)
    {
        const float k = std::min(1.0f, brake_time / kBrakeReleaseFullHold);
        PlaySfx(SfxBrakeRelease,
                kBrakeReleaseMinLevel + (1.0f - kBrakeReleaseMinLevel) * k,
                kBrakeReleaseMinLen   + (1.0f - kBrakeReleaseMinLen)   * k);
        brake_time = 0.0f;
    }
    prev_brake = brake;

    // --- Marcha à ré: bipe em loop ---
    if (reverse != prev_reverse)
    {
        prev_reverse = reverse;
        if (reverse) PlaySfx(SfxReverse);
        else         SetSfxLevel(SfxReverse, 0.0f);
    }

    // --- Freio de mão ---
    if (bus.handbrake_engaged != prev_handbrake)
    {
        prev_handbrake = bus.handbrake_engaged;
        PlaySfx(prev_handbrake ? SfxHandbrakeOn : SfxHandbrakeOff);
        SetSfxLevel(prev_handbrake ? SfxHandbrakeOff : SfxHandbrakeOn, 0.0f);
    }

    // --- Secador de ar (balao): o compressor só trabalha com o motor ligado; a descarga
    //     acontece na próxima vez que o ônibus estiver parado depois do intervalo sorteado ---
    stopped_time = (v < 0.05f) ? stopped_time + dt : 0.0f;
    if (engine == BusAudio::Running)
    {
        air_dryer_timer -= dt;
        if (air_dryer_timer <= 0.0f && stopped_time >= kAirDryerStoppedDelay)
        {
            PlaySfx(SfxAirDryer);
            air_dryer_timer = RandomRange(kAirDryerMinInterval, kAirDryerMaxInterval);
        }
    }
}

// Mistura um bloco de até kMixBlock quadros (estéreo intercalado)
void BusAudio::Impl::MixBlock(float* out, std::uint32_t frames)
{
    float mono[kMixBlock];   // motor (loops + partida/desligamento)
    std::fill(mono, mono + frames, 0.0f);
    std::fill(out, out + 2 * frames, 0.0f);
    const float inv_frames = 1.0f / (float)frames;

    // Rampas de ganho de cada emissor neste bloco (do valor anterior ao publicado agora)
    EmitterRamp ramps[kNumEmitters];
    for (int e = 0; e < kNumEmitters; ++e)
    {
        const float l1 = p_em_gain_l[e].load(std::memory_order_relaxed);
        const float r1 = p_em_gain_r[e].load(std::memory_order_relaxed);
        ramps[e] = { em_gain_l[e], (l1 - em_gain_l[e]) * inv_frames,
                     em_gain_r[e], (r1 - em_gain_r[e]) * inv_frames };
        em_gain_l[e] = l1;
        em_gain_r[e] = r1;
    }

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
    if (level > 0.0f)
    {
        const float w_load[2] = { std::cos(load * 0.5f * kPi), std::sin(load * 0.5f * kPi) };
        for (int l = 0; l < 2; ++l)
        {
            // Amostras vizinhas do RPM atual entre as usadas nesta carga (posição em escala log)
            const float* ref  = kSampleRpm;
            const bool*  used = kSampleUsed[l];
            int i0 = 0;
            int i1 = 1;
            for (;;)
            {
                i1 = i0 + 1;
                while (i1 < kNumRpmSamples - 1 && !used[i1])
                    ++i1;
                if (i1 >= kNumRpmSamples - 1 || rpm < ref[i1])
                    break;
                i0 = i1;
            }
            float f = std::log(std::max(rpm, 1.0f) / ref[i0]) / std::log(ref[i1] / ref[i0]);
            f = std::min(1.0f, std::max(0.0f, f));
            target[l][i0] += level * w_load[l] * std::cos(f * 0.5f * kPi);
            target[l][i1] += level * w_load[l] * std::sin(f * 0.5f * kPi);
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
            const double step = (double)(clip.rate / dev_rate) * (double)(rpm / kSampleRpm[i]);
            const float  dg   = (g1 - g0) * inv_frames;
            double pos = loop_pos[l][i];
            for (std::uint32_t n = 0; n < frames; ++n)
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
        for (std::uint32_t n = 0; n < frames && start_pos < len - 1.0; ++n)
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
        for (std::uint32_t n = 0; n < frames && stop_pos < len - 1.0; ++n)
        {
            mono[n] += SampleAt(stop_clip, stop_pos);
            stop_pos += step;
        }
        if (stop_pos >= len - 1.0) stop_playing = false;
    }

    // --- Motor: volume (distância/mudo) e panorâmica do emissor do motor ---
    AddWithEmitter(out, mono, frames, ramps[EmEngine], 1.0f);

    // --- Efeitos (portas, freios, ré, secador de ar), cada um no seu emissor ---
    MixSfx(out, frames, ramps);

    for (std::uint32_t n = 0; n < 2 * frames; ++n)
        out[n] = std::max(-1.0f, std::min(1.0f, out[n]));
}

// Zera imediatamente os ganhos de todos os emissores (pausa)
void BusAudio::Impl::SilenceEmitters()
{
    for (int e = 0; e < kNumEmitters; ++e)
    {
        main_em_l[e] = main_em_r[e] = 0.0f;
        p_em_gain_l[e].store(0.0f, std::memory_order_relaxed);
        p_em_gain_r[e].store(0.0f, std::memory_order_relaxed);
    }
}

// Callback da SDL (thread de áudio): o dispositivo pede mais amostras; mistura em blocos e entrega
static void SDLCALL StreamCallback(void* userdata, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/)
{
    BusAudio::Impl* impl = (BusAudio::Impl*)userdata;
    const int frame_bytes = 2 * (int)sizeof(float);
    std::uint32_t frame_count = (std::uint32_t)((additional_amount + frame_bytes - 1) / frame_bytes);
    float block[2 * kMixBlock];
    while (frame_count > 0)
    {
        const std::uint32_t n = std::min<std::uint32_t>(frame_count, kMixBlock);
        impl->MixBlock(block, n);
        SDL_PutAudioStreamData(stream, block, (int)(n * frame_bytes));
        frame_count -= n;
    }
}

// ============================================================================
// BusAudio (thread principal)
// ============================================================================
BusAudio::BusAudio()
    : impl(nullptr), device_ok(false), muted(false), paused(false), volume(1.0f), state(Off), state_time(0.0f),
      rpm(kIdleRpm), load(0.0f), loop_level(0.0f), master_gain(0.0f)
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

    bool ok = true;
    // [0] = motor aliviado ("unloaded"), [1] = motor puxando ("loaded"), sem as "loaded" 6 e
    // 7 (kSampleUsed). O .cfg do OMSI usa os nomes ao contrário no som interno, mas assim o
    // resultado ficou mais agradável.
    const char* load_names[2] = { "unloaded", "loaded" };
    for (int l = 0; l < 2; ++l)
    {
        for (int i = 0; i < kNumRpmSamples; ++i)
        {
            if (!kSampleUsed[l][i])
                continue;
            char name[64];
            snprintf(name, sizeof(name), "engine_rpm_%d_%s.wav", kSampleFile[i], load_names[l]);
            if (LoadClip(sound_dir + name, impl->loops[l][i]))
                MakeSeamlessLoop(impl->loops[l][i]);
            else
                ok = false;
        }
    }
    if (LoadClip(sound_dir + "engine_start.wav", impl->start_clip)) NormalizeOneShot(impl->start_clip);
    if (LoadClip(sound_dir + "engine_stop.wav",  impl->stop_clip))  NormalizeOneShot(impl->stop_clip);

    // Efeitos: arquivos ausentes apenas silenciam aquele efeito
    for (int id = 0; id < kNumSfx; ++id)
    {
        Clip& clip = impl->sfx[id].clip;
        if (!LoadClip(sound_dir + kSfxInfo[id].file, clip))
            continue;
        NormalizeOneShot(clip);
        // O bipe de ré já é um ciclo completo (bipe + silêncio); os demais loops precisam de emenda
        if (kSfxInfo[id].loop && id != SfxReverse)
            CrossfadeLoopEnds(clip);
    }

    if (!ok)
    {
        fprintf(stderr, "Audio: amostras do motor ausentes em \"%s\". Simulador seguira sem som.\n", sound_dir.c_str());
        delete impl;
        impl = nullptr;
        return false;
    }

    // Dispositivo de saída: float estéreo na taxa nativa do sistema. O subsistema de áudio é
    // iniciado aqui (e não com a janela) para o jogo seguir sem som se ele falhar.
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        fprintf(stderr, "Audio: falha ao iniciar o audio (%s). Simulador seguira sem som.\n", SDL_GetError());
        delete impl;
        impl = nullptr;
        return false;
    }
    SDL_AudioSpec dev_spec = { SDL_AUDIO_F32, 2, 48000 };
    int dev_frames = 0;
    if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &dev_spec, &dev_frames) && dev_spec.freq > 0)
        impl->dev_rate = (float)dev_spec.freq;
    const SDL_AudioSpec out_spec = { SDL_AUDIO_F32, 2, (int)impl->dev_rate };

    impl->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &out_spec, StreamCallback, impl);
    if (!impl->stream)
    {
        fprintf(stderr, "Audio: nenhum dispositivo de saida disponivel (%s). Simulador seguira sem som.\n", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        delete impl;
        impl = nullptr;
        return false;
    }
    SDL_ResumeAudioStreamDevice(impl->stream);

    device_ok = true;
    const char* dev_name = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(impl->stream));
    printf("Audio: %s, %d Hz. Motor: E (liga/desliga), Som: M (mudo)\n",
           dev_name ? dev_name : "dispositivo padrao", (int)impl->dev_rate);
    return true;
}

void BusAudio::Shutdown()
{
    if (impl)
    {
        if (impl->stream)
        {
            SDL_DestroyAudioStream(impl->stream);  // para a thread de áudio antes de liberar o mixer
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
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

void BusAudio::ToggleEngine()
{
    if (state == Running || state == Cranking) StopEngine();
    else                                       StartEngine();
}

void BusAudio::SetMuted(bool m)
{
    muted = m;
    printf("Som (M): %s\n", muted ? "MUDO" : "LIGADO");
}

void BusAudio::SetVolume(float v)
{
    volume = std::max(0.0f, std::min(1.0f, v));
}

void BusAudio::SetPaused(bool p)
{
    if (paused == p)
        return;

    paused = p;
    if (paused)
    {
        master_gain = 0.0f;
        if (impl)
            impl->SilenceEmitters();
    }
}

void BusAudio::Update(double deltaT, const Bus& bus, const glm::mat4& view)
{
    // Delta T limitado: travadas longas (ex.: arrastar a janela) não geram saltos
    const float dt = std::min(0.1f, std::max(0.0f, (float)deltaT));
    state_time  += dt;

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

    // --- RPM e carga do motor simulado ---
    // A partida e a parada usam engine_start / engine_stop; o giro do motor (que cai até
    // zero ao desligar) só define o pitch do loop enquanto ele some.
    const float engine_rpm = std::max(bus.engine_rpm, kMinPitchRpm);
    rpm = Approach(rpm, engine_rpm, kRpmSmoothing, dt);

    const float target_load = (state == Running)
                            ? std::min(1.0f, std::max(0.0f, (bus.engine_load - kIdleLoad) / (1.0f - kIdleLoad)))
                            : 0.0f;
    load = Approach(load, target_load, kLoadSmoothing, dt);

    // Volume do motor cresce com o giro e com a carga
    const float rpm_n      = std::min(1.0f, std::max(0.0f, (rpm - kIdleRpm) / (kLoudestRpm - kIdleRpm)));
    const float engine_vol = (0.6f + 0.4f * rpm_n) * (0.85f + 0.3f * load);

    // --- Espacialização: posição da câmera e vetor "direita" a partir da matriz View ---
    //   View = [R | t]  =>  câmera = -R^T t;  direita = 1ª linha de R
    const glm::vec3 t(view[3][0], view[3][1], view[3][2]);
    const glm::vec3 cam(-(view[0][0] * t.x + view[0][1] * t.y + view[0][2] * t.z),
                        -(view[1][0] * t.x + view[1][1] * t.y + view[1][2] * t.z),
                        -(view[2][0] * t.x + view[2][1] * t.y + view[2][2] * t.z));
    const glm::vec3 right(view[0][0], view[1][0], view[2][0]);

    // Volume e panorâmica de um ponto no mundo, vistos da câmera
    auto spatialize = [&](const glm::vec4& src, float& out_l, float& out_r)
    {
        const glm::vec3 to_src(src.x - cam.x, src.y - cam.y, src.z - cam.z);
        const float dist = std::sqrt(to_src.x * to_src.x + to_src.y * to_src.y + to_src.z * to_src.z);

        float dist_gain = (dist <= kRefDistance)
                        ? (kRefDistance + kNearSoftness) / (dist + kNearSoftness)
                        : kRefDistance / dist;
        if (dist > kMaxDistance) dist_gain = 0.0f;

        float pan = 0.0f;
        if (dist > 1e-3f)
        {
            const float side   = (to_src.x * right.x + to_src.y * right.y + to_src.z * right.z) / dist;
            const float s      = std::min(1.0f, std::max(0.0f, (dist - kPanNearDist) / (kPanFullDist - kPanNearDist)));
            const float spread = s * s * (3.0f - 2.0f * s); // colado na fonte, som centralizado
            pan = std::min(1.0f, std::max(-1.0f, side)) * kMaxPan * spread;
        }
        const float angle = (pan + 1.0f) * 0.25f * kPi;
        out_l = dist_gain * std::min(1.0f, std::cos(angle) * 1.41421356f);
        out_r = dist_gain * std::min(1.0f, std::sin(angle) * 1.41421356f);
    };

    // Posição de cada emissor no mundo (portas: topo de cada folha, seguindo a abertura)
    const glm::mat4 bus_model = bus.GetModelMatrix();
    glm::vec4 emitter_local[kNumEmitters];
    emitter_local[EmEngine]  = kEngineLocal;
    emitter_local[EmChassis] = kChassisLocal;
    emitter_local[EmReverse] = kReverseLocal;
    const int door_emitters[4] = { EmFrontDoorLeafA, EmFrontDoorLeafB, EmRearDoorLeafA, EmRearDoorLeafB };
    for (int leaf = 0; leaf < 4; ++leaf)
    {
        glm::vec4 top;
        // Sem a folha no modelo: usa uma posição aproximada no lado das portas
        if (!bus.GetDoorLeafTopLocal(leaf, top))
            top = glm::vec4(1.2f, 2.6f, (leaf < 2) ? -7.9f : -2.9f, 1.0f);
        emitter_local[door_emitters[leaf]] = top;
    }

    // Slider de volume com curva quadrática (percepção de intensidade aproximadamente linear)
    const float user_gain = volume * volume;
    master_gain = Approach(master_gain, (muted || paused) ? 0.0f : kMasterVolume * user_gain, 0.08f, dt);

    // --- Publica para a thread de áudio ---
    if (impl)
    {
        impl->p_rpm.store(rpm, std::memory_order_relaxed);
        impl->p_load.store(load, std::memory_order_relaxed);
        impl->p_level.store(loop_level * engine_vol, std::memory_order_relaxed);
        for (int e = 0; e < kNumEmitters; ++e)
        {
            float gl = 0.0f, gr = 0.0f;
            spatialize(bus_model * emitter_local[e], gl, gr);
            impl->main_em_l[e] = Approach(impl->main_em_l[e], master_gain * gl, kEmitterSmooth, dt);
            impl->main_em_r[e] = Approach(impl->main_em_r[e], master_gain * gr, kEmitterSmooth, dt);
            impl->p_em_gain_l[e].store(impl->main_em_l[e], std::memory_order_relaxed);
            impl->p_em_gain_r[e].store(impl->main_em_r[e], std::memory_order_relaxed);
        }

        impl->UpdateEffects(dt, bus, state);
    }
}
