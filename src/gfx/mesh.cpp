// ============================================================================
// gfx/mesh.cpp - Buffers, malhas e draws (backend OpenGL)
// ============================================================================

#include "gfx/mesh.h"

#include <cstdio>
#include <glad/glad.h>

namespace gfx
{

namespace
{
struct BufferRecord
{
    GLuint      gl_id = 0;
    std::size_t size  = 0;
    GLenum      usage = GL_STATIC_DRAW;
};

struct MeshRecord
{
    GLuint gl_vao     = 0;
    GLenum mode       = GL_TRIANGLES;
    bool   alive      = false;
};

// Índice 0 é reservado para o handle nulo.
std::vector<BufferRecord> s_Buffers(1);
std::vector<MeshRecord>   s_Meshes(1);
std::vector<std::uint32_t> s_FreeBuffers;
std::vector<std::uint32_t> s_FreeMeshes;

GLenum ToGlUsage(BufferUsage usage)
{
    switch (usage)
    {
        case BufferUsage::Static:  return GL_STATIC_DRAW;
        case BufferUsage::Dynamic: return GL_DYNAMIC_DRAW;
        case BufferUsage::Stream:  return GL_STREAM_DRAW;
    }
    return GL_STATIC_DRAW;
}

GLenum ToGlMode(Topology topology)
{
    switch (topology)
    {
        case Topology::Triangles:     return GL_TRIANGLES;
        case Topology::TriangleStrip: return GL_TRIANGLE_STRIP;
        case Topology::Lines:         return GL_LINES;
    }
    return GL_TRIANGLES;
}

GLint ComponentCount(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float1: return 1;
        case VertexFormat::Float2: return 2;
        case VertexFormat::Float3: return 3;
        case VertexFormat::Float4: return 4;
    }
    return 4;
}

BufferRecord* GetBuffer(BufferHandle h)
{
    if (h.id == 0 || h.id >= s_Buffers.size() || s_Buffers[h.id].gl_id == 0)
        return nullptr;
    return &s_Buffers[h.id];
}

MeshRecord* GetMesh(MeshHandle h)
{
    if (h.id == 0 || h.id >= s_Meshes.size() || !s_Meshes[h.id].alive)
        return nullptr;
    return &s_Meshes[h.id];
}

// Uploads usam GL_COPY_WRITE_BUFFER: não alteram o VAO ligado nem os alvos
// GL_ARRAY_BUFFER / GL_ELEMENT_ARRAY_BUFFER usados pelo resto do código.
void Upload(GLuint id, std::size_t size, const void* data, GLenum usage)
{
    glBindBuffer(GL_COPY_WRITE_BUFFER, id);
    glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(size), data, usage);
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
}

// Configura no VAO atualmente ligado os atributos que leem 'binding'.
void ApplyBinding(const VertexBinding& binding, const std::vector<VertexAttribute>& attributes)
{
    const BufferRecord* buf = GetBuffer(binding.buffer);
    if (buf == nullptr)
    {
        fprintf(stderr, "ERROR: gfx: malha usa um buffer inválido no binding %u.\n", binding.binding);
        return;
    }

    glBindBuffer(GL_ARRAY_BUFFER, buf->gl_id);
    for (const VertexAttribute& attr : attributes)
    {
        if (attr.binding != binding.binding)
            continue;
        const std::uintptr_t offset = static_cast<std::uintptr_t>(binding.offset) + attr.offset;
        glEnableVertexAttribArray(attr.location);
        glVertexAttribPointer(attr.location, ComponentCount(attr.format), GL_FLOAT, GL_FALSE,
                              static_cast<GLsizei>(binding.stride), reinterpret_cast<const void*>(offset));
        glVertexAttribDivisor(attr.location, binding.per_instance ? 1 : 0);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}
} // namespace

// ---------------------------------------------------------------- Buffers ---

BufferHandle CreateBuffer(std::size_t size, const void* data, BufferUsage usage)
{
    BufferRecord rec;
    glGenBuffers(1, &rec.gl_id);
    rec.size  = size;
    rec.usage = ToGlUsage(usage);
    Upload(rec.gl_id, size, data, rec.usage);

    BufferHandle h;
    if (!s_FreeBuffers.empty())
    {
        h.id = s_FreeBuffers.back();
        s_FreeBuffers.pop_back();
        s_Buffers[h.id] = rec;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Buffers.size());
        s_Buffers.push_back(rec);
    }
    return h;
}

void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::size_t size, const void* data)
{
    BufferRecord* buf = GetBuffer(buffer);
    if (buf == nullptr || size == 0)
        return;
    if (offset + size > buf->size)
    {
        fprintf(stderr, "ERROR: gfx::UpdateBuffer fora dos limites (%zu + %zu > %zu).\n", offset, size, buf->size);
        return;
    }
    glBindBuffer(GL_COPY_WRITE_BUFFER, buf->gl_id);
    glBufferSubData(GL_COPY_WRITE_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size), data);
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
}

void ResizeBuffer(BufferHandle buffer, std::size_t size, const void* data)
{
    BufferRecord* buf = GetBuffer(buffer);
    if (buf == nullptr)
        return;
    buf->size = size;
    Upload(buf->gl_id, size, data, buf->usage);
}

std::size_t GetBufferSize(BufferHandle buffer)
{
    const BufferRecord* buf = GetBuffer(buffer);
    return buf ? buf->size : 0;
}

void DestroyBuffer(BufferHandle& buffer)
{
    BufferRecord* buf = GetBuffer(buffer);
    if (buf != nullptr)
    {
        glDeleteBuffers(1, &buf->gl_id);
        *buf = BufferRecord();
        s_FreeBuffers.push_back(buffer.id);
    }
    buffer = BufferHandle();
}

// ----------------------------------------------------------------- Malhas ---

MeshHandle CreateMesh(const MeshDesc& desc)
{
    MeshRecord rec;
    rec.alive = true;
    rec.mode  = ToGlMode(desc.topology);
    glGenVertexArrays(1, &rec.gl_vao);
    glBindVertexArray(rec.gl_vao);

    for (const VertexBinding& binding : desc.bindings)
        ApplyBinding(binding, desc.attributes);

    if (desc.index_buffer)
    {
        const BufferRecord* ibo = GetBuffer(desc.index_buffer);
        if (ibo != nullptr)
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo->gl_id); // Fica gravado no VAO
    }

    glBindVertexArray(0);

    MeshHandle h;
    if (!s_FreeMeshes.empty())
    {
        h.id = s_FreeMeshes.back();
        s_FreeMeshes.pop_back();
        s_Meshes[h.id] = rec;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Meshes.size());
        s_Meshes.push_back(rec);
    }
    return h;
}

void AttachVertexBuffer(MeshHandle mesh, const VertexBinding& binding, const std::vector<VertexAttribute>& attributes)
{
    MeshRecord* m = GetMesh(mesh);
    if (m == nullptr)
        return;
    glBindVertexArray(m->gl_vao);
    ApplyBinding(binding, attributes);
    glBindVertexArray(0);
}

void DestroyMesh(MeshHandle& mesh)
{
    MeshRecord* m = GetMesh(mesh);
    if (m != nullptr)
    {
        glDeleteVertexArrays(1, &m->gl_vao);
        *m = MeshRecord();
        s_FreeMeshes.push_back(mesh.id);
    }
    mesh = MeshHandle();
}

std::vector<VertexAttribute> Mat4Attributes(std::uint32_t first_location, std::uint32_t binding, std::uint32_t offset)
{
    std::vector<VertexAttribute> attrs;
    for (std::uint32_t col = 0; col < 4; ++col)
        attrs.push_back({ first_location + col, binding, VertexFormat::Float4, offset + col * 4u * static_cast<std::uint32_t>(sizeof(float)) });
    return attrs;
}

// ------------------------------------------------------------------ Draws ---

void Draw(MeshHandle mesh, std::uint32_t vertex_count, std::uint32_t first_vertex, std::uint32_t instance_count)
{
    const MeshRecord* m = GetMesh(mesh);
    if (m == nullptr || vertex_count == 0 || instance_count == 0)
        return;
    glBindVertexArray(m->gl_vao);
    if (instance_count == 1)
        glDrawArrays(m->mode, static_cast<GLint>(first_vertex), static_cast<GLsizei>(vertex_count));
    else
        glDrawArraysInstanced(m->mode, static_cast<GLint>(first_vertex), static_cast<GLsizei>(vertex_count),
                              static_cast<GLsizei>(instance_count));
    glBindVertexArray(0);
}

void DrawIndexed(MeshHandle mesh, std::uint32_t index_count, std::uint32_t first_index, std::uint32_t instance_count)
{
    const MeshRecord* m = GetMesh(mesh);
    if (m == nullptr || index_count == 0 || instance_count == 0)
        return;
    const void* offset = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first_index) * sizeof(GLuint));
    glBindVertexArray(m->gl_vao);
    if (instance_count == 1)
        glDrawElements(m->mode, static_cast<GLsizei>(index_count), GL_UNSIGNED_INT, offset);
    else
        glDrawElementsInstanced(m->mode, static_cast<GLsizei>(index_count), GL_UNSIGNED_INT, offset,
                                static_cast<GLsizei>(instance_count));
    glBindVertexArray(0);
}

void MultiDrawIndexed(MeshHandle mesh, const std::int32_t* index_counts, const std::uint32_t* first_indices,
                      std::uint32_t draw_count)
{
    const MeshRecord* m = GetMesh(mesh);
    if (m == nullptr || draw_count == 0)
        return;

    static std::vector<const void*> s_Offsets;
    s_Offsets.resize(draw_count);
    for (std::uint32_t i = 0; i < draw_count; ++i)
        s_Offsets[i] = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(first_indices[i]) * sizeof(GLuint));

    glBindVertexArray(m->gl_vao);
    glMultiDrawElements(m->mode, index_counts, GL_UNSIGNED_INT, s_Offsets.data(), static_cast<GLsizei>(draw_count));
    glBindVertexArray(0);
}

// ------------------------------------------------ Quad dinâmico (UI/2D) ---

DynamicQuad CreateDynamicQuad(QuadLayout layout)
{
    DynamicQuad quad;
    quad.vbo = CreateBuffer(24 * sizeof(float), nullptr, BufferUsage::Dynamic);

    MeshDesc desc;
    desc.topology = Topology::Triangles;
    desc.bindings.push_back({ 0, 4 * sizeof(float), false, quad.vbo });
    if (layout == QuadLayout::Vec4)
    {
        desc.attributes.push_back({ 0, 0, VertexFormat::Float4, 0 });
    }
    else
    {
        desc.attributes.push_back({ 0, 0, VertexFormat::Float2, 0 });
        desc.attributes.push_back({ 1, 0, VertexFormat::Float2, 2 * sizeof(float) });
    }
    quad.mesh = CreateMesh(desc);
    return quad;
}

void UpdateDynamicQuad(const DynamicQuad& quad, const float* vertices24)
{
    UpdateBuffer(quad.vbo, 0, 24 * sizeof(float), vertices24);
}

void DrawDynamicQuad(const DynamicQuad& quad)
{
    Draw(quad.mesh, 6);
}

void DestroyDynamicQuad(DynamicQuad& quad)
{
    DestroyMesh(quad.mesh);
    DestroyBuffer(quad.vbo);
}

} // namespace gfx
