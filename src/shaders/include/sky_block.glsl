// ============================================================================
// sky_block.glsl - Estado do skybox HDR dinâmico (câmera do céu, pesos, estrelas)
//
// Incluído pelos shaders de vértice e de fragmento do skybox. Preenchido a cada
// Skybox::Draw() (skybox.cpp) e espelhado em C++ por gfx::SkyBlock
// (include/gfx/uniform_blocks.h): ao mudar algo aqui, mude lá também.
// ============================================================================

layout(std140, set = 0, binding = 4) uniform SkyBlock
{
    mat4  u_view_rot;        // View da passada sem a translação
    mat4  u_projection;      // Projeção do céu (perspectiva de fallback com câmera ortográfica)
    mat3  u_star_rot;        // rotação sideral + inclinação da latitude
    vec4  u_weights;         // (day, sunset, dusk, night)
    vec3  u_exposures;       // (day, sunset, dusk)
    float u_world_sun_yaw;   // atan(sun_dir.z, sun_dir.x)
    vec3  u_layer_yaw;       // azimute da região mais brilhante em cada HDRI
    float u_star_visibility; // [0..1]
    vec3  u_sun_dir;         // direção normalizada do Sol
    float u_time;            // tempo em segundos (cintilação e nuvens noturnas)
    vec3  u_fog_color;       // sRGB (mesmo espaço de glClearColor / fog_color)
    int   u_fog_enabled;
};
