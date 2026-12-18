// ============================================================================
// gfx/vulkan/context.h - Estado interno do backend Vulkan (uso só em src/gfx/vulkan/)
//
// Organização do backend:
//   device.cpp        instância, device, swapchain, quadros em voo, memória
//                     temporária, uploads, destruição adiada e capturas;
//   texture.cpp       imagens, samplers, envio de pixels, mipmaps e layouts;
//   render_target.cpp alvos, passadas (dynamic rendering), clears e blits;
//   mesh.cpp          buffers (estáticos na GPU, dinâmicos com versão por quadro);
//   program.cpp       glslang em tempo de execução, reflexão, push constants;
//   pipeline.cpp      cache de VkPipeline, descriptors e gravação dos draws.
//
// Convenções que reproduzem o OpenGL:
//   - Os alvos offscreen guardam as linhas como o OpenGL (linha 0 = base da
//     imagem), então amostrar uma textura renderizada dá o mesmo resultado; o
//     front face desses alvos é CLOCKWISE para equivaler ao CCW do OpenGL.
//   - A janela usa viewport com altura negativa (linha 0 = topo, como a
//     swapchain espera) e front face CCW. Blits entre os dois tipos invertem Y.
//   - Com VK_EXT_depth_clip_control a profundidade do clip space fica em
//     [-1, 1] como no OpenGL, sem mudar as projeções do jogo.
// ============================================================================

#ifndef _GFX_VULKAN_CONTEXT_H
#define _GFX_VULKAN_CONTEXT_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <volk.h>
#include <vk_mem_alloc.h>
#include <glm/vec4.hpp>

#include "gfx/mesh.h"
#include "gfx/object_uniforms.h"
#include "gfx/program.h"
#include "gfx/render_state.h"
#include "gfx/render_target.h"
#include "gfx/spirv_compiler.h"
#include "gfx/texture.h"

namespace gfx::vk
{

constexpr std::uint32_t kFramesInFlight = 2;

// Exigido do dispositivo: o bloco ObjectConstants (src/shaders/include/object_constants.glsl)
// tem 180 bytes; o mínimo garantido pelo Vulkan é 128.
constexpr std::uint32_t kRequiredPushConstantBytes = 256;

// Unidades de textura (bindings do set 1); a 47 (kScratchTextureUnit) é reservada.
constexpr std::uint32_t kMaxTextureUnits = 48;

// Binding de vértices usado para atributos que o shader declara e a malha não fornece.
constexpr std::uint32_t kNeutralVertexBinding = 15;

struct Context
{
    VkInstance                 instance           = VK_NULL_HANDLE;
    VkPhysicalDevice           physical_device    = VK_NULL_HANDLE;
    VkDevice                   device             = VK_NULL_HANDLE;
    VkQueue                    queue              = VK_NULL_HANDLE; // Gráficos + apresentação
    std::uint32_t              queue_family       = 0;
    VkPhysicalDeviceProperties properties         = {};
    VkPhysicalDeviceFeatures   features           = {};             // Recursos habilitados no device
    VmaAllocator               allocator          = VK_NULL_HANDLE;
    bool                       validation         = false;          // Validation layers ativas
    bool                       depth_clip_control = false;          // VK_EXT_depth_clip_control (z em [-1, 1])
    VkFormat                   depth_format       = VK_FORMAT_D32_SFLOAT;
    VkPipelineCache            pipeline_cache     = VK_NULL_HANDLE; // Persistido em shader_cache/pipelines.bin
};

// Válido entre gfx::InitializeDevice e gfx::ShutdownDevice.
const Context& Ctx();
bool           IsInitialized();
const char*    ResultName(VkResult result);
bool           Check(VkResult result, const char* what);
void           WarnOnce(const std::string& message);

// Arquivos do cache em disco (pasta shader_cache/ ao lado do executável, fora do Git):
// SPIR-V + reflexão de cada programa e o VkPipelineCache do driver.
bool ReadCacheFile(const std::string& name, std::vector<std::uint8_t>& out);
void WriteCacheFile(const std::string& name, const std::vector<std::uint8_t>& data);

// ------------------------------------------------------------------- Imagens

struct Image
{
    VkImage               image       = VK_NULL_HANDLE;
    VmaAllocation         allocation  = VK_NULL_HANDLE; // Nulo nas imagens da swapchain
    VkImageView           view        = VK_NULL_HANDLE; // Todas as mips/camadas (amostragem)
    VkImageView           target_view = VK_NULL_HANDLE; // Mip 0, camada 0 (anexo de renderização)
    VkFormat              format      = VK_FORMAT_UNDEFINED;
    // Formato das views de anexo: o OpenGL do jogo não liga GL_FRAMEBUFFER_SRGB, então
    // renderizar numa textura sRGB grava os valores sem conversão; aqui isso vira uma
    // view UNORM da mesma imagem (VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT).
    VkFormat              target_format = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags    aspect      = VK_IMAGE_ASPECT_COLOR_BIT;
    VkExtent2D            extent      = { 0, 0 };
    std::uint32_t         mip_levels  = 1;
    std::uint32_t         layers      = 1;
    VkSampleCountFlagBits samples     = VK_SAMPLE_COUNT_1_BIT;
    bool                  is_array    = false;
    bool                  top_down    = false;          // Imagem da janela (linha 0 = topo)
    VkImageLayout         layout      = VK_IMAGE_LAYOUT_UNDEFINED; // Layout de todas as sub-regiões
    std::uint64_t         last_use    = 0;              // Último quadro com comandos sobre a imagem (0 = nunca)
    std::vector<VkImageView> layer_views;               // Anexos por camada (SetColorLayer)
};

struct ImageCreateInfo
{
    VkFormat              format   = VK_FORMAT_R8G8B8A8_UNORM;
    std::uint32_t         width    = 1;
    std::uint32_t         height   = 1;
    std::uint32_t         mips     = 1;
    std::uint32_t         layers   = 1;
    bool                  is_array = false;
    VkSampleCountFlagBits samples  = VK_SAMPLE_COUNT_1_BIT;
    VkImageUsageFlags     usage    = 0;
};

bool CreateImage(const ImageCreateInfo& info, Image& out);
// Destrói na hora se a GPU nunca usou a imagem ou já terminou o último quadro que a usou;
// senão adia até lá (ex.: alvos recriados várias vezes no arrasto da janela não acumulam).
void DestroyImage(Image& image);
void DestroyImageNow(Image& image);             // Imediata (GPU ociosa)
// Barreira + troca de layout (todas as sub-regiões). Sem mudança de layout a
// barreira só é emitida com 'always' (ex.: duas passadas seguidas no mesmo anexo).
void TransitionImage(VkCommandBuffer cmd, Image& image, VkImageLayout new_layout, bool always = false);
VkImageView LayerView(Image& image, std::uint32_t layer);
bool IsDepthFormat(VkFormat format);
VkFormat ToVkFormat(TextureFormat format);

// ------------------------------------------------------------- Quadro atual

std::uint64_t   FrameNumber();          // Incrementa a cada gfx::Present
std::uint64_t   CompletedFrame();       // Último quadro que a GPU terminou (consulta as fences)
VkCommandBuffer FrameCmd();             // Começa o quadro se necessário
void            DeferDestroy(std::function<void()> destroy); // Roda quando a GPU terminar o quadro atual

// Memória visível pela CPU válida só durante o quadro atual (vértices dinâmicos, UBOs).
struct TransientAllocation
{
    VkBuffer     buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void*        ptr    = nullptr;
};
TransientAllocation AllocateTransient(VkDeviceSize size, VkDeviceSize alignment);

// Uploads: comandos de cópia gravados à parte e executados antes do quadro atual
// (texturas e buffers estáticos). A memória de staging vive até eles terminarem.
VkCommandBuffer     UploadCmd();
TransientAllocation AllocateStaging(VkDeviceSize size);

// Janela: imagem da swapchain do quadro (nulo se a janela estiver minimizada) e profundidade.
Image* WindowColorImage();
Image* WindowDepthImage();
// Cor usada se nada for desenhado na janela no quadro (último gfx::Clear da janela).
void   SetWindowClearColor(const glm::vec4& color);

// Descriptor sets do quadro (pool zerado a cada quadro).
VkDescriptorSet AllocateDescriptorSet(VkDescriptorSetLayout layout);

// --------------------------------------------------------------- Texturas

struct TextureUnit
{
    TextureHandle texture;
    SamplerHandle sampler;
};

Image*             GetTextureImage(TextureHandle texture);
const TextureUnit& GetTextureUnit(std::uint32_t unit);
VkSampler          GetTextureSampler(TextureHandle texture, SamplerHandle override_sampler);
Image&             NeutralTexture(bool is_array);
VkSampler          NeutralSampler();
// A textura passou a mudar de layout no quadro (anexo, blit, mipmaps em jogo):
// os próximos UpdateTexture dela vão para o quadro, na ordem dos comandos.
void               MarkFrameTransitions(TextureHandle texture);
void               InitTextures();
void               ShutdownTextures();

// ------------------------------------------------------------- Alvos/passadas

struct PassInfo
{
    VkFormat              color_format = VK_FORMAT_UNDEFINED;
    VkFormat              depth_format = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples      = VK_SAMPLE_COUNT_1_BIT;
    bool                  top_down     = false;
    VkExtent2D            extent       = { 0, 0 };
};

// Garante uma passada de renderização ativa no alvo ligado. Retorna false se o
// alvo não puder receber desenhos agora (janela minimizada).
bool BeginPassForDraw(VkCommandBuffer cmd, PassInfo& out);
// Fecha a passada ativa (antes de barreiras, cópias e blits).
void EndPass();
bool IsPassActive();
VkViewport CurrentViewport(const PassInfo& pass);
void ShutdownRenderTargets();

// ---------------------------------------------------------------- Buffers

struct BufferBinding
{
    VkBuffer     buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
};

// Conteúdo válido do buffer para um draw deste quadro (versão dinâmica copiada se preciso).
bool              ResolveBuffer(BufferHandle buffer, BufferBinding& out);
const MeshDesc*   GetMeshDesc(MeshHandle mesh);
VkBuffer          NeutralVertexBuffer();
void              ShutdownBuffers();

// Uniform buffers (gfx::UniformBuffer): conteúdo do binding para este quadro.
bool ResolveUniformBinding(std::uint32_t binding, VkDescriptorBufferInfo& out);
void ShutdownUniformBuffers();

// --------------------------------------------------------------- Programas

struct ProgramInfo
{
    std::uint32_t         id         = 0;
    std::uint32_t         generation = 0;           // Muda quando o slot é reaproveitado
    std::string           name;
    VkShaderModule        vertex     = VK_NULL_HANDLE;
    VkShaderModule        fragment   = VK_NULL_HANDLE;
    SpirvReflection       reflection;
    VkDescriptorSetLayout set_layouts[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkPipelineLayout      pipeline_layout = VK_NULL_HANDLE;
    std::vector<std::uint32_t> uniform_bindings;     // Bindings do set 0 usados
    std::vector<std::uint32_t> uniform_sizes;        // Tamanho de cada bloco (bytes)
    std::uint32_t         push_size  = 0;            // 0 = sem push constants
    bool                  uses_object_constants = false; // Bloco ObjectConstants (gfx::Set*)
    std::vector<std::uint8_t> push_data;             // Valores atuais (gfx::SetUniform)
};

const ProgramInfo* CurrentProgram();
void               ShutdownPrograms();

// --------------------------------------------------------- Estado e draws

struct RenderStateDesc
{
    BlendMode blend         = BlendMode::Opaque;
    bool      depth_test    = false;
    bool      depth_write   = true;
    CompareOp depth_compare = CompareOp::Less;
    CullMode  cull          = CullMode::None;
    bool      color_write   = true;
    float     line_width    = 1.0f;
    bool      depth_bias    = false;
    float     bias_factor   = 0.0f;
    float     bias_units    = 0.0f;
    bool      clip_plane    = false;
};
const RenderStateDesc& CurrentRenderState();

const ObjectConstants& CurrentObjectConstants();

struct DrawCall
{
    bool                 indexed        = false;
    std::uint32_t        count          = 0;
    std::uint32_t        first          = 0;
    std::uint32_t        instance_count = 1;
    const std::int32_t*  multi_counts   = nullptr; // MultiDrawIndexed
    const std::uint32_t* multi_firsts   = nullptr;
    std::uint32_t        multi_count    = 0;
};
void RecordDraw(MeshHandle mesh, const DrawCall& call);
void ResetBoundPipelineState();                   // Início de passada / quadro
void DestroyPipelinesOfProgram(std::uint32_t program_id);
void ShutdownPipelines();

} // namespace gfx::vk

#endif // _GFX_VULKAN_CONTEXT_H
