// ============================================================================
// gamepad.cpp - Controles de Xbox e genéricos pela SDL3 (ver o resumo dos comandos em gamepad.h)
//
// A SDL é inicializada só com o subsistema de gamepad (joystick + eventos) e roda sem janela
// própria: a GLFW continua dona da janela, do teclado e do mouse. Os eventos da SDL são
// drenados a cada quadro em Update, o que também atualiza o estado dos controles.
// ============================================================================

#include "gamepad.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <SDL3/SDL.h>
#include <GLFW/glfw3.h>

#include "bus.h"
#include "camera.h"
#include "menu.h"

GamepadInput g_Gamepad;

static_assert(GamepadInput::kButtonCount == SDL_GAMEPAD_BUTTON_COUNT,
              "GamepadInput::kButtonCount deve ser igual a SDL_GAMEPAD_BUTTON_COUNT");

// main.cpp: os botões do controle viram teclas e seguem as mesmas regras do teclado
void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mod);

namespace
{
constexpr int    kButtonCount     = GamepadInput::kButtonCount;
constexpr float  kStickDeadzone   = 0.15f;  // zona morta radial dos analógicos
constexpr float  kTriggerDeadzone = 0.04f;
constexpr float  kSteerExponent   = 1.5f;   // curva da direção: mais precisão perto do centro
constexpr float  kLookYawRate     = 2.6f;   // rad/s com o analógico direito no fim de curso
constexpr float  kLookPitchRate   = 1.6f;
constexpr float  kZoomRate        = 6.0f;   // "cliques" de roda do mouse por segundo (D-pad ← / →)
constexpr float  kNavThreshold    = 0.55f;  // inclinação do analógico que conta como direção no menu
constexpr double kNavFirstDelay   = 0.40;   // s até começar a repetir a navegação
constexpr double kNavRepeat       = 0.11;   // s entre repetições

enum Axis { AXIS_LX, AXIS_LY, AXIS_RX, AXIS_RY, AXIS_LT, AXIS_RT };

float NormalizeAxis(Sint16 v)
{
    return std::max(-1.0f, std::min(1.0f, (float)v / 32767.0f));
}

// Zona morta radial com reescala: fora dela o valor recomeça de 0 e chega a 1 no fim de curso
void ApplyRadialDeadzone(float& x, float& y)
{
    const float mag = std::sqrt(x * x + y * y);
    if (mag <= kStickDeadzone)
    {
        x = y = 0.0f;
        return;
    }
    const float scaled = std::min(1.0f, (mag - kStickDeadzone) / (1.0f - kStickDeadzone));
    x = x / mag * scaled;
    y = y / mag * scaled;
}

float ApplyTriggerDeadzone(float t)
{
    return (t <= kTriggerDeadzone) ? 0.0f : std::min(1.0f, (t - kTriggerDeadzone) / (1.0f - kTriggerDeadzone));
}

float ApplyCurve(float v, float exponent)
{
    return std::copysign(std::pow(std::fabs(v), exponent), v);
}

Uint16 ToMotor(float v)
{
    return (Uint16)std::lround(std::max(0.0f, std::min(1.0f, v)) * 65535.0f);
}

// Tecla enviada por cada botão em jogo (0 = o botão não vira tecla)
int GameplayKey(int button)
{
    switch (button)
    {
    case SDL_GAMEPAD_BUTTON_SOUTH:          return GLFW_KEY_SPACE;  // A: freio de mão
    case SDL_GAMEPAD_BUTTON_EAST:           return GLFW_KEY_L;      // B: farol principal
    case SDL_GAMEPAD_BUTTON_WEST:           return GLFW_KEY_P;      // X: luz alta
    case SDL_GAMEPAD_BUTTON_NORTH:          return GLFW_KEY_C;      // Y: câmera
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  return GLFW_KEY_1;      // LB: pisca esquerda
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return GLFW_KEY_3;      // RB: pisca direita
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      return GLFW_KEY_2;      // pisca-alerta
    case SDL_GAMEPAD_BUTTON_DPAD_UP:        return GLFW_KEY_SLASH;  // seta de navegação
    case SDL_GAMEPAD_BUTTON_BACK:           return GLFW_KEY_E;      // motor
    case SDL_GAMEPAD_BUTTON_START:          return GLFW_KEY_ESCAPE; // pausa
    default:                                return 0;
    }
}

// Tecla enviada por cada botão nos menus (direções ficam com a navegação com repetição)
int MenuKey(int button)
{
    switch (button)
    {
    case SDL_GAMEPAD_BUTTON_SOUTH: return GLFW_KEY_ENTER;
    case SDL_GAMEPAD_BUTTON_EAST:  return GLFW_KEY_ESCAPE;
    case SDL_GAMEPAD_BUTTON_START: return GLFW_KEY_ESCAPE;
    default:                       return 0;
    }
}
} // namespace

void GamepadInput::Init()
{
    // Sem janela da SDL, ela não sabe do foco: sem esta dica, poderia ignorar o controle.
    // Sem tratadores de sinal: o Ctrl+C no terminal continua encerrando o jogo como antes.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    if (!SDL_Init(SDL_INIT_GAMEPAD))
    {
        printf("Controle: falha ao inicializar a SDL (%s); controles desativados\n", SDL_GetError());
        return;
    }
    m_Initialized = true;

    // Mapeamentos extras no formato do SDL_GameControllerDB (opcional): a SDL já traz o banco
    // embutido; este arquivo só é preciso para controles que ela não conhece.
    const int added = SDL_AddGamepadMappingsFromFile("../../data/input/gamecontrollerdb.txt");
    if (added >= 0)
        printf("Controle: %d mapeamento(s) extra(s) de data/input/gamecontrollerdb.txt\n", added);

    m_RescanPending = true;
}

void GamepadInput::Shutdown()
{
    if (!m_Initialized)
        return;
    CloseDevice();
    SDL_Quit();
    m_Initialized = false;
}

void GamepadInput::CloseDevice()
{
    if (m_Gamepad)  SDL_CloseGamepad(m_Gamepad);
    if (m_Joystick) SDL_CloseJoystick(m_Joystick);
    m_Gamepad  = nullptr;
    m_Joystick = nullptr;
    m_DeviceId = 0;
}

void GamepadInput::SelectDevice()
{
    // Prefere um controle com mapeamento de gamepad; senão, o primeiro joystick presente.
    // Mantém o atual se ele continua conectado e no mesmo modo.
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    SDL_JoystickID chosen = 0;
    bool mapped = false;
    bool current_present = false;
    for (int i = 0; i < count; ++i)
    {
        if (ids[i] == m_DeviceId)
            current_present = true;
        const bool is_pad = SDL_IsGamepad(ids[i]);
        if (is_pad && !mapped)
        {
            chosen = ids[i];
            mapped = true;
        }
        else if (chosen == 0)
        {
            chosen = ids[i];
        }
    }
    SDL_free(ids);

    // Um joystick genérico só é trocado se aparecer um controle com mapeamento
    // (inclusive ele mesmo, depois de um remapeamento)
    if (current_present && (m_Gamepad != nullptr || !mapped))
        return;

    const bool had_device = IsConnected();
    CloseDevice();
    m_TriggerArmed[0] = m_TriggerArmed[1] = false;

    if (chosen == 0)
    {
        if (had_device)
            printf("Controle: desconectado\n");
        return;
    }

    if (mapped)
        m_Gamepad = SDL_OpenGamepad(chosen);
    else
        m_Joystick = SDL_OpenJoystick(chosen);

    if (!IsConnected())
    {
        printf("Controle: falha ao abrir o dispositivo (%s)\n", SDL_GetError());
        return;
    }
    m_DeviceId = chosen;

    const char* name = mapped ? SDL_GetGamepadName(m_Gamepad) : SDL_GetJoystickName(m_Joystick);
    const SDL_PropertiesID props = mapped ? SDL_GetGamepadProperties(m_Gamepad)
                                          : SDL_GetJoystickProperties(m_Joystick);
    const bool rumble = SDL_GetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false);
    printf("Controle: %s (%s%s)\n", name ? name : "sem nome",
           mapped ? "layout Xbox" : "sem mapeamento, layout generico",
           rumble ? ", com vibracao" : "");
}

bool GamepadInput::ReadState(float axes[6], bool buttons[kButtonCount])
{
    std::fill(axes, axes + 6, 0.0f);
    std::fill(buttons, buttons + kButtonCount, false);

    if (m_Gamepad)
    {
        if (!SDL_GamepadConnected(m_Gamepad))
            return false;
        axes[AXIS_LX] = NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_LEFTX));
        axes[AXIS_LY] = NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_LEFTY));
        axes[AXIS_RX] = NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_RIGHTX));
        axes[AXIS_RY] = NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_RIGHTY));
        // Gatilhos de 0 (solto) a 32767 (no fundo)
        axes[AXIS_LT] = std::max(0.0f, NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)));
        axes[AXIS_RT] = std::max(0.0f, NormalizeAxis(SDL_GetGamepadAxis(m_Gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)));
        for (int b = 0; b < kButtonCount; ++b)
            buttons[b] = SDL_GetGamepadButton(m_Gamepad, (SDL_GamepadButton)b);
        return true;
    }

    if (!m_Joystick || !SDL_JoystickConnected(m_Joystick))
        return false;

    // Layout genérico (joysticks DirectInput / HID sem mapeamento)
    const int axis_count   = SDL_GetNumJoystickAxes(m_Joystick);
    const int button_count = SDL_GetNumJoystickButtons(m_Joystick);
    const int hat_count    = SDL_GetNumJoystickHats(m_Joystick);
    auto raw_axis = [&](int i) { return NormalizeAxis(SDL_GetJoystickAxis(m_Joystick, i)); };
    auto raw_button = [&](int i) { return i < button_count && SDL_GetJoystickButton(m_Joystick, i); };

    if (axis_count > 1)
    {
        axes[AXIS_LX] = raw_axis(0);
        axes[AXIS_LY] = raw_axis(1);
    }
    if (axis_count > 3)
    {
        axes[AXIS_RX] = raw_axis(2);
        axes[AXIS_RY] = raw_axis(3);
    }

    // Gatilhos analógicos (eixos 4 e 5, de -1 solto a +1 no fundo). Alguns drivers informam 0
    // até o primeiro toque: o gatilho só vale depois de ter sido visto solto, para o ônibus
    // não acelerar sozinho. Sem esses eixos, usa os botões 6 e 7 como gatilhos digitais.
    if (axis_count > 5)
    {
        for (int i = 0; i < 2; ++i)
        {
            const float v = raw_axis(4 + i);
            if (v < -0.9f)
                m_TriggerArmed[i] = true;
            axes[AXIS_LT + i] = m_TriggerArmed[i] ? (v + 1.0f) * 0.5f : 0.0f;
        }
    }
    else
    {
        axes[AXIS_LT] = raw_button(6) ? 1.0f : 0.0f;
        axes[AXIS_RT] = raw_button(7) ? 1.0f : 0.0f;
    }

    // Botões na ordem A, B, X, Y, LB, RB, (LT, RT), Back, Start, L3, R3
    static const int kGenericButton[] = {
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,
        SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    };
    for (int i = 0; i < (int)(sizeof(kGenericButton) / sizeof(int)); ++i)
        if (kGenericButton[i] >= 0 && raw_button(i))
            buttons[kGenericButton[i]] = true;

    if (hat_count > 0)
    {
        const Uint8 hat = SDL_GetJoystickHat(m_Joystick, 0);
        if (hat & SDL_HAT_UP)    buttons[SDL_GAMEPAD_BUTTON_DPAD_UP]    = true;
        if (hat & SDL_HAT_DOWN)  buttons[SDL_GAMEPAD_BUTTON_DPAD_DOWN]  = true;
        if (hat & SDL_HAT_LEFT)  buttons[SDL_GAMEPAD_BUTTON_DPAD_LEFT]  = true;
        if (hat & SDL_HAT_RIGHT) buttons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = true;
    }
    return true;
}

bool GamepadInput::Rumble(float low, float high, std::uint32_t duration_ms)
{
    if (m_Gamepad)  return SDL_RumbleGamepad(m_Gamepad, ToMotor(low), ToMotor(high), duration_ms);
    if (m_Joystick) return SDL_RumbleJoystick(m_Joystick, ToMotor(low), ToMotor(high), duration_ms);
    return false;
}

bool GamepadInput::RumbleTriggers(float left, float right, std::uint32_t duration_ms)
{
    if (m_Gamepad)  return SDL_RumbleGamepadTriggers(m_Gamepad, ToMotor(left), ToMotor(right), duration_ms);
    if (m_Joystick) return SDL_RumbleJoystickTriggers(m_Joystick, ToMotor(left), ToMotor(right), duration_ms);
    return false;
}

void GamepadInput::ClearAnalog()
{
    g_Bus.pad_forward  = 0.0f;
    g_Bus.pad_backward = 0.0f;
    g_Bus.pad_steer    = 0.0f;
}

void GamepadInput::ReleaseAll(GLFWwindow* window)
{
    for (int b = 0; b < kButtonCount; ++b)
    {
        if (m_SentKey[b] != 0)
            KeyCallback(window, m_SentKey[b], 0, GLFW_RELEASE, 0);
        m_SentKey[b] = 0;
        m_Prev[b]    = false;
    }
    m_NavKey = 0;
    ClearAnalog();
}

void GamepadInput::Update(GLFWwindow* window, double deltaT)
{
    if (!m_Initialized)
        return;

    // Drena a fila da SDL (atualiza os controles); conexões e remapeamentos pedem nova escolha
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        switch (event.type)
        {
        case SDL_EVENT_JOYSTICK_ADDED:
        case SDL_EVENT_JOYSTICK_REMOVED:
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
        case SDL_EVENT_GAMEPAD_REMAPPED:
            m_RescanPending = true;
            break;
        default:
            break;
        }
    }

    if (m_RescanPending)
    {
        m_RescanPending = false;
        const std::uint32_t previous = m_DeviceId;
        const bool previous_mapped = (m_Gamepad != nullptr);
        SelectDevice();
        // Trocou ou perdeu o controle: solta tudo o que ele segurava
        if (m_DeviceId != previous || (m_Gamepad != nullptr) != previous_mapped)
            ReleaseAll(window);
    }

    if (!IsConnected())
        return;

    float axes[6];
    bool  buttons[kButtonCount];
    if (!ReadState(axes, buttons))
    {
        ReleaseAll(window);
        m_RescanPending = true;
        return;
    }

    const bool menu_open = g_Menu.IsOpen();
    const float dt = (float)deltaT;

    // --- Botões: borda de subida vira PRESS, de descida o RELEASE da mesma tecla ---
    for (int b = 0; b < kButtonCount; ++b)
    {
        const bool down     = buttons[b];
        const bool was_down = m_Prev[b];
        if (down && !was_down)
        {
            const int key = menu_open ? MenuKey(b) : GameplayKey(b);
            if (key != 0)
            {
                m_SentKey[b] = key;
                KeyCallback(window, key, 0, GLFW_PRESS, 0);
            }
            if (!menu_open && b == SDL_GAMEPAD_BUTTON_RIGHT_STICK)
                g_Camera.ResetLook(g_Bus);
        }
        else if (!down && was_down)
        {
            if (m_SentKey[b] != 0)
                KeyCallback(window, m_SentKey[b], 0, GLFW_RELEASE, 0);
            m_SentKey[b] = 0;
        }
        m_Prev[b] = down;
    }

    // Os botões podem ter aberto ou fechado o menu
    const bool menu_now = g_Menu.IsOpen();

    float lx = axes[AXIS_LX], ly = axes[AXIS_LY];
    float rx = axes[AXIS_RX], ry = axes[AXIS_RY];
    ApplyRadialDeadzone(lx, ly);
    ApplyRadialDeadzone(rx, ry);
    const float lt = ApplyTriggerDeadzone(axes[AXIS_LT]);
    const float rt = ApplyTriggerDeadzone(axes[AXIS_RT]);

    if (menu_now)
    {
        ClearAnalog();

        // Navegação com repetição: D-pad ou analógico esquerdo
        int nav = 0;
        if      (buttons[SDL_GAMEPAD_BUTTON_DPAD_UP]    || ly < -kNavThreshold) nav = GLFW_KEY_UP;
        else if (buttons[SDL_GAMEPAD_BUTTON_DPAD_DOWN]  || ly >  kNavThreshold) nav = GLFW_KEY_DOWN;
        else if (buttons[SDL_GAMEPAD_BUTTON_DPAD_LEFT]  || lx < -kNavThreshold) nav = GLFW_KEY_LEFT;
        else if (buttons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] || lx >  kNavThreshold) nav = GLFW_KEY_RIGHT;

        if (nav == 0)
        {
            m_NavKey = 0;
        }
        else if (nav != m_NavKey)
        {
            m_NavKey   = nav;
            m_NavTimer = kNavFirstDelay;
            KeyCallback(window, nav, 0, GLFW_PRESS, 0);
        }
        else
        {
            m_NavTimer -= deltaT;
            if (m_NavTimer <= 0.0)
            {
                m_NavTimer += kNavRepeat;
                KeyCallback(window, nav, 0, GLFW_PRESS, 0);
            }
        }
        return;
    }
    m_NavKey = 0;

    // --- Pedais e direção (a câmera livre usa o teclado; o ônibus fica parado nela) ---
    if (g_Camera.mode == Camera::Free)
    {
        ClearAnalog();
    }
    else
    {
        g_Bus.pad_forward  = rt;                              // RT
        g_Bus.pad_backward = lt;                              // LT
        g_Bus.pad_steer    = -ApplyCurve(lx, kSteerExponent); // + = esquerda
    }

    // --- Câmera: analógico direito olha, D-pad ← / → controla o zoom ---
    if (rx != 0.0f || ry != 0.0f)
        g_Camera.ApplyLookInput(rx * kLookYawRate * dt, ry * kLookPitchRate * dt);

    const float zoom = (buttons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] ? 1.0f : 0.0f) -
                       (buttons[SDL_GAMEPAD_BUTTON_DPAD_LEFT]  ? 1.0f : 0.0f);
    if (zoom != 0.0f)
        g_Camera.OnScroll(0.0, zoom * kZoomRate * dt);
}
