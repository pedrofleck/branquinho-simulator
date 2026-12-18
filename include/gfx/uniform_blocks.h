// ============================================================================
// gfx/uniform_blocks.h - Blocos de uniforms (UBOs) compartilhados entre shaders
//
// Cada struct aqui espelha byte a byte um bloco "layout(std140) uniform" de
// src/shaders/include/. Regras std140 relevantes:
//   - vec3 é alinhado a 16 bytes, mas um float/int declarado logo depois ocupa
//     o 4º componente (por isso os escalares vêm intercalados com os vec3);
//   - elementos de arrays e structs são alinhados a 16 bytes.
// glm::vec3 tem 12 bytes sem padding, então a mesma ordem de campos reproduz o
// layout. Os static_assert garantem que C++ e GLSL não divirjam: ao alterar um
// bloco, altere os dois lados.
//
// Estes blocos são o ponto de partida dos descriptor sets do backend Vulkan
// (ROADMAP_VULKAN.md, Fase 1).
// ============================================================================

#ifndef _GFX_UNIFORM_BLOCKS_H
#define _GFX_UNIFORM_BLOCKS_H

#include <cstddef>
#include <cstdint>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace gfx
{

// Pontos de ligação (binding points) dos blocos. Em OpenGL 3.3 o shader não
// declara o binding: gfx::CreateProgramFromFiles liga cada bloco pelo nome. No
// Vulkan o mesmo número é o binding do set 0, escrito no shader como
// UNIFORM_BLOCK(n) (src/shaders/include/backend.glsl; o shader_compiler confere).
enum UniformBlockBinding : unsigned int
{
    kLightingBlockBinding = 0,
    kCameraBlockBinding   = 1,
    kSceneBlockBinding    = 2,
    kWaterBlockBinding    = 3,
    kSkyBlockBinding      = 4,
    kSmokeBlockBinding    = 5,
};

constexpr const char* kLightingBlockName = "LightingBlock";
constexpr const char* kCameraBlockName   = "CameraBlock";
constexpr const char* kSceneBlockName    = "SceneBlock";
constexpr const char* kWaterBlockName    = "WaterBlock";
constexpr const char* kSkyBlockName      = "SkyBlock";
constexpr const char* kSmokeBlockName    = "SmokeBlock";
constexpr int         kMaxPointLights    = 24; // = MAX_POINT_LIGHTS em lighting_block.glsl

// Espelha "struct PointLight" de src/shaders/include/lighting_block.glsl.
struct PointLightStd140
{
    glm::vec3 position;         // Posição no mundo
    float     intensity;
    glm::vec3 direction;        // Direção principal do feixe
    float     constant;         // Atenuação constante (kc)
    glm::vec3 color;            // Cor RGB [0..1]
    float     linear;           // Atenuação linear (kl)
    float     quadratic;        // Atenuação quadrática (kq)
    float     inner_cutoff_cos; // Cosseno do cone interno (iluminação plena)
    float     outer_cutoff_cos; // Cosseno do cone externo (sem luz fora dele)
    float     _pad0;
};

// Espelha "uniform LightingBlock" de src/shaders/include/lighting_block.glsl.
struct LightingBlock
{
    glm::vec4        sun_direction;      // Direção unitária para o Sol (w = 0)
    glm::vec3        sun_color;
    float            street_lamp_factor; // [0..1] intensidade dos postes
    glm::vec3        ambient_color;
    float            fog_density;        // 0 com a névoa desligada
    glm::vec3        fog_color;
    std::int32_t     num_point_lights;
    PointLightStd140 point_lights[kMaxPointLights];
};

static_assert(sizeof(PointLightStd140) == 64, "PointLight std140 deve ter 64 bytes");
static_assert(offsetof(PointLightStd140, direction) == 16 &&
              offsetof(PointLightStd140, color) == 32 &&
              offsetof(PointLightStd140, quadratic) == 48, "layout std140 de PointLight");
static_assert(offsetof(LightingBlock, sun_color) == 16 &&
              offsetof(LightingBlock, ambient_color) == 32 &&
              offsetof(LightingBlock, fog_color) == 48 &&
              offsetof(LightingBlock, num_point_lights) == 60 &&
              offsetof(LightingBlock, point_lights) == 64, "layout std140 de LightingBlock");
static_assert(sizeof(LightingBlock) == 64 + 64 * kMaxPointLights, "tamanho de LightingBlock difere do std140");

// Espelha "uniform CameraBlock" de src/shaders/include/camera_block.glsl.
// Uma câmera por passada (retrovisores, reflexo da água, cena principal).
struct CameraBlock
{
    glm::mat4 view;            // Mundo -> câmera
    glm::mat4 projection;      // Câmera -> clip space
    glm::vec4 camera_position; // Posição da câmera no mundo (w = 1)
    glm::vec4 clip_plane;      // Plano de recorte (gl_ClipDistance[0]); zero = sem recorte
};

static_assert(offsetof(CameraBlock, projection) == 64 &&
              offsetof(CameraBlock, camera_position) == 128 &&
              offsetof(CameraBlock, clip_plane) == 144 &&
              sizeof(CameraBlock) == 160, "layout std140 de CameraBlock");

// Espelha "uniform SceneBlock" de src/shaders/include/scene_block.glsl.
// Flags globais/da passada e parâmetros de fade das árvores. Os campos estão
// ordenados para dispensar padding (vec2 alinha em 8, vec3 em 16).
struct SceneBlock
{
    glm::vec2    tree_lod_fade;          // (início, fim) do crossfade árvore 3D -> impostor 2D (m)
    glm::vec2    tree_outer_fade;        // (início, fim) da dissolução na borda do raio de desenho (m)
    glm::vec3    tree_fade_center;       // Centro (XZ) da área de desenho das árvores
    std::int32_t has_satellite_texture;  // 1 = modo satélite (F10) ativo
    std::int32_t has_terrain_splatmaps;  // 1 = texturas multi-material do terreno carregadas
    std::int32_t has_terrain_pbr_maps;   // 1 = normal/ARM do terreno ativos nesta passada
    std::int32_t has_water_system;       // 1 = sistema dedicado de água ativo nesta passada
    std::int32_t sidewalk_style;         // 0 = concreto, 1 = pedra de basalto
};

static_assert(offsetof(SceneBlock, tree_outer_fade) == 8 &&
              offsetof(SceneBlock, tree_fade_center) == 16 &&
              offsetof(SceneBlock, has_satellite_texture) == 28 &&
              offsetof(SceneBlock, sidewalk_style) == 44 &&
              sizeof(SceneBlock) == 48, "layout std140 de SceneBlock");

constexpr int kMaxWaterRipples = 32; // = MAX_WATER_RIPPLES em water_block.glsl e Water::kMaxRipples
constexpr int kMaxWaterWakes   = 64; // = MAX_WATER_WAKES em water_block.glsl e Water::kMaxWakePoints

// Espelha "uniform WaterBlock" de src/shaders/include/water_block.glsl.
// Estado da superfície da água (water.cpp) lido pelos shaders de vértice e de
// fragmento da água. Os nomes u_* são os dos antigos uniforms avulsos.
struct WaterBlock
{
    float        u_Time;
    float        u_WaterPlaneY;
    float        u_NearPlane;            // Distâncias positivas da câmera principal
    float        u_FarPlane;
    std::int32_t u_HasPlanarReflection;
    std::int32_t u_HasRefraction;
    std::int32_t u_IsPerspective;
    float        u_WaveAmplitude;
    glm::vec3    u_ShallowColor;
    float        u_FakeDepthSlope;
    glm::vec3    u_DeepColor;
    float        u_FakeDepthMax;
    glm::vec3    u_Extinction;
    float        u_SoftEdgeDepth;
    glm::vec3    u_FoamColor;
    float        u_FoamDepth;
    glm::vec2    u_FlowSpeed1;
    glm::vec2    u_FlowSpeed2;
    float        u_NormalStrength;
    float        u_RefractionDistortion;
    float        u_ReflectionDistortion;
    float        u_FlowTiling1;
    float        u_FlowTiling2;
    float        u_FresnelF0;
    float        u_FresnelPower;
    float        u_FresnelStrength;
    float        u_ReflectionDarken;
    float        u_SpecularShininess;
    float        u_SpecularIntensity;
    float        u_CausticIntensity;
    float        u_CausticScale;
    float        u_CausticSpeed;
    float        u_CausticDepthFalloff;
    float        u_FoamIntensity;
    float        u_FoamScale;
    float        u_WaveFrequency;
    float        u_WaveSpeed;
    float        _pad0;
    glm::vec4    u_Ripples[kMaxWaterRipples];  // (x, z, instante inicial, força)
    glm::vec4    u_WakePoints[kMaxWaterWakes]; // esteira dos patos: (x, z, instante inicial, força)
};

static_assert(offsetof(WaterBlock, u_HasPlanarReflection) == 16 &&
              offsetof(WaterBlock, u_ShallowColor) == 32 &&
              offsetof(WaterBlock, u_FoamColor) == 80 &&
              offsetof(WaterBlock, u_FlowSpeed1) == 96 &&
              offsetof(WaterBlock, u_NormalStrength) == 112 &&
              offsetof(WaterBlock, u_Ripples) == 192 &&
              offsetof(WaterBlock, u_WakePoints) == 192 + 16 * kMaxWaterRipples &&
              sizeof(WaterBlock) == 192 + 16 * (kMaxWaterRipples + kMaxWaterWakes), "layout std140 de WaterBlock");

// Espelha "uniform SkyBlock" de src/shaders/include/sky_block.glsl.
// O céu tem câmera própria (view sem translação e, com a câmera ortográfica,
// uma perspectiva de fallback), por isso não usa o CameraBlock.
struct SkyBlock
{
    glm::mat4    u_view_rot;        // View da passada sem a translação
    glm::mat4    u_projection;
    glm::vec4    u_star_rot[3];     // mat3 em std140: 3 colunas de vec4 (w sem uso)
    glm::vec4    u_weights;         // (dia, pôr do sol, crepúsculo, noite)
    glm::vec3    u_exposures;       // (dia, pôr do sol, crepúsculo)
    float        u_world_sun_yaw;   // atan(sun_dir.z, sun_dir.x)
    glm::vec3    u_layer_yaw;       // Azimute da região mais brilhante de cada HDRI
    float        u_star_visibility; // [0..1]
    glm::vec3    u_sun_dir;         // Direção normalizada do Sol
    float        u_time;            // Segundos (cintilação e nuvens noturnas)
    glm::vec3    u_fog_color;       // sRGB
    std::int32_t u_fog_enabled;
};

static_assert(offsetof(SkyBlock, u_star_rot) == 128 &&
              offsetof(SkyBlock, u_weights) == 176 &&
              offsetof(SkyBlock, u_world_sun_yaw) == 204 &&
              offsetof(SkyBlock, u_fog_enabled) == 252 &&
              sizeof(SkyBlock) == 256, "layout std140 de SkyBlock");

// Espelha "uniform SmokeBlock" de src/shaders/include/smoke_block.glsl.
// Caixa da carroceria do ônibus para o soft-fade da fumaça contra o interior.
struct SmokeBlock
{
    glm::mat4 bus_inv_model;  // Mundo -> espaço do modelo do ônibus
    glm::vec3 bus_cabin_min;  // AABB da carroceria no espaço do modelo
    float     _pad0;
    glm::vec3 bus_cabin_max;
    float     _pad1;
};

static_assert(offsetof(SmokeBlock, bus_cabin_min) == 64 &&
              offsetof(SmokeBlock, bus_cabin_max) == 80 &&
              sizeof(SmokeBlock) == 96, "layout std140 de SmokeBlock");

} // namespace gfx

#endif // _GFX_UNIFORM_BLOCKS_H
