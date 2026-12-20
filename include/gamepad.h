#ifndef _GAMEPAD_H
#define _GAMEPAD_H

#include <cstdint>

struct GLFWwindow;
struct SDL_Gamepad;
struct SDL_Joystick;

// Controles de Xbox e genéricos (gamepad.cpp), lidos pelo subsistema de gamepad da SDL3.
// A SDL cuida só dos controles: janela, teclado e mouse continuam na GLFW.
//
// Controles reconhecidos pela SDL (XInput, HIDAPI para PlayStation/Switch/Xbox, e o banco
// SDL_GameControllerDB embutido, ampliável por data/input/gamecontrollerdb.txt) usam o layout
// do Xbox pela posição dos botões (A = botão de baixo, B = da direita, X = da esquerda, Y = de cima).
// Joysticks sem mapeamento caem num layout genérico: eixos 0/1 = analógico esquerdo,
// 2/3 = direito, 4/5 = gatilhos, botões na ordem A, B, X, Y, LB, RB, LT, RT, Back, Start,
// L3, R3 e hat 0 = D-pad.
//
// Em jogo:
//   RT / LT        acelerador / freio (em ré, LT acelera para trás e RT freia), analógicos
//   Analógico esq. direção (analógica)
//   Analógico dir. olhar (câmeras Orbit e Driver);  R3 recentraliza
//   D-pad ← / →    zoom da câmera (afasta / aproxima)
//   A              freio de mão (Espaço)        B  farol principal (L)
//   X              luz alta (P: toque pisca, segurar trava)
//   Y              câmera (C)                   LB / RB  pisca esquerda / direita (1 / 3)
//   D-pad ↓        pisca-alerta (2)             D-pad ↑  seta de navegação (/)
//   Back / View    liga ou desliga o motor (E)  Start / Menu  pausa (Esc)
// Nos menus: D-pad ou analógico esquerdo navegam (com repetição), A confirma, B / Start voltam.
//
// Os botões viram eventos de tecla entregues ao KeyCallback de main.cpp, então seguem as mesmas
// regras do teclado (menus, editores, câmera livre). Pedais e direção são analógicos e entram
// no ônibus por Bus::pad_forward / pad_backward / pad_steer.
class GamepadInput
{
public:
    // Inicializa a SDL (só gamepads/joysticks/haptic), carrega mapeamentos extras e procura um controle
    void Init();

    // Fecha o controle e encerra a SDL (antes de glfwTerminate)
    void Shutdown();

    // Lê o controle ativo e despacha botões, pedais, direção e câmera (chamar uma vez por quadro)
    void Update(GLFWwindow* window, double deltaT);

    bool IsConnected() const { return m_Gamepad != nullptr || m_Joystick != nullptr; }

    // Vibração dos motores grave (low) e agudo (high), 0..1, por duration_ms milissegundos;
    // uma nova chamada substitui a anterior e intensidade 0 desliga. Retorna false se o
    // controle não vibra.
    bool Rumble(float low, float high, std::uint32_t duration_ms);
    // Vibração dos gatilhos (controles de Xbox One/Series); 0..1
    bool RumbleTriggers(float left, float right, std::uint32_t duration_ms);

    // Número de botões acompanhados (SDL_GAMEPAD_BUTTON_COUNT, conferido em gamepad.cpp)
    static constexpr int kButtonCount = 26;

private:
    void SelectDevice();
    void CloseDevice();
    void ReleaseAll(GLFWwindow* window);
    void ClearAnalog();
    // axes: LX, LY, RX, RY (-1..1, Y + = baixo), LT, RT (0..1)
    bool ReadState(float axes[6], bool buttons[kButtonCount]);

    bool          m_Initialized = false;
    bool          m_RescanPending = true;
    SDL_Gamepad*  m_Gamepad   = nullptr;  // controle com mapeamento (layout Xbox)
    SDL_Joystick* m_Joystick  = nullptr;  // joystick sem mapeamento (layout genérico)
    std::uint32_t m_DeviceId  = 0;        // SDL_JoystickID em uso (0 = nenhum)

    bool m_Prev[kButtonCount]    = {};   // estado anterior de cada botão (SDL_GamepadButton)
    int  m_SentKey[kButtonCount] = {};   // tecla enviada no PRESS de cada botão (para o RELEASE)
    bool m_TriggerArmed[2]       = {};   // layout genérico: o gatilho já foi visto em repouso

    // Repetição da navegação nos menus (D-pad / analógico esquerdo)
    int    m_NavKey   = 0;
    double m_NavTimer = 0.0;
};

extern GamepadInput g_Gamepad;

#endif // _GAMEPAD_H
