#ifndef _AUDIO_H
#define _AUDIO_H

// ============================================================================
// audio.h - Som do motor do ônibus "Branquinho"
//
// Usa a biblioteca miniaudio (include/miniaudio.h, domínio público / MIT-0)
// apenas para abrir o dispositivo de saída de áudio; a mixagem é feita aqui:
//
//   - 14 amostras em loop de RPM crescente (data/branquinho/sound/engine_rpm_N),
//     cada uma em duas versões: "loaded" (acelerando) e "unloaded" (sem carga);
//   - o RPM atual escolhe as duas amostras vizinhas, que são misturadas
//     (crossfade de potência constante) e reamostradas para o pitch exato;
//   - a carga do motor mistura o som "aliviado" ("unloaded") e o "puxando" ("loaded"),
//     sem as "loaded" 6 e 7, que soam sem carga (ver kSampleUsed em audio.cpp);
//   - engine_start / engine_stop tocam ao ligar / desligar o motor (tecla E);
//   - RPM e carga vêm do motor simulado (Bus::engine_rpm / engine_load, calculados
//     por bus_drivetrain.cpp junto com o câmbio automático e o conversor de torque);
//   - volume e panorâmica (estéreo) dependem da posição da câmera;
//   - efeitos: portas abrindo/fechando, frenagem (loop), soltura do freio (duração e
//     volume conforme o tempo segurando o pedal), bipe de ré (loop), freio de mão
//     puxado/solto e descarga do secador de ar ("balao") de tempos em tempos parado.
//
// Toda a dinâmica (suavização de RPM e carga, envelopes) é atualizada com Delta T.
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

    // Atualiza RPM, carga (do motor do ônibus) e posição do som em relação à câmera
    void Update(double deltaT, const Bus& bus, const glm::mat4& view);

    // Liga o motor se estiver desligado (ou parando); desliga se estiver ligado ou dando partida
    void ToggleEngine();

    void StartEngine();
    void StopEngine();

    // Motor ligado e "pegando": só assim o acelerador tem efeito no ônibus
    bool IsEngineRunning() const { return state == Running; }

    // Informações para o HUD
    EngineState GetState() const { return state; }
    float GetRpm()  const { return rpm; }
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
};

extern BusAudio g_Audio;

#endif // _AUDIO_H
