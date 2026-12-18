// ============================================================================
// gfx/vulkan/mesh.cpp - Buffers, malhas e draws (backend Vulkan)
//
// Fase 3, passo 1: só registra buffers e malhas (tamanhos e layouts); nada é
// enviado à GPU e os draws são ignorados. Os buffers reais (VMA + staging) e
// os draws entram no próximo passo.
// ============================================================================

#include "gfx/mesh.h"

#include <vector>

namespace gfx
{

namespace
{
struct BufferRecord
{
    bool        alive = false;
    std::size_t size  = 0;
    BufferUsage usage = BufferUsage::Static;
};

struct MeshRecord
{
    bool     alive = false;
    MeshDesc desc;
};

std::vector<BufferRecord>  s_Buffers(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreeBuffers;
std::vector<MeshRecord>    s_Meshes(1);
std::vector<std::uint32_t> s_FreeMeshes;

template <typename Record>
std::uint32_t Allocate(std::vector<Record>& records, std::vector<std::uint32_t>& free_list)
{
    if (!free_list.empty())
    {
        const std::uint32_t id = free_list.back();
        free_list.pop_back();
        return id;
    }
    records.emplace_back();
    return static_cast<std::uint32_t>(records.size() - 1);
}

BufferRecord* GetBuffer(BufferHandle h)
{
    return (h.id != 0 && h.id < s_Buffers.size() && s_Buffers[h.id].alive) ? &s_Buffers[h.id] : nullptr;
}

MeshRecord* GetMesh(MeshHandle h)
{
    return (h.id != 0 && h.id < s_Meshes.size() && s_Meshes[h.id].alive) ? &s_Meshes[h.id] : nullptr;
}
} // namespace

BufferHandle CreateBuffer(std::size_t size, const void* /*data*/, BufferUsage usage)
{
    BufferHandle h;
    h.id = Allocate(s_Buffers, s_FreeBuffers);
    s_Buffers[h.id] = BufferRecord{ true, size, usage };
    return h;
}

void UpdateBuffer(BufferHandle /*buffer*/, std::size_t /*offset*/, std::size_t /*size*/, const void* /*data*/)
{
}

void ResizeBuffer(BufferHandle buffer, std::size_t size, const void* /*data*/)
{
    if (BufferRecord* b = GetBuffer(buffer))
        b->size = size;
}

std::size_t GetBufferSize(BufferHandle buffer)
{
    const BufferRecord* b = GetBuffer(buffer);
    return b ? b->size : 0;
}

void DestroyBuffer(BufferHandle& buffer)
{
    if (BufferRecord* b = GetBuffer(buffer))
    {
        *b = BufferRecord();
        s_FreeBuffers.push_back(buffer.id);
    }
    buffer = BufferHandle();
}

MeshHandle CreateMesh(const MeshDesc& desc)
{
    MeshHandle h;
    h.id = Allocate(s_Meshes, s_FreeMeshes);
    s_Meshes[h.id] = MeshRecord{ true, desc };
    return h;
}

void AttachVertexBuffer(MeshHandle mesh, const VertexBinding& binding, const std::vector<VertexAttribute>& attributes)
{
    if (MeshRecord* m = GetMesh(mesh))
    {
        m->desc.bindings.push_back(binding);
        m->desc.attributes.insert(m->desc.attributes.end(), attributes.begin(), attributes.end());
    }
}

void DestroyMesh(MeshHandle& mesh)
{
    if (MeshRecord* m = GetMesh(mesh))
    {
        *m = MeshRecord();
        s_FreeMeshes.push_back(mesh.id);
    }
    mesh = MeshHandle();
}

void Draw(MeshHandle, std::uint32_t, std::uint32_t, std::uint32_t)
{
}

void DrawIndexed(MeshHandle, std::uint32_t, std::uint32_t, std::uint32_t)
{
}

void MultiDrawIndexed(MeshHandle, const std::int32_t*, const std::uint32_t*, std::uint32_t)
{
}

} // namespace gfx
