// ============================================================================
// gfx/scene_uniforms.cpp - Blocos CameraBlock e SceneBlock (comum aos backends)
//
// Monta os blocos na CPU e os envia por gfx::UniformBuffer, que cada backend
// implementa (src/gfx/opengl/uniform_buffer.cpp, src/gfx/vulkan/...).
// ============================================================================

#include "gfx/uniform_buffer.h"

#include <cstring>

#include "gfx/uniform_blocks.h"

namespace gfx
{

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
