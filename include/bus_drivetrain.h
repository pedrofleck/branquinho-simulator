// ============================================================================
// bus_drivetrain.h - Motor, embreagem e câmbio manual do ônibus
//
// Trem de força do Volksbus 17.230 EOD, independente do Jolt. A cada passo de
// física (BusPhysics, 60 Hz, com subpassos internos) recebe o acelerador e a
// velocidade nas rodas de tração e devolve a força de tração no chão:
//
//   motor MWM 6.12 TCE --(volante)--> embreagem monodisco a seco
//         --> câmbio Eaton FSB-6406 A (6 marchas sincronizadas + ré)
//         --> eixo traseiro Meritor (redução 4,56:1) --> rodas 275/80 R22.5
//
//   - Motor: curva de torque em plena carga, atrito/compressão (freio-motor),
//     governador de marcha lenta e corte de rotação. A rotação é um estado
//     integrado: I * dω/dt = T_motor - T_atrito - T_embreagem.
//   - Embreagem: atrito seco com capacidade proporcional ao acoplamento (0..1);
//     escorrega enquanto as rotações diferem e trava quando se igualam.
//   - Embreagem automática (modo arcade): o jogador só usa acelerador e freio.
//     Parado ou abaixo da lenta sem acelerar, a embreagem fica aberta (o ônibus
//     não anda sozinho e o motor não morre); ao acelerar, ela morde conforme o
//     giro do motor sobe, como um motorista soltando o pedal na arrancada.
//   - Trocas automáticas, como as faria um motorista: abre a embreagem e tira o
//     pé do acelerador, passa a marcha (o motor cai ou recebe uma acelerada para
//     casar o giro), fecha a embreagem e volta a acelerar. A tração some durante
//     a troca. Sai em 2ª no plano e em 1ª em aclive.
//
// Convenções: rotações em rad/s internamente (rpm só na interface), torques em
// N·m, força em N (+ = para a frente do ônibus).
// ============================================================================

#ifndef _BUS_DRIVETRAIN_H
#define _BUS_DRIVETRAIN_H

struct DrivetrainInput
{
    float throttle     = 0.0f;  // pedal do acelerador, 0..1
    bool  engine_on    = false; // motor funcionando (pegou)
    bool  cranking     = false; // motor de partida girando o motor
    int   direction    = 1;     // sentido escolhido: +1 = à frente, -1 = ré
    bool  output_held  = false; // rodas seguras pelos freios parado: a embreagem fica aberta
    float grade        = 0.0f;  // inclinação no sentido da marcha (seno; + = subida)
};

class BusDrivetrain
{
public:
    static constexpr int kNumGears = 6;

    BusDrivetrain();

    // Avança h segundos. wheel_speed: velocidade longitudinal nas rodas de tração
    // (m/s, + = para a frente); wheel_radius em m. Retorna a força de tração (N).
    float Step(float h, const DrivetrainInput& in, float wheel_speed, float wheel_radius);

    float EngineRpm() const;
    int   Gear() const       { return gear; }          // 1..kNumGears (ré: 1)
    bool  IsNeutral() const;                            // sem marcha transmitindo (troca ou embreagem aberta)
    bool  IsShifting() const { return phase != Phase::None; }
    float Clutch() const     { return clutch; }        // acoplamento da embreagem (0 = aberta, 1 = fechada)
    float Load() const       { return fuel; }          // fração do torque de plena carga injetada (0..1)

private:
    enum class Phase { None, Disengage, Neutral, Engage };

    float omega_e;          // rotação do motor (rad/s)
    int   gear;             // marcha engatada (ou pré-selecionada com a embreagem aberta)
    int   target_gear;      // marcha de destino durante a troca
    int   last_direction;
    Phase phase;
    float phase_timer;      // s na fase atual da troca
    float shift_cooldown;   // s até a próxima troca ser permitida
    float clutch;           // acoplamento atual (0..1)
    bool  clutch_locked;    // embreagem sem escorregamento
    bool  launching;        // embreagem mordendo pelo giro do motor (arrancada)
    float fuel;             // fração de torque injetada (governadores incluídos)
    float sync_omega;       // giro alvo do motor durante a troca (casar com a marcha nova)
    float clutch_load_prev; // torque na embreagem no subpasso anterior (antecipação do governador)

    float Ratio(int direction, int g) const;
    void  UpdateControl(float h, const DrivetrainInput& in, float omega_out);
    float SubStep(float h, const DrivetrainInput& in, float omega_c);
};

#endif // _BUS_DRIVETRAIN_H
