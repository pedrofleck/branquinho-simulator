// ============================================================================
// gfx/uniform_buffer.cpp - Buffers de uniforms (UBOs) da GPU (backend OpenGL)
// ============================================================================

#include "gfx/uniform_buffer.h"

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

void DestroySharedUniformBuffers()
{
    s_CameraBuffer.Destroy();
}

} // namespace gfx
