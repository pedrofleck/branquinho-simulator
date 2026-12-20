#ifndef _GAMEPAD_H
#define _GAMEPAD_H

struct GLFWwindow;

// Controles de Xbox e genéricos (gamepad.cpp), lidos pela API de gamepad da GLFW.
//
// Controles reconhecidos pela GLFW (XInput no Windows e os do banco SDL_GameControllerDB
// embutido na GLFW 3.4, ampliável por data/input/gamecontrollerdb.txt) usam o layout do Xbox.
// Joysticks sem mapeamento caem num layout genérico: eixos 0/1 = analógico esquerdo,
// 2/3 = direito, botões na ordem A, B, X, Y, LB, RB, LT, RT, Back, Start e hat 0 = D-pad.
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
    // Registra o callback de conexão, carrega mapeamentos extras e procura um controle
    void Init();

    // Lê o controle ativo e despacha botões, pedais, direção e câmera (chamar uma vez por quadro)
    void Update(GLFWwindow* window, double deltaT);

    bool IsConnected() const { return m_Joystick >= 0; }

private:
    void SelectJoystick();
    void ReleaseAll(GLFWwindow* window);
    void ClearAnalog();
    bool ReadState(float axes[6], unsigned char buttons[15]);

    int   m_Joystick = -1;      // GLFW_JOYSTICK_* em uso (-1 = nenhum)
    bool  m_IsMapped = false;   // true: mapeamento de gamepad da GLFW; false: layout genérico

    unsigned char m_Prev[15] = {};   // estado anterior de cada botão (GLFW_GAMEPAD_BUTTON_*)
    int           m_SentKey[15] = {};// tecla enviada no PRESS de cada botão (para o RELEASE)
    bool          m_TriggerArmed[2] = {}; // o gatilho já foi visto em repouso (evita aceleração fantasma)

    // Repetição da navegação nos menus (D-pad / analógico esquerdo)
    int    m_NavKey   = 0;
    double m_NavTimer = 0.0;
};

extern GamepadInput g_Gamepad;

#endif // _GAMEPAD_H
