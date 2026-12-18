// ============================================================================
// gfx/uniform_buffer.cpp - Buffers de uniforms (UBOs) da GPU (backend OpenGL)
// ============================================================================

#include "gfx/uniform_buffer.h"

#include <cstring>
#include <glad/glad.h>

#include "gfx/uniform_blocks.h"

namespace gfx
{

void UniformBuffer::Upload(const void* data, std::size_t size, unsigned int binding)
{
    if (m_Buffer == 0)
        glGenBuffers(1, &m_Buffer);

    glBindBuffer(GL_UNIFORM_BUFFER, m_Buffer);
    glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(size), data, GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, m_Buffer);
}

void UniformBuffer::Destroy()
{
    if (m_Buffer != 0)
    {
        glDeleteBuffers(1, &m_Buffer);
        m_Buffer = 0;
    }
}

static UniformBuffer s_CameraBuffer;

void UploadCameraBlock(const glm::mat4& view,
                       const glm::mat4& projection,
                       const glm::vec3& camera_position,
                       const glm::vec4& clip_plane)
{
    CameraBlock block;
    block.view            = view;
    block.projection      = projection;
    block.camera_position = glm::vec4(camera_position, 1.0f);
    block.clip_plane      = clip_plane;
    s_CameraBuffer.Upload(&block, sizeof(block), kCameraBlockBinding);
}

// ----------------------------------------------------------------------------
// SceneBlock: cópia na CPU + reenvio apenas quando algo muda
// ----------------------------------------------------------------------------
static UniformBuffer s_SceneBuffer;
static SceneBlock    s_Scene        = {};
static bool          s_SceneOnGpu   = false;

static void CommitScene(const SceneBlock& next)
{
    if (s_SceneOnGpu && std::memcmp(&next, &s_Scene, sizeof(SceneBlock)) == 0)
        return;
    s_Scene      = next;
    s_SceneOnGpu = true;
    s_SceneBuffer.Upload(&s_Scene, sizeof(s_Scene), kSceneBlockBinding);
}

void SetSatelliteTerrain(bool active)
{
    SceneBlock next = s_Scene;
    next.has_satellite_texture = active ? 1 : 0;
    CommitScene(next);
}

void SetTerrainSplatmapsLoaded(bool loaded)
{
    SceneBlock next = s_Scene;
    next.has_terrain_splatmaps = loaded ? 1 : 0;
    CommitScene(next);
}

void SetTerrainPbrMaps(bool active)
{
    SceneBlock next = s_Scene;
    next.has_terrain_pbr_maps = active ? 1 : 0;
    CommitScene(next);
}

void SetWaterSystemActive(bool active)
{
    SceneBlock next = s_Scene;
    next.has_water_system = active ? 1 : 0;
    CommitScene(next);
}

void SetSidewalkStyle(int style)
{
    SceneBlock next = s_Scene;
    next.sidewalk_style = style;
    CommitScene(next);
}

void SetTreeFade(const glm::vec2& lod_fade, const glm::vec2& outer_fade, const glm::vec3& center)
{
    SceneBlock next = s_Scene;
    next.tree_lod_fade    = lod_fade;
    next.tree_outer_fade  = outer_fade;
    next.tree_fade_center = center;
    CommitScene(next);
}

void DestroySharedUniformBuffers()
{
    s_CameraBuffer.Destroy();
    s_SceneBuffer.Destroy();
    s_SceneOnGpu = false;
}

} // namespace gfx
