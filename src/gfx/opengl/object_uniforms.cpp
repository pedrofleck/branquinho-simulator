// ============================================================================
// gfx/opengl/object_uniforms.cpp - Estado por objeto do programa principal (OpenGL)
// ============================================================================

#include "gfx/object_uniforms.h"

#include <glad/glad.h>
#include <glm/gtc/type_ptr.hpp>

namespace gfx
{

namespace
{
struct ObjectUniformLocations
{
    GLint model                    = -1;
    GLint object_id                = -1;
    GLint use_instancing           = -1;
    GLint bbox_min                 = -1;
    GLint bbox_max                 = -1;
    GLint use_material_texture     = -1;
    GLint material_kd              = -1;
    GLint material_metallic        = -1;
    GLint material_roughness       = -1;
    GLint material_clearcoat       = -1;
    GLint material_clearcoat_gloss = -1;
    GLint material_alpha_mode      = -1;
    GLint prop_tint                = -1;
    GLint prop_alpha               = -1;
    GLint mirror_uv_min            = -1;
    GLint mirror_uv_max            = -1;
};

ObjectUniformLocations s_Loc;
} // namespace

void BindObjectUniformLocations(ProgramHandle program_handle)
{
    const GLuint program = GetNativeProgram(program_handle);
    s_Loc.model                    = glGetUniformLocation(program, "model");
    s_Loc.object_id                = glGetUniformLocation(program, "object_id");
    s_Loc.use_instancing           = glGetUniformLocation(program, "use_instancing");
    s_Loc.bbox_min                 = glGetUniformLocation(program, "bbox_min");
    s_Loc.bbox_max                 = glGetUniformLocation(program, "bbox_max");
    s_Loc.use_material_texture     = glGetUniformLocation(program, "use_material_texture");
    s_Loc.material_kd              = glGetUniformLocation(program, "material_Kd");
    s_Loc.material_metallic        = glGetUniformLocation(program, "material_metallic");
    s_Loc.material_roughness       = glGetUniformLocation(program, "material_roughness");
    s_Loc.material_clearcoat       = glGetUniformLocation(program, "material_clearcoat");
    s_Loc.material_clearcoat_gloss = glGetUniformLocation(program, "material_clearcoat_gloss");
    s_Loc.material_alpha_mode      = glGetUniformLocation(program, "material_alpha_mode");
    s_Loc.prop_tint                = glGetUniformLocation(program, "prop_tint");
    s_Loc.prop_alpha               = glGetUniformLocation(program, "prop_alpha");
    s_Loc.mirror_uv_min            = glGetUniformLocation(program, "mirror_uv_min");
    s_Loc.mirror_uv_max            = glGetUniformLocation(program, "mirror_uv_max");
}

void SetModelMatrix(const glm::mat4& model)
{
    if (s_Loc.model >= 0) glUniformMatrix4fv(s_Loc.model, 1, GL_FALSE, glm::value_ptr(model));
}

void SetObjectId(int object_id)
{
    if (s_Loc.object_id >= 0) glUniform1i(s_Loc.object_id, object_id);
}

void SetInstancing(bool enabled)
{
    if (s_Loc.use_instancing >= 0) glUniform1i(s_Loc.use_instancing, enabled ? 1 : 0);
}

void SetBoundingBox(const glm::vec3& bbox_min, const glm::vec3& bbox_max)
{
    if (s_Loc.bbox_min >= 0) glUniform4f(s_Loc.bbox_min, bbox_min.x, bbox_min.y, bbox_min.z, 1.0f);
    if (s_Loc.bbox_max >= 0) glUniform4f(s_Loc.bbox_max, bbox_max.x, bbox_max.y, bbox_max.z, 1.0f);
}

void SetMaterialTexture(bool enabled)
{
    if (s_Loc.use_material_texture >= 0) glUniform1i(s_Loc.use_material_texture, enabled ? 1 : 0);
}

void SetMaterialKd(const glm::vec3& kd)
{
    if (s_Loc.material_kd >= 0) glUniform3f(s_Loc.material_kd, kd.x, kd.y, kd.z);
}

void SetMaterialMetallic(float metallic)
{
    if (s_Loc.material_metallic >= 0) glUniform1f(s_Loc.material_metallic, metallic);
}

void SetMaterialRoughness(float roughness)
{
    if (s_Loc.material_roughness >= 0) glUniform1f(s_Loc.material_roughness, roughness);
}

void SetMaterialClearcoat(float clearcoat)
{
    if (s_Loc.material_clearcoat >= 0) glUniform1f(s_Loc.material_clearcoat, clearcoat);
}

void SetMaterialClearcoatGloss(float gloss)
{
    if (s_Loc.material_clearcoat_gloss >= 0) glUniform1f(s_Loc.material_clearcoat_gloss, gloss);
}

void SetMaterialAlphaMode(int alpha_mode)
{
    if (s_Loc.material_alpha_mode >= 0) glUniform1i(s_Loc.material_alpha_mode, alpha_mode);
}

void SetTint(const glm::vec3& tint)
{
    if (s_Loc.prop_tint >= 0) glUniform3f(s_Loc.prop_tint, tint.x, tint.y, tint.z);
}

void SetAlpha(float alpha)
{
    if (s_Loc.prop_alpha >= 0) glUniform1f(s_Loc.prop_alpha, alpha);
}

void SetMirrorUvBounds(const glm::vec3& uv_min, const glm::vec3& uv_max)
{
    if (s_Loc.mirror_uv_min >= 0) glUniform3f(s_Loc.mirror_uv_min, uv_min.x, uv_min.y, uv_min.z);
    if (s_Loc.mirror_uv_max >= 0) glUniform3f(s_Loc.mirror_uv_max, uv_max.x, uv_max.y, uv_max.z);
}

} // namespace gfx
