#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_vertex.glsl - Vertex Shader principal da cena
//
// Executado uma vez por vértice na GPU. Responsável por:
//   - Transformar a posição do vértice do espaço do modelo para clip space
//     (gl_Position = projection * view * model * posição);
//   - Calcular e repassar ao rasterizador os atributos a serem interpolados
//     para o Fragment Shader: posição no mundo, posição no modelo, normal no
//     mundo (via inversa da transposta da matriz Model) e coordenadas de
//     textura vindas do arquivo .obj.
// ============================================================================

// Atributos de vértice recebidos como entrada ("in") pelo Vertex Shader.
// Veja a função BuildTrianglesAndAddToVirtualScene() em "main.cpp".
layout (location = 0) in vec4 model_coefficients;
layout (location = 1) in vec4 normal_coefficients;
layout (location = 2) in vec2 texture_coefficients;
layout (location = 3) in float terrain_zone;
layout (location = 4) in mat4 instance_model;

// Estado por objeto: model, use_instancing, material, ... (push constants no Vulkan)
#include "include/object_constants.glsl"

// view, projection, camera_position e clip_plane da passada atual
#include "include/camera_block.glsl"

// Atributos de vértice que serão gerados como saída ("out") pelo Vertex Shader.
// ** Estes serão interpolados pelo rasterizador! ** gerando, assim, valores
// para cada fragmento, os quais serão recebidos como entrada pelo Fragment
// Shader. Veja o arquivo "shader_fragment.glsl".
IO_LOCATION(0) out vec4 position_world;
IO_LOCATION(1) out vec4 position_model;
IO_LOCATION(2) out vec4 normal;
IO_LOCATION(3) out vec2 texcoords;
IO_LOCATION(4) out float v_terrain_zone;

void main()
{
    // A variável gl_Position define a posição final de cada vértice
    // OBRIGATORIAMENTE em "normalized device coordinates" (NDC), onde cada
    // coeficiente estará entre -1 e 1 após divisão por w.
    // Veja {+NDC2+}.
    //
    // O código em "main.cpp" define os vértices dos modelos em coordenadas
    // locais de cada modelo (array model_coefficients). Abaixo, utilizamos
    // operações de modelagem, definição da câmera, e projeção, para computar
    // as coordenadas finais em NDC (variável gl_Position). Após a execução
    // deste Vertex Shader, a placa de vídeo (GPU) fará a divisão por W. Veja
    // slides 41-67 e 69-86 do documento Aula_09_Projecoes.pdf.

    mat4 active_model = (use_instancing == 1) ? instance_model : model;

    gl_Position = projection * view * active_model * model_coefficients;

    // Como as variáveis acima  (tipo vec4) são vetores com 4 coeficientes,
    // também é possível acessar e modificar cada coeficiente de maneira
    // independente. Esses são indexados pelos nomes x, y, z, e w (nessa
    // ordem, isto é, 'x' é o primeiro coeficiente, 'y' é o segundo, ...):
    //
    //     gl_Position.x = model_coefficients.x;
    //     gl_Position.y = model_coefficients.y;
    //     gl_Position.z = model_coefficients.z;
    //     gl_Position.w = model_coefficients.w;
    //

    // Agora definimos outros atributos dos vértices que serão interpolados pelo
    // rasterizador para gerar atributos únicos para cada fragmento gerado.

    // Posição do vértice atual no sistema de coordenadas global (World).
    position_world = active_model * model_coefficients;

    // Plano de recorte opcional para a passada de reflexo planar da água
    gl_ClipDistance[0] = dot(position_world, clip_plane);

    // Posição do vértice atual no sistema de coordenadas local do modelo.
    position_model = model_coefficients;

    // Normal do vértice atual no sistema de coordenadas global (World) via matriz adjunta 3x3 (evita inverse(mat4) por vértice).
    mat3 m3 = mat3(active_model);
    vec3 c0 = cross(m3[1], m3[2]);
    vec3 c1 = cross(m3[2], m3[0]);
    vec3 c2 = cross(m3[0], m3[1]);
    float det_sign = (dot(m3[0], c0) < 0.0) ? -1.0 : 1.0;
    normal = vec4((mat3(c0, c1, c2) * normal_coefficients.xyz) * det_sign, 0.0);

    // Coordenadas de textura obtidas do arquivo OBJ (se existirem!)
    texcoords = texture_coefficients;
    v_terrain_zone = terrain_zone;
}

