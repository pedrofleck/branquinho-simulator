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
// Backend Vulkan (futuro): os valores formam o bloco de push constants do draw.
// ============================================================================

#ifndef _GFX_OBJECT_UNIFORMS_H
#define _GFX_OBJECT_UNIFORMS_H

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "gfx/program.h"

namespace gfx
{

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
