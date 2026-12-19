// ============================================================================
// bus_drivetrain.cpp - Motor, embreagem e câmbio manual do ônibus
// (ver bus_drivetrain.h)
//
// Dados do Volksbus 17.230 EOD (ficha técnica VW, 2008):
//   motor MWM 6.12 TCE, 6 cilindros em linha, turbo e intercooler, 7.118 cm³:
//     225 cv (165 kW) a 2200 rpm, 830 N·m de 1200 a 1600 rpm,
//     marcha lenta 750 rpm, corte de rotação 2750 rpm;
//   embreagem ZF Sachs monodisco a seco, 395 mm;
//   câmbio Eaton FSB-6406 A (a partir de 2007): 8,03 / 5,06 / 3,09 / 1,96 /
//     1,31 / 1,00, ré 7,70;
//   eixo traseiro Meritor MS 23-155, redução 4,56:1 (padrão);
//   pneus 275/80 R22.5 (o diâmetro da roda no modelo, 1,012 m, confere).
// Valores estimados (não constam da ficha) estão marcados com "estimado".
// ============================================================================

#include "bus_drivetrain.h"

#include <algorithm>
#include <cmath>

namespace
{

constexpr float kPi       = 3.14159265f;
constexpr float kRpmToRad = 2.0f * kPi / 60.0f;

// --- Motor (MWM 6.12 TCE) -------------------------------------------------------
// Pontos de 1200 a 2200 rpm vêm da ficha (830 N·m no patamar; 716 N·m = 165 kW a
// 2200 rpm); abaixo de 1200 rpm (turbo ainda enchendo) e a queda até o corte são
// estimados.
struct TorquePoint { float rpm; float torque; };
constexpr TorquePoint kFullLoadTorque[] = {
    {    0.0f, 300.0f }, {  600.0f, 430.0f }, {  750.0f, 500.0f }, { 1000.0f, 690.0f },
    { 1200.0f, 830.0f }, { 1600.0f, 830.0f }, { 1800.0f, 805.0f }, { 2000.0f, 765.0f },
    { 2200.0f, 716.0f }, { 2750.0f,   0.0f },
};
constexpr float kIdleRpm        = 750.0f;  // ficha: 650-850
constexpr float kCrankRpm       = 200.0f;  // motor de partida (estimado)
constexpr float kEngineInertia  = 1.6f;    // kg·m², virabrequim + volante + platô (estimado)
// Atrito e bombeamento com o acelerador solto (freio-motor): T = a + b * rpm (estimado)
constexpr float kFrictionBase   = 35.0f;   // N·m
constexpr float kFrictionPerRpm = 0.055f;  // N·m por rpm (156 N·m a 2200 rpm: cai ~900 rpm/s sem acelerar)
constexpr float kOffDrag        = 150.0f;  // N·m a mais sem combustão (compressão): para em ~1 s
// Governador (lenta e casamento de giro nas trocas): antecipa a carga e corrige o erro
constexpr float kGovernorGain   = 0.04f;   // fração de combustível por rad/s de erro

// --- Embreagem (ZF Sachs 395 mm) -------------------------------------------------------
constexpr float kClutchCapacity = 1600.0f; // N·m com o platô fechado (estimado, ~2x o torque do motor)

// --- Câmbio (Eaton FSB-6406 A) e eixo traseiro ----------------------------------------
constexpr float kGearRatio[BusDrivetrain::kNumGears] = { 8.03f, 5.06f, 3.09f, 1.96f, 1.31f, 1.00f };
constexpr float kReverseRatio   = 7.70f;
constexpr float kFinalDrive     = 4.56f;
constexpr float kEfficiency     = 0.92f;   // câmbio + diferencial (estimado)

// --- Embreagem automática e trocas (comportamento de motorista, ajuste de jogo) -------
// Arrancada: a embreagem morde conforme o giro do motor passa de "bite_start" e fica
// toda fechada em "bite_full" (interpolados pela posição do pedal).
constexpr float kBiteStartLight = 850.0f,  kBiteStartFull = 1000.0f;
constexpr float kBiteFullLight  = 1050.0f, kBiteFullFull  = 1400.0f;
constexpr float kClutchCloseRate = 1.0f / 0.4f;  // 1/s, fechando na arrancada
constexpr float kClutchOpenRate  = 1.0f / 0.08f; // 1/s, abrindo
constexpr float kClutchTopUpRate = 1.0f / 0.3f;  // 1/s, completa o fechamento depois de travar
// Sem acelerar, abre abaixo disto: acima da lenta, para que o governador de lenta nunca
// empurre o ônibus (sem "creep") e o motor não seja arrastado para baixo da lenta
constexpr float kDisengageRpm   = 850.0f;
constexpr float kLugRpm         = 650.0f;  // acelerando, abaixo disto patina a embreagem
constexpr float kPreselectRpm   = 1100.0f; // embreagem aberta em movimento: marcha mais alta acima disto
constexpr float kHillLaunchGrade = 0.04f;  // sai em 1ª acima de 4% de subida; senão em 2ª
// Trocas pelo giro do motor, interpoladas pelo pedal (0 = solto, 1 = fundo). Com o pé no
// fundo, os pontos de troca sobem do plano (*Flat) a kSteepGrade de aclive (*Steep): sobe a
// marcha perto da potência máxima e reduz antes de o giro cair muito, para não perder
// velocidade na subida
constexpr float kUpshiftRpmLight   = 1500.0f;
constexpr float kUpshiftRpmFlat    = 1800.0f;
constexpr float kUpshiftRpmSteep   = 2300.0f;
constexpr float kSteepGrade        = 0.08f;
constexpr float kDownshiftRpmLight = 800.0f;
constexpr float kDownshiftRpmFlat  = 1200.0f;
constexpr float kDownshiftRpmSteep = 1500.0f;
constexpr float kShiftHysteresis   = 150.0f;  // a marcha de baixo deve ficar abaixo do ponto de subida
constexpr float kMinShiftInterval  = 1.0f;    // s entre o fim de uma troca e o início da próxima
// Fases da troca (s): abre a embreagem e tira o pé; neutro, casando o giro; fecha a embreagem
constexpr float kDisengageTime = 0.15f;
constexpr float kNeutralTime   = 0.40f;
constexpr float kEngageTime    = 0.35f;

constexpr int   kSubSteps = 4; // subpassos do motor por passo de física

float FullLoadTorque(float rpm)
{
    constexpr int n = sizeof(kFullLoadTorque) / sizeof(kFullLoadTorque[0]);
    if (rpm <= kFullLoadTorque[0].rpm)
        return kFullLoadTorque[0].torque;
    for (int i = 1; i < n; ++i)
    {
        if (rpm <= kFullLoadTorque[i].rpm)
        {
            const TorquePoint& a = kFullLoadTorque[i - 1];
            const TorquePoint& b = kFullLoadTorque[i];
            return a.torque + (b.torque - a.torque) * (rpm - a.rpm) / (b.rpm - a.rpm);
        }
    }
    return 0.0f;
}

float FrictionTorque(float rpm)
{
    return (rpm > 1.0f) ? kFrictionBase + kFrictionPerRpm * rpm : 0.0f;
}

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

} // namespace

BusDrivetrain::BusDrivetrain()
    : omega_e(0.0f), gear(2), target_gear(2), last_direction(1), phase(Phase::None), phase_timer(0.0f),
      shift_cooldown(0.0f), clutch(0.0f), clutch_locked(false), launching(false), fuel(0.0f),
      sync_omega(0.0f), clutch_load_prev(0.0f)
{
}

float BusDrivetrain::EngineRpm() const
{
    return omega_e / kRpmToRad;
}

bool BusDrivetrain::IsNeutral() const
{
    return phase == Phase::Disengage || phase == Phase::Neutral || clutch <= 0.01f;
}

float BusDrivetrain::Ratio(int direction, int g) const
{
    return (direction < 0) ? kReverseRatio : kGearRatio[std::clamp(g, 1, kNumGears) - 1];
}

void BusDrivetrain::UpdateControl(float h, const DrivetrainInput& in, float omega_out)
{
    const int   dir = (in.direction < 0) ? -1 : 1;
    const float th  = in.engine_on ? std::clamp(in.throttle, 0.0f, 1.0f) : 0.0f;
    const int   launch_gear = (dir < 0 || in.grade > kHillLaunchGrade) ? 1 : 2;
    auto omega_c = [&](int g) { return omega_out * Ratio(dir, g); };
    // Marcha mais alta em que o motor fica acima de kPreselectRpm na velocidade atual
    auto best_gear = [&]()
    {
        if (dir < 0)
            return 1;
        for (int g = kNumGears; g > launch_gear; --g)
            if (omega_c(g) >= kPreselectRpm * kRpmToRad)
                return g;
        return launch_gear;
    };
    auto open_clutch = [&]()
    {
        clutch        = std::max(0.0f, clutch - kClutchOpenRate * h);
        clutch_locked = false;
    };

    shift_cooldown = std::max(0.0f, shift_cooldown - h);

    // Troca de sentido (à frente <-> ré): embreagem aberta, marcha de saída
    if (dir != last_direction)
    {
        last_direction = dir;
        phase          = Phase::None;
        launching      = false;
        clutch         = 0.0f;
        clutch_locked  = false;
        gear           = launch_gear;
    }

    // Motor parado ou rodas seguras pelos freios: embreagem aberta, marcha de saída pronta
    if (!in.engine_on || in.output_held)
    {
        phase     = Phase::None;
        launching = false;
        open_clutch();
        if (clutch <= 0.0f)
            gear = best_gear();
        return;
    }

    // --- Troca em andamento ---
    // Marcha nova abaixo do limite (freada forte ou batida no meio-fio durante a troca):
    // desiste da troca com a embreagem aberta; acelerando, arranca de novo abaixo
    const float abort_rpm = (th < 0.05f) ? kDisengageRpm : kLugRpm;
    if ((phase == Phase::Neutral || phase == Phase::Engage) &&
        omega_c(target_gear) < abort_rpm * kRpmToRad)
    {
        phase         = Phase::None;
        launching     = false;
        clutch        = 0.0f;
        clutch_locked = false;
    }
    if (phase != Phase::None)
    {
        phase_timer += h;
        switch (phase)
        {
            case Phase::Disengage:
                open_clutch();
                if (phase_timer >= kDisengageTime)
                {
                    clutch      = 0.0f;
                    gear        = target_gear;
                    phase       = Phase::Neutral;
                    phase_timer = 0.0f;
                }
                break;
            case Phase::Neutral:
                sync_omega = omega_c(gear);
                if (phase_timer >= kNeutralTime)
                {
                    phase       = Phase::Engage;
                    phase_timer = 0.0f;
                }
                break;
            case Phase::Engage:
                clutch = std::min(1.0f, clutch + h / kEngageTime);
                if (phase_timer >= kEngageTime)
                {
                    clutch         = 1.0f; // se ainda escorrega, trava logo com a capacidade toda
                    phase          = Phase::None;
                    shift_cooldown = kMinShiftInterval;
                    launching      = false;
                }
                break;
            case Phase::None:
                break;
        }
        return;
    }

    if (clutch_locked)
    {
        clutch = std::min(1.0f, clutch + kClutchTopUpRate * h);
        const float rpm = omega_c(gear) / kRpmToRad;

        // Sem acelerar, abre antes de o motor cair abaixo da lenta (vai parando em ponto morto);
        // acelerando com o motor afogado (batida no meio-fio, subida forte), também abre e
        // arranca de novo na marcha de saída. Pisa fundo na embreagem de uma vez: abrindo
        // devagar, com as rotações quase iguais ela travaria de novo no subpasso seguinte e
        // arrastaria o motor para baixo da lenta.
        if ((th < 0.05f && rpm < kDisengageRpm) || rpm < kLugRpm)
        {
            clutch_locked = false;
            launching     = false;
            clutch        = 0.0f;
            if (th < 0.05f)
                return;
            // Acelerando: segue para a arrancada abaixo, que escolhe a marcha e morde a
            // embreagem pelo giro do motor
        }
        else if (dir > 0 && shift_cooldown <= 0.0f)
        {
            const float hill = std::min(1.0f, std::max(0.0f, in.grade / kSteepGrade));
            const float up_full = Lerp(kUpshiftRpmFlat, kUpshiftRpmSteep, hill);
            const float up   = Lerp(kUpshiftRpmLight,   up_full,           th);
            const float down_full = Lerp(kDownshiftRpmFlat, kDownshiftRpmSteep, hill);
            const float down = Lerp(kDownshiftRpmLight, down_full,         th);
            int next = gear;
            if (gear < kNumGears && rpm > up)
                next = gear + 1;
            // Reduz só se, na marcha de baixo, o giro ficar abaixo do ponto de subida (sem
            // vai-e-vem); sem acelerar, não reduz abaixo da marcha de saída (vai em ponto morto)
            else if (gear > 1 && rpm < down && (th >= 0.05f || gear > launch_gear) &&
                     rpm * kGearRatio[gear - 2] / kGearRatio[gear - 1] < up - kShiftHysteresis)
                next = gear - 1;
            if (next != gear)
            {
                target_gear = next;
                phase       = Phase::Disengage;
                phase_timer = 0.0f;
            }
        }
        if (clutch_locked)
            return;
    }

    // --- Embreagem aberta ou patinando ---
    if (th >= 0.05f)
    {
        // Arrancada (ou retomada em movimento): escolhe a marcha com a embreagem aberta e
        // deixa a embreagem morder conforme o giro do motor sobe
        // Patinando numa marcha acima da de saída e a velocidade despencou (meio-fio): abre e
        // volta para a marcha de saída, em vez de ficar patinando numa marcha alta
        if (launching && gear > launch_gear && omega_c(gear) < kLugRpm * kRpmToRad)
        {
            launching = false;
            clutch    = 0.0f;
        }
        if (!launching && clutch <= 0.05f)
            gear = best_gear();
        launching = true;
        const float bite0  = Lerp(kBiteStartLight, kBiteStartFull, th) * kRpmToRad;
        const float bite1  = Lerp(kBiteFullLight,  kBiteFullFull,  th) * kRpmToRad;
        const float target = std::clamp((omega_e - bite0) / (bite1 - bite0), 0.0f, 1.0f);
        if (target > clutch) clutch = std::min(target, clutch + kClutchCloseRate * h);
        else                 clutch = std::max(target, clutch - kClutchOpenRate * h);
    }
    else
    {
        // Sem acelerar: ponto morto (embreagem aberta), já com a marcha certa para retomar
        launching = false;
        open_clutch();
        if (clutch <= 0.0f)
            gear = best_gear();
    }
}

float BusDrivetrain::SubStep(float h, const DrivetrainInput& in, float omega_c)
{
    const float rpm = omega_e / kRpmToRad;

    // Motor parado: o motor de partida gira o virabrequim, ou ele para por compressão
    if (!in.engine_on)
    {
        fuel             = 0.0f;
        clutch_load_prev = 0.0f;
        if (in.cranking)
            omega_e += (kCrankRpm * kRpmToRad - omega_e) * (1.0f - std::exp(-h / 0.15f));
        else
            omega_e = std::max(0.0f, omega_e - h * (FrictionTorque(rpm) + kOffDrag) / kEngineInertia);
        return 0.0f;
    }

    // Combustível: pedal (cortado durante a troca e devolvido aos poucos ao fechar a
    // embreagem) ou governador (marcha lenta; no neutro da troca, giro da marcha nova)
    const float t_full = FullLoadTorque(rpm);
    const float t_fric = FrictionTorque(rpm);
    float driver = std::clamp(in.throttle, 0.0f, 1.0f);
    float gov_target = kIdleRpm * kRpmToRad;
    if (phase == Phase::Disengage)
        driver = 0.0f;
    else if (phase == Phase::Neutral)
    {
        driver     = 0.0f;
        gov_target = std::max(gov_target, sync_omega);
    }
    else if (phase == Phase::Engage)
        driver *= std::clamp(phase_timer / kEngageTime, 0.0f, 1.0f);
    const float feed_fwd = (t_fric + std::max(clutch_load_prev, 0.0f)) / std::max(t_full, 1.0f);
    const float governor = std::clamp(feed_fwd + kGovernorGain * (gov_target - omega_e), 0.0f, 1.0f);
    fuel = std::max(driver, governor);
    const float t_engine = fuel * t_full - t_fric; // torque líquido no volante

    // Embreagem aberta: motor livre
    const float capacity = clutch * kClutchCapacity;
    if (capacity <= 0.0f)
    {
        clutch_locked    = false;
        clutch_load_prev = 0.0f;
        omega_e = std::max(0.0f, omega_e + h * t_engine / kEngineInertia);
        return 0.0f;
    }

    // Travada: motor e câmbio giram juntos enquanto a capacidade aguentar o torque
    if (clutch_locked)
    {
        if (std::fabs(t_engine) <= capacity)
        {
            omega_e          = std::max(0.0f, omega_c);
            clutch_load_prev = t_engine;
            return t_engine;
        }
        clutch_locked = false;
    }

    // Patinando: atrito seco no sentido de igualar as rotações
    const float slip      = omega_e - omega_c;
    const float t_clutch  = (slip >= 0.0f ? 1.0f : -1.0f) * capacity;
    const float next      = omega_e + h * (t_engine - t_clutch) / kEngineInertia;
    const float next_slip = next - omega_c;
    if (omega_c > 0.0f && (std::fabs(slip) < 0.5f || (next_slip >= 0.0f) != (slip >= 0.0f)) &&
        std::fabs(t_engine) <= capacity)
    {
        clutch_locked    = true;
        omega_e          = omega_c;
        clutch_load_prev = t_engine;
        return t_engine;
    }
    omega_e          = std::max(0.0f, next);
    clutch_load_prev = t_clutch;
    return t_clutch;
}

float BusDrivetrain::Step(float h, const DrivetrainInput& in, float wheel_speed, float wheel_radius)
{
    const int dir = (in.direction < 0) ? -1 : 1;
    // Rotação na saída do câmbio (rad/s, + = no sentido da marcha engatada)
    float omega_out = static_cast<float>(dir) * wheel_speed / std::max(wheel_radius, 0.05f) * kFinalDrive;
    if (in.output_held)
        omega_out = 0.0f;

    UpdateControl(h, in, omega_out);

    const float ratio   = Ratio(dir, gear);
    const float omega_c = omega_out * ratio; // rotação do disco da embreagem (lado do câmbio)

    const float hs = h / static_cast<float>(kSubSteps);
    float t_out = 0.0f;
    for (int i = 0; i < kSubSteps; ++i)
        t_out += SubStep(hs, in, omega_c);
    t_out /= static_cast<float>(kSubSteps);

    if (in.output_held)
        return 0.0f;

    return static_cast<float>(dir) * t_out * ratio * kFinalDrive * kEfficiency / std::max(wheel_radius, 0.05f);
}
