// ============================================================================
// input.cpp - Camada de entrada por ações (ver input.h)
//
// Fontes: teclado (eventos entregues pela janela) e o gamepad da SDL3 (layout
// Xbox pela posição dos botões; joysticks sem mapeamento caem num layout
// genérico). Cada ação junta as ligações da tabela kBindings.
// ============================================================================

#include "input/input.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <SDL3/SDL.h>

namespace input
{
namespace
{
constexpr int kKeyCount    = (int)Key::Count;
constexpr int kActionCount = (int)Action::Count;
constexpr int kPadButtons  = SDL_GAMEPAD_BUTTON_COUNT;

// ----- Ajustes do controle -----
constexpr float  kStickDeadzone   = 0.15f;  // zona morta radial dos analógicos
constexpr float  kTriggerDeadzone = 0.04f;
constexpr float  kSteerExponent   = 1.5f;   // curva da direção: mais precisão perto do centro
constexpr float  kLookYawRate     = 2.6f;   // rad/s com o analógico direito no fim de curso
constexpr float  kLookPitchRate   = 1.6f;
constexpr float  kZoomRate        = 6.0f;   // "cliques" de roda do mouse por segundo (D-pad ← / →)
constexpr float  kStickNavThreshold = 0.55f; // inclinação do analógico que conta como direção nos menus
constexpr double kRepeatFirstDelay = 0.40;  // s até começar a repetir (Triggered)
constexpr double kRepeatInterval   = 0.11;  // s entre repetições

// ----- Ligações -----
enum class Src : std::uint8_t
{
    Key,        // tecla física (code = Key)
    Sym,        // caractere do layout (code = char32_t)
    PadButton,  // botão do controle (code = SDL_GamepadButton)
    PadAxis,    // eixo do controle (code = PadAxis), valor contínuo
    PadStick,   // eixo do controle como direção digital (code = PadAxis, passa do limiar)
};

// Eixos do controle já tratados (zona morta, curva)
enum PadAxis
{
    PAD_LX, PAD_LY, PAD_RX, PAD_RY, PAD_LT, PAD_RT,
    PAD_STEER,      // LX com a curva da direção
    PAD_AXIS_COUNT
};

struct Binding
{
    Action       action;
    Src          src;
    int          code;
    float        scale;            // valor da ligação ativa (sinal define o lado em Steer e nos eixos)
    std::uint8_t mods_required;    // modificadores obrigatórios
    std::uint8_t mods_forbidden;   // modificadores que desativam a ligação
};

constexpr std::uint8_t kCtrlAlt = ModCtrl | ModAlt;

Binding KeyB(Action a, Key k, float scale = 1.0f, std::uint8_t req = ModNone, std::uint8_t forb = kCtrlAlt)
{
    return Binding{ a, Src::Key, (int)k, scale, req, forb };
}
Binding SymB(Action a, char32_t c) { return Binding{ a, Src::Sym, (int)c, 1.0f, ModNone, kCtrlAlt }; }
Binding PadB(Action a, int button)  { return Binding{ a, Src::PadButton, button, 1.0f, ModNone, ModNone }; }
Binding AxisB(Action a, int axis, float scale = 1.0f)  { return Binding{ a, Src::PadAxis, axis, scale, ModNone, ModNone }; }
Binding StickB(Action a, int axis, float sign) { return Binding{ a, Src::PadStick, axis, sign, ModNone, ModNone }; }

const Binding kBindings[] = {
    // Ônibus
    KeyB(Action::Throttle, Key::W),                 AxisB(Action::Throttle, PAD_RT),
    KeyB(Action::BrakeReverse, Key::S),             AxisB(Action::BrakeReverse, PAD_LT),
    KeyB(Action::Steer, Key::A, -1.0f),             KeyB(Action::Steer, Key::D, 1.0f),
    AxisB(Action::Steer, PAD_STEER),
    KeyB(Action::Handbrake, Key::Space),            PadB(Action::Handbrake, SDL_GAMEPAD_BUTTON_SOUTH),
    KeyB(Action::EngineToggle, Key::E),             PadB(Action::EngineToggle, SDL_GAMEPAD_BUTTON_BACK),
    KeyB(Action::Headlights, Key::L),               PadB(Action::Headlights, SDL_GAMEPAD_BUTTON_EAST),
    KeyB(Action::HighBeam, Key::P),                 PadB(Action::HighBeam, SDL_GAMEPAD_BUTTON_WEST),
    KeyB(Action::BlinkerLeft, Key::Num1),           PadB(Action::BlinkerLeft, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER),
    KeyB(Action::Hazard, Key::Num2),                PadB(Action::Hazard, SDL_GAMEPAD_BUTTON_DPAD_DOWN),
    KeyB(Action::BlinkerRight, Key::Num3),          PadB(Action::BlinkerRight, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER),

    // Câmera e HUD
    KeyB(Action::CameraNext, Key::C),               PadB(Action::CameraNext, SDL_GAMEPAD_BUTTON_NORTH),
    PadB(Action::CameraReset, SDL_GAMEPAD_BUTTON_RIGHT_STICK),
    SymB(Action::NavArrow, U'/'),                   KeyB(Action::NavArrow, Key::KpDivide),
    PadB(Action::NavArrow, SDL_GAMEPAD_BUTTON_DPAD_UP),

    // Jogo e sistema
    KeyB(Action::Pause, Key::Escape, 1.0f, ModNone, kCtrlAlt | ModShift),
    PadB(Action::Pause, SDL_GAMEPAD_BUTTON_START),
    KeyB(Action::Mute, Key::M),
    KeyB(Action::TimeMode, Key::T),
    KeyB(Action::TimeBack, Key::J),
    KeyB(Action::TimeForward, Key::K),
    KeyB(Action::ToggleVsync, Key::V),
    KeyB(Action::ToggleFullscreen, Key::Enter, 1.0f, ModAlt, ModCtrl),
    KeyB(Action::ToggleFullscreen, Key::KpEnter, 1.0f, ModAlt, ModCtrl),
    KeyB(Action::Quit, Key::Escape, 1.0f, ModShift, kCtrlAlt),

    // Menus
    KeyB(Action::UiUp, Key::Up),        KeyB(Action::UiUp, Key::W),
    PadB(Action::UiUp, SDL_GAMEPAD_BUTTON_DPAD_UP),       StickB(Action::UiUp, PAD_LY, -1.0f),
    KeyB(Action::UiDown, Key::Down),    KeyB(Action::UiDown, Key::S),
    PadB(Action::UiDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN),   StickB(Action::UiDown, PAD_LY, 1.0f),
    KeyB(Action::UiLeft, Key::Left),    KeyB(Action::UiLeft, Key::A),
    PadB(Action::UiLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT),   StickB(Action::UiLeft, PAD_LX, -1.0f),
    KeyB(Action::UiRight, Key::Right),  KeyB(Action::UiRight, Key::D),
    PadB(Action::UiRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT), StickB(Action::UiRight, PAD_LX, 1.0f),
    KeyB(Action::UiConfirm, Key::Enter), KeyB(Action::UiConfirm, Key::KpEnter), KeyB(Action::UiConfirm, Key::Space),
    PadB(Action::UiConfirm, SDL_GAMEPAD_BUTTON_SOUTH),
    KeyB(Action::UiBack, Key::Escape, 1.0f, ModNone, kCtrlAlt | ModShift),
    PadB(Action::UiBack, SDL_GAMEPAD_BUTTON_EAST),        PadB(Action::UiBack, SDL_GAMEPAD_BUTTON_START),

    // Câmera livre (Shift faz parte do movimento: não é proibido)
    KeyB(Action::FreeForward, Key::W),  KeyB(Action::FreeBackward, Key::S),
    KeyB(Action::FreeLeft, Key::A),     KeyB(Action::FreeRight, Key::D),
    KeyB(Action::FreeUp, Key::Space),   KeyB(Action::FreeDown, Key::X),
    KeyB(Action::FreeSlow, Key::LeftShift), KeyB(Action::FreeSlow, Key::RightShift),
};

bool RepeatsWhenHeld(Action a)
{
    switch (a)
    {
    case Action::UiUp: case Action::UiDown: case Action::UiLeft: case Action::UiRight:
    case Action::TimeBack: case Action::TimeForward:
        return true;
    default:
        return false;
    }
}

// ----- Estado do teclado -----
struct KeyState
{
    bool     down     = false;
    bool     pressed  = false;  // borda de descida neste quadro (sem repetição)
    bool     released = false;
    char32_t sym      = 0;      // caractere do último evento desta tecla
};
KeyState              g_Keys[kKeyCount];
std::vector<KeyEvent> g_Events;

// ----- Estado do mouse -----
std::vector<MouseEvent> g_MouseEvents;
glm::vec2               g_MousePos(0.0f);
bool                    g_MouseButtons[(int)MouseButton::Count] = {};

// ----- Estado do controle -----
bool          g_SdlReady      = false;
bool          g_RescanPending = true;
SDL_Gamepad*  g_Gamepad       = nullptr;  // controle com mapeamento (layout Xbox)
SDL_Joystick* g_Joystick      = nullptr;  // joystick sem mapeamento (layout genérico)
SDL_JoystickID g_DeviceId     = 0;
bool          g_TriggerArmed[2] = {};     // layout genérico: o gatilho já foi visto em repouso
bool          g_PadButtons[kPadButtons] = {};
float         g_PadAxes[PAD_AXIS_COUNT] = {};

// ----- Estado das ações -----
struct ActionState
{
    float  value      = 0.0f;
    float  raw        = 0.0f;   // valor antes da supressão
    bool   held       = false;
    bool   prev_held  = false;
    bool   suppressed = false;
    bool   triggered  = false;
    double repeat_timer = 0.0;
};
ActionState g_Actions[kActionCount];
glm::vec2   g_LookDelta(0.0f);
float       g_ZoomDelta = 0.0f;

// ----------------------------------------------------------------------------
std::uint8_t CurrentMods()
{
    std::uint8_t m = ModNone;
    if (g_Keys[(int)Key::LeftShift].down || g_Keys[(int)Key::RightShift].down) m |= ModShift;
    if (g_Keys[(int)Key::LeftCtrl].down  || g_Keys[(int)Key::RightCtrl].down)  m |= ModCtrl;
    if (g_Keys[(int)Key::LeftAlt].down   || g_Keys[(int)Key::RightAlt].down)   m |= ModAlt;
    return m;
}

// Tecla ativa neste quadro: segurada ou tocada (pressionada e solta dentro do mesmo quadro)
bool KeyActive(int k) { return g_Keys[k].down || g_Keys[k].pressed; }

bool SymActive(char32_t c)
{
    for (int k = 1; k < kKeyCount; ++k)
        if (g_Keys[k].sym == c && KeyActive(k))
            return true;
    return false;
}

float NormalizeAxis(Sint16 v) { return std::max(-1.0f, std::min(1.0f, (float)v / 32767.0f)); }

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

Uint16 ToMotor(float v) { return (Uint16)std::lround(std::max(0.0f, std::min(1.0f, v)) * 65535.0f); }

// Tecla física da SDL -> tecla do jogo
Key TranslateScancode(SDL_Scancode sc)
{
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)   return (Key)((int)Key::A + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)   return (Key)((int)Key::Num1 + (sc - SDL_SCANCODE_1));
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return (Key)((int)Key::F1 + (sc - SDL_SCANCODE_F1));
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return (Key)((int)Key::Kp1 + (sc - SDL_SCANCODE_KP_1));
    switch (sc)
    {
    case SDL_SCANCODE_0:            return Key::Num0;
    case SDL_SCANCODE_KP_0:         return Key::Kp0;
    case SDL_SCANCODE_ESCAPE:       return Key::Escape;
    case SDL_SCANCODE_RETURN:       return Key::Enter;
    case SDL_SCANCODE_SPACE:        return Key::Space;
    case SDL_SCANCODE_TAB:          return Key::Tab;
    case SDL_SCANCODE_BACKSPACE:    return Key::Backspace;
    case SDL_SCANCODE_DELETE:       return Key::Delete;
    case SDL_SCANCODE_INSERT:       return Key::Insert;
    case SDL_SCANCODE_HOME:         return Key::Home;
    case SDL_SCANCODE_END:          return Key::End;
    case SDL_SCANCODE_PAGEUP:       return Key::PageUp;
    case SDL_SCANCODE_PAGEDOWN:     return Key::PageDown;
    case SDL_SCANCODE_UP:           return Key::Up;
    case SDL_SCANCODE_DOWN:         return Key::Down;
    case SDL_SCANCODE_LEFT:         return Key::Left;
    case SDL_SCANCODE_RIGHT:        return Key::Right;
    case SDL_SCANCODE_LSHIFT:       return Key::LeftShift;
    case SDL_SCANCODE_RSHIFT:       return Key::RightShift;
    case SDL_SCANCODE_LCTRL:        return Key::LeftCtrl;
    case SDL_SCANCODE_RCTRL:        return Key::RightCtrl;
    case SDL_SCANCODE_LALT:         return Key::LeftAlt;
    case SDL_SCANCODE_RALT:         return Key::RightAlt;
    case SDL_SCANCODE_KP_PLUS:      return Key::KpAdd;
    case SDL_SCANCODE_KP_MINUS:     return Key::KpSubtract;
    case SDL_SCANCODE_KP_MULTIPLY:  return Key::KpMultiply;
    case SDL_SCANCODE_KP_DIVIDE:    return Key::KpDivide;
    case SDL_SCANCODE_KP_ENTER:     return Key::KpEnter;
    case SDL_SCANCODE_KP_PERIOD:    return Key::KpDecimal;
    case SDL_SCANCODE_MINUS:        return Key::Minus;
    case SDL_SCANCODE_EQUALS:       return Key::Equals;
    case SDL_SCANCODE_LEFTBRACKET:  return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET: return Key::RightBracket;
    case SDL_SCANCODE_BACKSLASH:    return Key::Backslash;
    case SDL_SCANCODE_SEMICOLON:    return Key::Semicolon;
    case SDL_SCANCODE_APOSTROPHE:   return Key::Apostrophe;
    case SDL_SCANCODE_GRAVE:        return Key::Grave;
    case SDL_SCANCODE_COMMA:        return Key::Comma;
    case SDL_SCANCODE_PERIOD:       return Key::Period;
    case SDL_SCANCODE_SLASH:        return Key::Slash;
    default:                        return Key::Unknown;
    }
}

// Coordenadas de janela da SDL -> pixels do framebuffer
float PixelDensity(SDL_WindowID window_id)
{
    SDL_Window* window = SDL_GetWindowFromID(window_id);
    const float density = window ? SDL_GetWindowPixelDensity(window) : 1.0f;
    return (density > 0.0f) ? density : 1.0f;
}

MouseButton TranslateMouseButton(Uint8 button)
{
    if (button == SDL_BUTTON_RIGHT)  return MouseButton::Right;
    if (button == SDL_BUTTON_MIDDLE) return MouseButton::Middle;
    return MouseButton::Left;
}

// ----------------------------------------------------------------------------
// Controle: escolha do dispositivo e leitura
// ----------------------------------------------------------------------------
bool PadConnected() { return g_Gamepad != nullptr || g_Joystick != nullptr; }

void CloseDevice()
{
    if (g_Gamepad)  SDL_CloseGamepad(g_Gamepad);
    if (g_Joystick) SDL_CloseJoystick(g_Joystick);
    g_Gamepad  = nullptr;
    g_Joystick = nullptr;
    g_DeviceId = 0;
}

// Prefere um controle com mapeamento; senão, o primeiro joystick. Mantém o atual se ele
// continua conectado, a menos que seja genérico e apareça um controle com mapeamento.
void SelectDevice()
{
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    SDL_JoystickID chosen = 0;
    bool mapped = false, current_present = false;
    for (int i = 0; i < count; ++i)
    {
        if (ids[i] == g_DeviceId)
            current_present = true;
        if (SDL_IsGamepad(ids[i]) && !mapped)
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

    if (current_present && (g_Gamepad != nullptr || !mapped))
        return;

    const bool had_device = PadConnected();
    CloseDevice();
    g_TriggerArmed[0] = g_TriggerArmed[1] = false;

    if (chosen == 0)
    {
        if (had_device)
            printf("Controle: desconectado\n");
        return;
    }

    if (mapped) g_Gamepad  = SDL_OpenGamepad(chosen);
    else        g_Joystick = SDL_OpenJoystick(chosen);
    if (!PadConnected())
    {
        printf("Controle: falha ao abrir o dispositivo (%s)\n", SDL_GetError());
        return;
    }
    g_DeviceId = chosen;

    const char* name = mapped ? SDL_GetGamepadName(g_Gamepad) : SDL_GetJoystickName(g_Joystick);
    const SDL_PropertiesID props = mapped ? SDL_GetGamepadProperties(g_Gamepad) : SDL_GetJoystickProperties(g_Joystick);
    const bool rumble = SDL_GetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false);
    printf("Controle: %s (%s%s)\n", name ? name : "sem nome",
           mapped ? "layout Xbox" : "sem mapeamento, layout generico", rumble ? ", com vibracao" : "");
}

// Lê o controle para g_PadButtons / g_PadAxes (zerados se não houver controle)
void ReadPad()
{
    std::fill(std::begin(g_PadButtons), std::end(g_PadButtons), false);
    std::fill(std::begin(g_PadAxes), std::end(g_PadAxes), 0.0f);
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;

    if (g_Gamepad && SDL_GamepadConnected(g_Gamepad))
    {
        lx = NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_LEFTX));
        ly = NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_LEFTY));
        rx = NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_RIGHTX));
        ry = NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_RIGHTY));
        // Gatilhos de 0 (solto) a 32767 (no fundo)
        lt = std::max(0.0f, NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)));
        rt = std::max(0.0f, NormalizeAxis(SDL_GetGamepadAxis(g_Gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)));
        for (int b = 0; b < kPadButtons; ++b)
            g_PadButtons[b] = SDL_GetGamepadButton(g_Gamepad, (SDL_GamepadButton)b);
    }
    else if (g_Joystick && SDL_JoystickConnected(g_Joystick))
    {
        // Layout genérico (joysticks DirectInput / HID sem mapeamento)
        const int axis_count   = SDL_GetNumJoystickAxes(g_Joystick);
        const int button_count = SDL_GetNumJoystickButtons(g_Joystick);
        auto raw_axis   = [&](int i) { return NormalizeAxis(SDL_GetJoystickAxis(g_Joystick, i)); };
        auto raw_button = [&](int i) { return i < button_count && SDL_GetJoystickButton(g_Joystick, i); };

        if (axis_count > 1) { lx = raw_axis(0); ly = raw_axis(1); }
        if (axis_count > 3) { rx = raw_axis(2); ry = raw_axis(3); }

        // Gatilhos analógicos (eixos 4 e 5, de -1 solto a +1 no fundo). Alguns drivers informam 0
        // até o primeiro toque: o gatilho só vale depois de ter sido visto solto, para o ônibus
        // não acelerar sozinho. Sem esses eixos, usa os botões 6 e 7 como gatilhos digitais.
        if (axis_count > 5)
        {
            float* trig[2] = { &lt, &rt };
            for (int i = 0; i < 2; ++i)
            {
                const float v = raw_axis(4 + i);
                if (v < -0.9f)
                    g_TriggerArmed[i] = true;
                *trig[i] = g_TriggerArmed[i] ? (v + 1.0f) * 0.5f : 0.0f;
            }
        }
        else
        {
            lt = raw_button(6) ? 1.0f : 0.0f;
            rt = raw_button(7) ? 1.0f : 0.0f;
        }

        // Botões na ordem A, B, X, Y, LB, RB, (LT, RT), Back, Start, L3, R3; hat 0 = D-pad
        static const int kGenericButton[] = {
            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
            SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1, -1,
            SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
            SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        };
        for (int i = 0; i < (int)(sizeof(kGenericButton) / sizeof(int)); ++i)
            if (kGenericButton[i] >= 0 && raw_button(i))
                g_PadButtons[kGenericButton[i]] = true;

        if (SDL_GetNumJoystickHats(g_Joystick) > 0)
        {
            const Uint8 hat = SDL_GetJoystickHat(g_Joystick, 0);
            g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_UP]    = (hat & SDL_HAT_UP) != 0;
            g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_DOWN]  = (hat & SDL_HAT_DOWN) != 0;
            g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_LEFT]  = (hat & SDL_HAT_LEFT) != 0;
            g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = (hat & SDL_HAT_RIGHT) != 0;
        }
    }
    else
    {
        return;
    }

    ApplyRadialDeadzone(lx, ly);
    ApplyRadialDeadzone(rx, ry);
    g_PadAxes[PAD_LX]    = lx;
    g_PadAxes[PAD_LY]    = ly;
    g_PadAxes[PAD_RX]    = rx;
    g_PadAxes[PAD_RY]    = ry;
    g_PadAxes[PAD_LT]    = ApplyTriggerDeadzone(lt);
    g_PadAxes[PAD_RT]    = ApplyTriggerDeadzone(rt);
    g_PadAxes[PAD_STEER] = std::copysign(std::pow(std::fabs(lx), kSteerExponent), lx);
}

// Valor de uma ligação neste quadro (0 = inativa)
float BindingValue(const Binding& b, std::uint8_t mods)
{
    switch (b.src)
    {
    case Src::Key:
    case Src::Sym:
    {
        if ((mods & b.mods_required) != b.mods_required || (mods & b.mods_forbidden) != 0)
            return 0.0f;
        const bool active = (b.src == Src::Key) ? KeyActive(b.code) : SymActive((char32_t)b.code);
        return active ? b.scale : 0.0f;
    }
    case Src::PadButton:
        return g_PadButtons[b.code] ? b.scale : 0.0f;
    case Src::PadAxis:
        return g_PadAxes[b.code] * b.scale;
    case Src::PadStick:
        return (g_PadAxes[b.code] * b.scale > kStickNavThreshold) ? 1.0f : 0.0f;
    }
    return 0.0f;
}
} // namespace

// ============================================================================
// API
// ============================================================================
void Init()
{
    g_SdlReady = (SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) != 0;
    if (!g_SdlReady)
    {
        printf("Controle: subsistema de gamepad da SDL indisponivel; controles desativados\n");
        return;
    }

    // Mapeamentos extras no formato do SDL_GameControllerDB (opcional)
    const int added = SDL_AddGamepadMappingsFromFile("../../data/input/gamecontrollerdb.txt");
    if (added >= 0)
        printf("Controle: %d mapeamento(s) extra(s) de data/input/gamecontrollerdb.txt\n", added);
    g_RescanPending = true;
}

void Shutdown()
{
    if (!g_SdlReady)
        return;
    CloseDevice();
    g_SdlReady = false;
}

void BeginFrame()
{
    for (KeyState& k : g_Keys)
    {
        k.pressed  = false;
        k.released = false;
    }
    g_Events.clear();
    g_MouseEvents.clear();
}

void HandleEvent(const SDL_Event& event)
{
    switch (event.type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    {
        KeyEvent e;
        e.key    = TranslateScancode(event.key.scancode);
        e.down   = event.key.down;
        e.repeat = event.key.repeat;
        // Caractere do layout: keycodes imprimíveis da SDL já são minúsculos e sem Shift
        if (event.key.key >= 0x20 && event.key.key < 0x7F)
            e.sym = (char32_t)event.key.key;
        OnKeyEvent(e);
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
    {
        const float d = PixelDensity(event.motion.windowID);
        MouseEvent e;
        e.type = MouseEvent::Type::Move;
        e.x  = event.motion.x * d;
        e.y  = event.motion.y * d;
        e.dx = event.motion.xrel * d;
        e.dy = event.motion.yrel * d;
        OnMouseEvent(e);
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    {
        const float d = PixelDensity(event.button.windowID);
        MouseEvent e;
        e.type   = MouseEvent::Type::Button;
        e.button = TranslateMouseButton(event.button.button);
        e.down   = event.button.down;
        e.x      = event.button.x * d;
        e.y      = event.button.y * d;
        OnMouseEvent(e);
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
    {
        const float d = PixelDensity(event.wheel.windowID);
        MouseEvent e;
        e.type  = MouseEvent::Type::Wheel;
        e.wheel = (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) ? -event.wheel.y : event.wheel.y;
        e.x     = event.wheel.mouse_x * d;
        e.y     = event.wheel.mouse_y * d;
        OnMouseEvent(e);
        break;
    }
    // Controles: conexões e remapeamentos pedem uma nova escolha de dispositivo
    case SDL_EVENT_JOYSTICK_ADDED:
    case SDL_EVENT_JOYSTICK_REMOVED:
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_GAMEPAD_REMAPPED:
        g_RescanPending = true;
        break;
    // A janela perdeu o foco: nada fica "preso" pressionado
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        for (int k = 1; k < kKeyCount; ++k)
            if (g_Keys[k].down)
            {
                KeyEvent e;
                e.key  = (Key)k;
                e.down = false;
                OnKeyEvent(e);
            }
        for (bool& b : g_MouseButtons)
            b = false;
        break;
    default:
        break;
    }
}

void OnMouseEvent(const MouseEvent& event)
{
    MouseEvent e = event;
    e.mods = CurrentMods();
    if (e.type == MouseEvent::Type::Button)
        g_MouseButtons[(int)e.button] = e.down;
    if (e.type != MouseEvent::Type::Wheel)
        g_MousePos = glm::vec2(e.x, e.y);
    g_MouseEvents.push_back(e);
}

void OnKeyEvent(const KeyEvent& event)
{
    if (event.key == Key::Unknown || event.key >= Key::Count)
        return;
    KeyState& k = g_Keys[(int)event.key];
    if (event.down)
    {
        if (!event.repeat && !k.down)
            k.pressed = true;
        k.down = true;
        if (event.sym != 0)
            k.sym = event.sym;
    }
    else
    {
        if (k.down)
            k.released = true;
        k.down = false;
    }

    KeyEvent e = event;
    if (e.sym == 0)
        e.sym = k.sym;
    e.mods = CurrentMods();
    g_Events.push_back(e);
}

void Update(double deltaT)
{
    if (g_SdlReady && g_RescanPending)
    {
        g_RescanPending = false;
        SelectDevice();
    }
    ReadPad();

    // Ações: o maior valor positivo mais o menor negativo entre as ligações
    float positive[kActionCount] = {};
    float negative[kActionCount] = {};
    const std::uint8_t mods = CurrentMods();
    for (const Binding& b : kBindings)
    {
        const float v = BindingValue(b, mods);
        const int   a = (int)b.action;
        positive[a] = std::max(positive[a], v);
        negative[a] = std::min(negative[a], v);
    }

    for (int a = 0; a < kActionCount; ++a)
    {
        ActionState& s = g_Actions[a];
        s.raw = std::max(-1.0f, std::min(1.0f, positive[a] + negative[a]));
        if (s.suppressed && s.raw == 0.0f)
            s.suppressed = false;
        s.value     = s.suppressed ? 0.0f : s.raw;
        s.prev_held = s.held;
        s.held      = std::fabs(s.value) >= 0.5f;

        // Repetição por tempo enquanto segura (menus, J/K)
        s.triggered = s.held && !s.prev_held;
        if (s.triggered)
        {
            s.repeat_timer = kRepeatFirstDelay;
        }
        else if (s.held && RepeatsWhenHeld((Action)a))
        {
            s.repeat_timer -= deltaT;
            if (s.repeat_timer <= 0.0)
            {
                s.repeat_timer += kRepeatInterval;
                s.triggered = true;
            }
        }
    }

    const float dt = (float)deltaT;
    g_LookDelta = glm::vec2(g_PadAxes[PAD_RX] * kLookYawRate * dt, g_PadAxes[PAD_RY] * kLookPitchRate * dt);
    g_ZoomDelta = ((g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] ? 1.0f : 0.0f) -
                   (g_PadButtons[SDL_GAMEPAD_BUTTON_DPAD_LEFT]  ? 1.0f : 0.0f)) * kZoomRate * dt;
}

float Value(Action action)     { return g_Actions[(int)action].value; }
bool  Held(Action action)      { return g_Actions[(int)action].held; }
bool  Pressed(Action action)   { const ActionState& s = g_Actions[(int)action]; return s.held && !s.prev_held; }
bool  Released(Action action)  { const ActionState& s = g_Actions[(int)action]; return !s.held && s.prev_held; }
bool  Triggered(Action action) { return g_Actions[(int)action].triggered; }

glm::vec2 LookDelta() { return g_LookDelta; }
float     ZoomDelta() { return g_ZoomDelta; }

void SuppressHeldUntilRelease()
{
    for (ActionState& s : g_Actions)
    {
        if (s.raw != 0.0f)
            s.suppressed = true;
        s.value     = 0.0f;
        s.held      = false;
        s.prev_held = false;
        s.triggered = false;
    }
}

bool KeyDown(Key key)    { return key < Key::Count && g_Keys[(int)key].down; }
bool KeyPressed(Key key) { return key < Key::Count && g_Keys[(int)key].pressed; }
std::uint8_t Mods()      { return CurrentMods(); }
const std::vector<KeyEvent>& KeyEvents() { return g_Events; }

const std::vector<MouseEvent>& MouseEvents() { return g_MouseEvents; }
glm::vec2 MousePosition() { return g_MousePos; }
bool      MouseDown(MouseButton button) { return button < MouseButton::Count && g_MouseButtons[(int)button]; }

bool GamepadConnected() { return PadConnected(); }

bool Rumble(float low, float high, std::uint32_t duration_ms)
{
    if (g_Gamepad)  return SDL_RumbleGamepad(g_Gamepad, ToMotor(low), ToMotor(high), duration_ms);
    if (g_Joystick) return SDL_RumbleJoystick(g_Joystick, ToMotor(low), ToMotor(high), duration_ms);
    return false;
}

bool RumbleTriggers(float left, float right, std::uint32_t duration_ms)
{
    if (g_Gamepad)  return SDL_RumbleGamepadTriggers(g_Gamepad, ToMotor(left), ToMotor(right), duration_ms);
    if (g_Joystick) return SDL_RumbleJoystickTriggers(g_Joystick, ToMotor(left), ToMotor(right), duration_ms);
    return false;
}

} // namespace input
