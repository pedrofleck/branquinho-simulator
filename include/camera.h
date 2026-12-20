#ifndef _CAMERA_H
#define _CAMERA_H

#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

class Bus;  // declaração antecipada
struct GLFWwindow;

// Classe que encapsula a câmera Look-At em coordenadas esféricas e projeções
class Camera
{
public:
    Camera();

    // Parâmetros em coordenadas esféricas
    float theta;       // Ângulo horizontal no plano XZ em relação a Z
    float phi;         // Ângulo vertical em relação ao plano XZ
    float distance;    // Distância da câmera ao ponto focal (look-at)

    // Parâmetros de projeção
    bool  use_perspective;
    float screen_ratio;
    float nearplane;
    float farplane;
    float fov;
    enum CameraMode { Orbit, Bumper, Driver, Free };
    CameraMode mode;
    CameraMode previous_mode;
    glm::vec4 bumper_offset_local;

    // Câmera do motorista (interior): olhos no banco do motorista, no referencial do ônibus.
    // O mouse gira o olhar em relação ao ônibus (driver_yaw > 0 = esquerda, driver_pitch > 0 = cima).
    glm::vec4 driver_eye_local;
    float driver_yaw;
    float driver_pitch;
    float driver_yaw_limit;        // limite (rad) da rotação horizontal da cabeça
    float driver_pitch_limit_up;   // limite (rad) para olhar para cima
    float driver_pitch_limit_down; // limite (rad) para olhar para baixo
    // Zoom da câmera do motorista (scroll): campo de visão vertical próprio, em rad
    float driver_fov;
    float driver_fov_min;
    float driver_fov_max;

    // Campo de visão vertical efetivo do modo atual (driver_fov na Driver, fov nas demais)
    float GetActiveFov() const { return (mode == Driver) ? driver_fov : fov; }
    glm::vec4 free_position;

    // Movimento da câmera livre neste quadro (input::Action::Free*): cada eixo em -1..1
    struct FreeMove
    {
        float forward = 0.0f;   // + = para onde olha
        float right   = 0.0f;
        float up      = 0.0f;
        bool  slow    = false;  // movimento lento e preciso
    };

    // Estado do mouse para controle da órbita
    bool   left_button_pressed;
    double last_cursor_x;
    double last_cursor_y;
    bool   cursor_reset_pending;   // ignora o primeiro evento após capturar/liberar o cursor

    // Câmera Orbit controlada pelo mouse (sem clique) com retorno automático à traseira
    float mouse_sensitivity;       // radianos por pixel de movimento do mouse
    float orbit_idle_time;         // segundos desde o último movimento do mouse na Orbit
    float orbit_hold_duration;     // tempo máximo parado na posição deixada pelo jogador
    float orbit_return_ramp;       // duração da rampa de aceleração do retorno (suaviza o início)
    float orbit_return_rate;       // taxa (1/s) da aproximação exponencial à traseira
    float orbit_default_phi;       // inclinação vertical padrão atrás do ônibus
    bool  cursor_captured;         // estado atualmente aplicado à janela (GLFW_CURSOR_DISABLED)

    // Eventos de entrada
    void OnCursorPos(double xpos, double ypos);
    void OnMouseButton(int button, int action, int mods, double xpos, double ypos);
    void OnScroll(double xoffset, double yoffset);
    // Analógico direito do controle (gamepad.cpp): deslocamentos em rad, já multiplicados por Δt
    void ApplyLookInput(float dx, float dy);
    // Recentraliza o olhar (traseira do ônibus na Orbit, frente na Driver); R3 no controle
    void ResetLook(const Bus& bus);
    void SetScreenRatio(int width, int height);
    void ToggleCameraMode();
    void ToggleFreeCamera(const glm::vec4& focus_position);
    void UpdateFreeCamera(double deltaT, const FreeMove& move);
    void UpdateOrbitCamera(double deltaT, const Bus& bus);
    bool IsHudFixedCamera() const { return mode == Bumper || mode == Driver; }
    void ApplyCursorMode(GLFWwindow* window);

    // Métodos de cálculo de matrizes usando matrices.h
    glm::vec4 GetFreeViewDirection() const;
    void GetCameraBasis(const Bus& bus, glm::vec4& out_pos, glm::vec4& out_view_dir, glm::vec4& out_up) const;
    glm::mat4 ComputeViewMatrix(const Bus& bus) const;
    glm::mat4 ComputeProjectionMatrix() const;
};

// Instância global da câmera
extern Camera g_Camera;

#endif // _CAMERA_H
