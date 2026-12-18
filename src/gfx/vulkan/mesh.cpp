// ============================================================================
// gfx/vulkan/mesh.cpp - Buffers, malhas e draws (backend Vulkan)
//
// - Static: buffer na memória da GPU, preenchido por staging no command buffer
//   de uploads (antes do quadro).
// - Dynamic/Stream: cópia na CPU. O OpenGL permite "atualiza, desenha, atualiza,
//   desenha" no mesmo quadro (quads da UI); aqui cada versão usada por um draw
//   fica num buffer visível pela CPU: o buffer próprio ("home") quando a GPU não
//   está mais lendo a versão anterior, senão a memória temporária do quadro.
// ============================================================================

#include "gfx/mesh.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "context.h"

namespace gfx
{

namespace
{
struct BufferRecord
{
    bool          alive = false;
    std::size_t   size  = 0;
    BufferUsage   usage = BufferUsage::Static;

    // Static
    VkBuffer      gpu            = VK_NULL_HANDLE;
    VmaAllocation gpu_allocation = VK_NULL_HANDLE;

    // Dynamic/Stream
    std::vector<std::uint8_t> shadow;
    bool          dirty          = true;
    VkBuffer      home           = VK_NULL_HANDLE;
    VmaAllocation home_allocation = VK_NULL_HANDLE;
    std::uint8_t* home_mapped    = nullptr;
    std::size_t   home_capacity  = 0;
    std::uint64_t home_last_use  = 0;   // Último quadro que leu o home
    vk::BufferBinding current;          // Versão mais recente na GPU
    bool          current_is_home = false;
    std::uint64_t current_frame  = 0;   // Quadro da versão temporária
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
VkBuffer                   s_NeutralBuffer     = VK_NULL_HANDLE;
VmaAllocation              s_NeutralAllocation = VK_NULL_HANDLE;

constexpr VkBufferUsageFlags kVertexIndexUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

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

void DestroyVkBuffer(VkBuffer& buffer, VmaAllocation& allocation)
{
    if (buffer == VK_NULL_HANDLE)
        return;
    VkBuffer      b = buffer;
    VmaAllocation a = allocation;
    vk::DeferDestroy([b, a]() { vmaDestroyBuffer(vk::Ctx().allocator, b, a); });
    buffer     = VK_NULL_HANDLE;
    allocation = VK_NULL_HANDLE;
}

// Envia 'size' bytes para o buffer estático (cópia no command buffer de uploads).
void UploadStatic(BufferRecord& b, std::size_t offset, std::size_t size, const void* data)
{
    if (size == 0 || data == nullptr || b.gpu == VK_NULL_HANDLE)
        return;
    vk::TransientAllocation staging = vk::AllocateStaging(size);
    std::memcpy(staging.ptr, data, size);
    VkBufferCopy region{ staging.offset, offset, size };
    vkCmdCopyBuffer(vk::UploadCmd(), staging.buffer, b.gpu, 1, &region);
}

void CreateStatic(BufferRecord& b, std::size_t size, const void* data)
{
    if (size == 0)
        return;
    VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size  = size;
    info.usage = kVertexIndexUsage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (!vk::Check(vmaCreateBuffer(vk::Ctx().allocator, &info, &alloc, &b.gpu, &b.gpu_allocation, nullptr), "vmaCreateBuffer"))
        return;
    UploadStatic(b, 0, size, data);
}

bool EnsureHome(BufferRecord& b)
{
    if (b.home != VK_NULL_HANDLE && b.home_capacity >= b.size)
        return true;
    DestroyVkBuffer(b.home, b.home_allocation);
    VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size  = std::max<std::size_t>(b.size, 16);
    info.usage = kVertexIndexUsage;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo result{};
    if (!vk::Check(vmaCreateBuffer(vk::Ctx().allocator, &info, &alloc, &b.home, &b.home_allocation, &result),
                   "vmaCreateBuffer (dinâmico)"))
        return false;
    b.home_mapped   = static_cast<std::uint8_t*>(result.pMappedData);
    b.home_capacity = info.size;
    b.home_last_use = 0;
    return true;
}
} // namespace

// ============================================================ gfx::vk:: ===

namespace vk
{

bool ResolveBuffer(BufferHandle buffer, BufferBinding& out)
{
    BufferRecord* b = GetBuffer(buffer);
    if (b == nullptr || b->size == 0)
        return false;
    if (b->usage == BufferUsage::Static)
    {
        out = { b->gpu, 0 };
        return b->gpu != VK_NULL_HANDLE;
    }

    const std::uint64_t frame = FrameNumber();
    const bool stale = b->dirty || (!b->current_is_home && b->current_frame != frame) || b->current.buffer == VK_NULL_HANDLE;
    if (stale)
    {
        // O home pode ser reescrito se nenhum quadro em voo (nem o atual) o estiver lendo
        const bool home_free = (b->home == VK_NULL_HANDLE || b->home_capacity < b->size ||
                                b->home_last_use + kFramesInFlight <= frame);
        if (home_free && EnsureHome(*b))
        {
            std::memcpy(b->home_mapped, b->shadow.data(), b->size);
            b->current         = { b->home, 0 };
            b->current_is_home = true;
        }
        else
        {
            TransientAllocation t = AllocateTransient(b->size, 256);
            if (t.buffer == VK_NULL_HANDLE)
                return false;
            std::memcpy(t.ptr, b->shadow.data(), b->size);
            b->current         = { t.buffer, t.offset };
            b->current_is_home = false;
            b->current_frame   = frame;
        }
        b->dirty = false;
    }
    if (b->current_is_home)
        b->home_last_use = frame;
    out = b->current;
    return true;
}

const MeshDesc* GetMeshDesc(MeshHandle mesh)
{
    const MeshRecord* m = GetMesh(mesh);
    return m ? &m->desc : nullptr;
}

VkBuffer NeutralVertexBuffer()
{
    if (s_NeutralBuffer == VK_NULL_HANDLE)
    {
        // Atributo ausente lido como (0, 0, 0, 1), como no OpenGL
        const float neutral[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        info.size  = sizeof(neutral);
        info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (!Check(vmaCreateBuffer(Ctx().allocator, &info, &alloc, &s_NeutralBuffer, &s_NeutralAllocation, nullptr),
                   "vmaCreateBuffer (neutro)"))
            return VK_NULL_HANDLE;
        TransientAllocation staging = AllocateStaging(sizeof(neutral));
        std::memcpy(staging.ptr, neutral, sizeof(neutral));
        VkBufferCopy region{ staging.offset, 0, sizeof(neutral) };
        vkCmdCopyBuffer(UploadCmd(), staging.buffer, s_NeutralBuffer, 1, &region);
    }
    return s_NeutralBuffer;
}

void ShutdownBuffers()
{
    for (BufferRecord& b : s_Buffers)
    {
        if (!b.alive)
            continue;
        DestroyVkBuffer(b.gpu, b.gpu_allocation);
        DestroyVkBuffer(b.home, b.home_allocation);
    }
    s_Buffers.assign(1, BufferRecord());
    s_FreeBuffers.clear();
    s_Meshes.assign(1, MeshRecord());
    s_FreeMeshes.clear();
    DestroyVkBuffer(s_NeutralBuffer, s_NeutralAllocation);
}

} // namespace vk

// =============================================================== gfx:: ===

BufferHandle CreateBuffer(std::size_t size, const void* data, BufferUsage usage)
{
    if (!vk::IsInitialized())
        return BufferHandle();
    BufferHandle h;
    h.id = Allocate(s_Buffers, s_FreeBuffers);
    BufferRecord& b = s_Buffers[h.id];
    b = BufferRecord();
    b.alive = true;
    b.size  = size;
    b.usage = usage;
    if (usage == BufferUsage::Static)
    {
        CreateStatic(b, size, data);
    }
    else
    {
        b.shadow.assign(size, 0);
        if (data != nullptr && size > 0)
            std::memcpy(b.shadow.data(), data, size);
    }
    return h;
}

void UpdateBuffer(BufferHandle buffer, std::size_t offset, std::size_t size, const void* data)
{
    BufferRecord* b = GetBuffer(buffer);
    if (b == nullptr || data == nullptr || size == 0 || offset + size > b->size)
        return;
    if (b->usage == BufferUsage::Static)
    {
        UploadStatic(*b, offset, size, data);
        return;
    }
    std::memcpy(b->shadow.data() + offset, data, size);
    b->dirty = true;
}

void ResizeBuffer(BufferHandle buffer, std::size_t size, const void* data)
{
    BufferRecord* b = GetBuffer(buffer);
    if (b == nullptr)
        return;
    b->size = size;
    if (b->usage == BufferUsage::Static)
    {
        DestroyVkBuffer(b->gpu, b->gpu_allocation);
        CreateStatic(*b, size, data);
        return;
    }
    b->shadow.assign(size, 0);
    if (data != nullptr && size > 0)
        std::memcpy(b->shadow.data(), data, size);
    b->dirty = true;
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
        DestroyVkBuffer(b->gpu, b->gpu_allocation);
        DestroyVkBuffer(b->home, b->home_allocation);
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
        // Mesmo binding de novo (troca de buffer) substitui o anterior, como no VAO do OpenGL
        auto& bindings = m->desc.bindings;
        bindings.erase(std::remove_if(bindings.begin(), bindings.end(),
                                      [&](const VertexBinding& b) { return b.binding == binding.binding; }),
                       bindings.end());
        bindings.push_back(binding);
        auto& attrs = m->desc.attributes;
        for (const VertexAttribute& a : attributes)
        {
            attrs.erase(std::remove_if(attrs.begin(), attrs.end(),
                                       [&](const VertexAttribute& x) { return x.location == a.location; }),
                        attrs.end());
            attrs.push_back(a);
        }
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

void Draw(MeshHandle mesh, std::uint32_t vertex_count, std::uint32_t first_vertex, std::uint32_t instance_count)
{
    if (vertex_count == 0 || instance_count == 0)
        return;
    vk::DrawCall call;
    call.count          = vertex_count;
    call.first          = first_vertex;
    call.instance_count = instance_count;
    vk::RecordDraw(mesh, call);
}

void DrawIndexed(MeshHandle mesh, std::uint32_t index_count, std::uint32_t first_index, std::uint32_t instance_count)
{
    if (index_count == 0 || instance_count == 0)
        return;
    vk::DrawCall call;
    call.indexed        = true;
    call.count          = index_count;
    call.first          = first_index;
    call.instance_count = instance_count;
    vk::RecordDraw(mesh, call);
}

void MultiDrawIndexed(MeshHandle mesh, const std::int32_t* index_counts, const std::uint32_t* first_indices,
                      std::uint32_t draw_count)
{
    if (draw_count == 0)
        return;
    vk::DrawCall call;
    call.indexed      = true;
    call.multi_counts = index_counts;
    call.multi_firsts = first_indices;
    call.multi_count  = draw_count;
    vk::RecordDraw(mesh, call);
}

} // namespace gfx
