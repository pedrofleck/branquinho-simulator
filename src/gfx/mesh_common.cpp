// ============================================================================
// gfx/mesh_common.cpp - Utilitários de malha comuns aos backends
//
// Montados só sobre a API pública de gfx/mesh.h (CreateBuffer, CreateMesh,
// Draw, ...), que cada backend implementa.
// ============================================================================

#include "gfx/mesh.h"

namespace gfx
{

std::vector<VertexAttribute> Mat4Attributes(std::uint32_t first_location, std::uint32_t binding, std::uint32_t offset)
{
    std::vector<VertexAttribute> attrs;
    for (std::uint32_t col = 0; col < 4; ++col)
        attrs.push_back({ first_location + col, binding, VertexFormat::Float4, offset + col * 4u * static_cast<std::uint32_t>(sizeof(float)) });
    return attrs;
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
