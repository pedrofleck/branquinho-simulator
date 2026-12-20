#ifndef _INPUT_INPUT_H
#define _INPUT_INPUT_H

// ============================================================================
// input.h - Camada de entrada por ações (src/input/input.cpp)
//
// Teclado e controle (gamepad da SDL3) alimentam ações nomeadas; o jogo lê
// ações, não teclas. As ligações ficam numa tabela única em input.cpp, com os
// mesmos nomes que um futuro manifesto do Steam Input usaria.
//
// Teclado: ações por posição física (Key, independente do layout); teclas de
// símbolo (ex.: "/") pelo caractere do layout (KeyEvent::sym). Ligações sem
// modificador ficam inativas com Ctrl ou Alt pressionado (Ctrl+S dos editores
// não freia o ônibus, Alt+Enter não confirma no menu).
//
// Ciclo por quadro: platform::PumpEvents() chama BeginFrame() e entrega cada
// evento da SDL a HandleEvent(); depois Update(dt) lê o controle e calcula as
// ações, e o jogo consulta.
//
// Ferramentas de teclado e mouse (editores F4/F5, teclas F de debug) usam as
// teclas cruas: KeyDown/KeyPressed e a lista de eventos do quadro (KeyEvents).
// O mouse (menus, editores, câmera) chega pela lista MouseEvents(), em pixels.
// ============================================================================

#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>

union SDL_Event;

namespace input
{

// Teclas físicas (posição no teclado americano)
enum class Key : std::uint8_t
{
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Escape, Enter, Space, Tab, Backspace, Delete, Insert, Home, End, PageUp, PageDown,
    Up, Down, Left, Right,
    LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt,
    Kp0, Kp1, Kp2, Kp3, Kp4, Kp5, Kp6, Kp7, Kp8, Kp9,
    KpAdd, KpSubtract, KpMultiply, KpDivide, KpEnter, KpDecimal,
    Minus, Equals, LeftBracket, RightBracket, Backslash, Semicolon, Apostrophe,
    Grave, Comma, Period, Slash,
    Count
};

// Modificadores (bits de KeyEvent::mods e de Mods())
enum Mod : std::uint8_t
{
    ModNone  = 0,
    ModShift = 1 << 0,
    ModCtrl  = 1 << 1,
    ModAlt   = 1 << 2,
};

struct KeyEvent
{
    Key           key    = Key::Unknown; // posição física
    char32_t      sym    = 0;            // caractere da tecla no layout atual (minúsculo, sem Shift); 0 se não for imprimível
    bool          down   = false;        // pressionou (true) ou soltou (false)
    bool          repeat = false;        // repetição automática do sistema com a tecla segurada
    std::uint8_t  mods   = ModNone;      // modificadores no momento do evento
};

enum class MouseButton : std::uint8_t { Left, Right, Middle, Count };

struct MouseEvent
{
    enum class Type : std::uint8_t { Move, Button, Wheel };
    Type         type   = Type::Move;
    MouseButton  button = MouseButton::Left; // Button
    bool         down   = false;             // Button: pressionou (true) ou soltou
    float        x = 0.0f, y = 0.0f;         // posição do cursor em pixels (origem no canto superior esquerdo)
    float        dx = 0.0f, dy = 0.0f;       // Move: deslocamento em pixels (vale também com o mouse relativo)
    float        wheel  = 0.0f;              // Wheel: cliques da roda (+ = para cima / afastar do usuário)
    std::uint8_t mods   = 0;                 // modificadores no momento do evento
};

enum class Action : std::uint8_t
{
    // Ônibus
    Throttle,       // acelerador (0..1): W / RT
    BrakeReverse,   // freio, ou acelerador em ré (0..1): S / LT
    Steer,          // direção (-1 esquerda .. +1 direita): A/D / analógico esquerdo
    Handbrake,      // freio de mão: Espaço / A
    EngineToggle,   // liga/desliga o motor: E / Back
    Headlights,     // farol principal: L / B
    HighBeam,       // luz alta (toque pisca, segurar trava): P / X
    BlinkerLeft,    // pisca esquerda: 1 / LB
    Hazard,         // pisca-alerta: 2 / D-pad baixo
    BlinkerRight,   // pisca direita: 3 / RB

    // Câmera e HUD
    CameraNext,     // próxima câmera: C / Y
    CameraReset,    // recentraliza o olhar: R3
    NavArrow,       // seta de navegação: "/" / D-pad cima

    // Jogo e sistema
    Pause,          // menu de pausa: Esc / Start
    Mute,           // mudo: M
    TimeMode,       // modo de passagem do tempo: T
    TimeBack,       // -15 min no modo livre: J (repete segurando)
    TimeForward,    // +15 min no modo livre: K (repete segurando)
    ToggleVsync,    // V
    ToggleFullscreen, // Alt+Enter
    Quit,           // Shift+Esc

    // Menus (repetem segurando: use Triggered)
    UiUp, UiDown, UiLeft, UiRight,
    UiConfirm,      // Enter / Espaço / A
    UiBack,         // Esc / B / Start

    // Câmera livre (debug)
    FreeForward, FreeBackward, FreeLeft, FreeRight, FreeUp, FreeDown,
    FreeSlow,       // Shift: movimento lento e preciso

    Count
};

// Inicializa a entrada (mapeamentos de controles; a SDL já foi iniciada pela plataforma) e encerra
void Init();
void Shutdown();

// ----- Ciclo do quadro -----
void BeginFrame();                          // limpa as bordas do quadro anterior (antes dos eventos)
void HandleEvent(const SDL_Event& event);   // teclado, mouse e conexão de controles
void OnKeyEvent(const KeyEvent& event);     // entrega um evento de tecla já traduzido
void OnMouseEvent(const MouseEvent& event); // entrega um evento de mouse já traduzido
void Update(double deltaT);                 // lê o controle e calcula as ações (depois dos eventos)

// ----- Ações -----
float Value(Action action);     // eixo: 0..1 (ou -1..1 em Steer); botões: 0 ou 1
bool  Held(Action action);      // ativa neste quadro
bool  Pressed(Action action);   // ficou ativa neste quadro
bool  Released(Action action);  // deixou de ficar ativa neste quadro
bool  Triggered(Action action); // Pressed ou repetição por tempo segurada (menus, J/K)

// Olhar da câmera pelo analógico direito: (dx, dy) em rad já multiplicados por Δt
// (dx > 0 = direita, dy > 0 = baixo, como o mouse)
glm::vec2 LookDelta();
// Zoom contínuo da câmera pelo D-pad (← / →), em "cliques" de roda do mouse neste quadro
float ZoomDelta();

// Ignora tudo o que está pressionado até ser solto (troca de contexto: abrir/fechar menu,
// entrar na câmera livre), para um botão segurado não vazar para o novo contexto.
void SuppressHeldUntilRelease();

// ----- Teclas cruas (ferramentas de teclado e debug) -----
bool         KeyDown(Key key);
bool         KeyPressed(Key key);            // pressionada neste quadro (sem repetição)
std::uint8_t Mods();                         // modificadores pressionados agora
const std::vector<KeyEvent>& KeyEvents();    // eventos de tecla deste quadro, em ordem

// ----- Mouse -----
const std::vector<MouseEvent>& MouseEvents(); // eventos de mouse deste quadro, em ordem
glm::vec2 MousePosition();                    // posição atual do cursor em pixels
bool      MouseDown(MouseButton button);

// ----- Controle -----
bool GamepadConnected();
// Vibração dos motores grave (low) e agudo (high), 0..1, por duration_ms; nova chamada substitui
bool Rumble(float low, float high, std::uint32_t duration_ms);
// Vibração dos gatilhos (controles de Xbox One/Series), 0..1
bool RumbleTriggers(float left, float right, std::uint32_t duration_ms);

} // namespace input

#endif // _INPUT_INPUT_H
