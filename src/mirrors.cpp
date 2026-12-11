// ============================================================================
// mirrors.cpp - Retrovisores externos com câmera traseira fixa em FBO (opção B)
//
// Renderiza os retrovisores externos esquerdo (reflexion0.bmp) e direito
// (reflexion1.bmp) usando câmeras virtuais fixas no referencial do ônibus.
// Todas as matrizes de visão e projeção são construídas exclusivamente com
// as funções de "matrices.h".
// ============================================================================

#include "mirrors.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "bus_materials.h"
#include "matrices.h"
#include "scene.h"

RearViewMirrors g_Mirrors;

namespace
{
inline float ClampF(float v, float lo, float hi)
{
    return std::max(lo, std::min(hi, v));
}

inline glm::vec3 NormalizeVec3(const glm::vec3& v)
{
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-6f)
        return glm::vec3(0.0f, 0.0f, 1.0f);
    return glm::vec3(v.x / len, v.y / len, v.z / len);
}

inline glm::vec4 NormalizeVec4Dir(const glm::vec4& v)
{
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-6f)
        return glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
    return glm::vec4(v.x / len, v.y / len, v.z / len, 0.0f);
}
} // namespace

RearViewMirrors::RearViewMirrors()
    : m_InPass(false)
    , m_Enabled(true)
    , m_MaxFps(30.0f)
{
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        m_Mirrors[i].material_base = nullptr;
        m_Mirrors[i].bbox_min      = glm::vec3(0.0f);
        m_Mirrors[i].bbox_max      = glm::vec3(0.0f);
        m_Mirrors[i].cam_pos_local = glm::vec3(0.0f);
        m_Mirrors[i].cam_dir_local = glm::vec3(0.0f, 0.0f, 1.0f);
        m_Mirrors[i].fov_y         = 0.5f;
        m_Mirrors[i].aspect        = 0.5f;
        m_Mirrors[i].tex_w         = 256;
        m_Mirrors[i].tex_h         = 512;
        m_Mirrors[i].fbo           = 0;
        m_Mirrors[i].color_tex     = 0;
        m_Mirrors[i].depth_rb      = 0;
        m_Mirrors[i].valid            = false;
        m_Mirrors[i].has_content      = false;
        m_Mirrors[i].last_render_time = -1.0;
    }
}

void RearViewMirrors::Init(const ObjModel& bus_model, const glm::vec3& body_min, const glm::vec3& body_max)
{
    Destroy();

    m_Mirrors[0].material_base = "reflexion0.bmp";
    m_Mirrors[1].material_base = "reflexion1.bmp";

    const float big = std::numeric_limits<float>::max();
    bool found_verts[kMaxMirrors] = { false, false };
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        m_Mirrors[i].bbox_min = glm::vec3( big,  big,  big);
        m_Mirrors[i].bbox_max = glm::vec3(-big, -big, -big);
    }

    for (const tinyobj::shape_t& shape : bus_model.shapes)
    {
        size_t index_offset = 0;
        const size_t num_faces = shape.mesh.num_face_vertices.size();
        for (size_t f = 0; f < num_faces; ++f)
        {
            const int fv  = static_cast<int>(shape.mesh.num_face_vertices[f]);
            const int mid = (f < shape.mesh.material_ids.size()) ? shape.mesh.material_ids[f] : -1;

            int mirror_idx = -1;
            if (mid >= 0 && static_cast<size_t>(mid) < bus_model.materials.size())
            {
                const std::string base = BusMaterialBaseName(bus_model.materials[mid].name);
                for (int i = 0; i < kMaxMirrors; ++i)
                {
                    if (base == m_Mirrors[i].material_base)
                    {
                        mirror_idx = i;
                        break;
                    }
                }
            }

            if (mirror_idx >= 0)
            {
                Mirror& m = m_Mirrors[mirror_idx];
                for (int v = 0; v < fv; ++v)
                {
                    const tinyobj::index_t idx = shape.mesh.indices[index_offset + v];
                    if (idx.vertex_index >= 0)
                    {
                        const size_t base_v = static_cast<size_t>(3 * idx.vertex_index);
                        if (base_v + 2 < bus_model.attrib.vertices.size())
                        {
                            const glm::vec3 p(
                                bus_model.attrib.vertices[base_v + 0],
                                bus_model.attrib.vertices[base_v + 1],
                                bus_model.attrib.vertices[base_v + 2]
                            );
                            m.bbox_min = glm::min(m.bbox_min, p);
                            m.bbox_max = glm::max(m.bbox_max, p);
                            found_verts[mirror_idx] = true;
                        }
                    }
                }
            }

            index_offset += static_cast<size_t>(fv);
        }
    }

    const float kPi = 3.14159265358979323846f;
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        if (!found_verts[i])
        {
            fprintf(stderr, "AVISO: Retrovisor %d (%s) nao encontrado no modelo.\n", i, m_Mirrors[i].material_base);
            continue;
        }

        Mirror& m = m_Mirrors[i];
        printf(
            "Retrovisor %d: bbox (%.2f, %.2f, %.2f)-(%.2f, %.2f, %.2f)\n",
            i,
            m.bbox_min.x, m.bbox_min.y, m.bbox_min.z,
            m.bbox_max.x, m.bbox_max.y, m.bbox_max.z
        );

        const float ext_x = m.bbox_max.x - m.bbox_min.x;
        const float ext_y = m.bbox_max.y - m.bbox_min.y;
        const float ext_z = m.bbox_max.z - m.bbox_min.z;
        if (ext_z > ext_x || ext_z > ext_y)
        {
            fprintf(stderr, "AVISO: Retrovisor %d nao parece planar em XY (ext_z=%.3f).\n", i, ext_z);
        }

        const glm::vec3 center = (m.bbox_min + m.bbox_max) * 0.5f;
        const float cam_x = (i == 0)
            ? std::min(center.x, body_min.x - 0.10f)
            : std::max(center.x, body_max.x + 0.10f);
        m.cam_pos_local = glm::vec3(cam_x, center.y, m.bbox_max.z + 0.05f);

        m.cam_dir_local = (i == 0)
            ? NormalizeVec3(glm::vec3(-0.10f, -0.06f, 1.0f))
            : NormalizeVec3(glm::vec3( 0.13f, -0.06f, 1.0f));

        m.fov_y  = ((i == 0) ? 28.0f : 38.0f) * (kPi / 180.0f);
        m.aspect = ClampF(ext_x / std::max(1e-4f, ext_y), 0.3f, 2.0f);
        m.tex_w  = 256;
        m.tex_h  = std::max(128, std::min(640, static_cast<int>(std::lround(256.0f / m.aspect))));

        glGenTextures(1, &m.color_tex);
        glBindTexture(GL_TEXTURE_2D, m.color_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m.tex_w, m.tex_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenerateMipmap(GL_TEXTURE_2D);

        glGenRenderbuffers(1, &m.depth_rb);
        glBindRenderbuffer(GL_RENDERBUFFER, m.depth_rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, m.tex_w, m.tex_h);

        glGenFramebuffers(1, &m.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m.color_tex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m.depth_rb);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            fprintf(stderr, "ERRO: FBO do retrovisor %d incompleto.\n", i);
            glDeleteFramebuffers(1, &m.fbo);
            glDeleteRenderbuffers(1, &m.depth_rb);
            glDeleteTextures(1, &m.color_tex);
            m.fbo       = 0;
            m.depth_rb  = 0;
            m.color_tex = 0;
            m.valid     = false;
        }
        else
        {
            m.valid = true;
        }
        m.has_content = false;
    }

    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RearViewMirrors::Destroy()
{
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        Mirror& m = m_Mirrors[i];
        if (m.fbo != 0)
        {
            glDeleteFramebuffers(1, &m.fbo);
            m.fbo = 0;
        }
        if (m.depth_rb != 0)
        {
            glDeleteRenderbuffers(1, &m.depth_rb);
            m.depth_rb = 0;
        }
        if (m.color_tex != 0)
        {
            glDeleteTextures(1, &m.color_tex);
            m.color_tex = 0;
        }
        m.valid       = false;
        m.has_content = false;
    }
    m_InPass = false;
}

bool RearViewMirrors::IsReady() const
{
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        if (m_Mirrors[i].valid)
            return true;
    }
    return false;
}

bool RearViewMirrors::ShouldRender(
    int              i,
    const glm::mat4& bus_model_matrix,
    const glm::vec3& camera_pos,
    unsigned int     frame_index,
    double           now_time
) const
{
    if (!m_Enabled || i < 0 || i >= kMaxMirrors)
        return false;

    const Mirror& m = m_Mirrors[i];
    if (!m.valid)
        return false;

    const glm::vec3 center = (m.bbox_min + m.bbox_max) * 0.5f;
    const glm::vec4 center_w4 = bus_model_matrix * glm::vec4(center, 1.0f);
    const glm::vec4 normal_w4 = bus_model_matrix * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);

    const glm::vec3 to_cam(
        camera_pos.x - center_w4.x,
        camera_pos.y - center_w4.y,
        camera_pos.z - center_w4.z
    );
    const float dist2 = to_cam.x * to_cam.x + to_cam.y * to_cam.y + to_cam.z * to_cam.z;
    if (dist2 > 70.0f * 70.0f)
        return false;

    const float facing = normal_w4.x * to_cam.x + normal_w4.y * to_cam.y + normal_w4.z * to_cam.z;
    if (facing <= 0.0f)
        return false;

    if (!m.has_content)
        return true;

    if (((frame_index + static_cast<unsigned int>(i)) % 2u) != 0u)
        return false;

    if (m_MaxFps > 0.0f && m.last_render_time >= 0.0)
    {
        const double min_interval = 1.0 / static_cast<double>(m_MaxFps);
        if ((now_time - m.last_render_time) < min_interval)
            return false;
    }

    return true;
}

void RearViewMirrors::BeginPass(
    int              i,
    const glm::mat4& bus_model_matrix,
    glm::mat4&       out_view,
    glm::mat4&       out_projection,
    glm::vec3&       out_cam_pos,
    double           now_time
)
{
    Mirror& m = m_Mirrors[i];
    m.last_render_time = now_time;

    glm::vec4 pos_w = bus_model_matrix * glm::vec4(m.cam_pos_local, 1.0f);
    pos_w.w = 1.0f;
    out_cam_pos = glm::vec3(pos_w.x, pos_w.y, pos_w.z);

    glm::vec4 dir_w = bus_model_matrix * glm::vec4(m.cam_dir_local, 0.0f);
    dir_w.w = 0.0f;
    dir_w = NormalizeVec4Dir(dir_w);

    glm::vec4 up_w = bus_model_matrix * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
    up_w.w = 0.0f;
    up_w = NormalizeVec4Dir(up_w);

    out_view       = Matrix_Camera_View(pos_w, dir_w, up_w);
    out_projection = Matrix_Perspective(m.fov_y, m.aspect, -0.05f, -400.0f);

    glDisable(GL_MULTISAMPLE);
    glBindFramebuffer(GL_FRAMEBUFFER, m.fbo);
    glViewport(0, 0, m.tex_w, m.tex_h);
    m_InPass = true;
}

void RearViewMirrors::EndPass(int i)
{
    Mirror& m = m_Mirrors[i];
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glActiveTexture(GL_TEXTURE0 + kMaterialTextureUnit);
    glBindTexture(GL_TEXTURE_2D, m.color_tex);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);

    m.has_content = true;
    m_InPass = false;
}

bool RearViewMirrors::BindForMaterial(const std::string& material_name) const
{
    if (!m_Enabled || m_InPass)
        return false;

    const std::string base = BusMaterialBaseName(material_name);
    for (int i = 0; i < kMaxMirrors; ++i)
    {
        const Mirror& m = m_Mirrors[i];
        if (!m.valid || !m.has_content || !m.material_base)
            continue;
        if (base == m.material_base)
        {
            glActiveTexture(GL_TEXTURE0 + kMaterialTextureUnit);
            glBindTexture(GL_TEXTURE_2D, m.color_tex);
            glUniform3f(glGetUniformLocation(g_GpuProgramID, "mirror_uv_min"), m.bbox_min.x, m.bbox_min.y, m.bbox_min.z);
            glUniform3f(glGetUniformLocation(g_GpuProgramID, "mirror_uv_max"), m.bbox_max.x, m.bbox_max.y, m.bbox_max.z);
            return true;
        }
    }
    return false;
}
