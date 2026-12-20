// ============================================================================
// gamepad.cpp - Controles de Xbox e genéricos (ver o resumo dos comandos em gamepad.h)
// ============================================================================

#include "gamepad.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include <GLFW/glfw3.h>

#include "bus.h"
#include "camera.h"
#include "menu.h"

GamepadInput g_Gamepad;

// main.cpp: os botões do controle viram teclas e seguem as mesmas regras do teclado
void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mod);

namespace
{
constexpr int   kButtonCount     = GLFW_GAMEPAD_BUTTON_LAST + 1; // 15
constexpr float kStickDeadzone   = 0.15f;  // zona morta radial dos analógicos
constexpr float kTriggerDeadzone = 0.04f;
constexpr float kSteerExponent   = 1.5f;   // curva da direção: mais precisão perto do centro
constexpr float kLookYawRate     = 2.6f;   // rad/s com o analógico direito no fim de curso
constexpr float kLookPitchRate   = 1.6f;
constexpr float kZoomRate        = 6.0f;   // "cliques" de roda do mouse por segundo (D-pad ← / →)
constexpr float kNavThreshold    = 0.55f;  // inclinação do analógico que conta como direção no menu
constexpr double kNavFirstDelay  = 0.40;   // s até começar a repetir a navegação
constexpr double kNavRepeat      = 0.11;   // s entre repetições

bool g_JoystickEventPending = true;

void JoystickCallback(int /*jid*/, int /*event*/)
{
    g_JoystickEventPending = true;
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

float ApplyCurve(float v, float exponent)
{
    return std::copysign(std::pow(std::fabs(v), exponent), v);
}

// Tecla enviada por cada botão em jogo (0 = o botão não vira tecla)
int GameplayKey(int button)
{
    switch (button)
    {
    case GLFW_GAMEPAD_BUTTON_A:            return GLFW_KEY_SPACE;  // freio de mão
    case GLFW_GAMEPAD_BUTTON_B:            return GLFW_KEY_L;      // farol principal
    case GLFW_GAMEPAD_BUTTON_X:            return GLFW_KEY_P;      // luz alta
    case GLFW_GAMEPAD_BUTTON_Y:            return GLFW_KEY_C;      // câmera
    case GLFW_GAMEPAD_BUTTON_LEFT_BUMPER:  return GLFW_KEY_1;      // pisca esquerda
    case GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER: return GLFW_KEY_3;      // pisca direita
    case GLFW_GAMEPAD_BUTTON_DPAD_DOWN:    return GLFW_KEY_2;      // pisca-alerta
    case GLFW_GAMEPAD_BUTTON_DPAD_UP:      return GLFW_KEY_SLASH;  // seta de navegação
    case GLFW_GAMEPAD_BUTTON_BACK:         return GLFW_KEY_E;      // motor
    case GLFW_GAMEPAD_BUTTON_START:        return GLFW_KEY_ESCAPE; // pausa
    default:                               return 0;
    }
}

// Tecla enviada por cada botão nos menus (direções ficam com a navegação com repetição)
int MenuKey(int button)
{
    switch (button)
    {
    case GLFW_GAMEPAD_BUTTON_A:     return GLFW_KEY_ENTER;
    case GLFW_GAMEPAD_BUTTON_B:     return GLFW_KEY_ESCAPE;
    case GLFW_GAMEPAD_BUTTON_START: return GLFW_KEY_ESCAPE;
    default:                        return 0;
    }
}
} // namespace

void GamepadInput::Init()
{
    std::fill(std::begin(m_SentKey), std::end(m_SentKey), 0);
    glfwSetJoystickCallback(JoystickCallback);

    // Mapeamentos extras no formato do SDL_GameControllerDB (opcional): a GLFW 3.4 já traz o banco
    // embutido; este arquivo só é preciso para controles mais novos que ela.
    std::ifstream file("../../data/input/gamecontrollerdb.txt");
    if (file)
    {
        std::stringstream ss;
        ss << file.rdbuf();
        const std::string text = ss.str();
        if (glfwUpdateGamepadMappings(text.c_str()) == GLFW_TRUE)
            printf("Controle: mapeamentos extras carregados de data/input/gamecontrollerdb.txt\n");
        else
            printf("Controle: falha ao ler data/input/gamecontrollerdb.txt\n");
    }

    g_JoystickEventPending = true;
}

void GamepadInput::SelectJoystick()
{
    // Prefere um controle com mapeamento de gamepad; senão, o primeiro joystick presente
    int chosen = -1;
    bool mapped = false;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid)
    {
        if (!glfwJoystickPresent(jid))
            continue;
        if (glfwJoystickIsGamepad(jid))
        {
            chosen = jid;
            mapped = true;
            break;
        }
        if (chosen < 0)
            chosen = jid;
    }

    if (chosen == m_Joystick && mapped == m_IsMapped)
        return;

    if (chosen < 0)
    {
        printf("Controle: desconectado\n");
    }
    else
    {
        const char* name = mapped ? glfwGetGamepadName(chosen) : glfwGetJoystickName(chosen);
        printf("Controle: %s (%s)\n", name ? name : "sem nome",
               mapped ? "layout Xbox" : "sem mapeamento, layout generico");
    }

    m_Joystick        = chosen;
    m_IsMapped        = mapped;
    m_TriggerArmed[0] = m_TriggerArmed[1] = false;
}

bool GamepadInput::ReadState(float axes[6], unsigned char buttons[15])
{
    std::fill(axes, axes + 6, 0.0f);
    axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER]  = -1.0f;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
    std::fill(buttons, buttons + kButtonCount, 0);

    if (m_IsMapped)
    {
        GLFWgamepadstate state;
        if (!glfwGetGamepadState(m_Joystick, &state))
            return false;
        std::copy(state.axes, state.axes + 6, axes);
        std::copy(state.buttons, state.buttons + kButtonCount, buttons);
        return true;
    }

    // Layout genérico (joysticks DirectInput / HID sem mapeamento)
    int axis_count = 0, button_count = 0, hat_count = 0;
    const float*         raw_axes    = glfwGetJoystickAxes(m_Joystick, &axis_count);
    const unsigned char* raw_buttons = glfwGetJoystickButtons(m_Joystick, &button_count);
    const unsigned char* raw_hats    = glfwGetJoystickHats(m_Joystick, &hat_count);
    if (!raw_axes && !raw_buttons)
        return false;

    if (axis_count > 0) axes[GLFW_GAMEPAD_AXIS_LEFT_X]  = raw_axes[0];
    if (axis_count > 1) axes[GLFW_GAMEPAD_AXIS_LEFT_Y]  = raw_axes[1];
    if (axis_count > 3)
    {
        axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = raw_axes[2];
        axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = raw_axes[3];
    }
    if (axis_count > 5)
    {
        axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER]  = raw_axes[4];
        axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = raw_axes[5];
    }

    // Botões na ordem A, B, X, Y, LB, RB, (LT, RT digitais), Back, Start, L3, R3
    static const int kGenericButton[] = {
        GLFW_GAMEPAD_BUTTON_A, GLFW_GAMEPAD_BUTTON_B, GLFW_GAMEPAD_BUTTON_X, GLFW_GAMEPAD_BUTTON_Y,
        GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, -1, -1,
        GLFW_GAMEPAD_BUTTON_BACK, GLFW_GAMEPAD_BUTTON_START,
        GLFW_GAMEPAD_BUTTON_LEFT_THUMB, GLFW_GAMEPAD_BUTTON_RIGHT_THUMB,
    };
    const int mapped_count = std::min(button_count, (int)(sizeof(kGenericButton) / sizeof(int)));
    for (int i = 0; i < mapped_count; ++i)
        if (kGenericButton[i] >= 0 && raw_buttons[i] == GLFW_PRESS)
            buttons[kGenericButton[i]] = GLFW_PRESS;

    // Gatilhos digitais (botões 6 e 7) quando o joystick não tem eixos para eles
    if (axis_count <= 5 && button_count > 7)
    {
        axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER]  = raw_buttons[6] ? 1.0f : -1.0f;
        axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = raw_buttons[7] ? 1.0f : -1.0f;
    }

    if (hat_count > 0)
    {
        const unsigned char hat = raw_hats[0];
        if (hat & GLFW_HAT_UP)    buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP]    = GLFW_PRESS;
        if (hat & GLFW_HAT_DOWN)  buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN]  = GLFW_PRESS;
        if (hat & GLFW_HAT_LEFT)  buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]  = GLFW_PRESS;
        if (hat & GLFW_HAT_RIGHT) buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] = GLFW_PRESS;
    }
    return true;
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
        m_Prev[b]    = 0;
    }
    m_NavKey = 0;
    ClearAnalog();
}

void GamepadInput::Update(GLFWwindow* window, double deltaT)
{
    if (g_JoystickEventPending)
    {
        g_JoystickEventPending = false;
        const int  previous        = m_Joystick;
        const bool previous_mapped = m_IsMapped;
        SelectJoystick();
        // Trocou ou perdeu o controle: solta tudo o que ele segurava
        if (m_Joystick != previous || m_IsMapped != previous_mapped)
            ReleaseAll(window);
    }

    if (m_Joystick < 0)
        return;

    float         axes[6];
    unsigned char buttons[kButtonCount];
    if (!ReadState(axes, buttons))
    {
        ReleaseAll(window);
        return;
    }

    const bool menu_open = g_Menu.IsOpen();
    const float dt = (float)deltaT;

    // --- Botões: borda de subida vira PRESS, de descida o RELEASE da mesma tecla ---
    for (int b = 0; b < kButtonCount; ++b)
    {
        const bool down     = (buttons[b] == GLFW_PRESS);
        const bool was_down = (m_Prev[b] == GLFW_PRESS);
        if (down && !was_down)
        {
            const int key = menu_open ? MenuKey(b) : GameplayKey(b);
            if (key != 0)
            {
                m_SentKey[b] = key;
                KeyCallback(window, key, 0, GLFW_PRESS, 0);
            }
            if (!menu_open && b == GLFW_GAMEPAD_BUTTON_RIGHT_THUMB)
                g_Camera.ResetLook(g_Bus);
        }
        else if (!down && was_down)
        {
            if (m_SentKey[b] != 0)
                KeyCallback(window, m_SentKey[b], 0, GLFW_RELEASE, 0);
            m_SentKey[b] = 0;
        }
        m_Prev[b] = buttons[b];
    }

    // Os botões podem ter aberto ou fechado o menu
    const bool menu_now = g_Menu.IsOpen();

    float lx = axes[GLFW_GAMEPAD_AXIS_LEFT_X],  ly = axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
    float rx = axes[GLFW_GAMEPAD_AXIS_RIGHT_X], ry = axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
    ApplyRadialDeadzone(lx, ly);
    ApplyRadialDeadzone(rx, ry);

    // Gatilhos: -1 solto, +1 no fundo. Alguns drivers informam 0 até o primeiro toque;
    // o gatilho só vale depois de ter sido visto solto, para o ônibus não acelerar sozinho.
    float trig[2];
    const int trig_axis[2] = { GLFW_GAMEPAD_AXIS_LEFT_TRIGGER, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER };
    for (int i = 0; i < 2; ++i)
    {
        const float v = axes[trig_axis[i]];
        if (v < -0.9f)
            m_TriggerArmed[i] = true;
        float t = m_TriggerArmed[i] ? (v + 1.0f) * 0.5f : 0.0f;
        t = (t <= kTriggerDeadzone) ? 0.0f : std::min(1.0f, (t - kTriggerDeadzone) / (1.0f - kTriggerDeadzone));
        trig[i] = t;
    }

    if (menu_now)
    {
        ClearAnalog();

        // Navegação com repetição: D-pad ou analógico esquerdo
        int nav = 0;
        if      (buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP]    || ly < -kNavThreshold) nav = GLFW_KEY_UP;
        else if (buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN]  || ly >  kNavThreshold) nav = GLFW_KEY_DOWN;
        else if (buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]  || lx < -kNavThreshold) nav = GLFW_KEY_LEFT;
        else if (buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] || lx >  kNavThreshold) nav = GLFW_KEY_RIGHT;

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
        g_Bus.pad_forward  = trig[1];                       // RT
        g_Bus.pad_backward = trig[0];                       // LT
        g_Bus.pad_steer    = -ApplyCurve(lx, kSteerExponent); // + = esquerda
    }

    // --- Câmera: analógico direito olha, D-pad ← / → controla o zoom ---
    if (rx != 0.0f || ry != 0.0f)
        g_Camera.ApplyLookInput(rx * kLookYawRate * dt, ry * kLookPitchRate * dt);

    const float zoom = (buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] ? 1.0f : 0.0f) -
                       (buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]  ? 1.0f : 0.0f);
    if (zoom != 0.0f)
        g_Camera.OnScroll(0.0, zoom * kZoomRate * dt);
}
