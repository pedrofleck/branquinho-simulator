// ============================================================================
// camera.cpp - Câmera orbital (look-at) e projeção
//
// Responsável por:
//   - Manter o estado da câmera em coordenadas esféricas (theta, phi,
//     distance) em torno de um ponto de interesse (look-at), tipicamente o
//     ônibus;
//   - Tratar a entrada do mouse que controla a câmera (na Orbit, o simples
//     movimento do mouse — cursor oculto e capturado — altera theta/phi; na
//     câmera livre, arrastar com o botão esquerdo; scroll altera a distância);
//   - Na Orbit, após no máximo 3 s sem movimento do mouse, retornar
//     suavemente para a traseira do ônibus e acompanhar sua rotação;
//   - Câmera do motorista (Driver): olhos no banco do motorista, presos ao
//     referencial do ônibus; o mouse (cursor capturado) gira o olhar;
//   - Calcular a matriz View via Matrix_Camera_View() e a matriz Projection
//     (perspectiva ou ortográfica) via Matrix_Perspective()/Matrix_Orthographic(),
//     considerando a razão de aspecto da janela e os planos near/far.
//
// Todas as matrizes são construídas exclusivamente com as funções de
// "matrices.h" (proibido usar glm::lookAt, glm::perspective, etc.).
// ============================================================================

#include "camera.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <algorithm>
#include <GLFW/glfw3.h>

#include "bus.h"
#include "matrices.h"

// Instância global
Camera g_Camera;

Camera::Camera(){
    theta = 0.0f;
    phi = 0.30f;
    distance = 12.0f;
    use_perspective = true;
    screen_ratio = 1.0f;
    nearplane = -0.1f;
    farplane = -3500.0f;
    fov = 3.141592f / 3.0f;
    left_button_pressed = false;
    last_cursor_x = 0.0;
    last_cursor_y = 0.0;
    cursor_reset_pending = true;
    mouse_sensitivity   = 0.002f;
    orbit_hold_duration = 2.0f;
    orbit_return_ramp   = 0.8f;
    orbit_return_rate   = 3.0f;
    orbit_default_phi   = phi;
    // Começa "ocioso" para já iniciar atrás do ônibus acompanhando sua rotação
    orbit_idle_time     = orbit_hold_duration + orbit_return_ramp;
    cursor_captured     = false;
    mode = Orbit;
    previous_mode = Orbit;
    bumper_offset_local = glm::vec4(0.0f, 1.6f, -8.5f, 1.0f); // logo à frente do para-choque (z = -8.45)
    // Banco do motorista (interno_Bancomotora): x em [-1.02, -0.45], z em [-7.32, -6.68]
    // (já com a origem no eixo traseiro); volante em z ~ -7.46, topo a y ~ 2.06.
    driver_eye_local        = glm::vec4(-0.73f, 2.32f, -6.88f, 1.0f);
    driver_yaw              = 0.0f;
    driver_pitch            = -0.12f;
    driver_yaw_limit        = 2.6f;   // ~150 graus para cada lado
    driver_pitch_limit_up   = 1.2f;
    driver_pitch_limit_down = 1.3f;
    driver_fov              = fov;                  // 60 graus, como as outras câmeras
    driver_fov_min          = 15.0f * 3.141592f / 180.0f;
    driver_fov_max          = 80.0f * 3.141592f / 180.0f;
    free_position = glm::vec4(0.0f, 5.0f, 8.0f, 1.0f);
    keyW = false;
    keyA = false;
    keyS = false;
    keyD = false;
    keySpace = false;
    keyX = false;
    keyShift = false;
}

// Reduz um ângulo ao intervalo [-pi, pi]
static float WrapAngle(float a)
{
    const float kPi = 3.14159265f;
    const float kTwoPi = 2.0f * kPi;
    a = std::fmod(a + kPi, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - kPi;
}

void Camera::OnCursorPos(double xpos, double ypos)
{
    // Só executa se câmera estiver em Orbit, Driver ou Free
    if (mode == Bumper) return;

    // Driver: cursor oculto/capturado; o movimento do mouse gira a cabeça do motorista
    if (mode == Driver)
    {
        if (cursor_reset_pending)
        {
            last_cursor_x = xpos;
            last_cursor_y = ypos;
            cursor_reset_pending = false;
            return;
        }

        float dx = (float)(xpos - last_cursor_x);
        float dy = (float)(ypos - last_cursor_y);
        last_cursor_x = xpos;
        last_cursor_y = ypos;

        // Com zoom, a sensibilidade diminui na mesma proporção do campo de visão
        const float zoom_sensitivity = mouse_sensitivity * (driver_fov / fov);
        driver_yaw   -= zoom_sensitivity * dx;
        driver_pitch -= zoom_sensitivity * dy;
        driver_yaw   = std::max(-driver_yaw_limit, std::min(driver_yaw, driver_yaw_limit));
        driver_pitch = std::max(-driver_pitch_limit_down, std::min(driver_pitch, driver_pitch_limit_up));
        return;
    }

    // Orbit: o cursor fica oculto/capturado e qualquer movimento gira a câmera
    if (mode == Orbit)
    {
        // Após capturar o cursor, a GLFW reposiciona-o; descarta esse salto
        if (cursor_reset_pending)
        {
            last_cursor_x = xpos;
            last_cursor_y = ypos;
            cursor_reset_pending = false;
            return;
        }

        float dx = (float)(xpos - last_cursor_x);
        float dy = (float)(ypos - last_cursor_y);
        last_cursor_x = xpos;
        last_cursor_y = ypos;

        if (dx == 0.0f && dy == 0.0f) return;

        theta = WrapAngle(theta - mouse_sensitivity * dx);
        phi  += mouse_sensitivity * dy;

        const float phimax = 3.141592f / 2.0f - 0.05f;
        const float phimin = 0.02f;
        if (phi > phimax) phi = phimax;
        if (phi < phimin) phi = phimin;

        // Jogador moveu a câmera: reinicia a contagem de espera
        orbit_idle_time = 0.0f;
        return;
    }

    // Free: cursor visível; gira a câmera apenas arrastando com o botão esquerdo
    if (left_button_pressed)
    {
        float dx = (float)(xpos - last_cursor_x);
        float dy = (float)(ypos - last_cursor_y);

        theta -= 0.01f * dx;
        phi   += 0.01f * dy;

        // Na câmera livre é possível olhar livremente para cima e para baixo
        const float phimax = 3.141592f / 2.0f - 0.05f;
        const float phimin = -phimax;
        if (phi > phimax) phi = phimax;
        if (phi < phimin) phi = phimin;

        last_cursor_x = xpos;
        last_cursor_y = ypos;
    }
}

// Analógico direito do controle (gamepad.cpp): deslocamentos já multiplicados por Δt, em rad.
// Mesmo sentido do mouse: dx > 0 olha para a direita, dy > 0 olha para baixo.
void Camera::ApplyLookInput(float dx, float dy)
{
    if (mode == Bumper) return;

    if (mode == Driver)
    {
        const float zoom_factor = driver_fov / fov;
        driver_yaw   -= dx * zoom_factor;
        driver_pitch -= dy * zoom_factor;
        driver_yaw   = std::max(-driver_yaw_limit, std::min(driver_yaw, driver_yaw_limit));
        driver_pitch = std::max(-driver_pitch_limit_down, std::min(driver_pitch, driver_pitch_limit_up));
        return;
    }

    const float phimax = 3.141592f / 2.0f - 0.05f;
    const float phimin = (mode == Orbit) ? 0.02f : -phimax;
    theta = WrapAngle(theta - dx);
    phi   = std::max(phimin, std::min(phi + dy, phimax));

    if (mode == Orbit)
        orbit_idle_time = 0.0f;
}

// Volta o olhar à posição padrão: atrás do ônibus na Orbit, para a frente na Driver
void Camera::ResetLook(const Bus& bus)
{
    if (mode == Orbit)
    {
        theta = bus.yaw;
        phi   = orbit_default_phi;
        orbit_idle_time = orbit_hold_duration; // deixa o retorno automático seguir a partir daqui
    }
    else if (mode == Driver)
    {
        driver_yaw   = 0.0f;
        driver_pitch = -0.12f; // mesmo valor inicial do construtor
    }
}

void Camera::OnMouseButton(int button, int action, int mods, double xpos, double ypos)
{
    if (button == GLFW_MOUSE_BUTTON_LEFT)
    {
        if (action == GLFW_PRESS)
        {
            last_cursor_x = xpos;
            last_cursor_y = ypos;
            left_button_pressed = true;
        }
        else if (action == GLFW_RELEASE)
        {
            left_button_pressed = false;
        }
    }
}

void Camera::OnScroll(double xoffset, double yoffset)
{
    // Driver: a câmera fica presa ao banco, então o zoom estreita/alarga o campo de
    // visão. Passo multiplicativo (~10% por clique) para ficar uniforme em toda a faixa.
    if (mode == Driver)
    {
        driver_fov *= std::exp(-0.1f * (float)yoffset);
        driver_fov  = std::max(driver_fov_min, std::min(driver_fov, driver_fov_max));
        return;
    }

    // Só executa se câmera estiver em Orbit
    if (mode != Orbit) return;

    distance -= 0.4f * (float)yoffset;

    const float kMinOrbitDistance = 0.25f;
    if (distance < kMinOrbitDistance)
        distance = kMinOrbitDistance;
}

// Trecho da câmera livre
void Camera::OnKey(int key, int action)
{
    bool isPressed = (action == GLFW_PRESS || action == GLFW_REPEAT);

    if (key == GLFW_KEY_W)           keyW = isPressed;
    else if (key == GLFW_KEY_S)      keyS = isPressed;
    else if (key == GLFW_KEY_A)      keyA = isPressed;
    else if (key == GLFW_KEY_D)      keyD = isPressed;
    else if (key == GLFW_KEY_SPACE)  keySpace = isPressed;
    else if (key == GLFW_KEY_X)      keyX = isPressed;
    else if (key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT)
        keyShift = isPressed;
}

glm::vec4 Camera::GetFreeViewDirection() const
{
    return glm::vec4(
        -std::cos(phi) * std::sin(theta),
        -std::sin(phi),
        -std::cos(phi) * std::cos(theta),
         0.0f
    );
}

void Camera::UpdateFreeCamera(double deltaT)
{
    if (mode != Free) return;

    float speed = (keyShift ? 18.0f : 120.0f) * (float)deltaT;

    glm::vec4 view_dir  = GetFreeViewDirection();
    glm::vec4 up_vec    = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
    glm::vec4 right_dir = crossproduct(view_dir, up_vec);
    float rlen = norm(right_dir);
    if (rlen > 1e-6f)
        right_dir = right_dir / rlen;

    if (keyW)     free_position += view_dir  * speed;
    if (keyS)     free_position -= view_dir  * speed;
    if (keyD)     free_position += right_dir * speed;
    if (keyA)     free_position -= right_dir * speed;
    if (keySpace) free_position += up_vec    * speed;
    if (keyX)     free_position -= up_vec    * speed;
    free_position.w = 1.0f;
}

// Retorno automático da câmera Orbit para a traseira do ônibus.
// Toda a atualização é baseada em Delta t (sem passos fixos por quadro).
void Camera::UpdateOrbitCamera(double deltaT, const Bus& bus)
{
    if (mode != Orbit) return;

    // Se o ônibus estiver parado, não retorna automaticamente após mexer o mouse
    if (std::fabs(bus.speed) < 0.5f)
        return;

    const float dt = (float)deltaT;
    orbit_idle_time += dt;

    // Ainda dentro do tempo de espera: mantém a posição deixada pelo jogador
    if (orbit_idle_time <= orbit_hold_duration) return;

    // Rampa suave (smoothstep) para a velocidade de retorno não começar bruscamente
    float t = (orbit_idle_time - orbit_hold_duration) / orbit_return_ramp;
    if (t > 1.0f) t = 1.0f;
    const float ramp = t * t * (3.0f - 2.0f * t);

    // Aproximação exponencial independente da taxa de quadros: 1 - e^(-k*dt)
    const float alpha = ramp * (1.0f - std::exp(-orbit_return_rate * dt));

    // Traseira do ônibus: forward = Rotate_Y(yaw) * (0,0,-1) = (-sin yaw, 0, -cos yaw);
    // o offset da câmera (sin theta, cos theta) aponta para trás quando theta = yaw.
    const float theta_target = bus.yaw;
    theta = WrapAngle(theta + alpha * WrapAngle(theta_target - theta));
    phi  += alpha * (orbit_default_phi - phi);
}

// Captura e oculta o cursor nas câmeras Orbit, Bumper e Driver (a câmera Livre usa cursor normal)
void Camera::ApplyCursorMode(GLFWwindow* window)
{
    const bool want_captured = (mode == Orbit || mode == Bumper || mode == Driver);
    if (want_captured == cursor_captured) return;

    glfwSetInputMode(window, GLFW_CURSOR, want_captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (want_captured && glfwRawMouseMotionSupported())
        glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);

    cursor_captured = want_captured;
    cursor_reset_pending = true;
    left_button_pressed = false;
}

void Camera::SetScreenRatio(int width, int height)
{
    screen_ratio = (float)width / (float)height;
}

void Camera::GetCameraBasis(const Bus& bus, glm::vec4& out_pos, glm::vec4& out_view_dir, glm::vec4& out_up) const
{
    if (mode == Orbit)
    {
        const float cp = std::cos(phi);
        const float sp = std::sin(phi);
        const float ct = std::cos(theta);
        const float st = std::sin(theta);

        float r = distance;
        out_up = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
        glm::vec4 camera_lookat_l = bus.GetCenterGlobal();
        out_pos = camera_lookat_l + glm::vec4(r * cp * st, r * sp, r * cp * ct, 0.0f);
        out_pos.w = 1.0f;
        out_view_dir = glm::vec4(-cp * st, -sp, -cp * ct, 0.0f);
    }
    else if (mode == Bumper)
    {
        const glm::mat4 bus_orientation = Matrix_Rotate_Y(bus.yaw)
                                        * Matrix_Rotate_X(bus.pitch)
                                        * Matrix_Rotate_Z(bus.roll);

        out_pos      = bus.GetModelMatrix() * bumper_offset_local;
        out_view_dir = bus_orientation * bus.forward_local;
        out_up       = bus_orientation * bus.up_local;
    }
    else if (mode == Driver)
    {
        // Olhos presos ao ônibus (acompanham yaw, pitch, roll e suspensão).
        // Direção local = Rotate_Y(driver_yaw) * Rotate_X(driver_pitch) * forward_local;
        // com forward_local = (0,0,-1), pitch > 0 olha para cima e yaw > 0 para a esquerda.
        const glm::mat4 bus_orientation = Matrix_Rotate_Y(bus.yaw)
                                        * Matrix_Rotate_X(bus.pitch)
                                        * Matrix_Rotate_Z(bus.roll);
        const glm::mat4 head = Matrix_Rotate_Y(driver_yaw) * Matrix_Rotate_X(driver_pitch);

        out_pos      = bus.GetModelMatrix() * driver_eye_local;
        out_view_dir = bus_orientation * head * bus.forward_local;
        out_up       = bus_orientation * bus.up_local;
    }
    else
    {
        out_up       = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
        out_pos      = free_position;
        out_view_dir = GetFreeViewDirection();
    }
}

glm::mat4 Camera::ComputeViewMatrix(const Bus& bus) const
{
    glm::vec4 camera_position_c;
    glm::vec4 camera_view_vector;
    glm::vec4 camera_up_vector;
    GetCameraBasis(bus, camera_position_c, camera_view_vector, camera_up_vector);

    return Matrix_Camera_View(camera_position_c, camera_view_vector, camera_up_vector);
}

void Camera::ToggleCameraMode(){
    keyW = keyA = keyS = keyD = false;
    keySpace = keyX = keyShift = false;

    // Ciclo: Orbit -> Bumper -> Driver -> Orbit
    if (mode == Orbit) mode = Bumper;
    else if (mode == Bumper)
    {
        mode = Driver;
        // Entra olhando para a frente, levemente para baixo (painel e pista)
        driver_yaw   = 0.0f;
        driver_pitch = -0.12f;
        // Na Bumper o mouse é ignorado; descarta o primeiro evento para evitar salto
        cursor_reset_pending = true;
    }
    else // nova condicional para a orbital
    {
        mode = Orbit;
        if (phi < 0.02f) phi = 0.02f;
        // Volta acompanhando a traseira do ônibus (sem esperar os 2 s)
        orbit_idle_time = orbit_hold_duration;
        // O cursor continua capturado vindo da Driver; descarta o primeiro
        // evento para evitar um salto da câmera
        cursor_reset_pending = true;
    }

    static const char* kNames[] = { "Orbit", "Bumper", "Driver", "Livre" };
    printf("Camera: %s\n", kNames[mode]);
}

// Trecho da câmera livre
void Camera::ToggleFreeCamera(const glm::vec4& focus_position){
    keyW = keyA = keyS = keyD = false;
    keySpace = keyX = keyShift = false;

    if (mode != Free)
    {
        previous_mode = mode;
        mode = Free;
        free_position = focus_position + glm::vec4(0.0f, 5.0f, 8.0f, 0.0f);
        free_position.w = 1.0f;
        printf("Camera: Livre (F11 para sair, WASD para mover, mouse para olhar)\n");
    }
    else
    {
        mode = previous_mode;
        if (mode == Orbit && phi < 0.02f) phi = 0.02f;
        if (mode == Orbit) orbit_idle_time = orbit_hold_duration;
        printf("Camera: %s\n", (mode == Orbit) ? "Orbit" : (mode == Driver) ? "Driver" : "Bumper");
    }
}

glm::mat4 Camera::ComputeProjectionMatrix() const
{
    if (use_perspective)
    {
        return Matrix_Perspective(GetActiveFov(), screen_ratio, nearplane, farplane);
    }
    else
    {
        float t = 1.5f * distance / 2.5f;
        float b = -t;
        float r = t * screen_ratio;
        float l = -r;
        return Matrix_Orthographic(l, r, b, t, nearplane, farplane);
    }
}
