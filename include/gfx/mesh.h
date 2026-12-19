// ============================================================================
// gfx/mesh.h - Buffers de GPU, malhas (layout de vértices) e chamadas de draw
//
// Recursos são referenciados por handles opacos (BufferHandle / MeshHandle),
// pertencentes à camada gfx. O código do jogo não vê VAOs nem VBOs.
//
//   BufferHandle vbo = gfx::CreateBuffer(bytes, data, gfx::BufferUsage::Static);
//   gfx::MeshDesc desc;
//   desc.topology = gfx::Topology::Triangles;
//   desc.bindings.push_back({ 0, sizeof(Vertex), false, vbo });
//   desc.attributes.push_back({ 0, 0, gfx::VertexFormat::Float3, offsetof(Vertex, pos) });
//   desc.index_buffer = ibo;                          // opcional (índices uint32)
//   MeshHandle mesh = gfx::CreateMesh(desc);
//   gfx::DrawIndexed(mesh, index_count);
//
// Vulkan (src/gfx/vulkan/mesh.cpp, pipeline.cpp): bindings e atributos viram o
// VkPipelineVertexInputState (parte da chave do pipeline, junto com a topologia
// e o render state). Buffers Static ficam na memória da GPU; Dynamic/Stream
// guardam uma cópia na CPU e podem ser atualizados várias vezes por quadro
// (cada draw vê o conteúdo do momento em que foi feito).
//
// Um atributo que o shader declara e a malha não fornece lê (0,0,0,1) de um
// buffer neutro: acontece com `terrain_zone` (location 3) nas treelines e com
// a matriz por instância (locations 4-7) nas malhas não instanciadas.
// ============================================================================

#ifndef _GFX_MESH_H
#define _GFX_MESH_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gfx
{

struct BufferHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
};

struct MeshHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(const MeshHandle& o) const { return id == o.id; }
    bool operator!=(const MeshHandle& o) const { return id != o.id; }
    bool operator<(const MeshHandle& o) const { return id < o.id; }
};

enum class BufferUsage
{
    Static,   // Enviado uma vez
    Dynamic,  // Atualizado de vez em quando
    Stream,   // Reescrito a cada frame
};

enum class VertexFormat
{
    Float1,
    Float2,
    Float3,
    Float4,
};

enum class Topology
{
    Triangles,
    TriangleStrip,
    Lines,
};

// Um buffer de vértices ligado a um "binding" (fluxo de dados) da malha.
struct VertexBinding
{
    std::uint32_t binding      = 0;
    std::uint32_t stride       = 0;     // Bytes entre elementos consecutivos (obrigatório)
    bool          per_instance = false; // true = avança uma vez por instância
    BufferHandle  buffer;
    std::uint32_t offset       = 0;     // Deslocamento inicial dentro do buffer
};

// Um atributo do vertex shader (layout(location = N)) lido de um binding.
struct VertexAttribute
{
    std::uint32_t location = 0;
    std::uint32_t binding  = 0;
    VertexFormat  format   = VertexFormat::Float4;
    std::uint32_t offset   = 0;         // Deslocamento dentro do elemento do binding
};

struct MeshDesc
{
    std::vector<VertexBinding>   bindings;
    std::vector<VertexAttribute> attributes;
    BufferHandle                 index_buffer;          // Índices uint32 (opcional)
    Topology                     topology = Topology::Triangles;
};

// ---------------------------------------------------------------- Buffers ---
// Cria um buffer de 'size' bytes (data pode ser nullptr para só reservar).
BufferHandle CreateBuffer(std::size_t size, const void* data, BufferUsage usage);
// Copia 'size' bytes para o buffer a partir de 'offset' (precisa caber no tamanho atual).
void         UpdateBuffer(BufferHandle buffer, std::size_t offset, std::size_t size, const void* data);
// Realoca o buffer com novo tamanho (o conteúdo anterior é descartado) e copia 'data' se não for nulo.
void         ResizeBuffer(BufferHandle buffer, std::size_t size, const void* data);
std::size_t  GetBufferSize(BufferHandle buffer);
void         DestroyBuffer(BufferHandle& buffer);

// ----------------------------------------------------------------- Malhas ---
MeshHandle   CreateMesh(const MeshDesc& desc);
// Acrescenta (ou substitui) um binding com seus atributos numa malha existente,
// por exemplo o buffer de matrizes por instância das árvores.
void         AttachVertexBuffer(MeshHandle mesh, const VertexBinding& binding,
                                const std::vector<VertexAttribute>& attributes);
void         DestroyMesh(MeshHandle& mesh);

// Atributo mat4 por instância ocupa 4 locations consecutivas (uma por coluna).
std::vector<VertexAttribute> Mat4Attributes(std::uint32_t first_location, std::uint32_t binding,
                                            std::uint32_t offset = 0);

// ------------------------------------------------------------------ Draws ---
void Draw(MeshHandle mesh, std::uint32_t vertex_count, std::uint32_t first_vertex = 0,
          std::uint32_t instance_count = 1);
void DrawIndexed(MeshHandle mesh, std::uint32_t index_count, std::uint32_t first_index = 0,
                 std::uint32_t instance_count = 1);
// Vários intervalos do index buffer num único envio (chunks do terreno).
void MultiDrawIndexed(MeshHandle mesh, const std::int32_t* index_counts,
                      const std::uint32_t* first_indices, std::uint32_t draw_count);

// ------------------------------------------------ Quad dinâmico (UI/2D) ---
// Quad de 2 triângulos (6 vértices x 4 floats: x, y, u, v) reescrito a cada
// uso: painéis do menu, texto, splash, glare e efeitos do Sol.
enum class QuadLayout
{
    Vec4,      // location 0 = vec4 (x, y, u, v)
    Vec2Vec2,  // location 0 = vec2 (x, y), location 1 = vec2 (u, v)
};

struct DynamicQuad
{
    MeshHandle   mesh;
    BufferHandle vbo;
    explicit operator bool() const { return static_cast<bool>(mesh); }
};

DynamicQuad CreateDynamicQuad(QuadLayout layout);
void        UpdateDynamicQuad(const DynamicQuad& quad, const float* vertices24);
void        DrawDynamicQuad(const DynamicQuad& quad); // Desenha os 6 vértices
void        DestroyDynamicQuad(DynamicQuad& quad);

} // namespace gfx

#endif // _GFX_MESH_H
