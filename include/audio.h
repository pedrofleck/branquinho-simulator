#ifndef _AUDIO_H
#define _AUDIO_H

// ============================================================================
// audio.h - Som do motor do ônibus "Branquinho"
//
// Usa a biblioteca miniaudio (include/miniaudio.h, domínio público / MIT-0)
// apenas para abrir o dispositivo de saída de áudio; a mixagem é feita aqui:
//
//   - 14 amostras em loop de RPM crescente (data/branquinho_v2/sound/engine_rpm_N),
//     cada uma em duas versões: "loaded" (acelerando) e "unloaded" (sem carga);
//   - o RPM atual escolhe as duas amostras vizinhas, que são misturadas
//     (crossfade de potência constante) e reamostradas para o pitch exato;
//   - a carga do motor (acelerador) mistura as versões loaded/unloaded;
//   - engine_start / engine_stop tocam ao ligar / desligar o motor (tecla E);
//   - o RPM vem de um câmbio automático virtual a partir da velocidade do ônibus;
//   - volume e panorâmica (estéreo) dependem da posição da câmera;
//   - efeitos: portas abrindo/fechando, frenagem (loop), soltura do freio (duração e
//     volume conforme o tempo segurando o pedal), bipe de ré (loop), freio de mão
//     puxado/solto e descarga do secador de ar ("balao") de tempos em tempos parado.
//
// Toda a dinâmica (RPM, carga, câmbio, envelopes) é atualizada com Delta T.
// ============================================================================

#include <string>
#include <glm/mat4x4.hpp>

class Bus;

class BusAudio
{
public:
    enum EngineState { Off, Cranking, Running, Stopping };

    BusAudio();
    ~BusAudio();

    // Carrega as amostras e abre o dispositivo de áudio. Retorna false se não houver
    // som (arquivos ausentes ou nenhum dispositivo); o simulador continua sem áudio.
    bool Init(const std::string& sound_dir);
    void Shutdown();

    // Atualiza câmbio virtual, RPM, carga e posição do som em relação à câmera
    void Update(double deltaT, const Bus& bus, const glm::mat4& view);

    // Tecla E liga/desliga o motor; tecla M liga/desliga o som
    void OnKey(int key, int action);

    void StartEngine();
    void StopEngine();

    // Motor ligado e "pegando": só assim o acelerador tem efeito no ônibus
    bool IsEngineRunning() const { return state == Running; }

    // Informações para o HUD
    EngineState GetState() const { return state; }
    float GetRpm()  const { return rpm; }
    int   GetGear() const { return auto_gear; }
    bool  IsMuted() const { return muted; }
    void  SetMuted(bool m);
    float GetVolume() const { return volume; }   // volume geral do jogo (0..1, slider do menu)
    void  SetVolume(float v);
    bool  IsPaused() const { return paused; }
    void  SetPaused(bool p);
    bool  HasDevice() const { return device_ok; }

    // Estado interno (amostras, dispositivo miniaudio e mixer), definido em audio.cpp
    struct Impl;

private:
    Impl* impl;

    bool        device_ok;
    bool        muted;
    bool        paused;
    float       volume;         // volume escolhido pelo usuário (0..1)
    EngineState state;
    float       state_time;     // tempo (s) no estado atual
    float       rpm;            // rotação atual do motor
    float       load;           // 0 = sem carga, 1 = acelerando (suavizado)
    float       loop_level;     // envelope do loop do motor (0..1)
    float       master_gain;    // volume geral (slider e mudo), suavizado; distância e panorâmica são por emissor
    int         auto_gear;      // marcha do câmbio automático virtual (1..N)
    float       shift_timer;    // tempo desde a última troca de marcha (s)
};

extern BusAudio g_Audio;

#endif // _AUDIO_H
