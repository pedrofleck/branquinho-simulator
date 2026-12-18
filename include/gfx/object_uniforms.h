// ============================================================================
// gfx/object_uniforms.h - Estado por objeto do programa principal da cena
//
// Parâmetros que mudam a cada draw (matriz model, tipo do objeto, material,
// tint do editor, bounding box, UVs do retrovisor) do par
// shader_vertex.glsl / shader_fragment.glsl.
//
// Os módulos de jogo usam estes setters em vez de chamar glUniform direto.
// Cada valor vale para os draws seguintes até ser trocado (como um uniform).
//
// Backend OpenGL: cada setter é um glUniform imediato no programa principal,
// que precisa estar ativo (glUseProgram(g_GpuProgramID)). Setters de uniforms
// que o shader não usa (location -1) são ignorados.
// Backend Vulkan (futuro): os valores formam o bloco de push constants do draw
// (gfx::ObjectConstants abaixo = src/shaders/include/object_constants.glsl).
// ============================================================================

#ifndef _GFX_OBJECT_UNIFORMS_H
#define _GFX_OBJECT_UNIFORMS_H

#include <cstddef>
#include <cstdint>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "gfx/program.h"

namespace gfx
{

// Bloco de push constants do programa principal no Vulkan (layout std430):
// espelha byte a byte "ObjectConstants" de src/shaders/include/object_constants.glsl.
// Cada vec3 é seguido de um escalar que ocupa seu 4º componente. Os offsets
// também são conferidos contra o SPIR-V pelo tools/shader_compiler.cpp.
struct ObjectConstants
{
    glm::mat4     model;
    glm::vec4     bbox_min;
    glm::vec4     bbox_max;
    glm::vec3     material_Kd;
    float         material_metallic;
    glm::vec3     prop_tint;
    float         prop_alpha;
    glm::vec3     mirror_uv_min;
    float         material_roughness;
    glm::vec3     mirror_uv_max;
    float         material_clearcoat;
    float         material_clearcoat_gloss;
    std::int32_t  material_alpha_mode;
    std::int32_t  object_id;
    std::int32_t  use_instancing;
    std::int32_t  use_material_texture;
};
static_assert(offsetof(ObjectConstants, bbox_min) == 64 &&
              offsetof(ObjectConstants, material_Kd) == 96 &&
              offsetof(ObjectConstants, prop_tint) == 112 &&
              offsetof(ObjectConstants, mirror_uv_min) == 128 &&
              offsetof(ObjectConstants, mirror_uv_max) == 144 &&
              offsetof(ObjectConstants, material_clearcoat_gloss) == 160 &&
              offsetof(ObjectConstants, use_material_texture) == 176 &&
              sizeof(ObjectConstants) == 180, "layout std430 de ObjectConstants");

// Busca as locations no programa recém-linkado (chamar após cada (re)link).
void BindObjectUniformLocations(ProgramHandle program);

void SetModelMatrix(const glm::mat4& model);
void SetObjectId(int object_id);                 // Constantes PLANE, BUS, PROP, ... de shader_fragment.glsl
void SetInstancing(bool enabled);                // true = usa a matriz por instância (atributo 4) no lugar de model
void SetBoundingBox(const glm::vec3& bbox_min, const glm::vec3& bbox_max);

void SetMaterialTexture(bool enabled);           // true = amostra MaterialDiffuseTex (unidade 15)
void SetMaterialKd(const glm::vec3& kd);         // Albedo base linear
void SetMaterialMetallic(float metallic);
void SetMaterialRoughness(float roughness);
void SetMaterialClearcoat(float clearcoat);
void SetMaterialClearcoatGloss(float gloss);
void SetMaterialAlphaMode(int alpha_mode);       // 0 = ignora alfa, 1 = recorte, 2 = translúcido

void SetTint(const glm::vec3& tint);             // Multiplicador/destaque do editor (1,1,1 = neutro)
void SetAlpha(float alpha);                      // Opacidade (preview fantasma do editor)
void SetMirrorUvBounds(const glm::vec3& uv_min, const glm::vec3& uv_max);

} // namespace gfx

#endif // _GFX_OBJECT_UNIFORMS_H
