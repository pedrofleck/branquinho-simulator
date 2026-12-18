// ============================================================================
// gfx/vulkan/object_uniforms.cpp - Estado por objeto do programa principal (Vulkan)
//
// Os setters preenchem gfx::ObjectConstants na CPU; o bloco é enviado como
// push constants a cada draw do programa principal (pipeline.cpp).
// ============================================================================

#include "gfx/object_uniforms.h"

#include "context.h"

namespace gfx
{

namespace
{
ObjectConstants s_Object = {};
} // namespace

namespace vk
{
const ObjectConstants& CurrentObjectConstants()
{
    return s_Object;
}
} // namespace vk

void BindObjectUniformLocations(ProgramHandle)
{
    // No Vulkan os offsets são fixos (gfx::ObjectConstants, conferidos pelo shader_compiler)
}

void SetModelMatrix(const glm::mat4& model)       { s_Object.model = model; }
void SetObjectId(int object_id)                   { s_Object.object_id = object_id; }
void SetInstancing(bool enabled)                  { s_Object.use_instancing = enabled ? 1 : 0; }
void SetMaterialTexture(bool enabled)             { s_Object.use_material_texture = enabled ? 1 : 0; }
void SetMaterialKd(const glm::vec3& kd)           { s_Object.material_Kd = kd; }
void SetMaterialMetallic(float metallic)          { s_Object.material_metallic = metallic; }
void SetMaterialRoughness(float roughness)        { s_Object.material_roughness = roughness; }
void SetMaterialClearcoat(float clearcoat)        { s_Object.material_clearcoat = clearcoat; }
void SetMaterialClearcoatGloss(float gloss)       { s_Object.material_clearcoat_gloss = gloss; }
void SetMaterialAlphaMode(int alpha_mode)         { s_Object.material_alpha_mode = alpha_mode; }
void SetTint(const glm::vec3& tint)               { s_Object.prop_tint = tint; }
void SetAlpha(float alpha)                        { s_Object.prop_alpha = alpha; }

void SetBoundingBox(const glm::vec3& bbox_min, const glm::vec3& bbox_max)
{
    s_Object.bbox_min = glm::vec4(bbox_min, 1.0f);
    s_Object.bbox_max = glm::vec4(bbox_max, 1.0f);
}

void SetMirrorUvBounds(const glm::vec3& uv_min, const glm::vec3& uv_max)
{
    s_Object.mirror_uv_min = uv_min;
    s_Object.mirror_uv_max = uv_max;
}

} // namespace gfx
