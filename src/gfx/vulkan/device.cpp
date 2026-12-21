// ============================================================================
// gfx/vulkan/device.cpp - Instância, device, swapchain e quadros (backend Vulkan)
//
// - Vulkan 1.3 com dynamic rendering e synchronization2 (sem VkRenderPass);
//   VK_EXT_depth_clip_control quando disponível (profundidade [-1, 1] do OpenGL);
// - validation layers ligadas no Debug quando instaladas (Vulkan SDK / pacote
//   vulkan-validationlayers); a variável de ambiente BRANQUINHO_VK_VALIDATION=0/1
//   força desligar/ligar em qualquer build;
// - dois quadros em voo. O quadro começa na primeira operação que precisa de
//   comandos (vk::FrameCmd / vk::UploadCmd) e termina em gfx::Present, que envia
//   [uploads, quadro] numa única submissão e apresenta a imagem da swapchain;
// - a destruição de recursos é adiada até a GPU terminar os quadros que podem
//   usá-los (vk::DeferDestroy).
// ============================================================================

#include "gfx/device.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <VkBootstrap.h>
#include "context.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <vulkan/vulkan_win32.h> // VK_EXT_full_screen_exclusive
#endif

// Depois dos headers do Vulkan (context.h), para a SDL usar os tipos de lá
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>

namespace gfx
{

namespace
{

constexpr VkDeviceSize kTransientBlockSize = 8ull * 1024 * 1024;
constexpr VkDeviceSize kStagingBlockSize   = 32ull * 1024 * 1024;
constexpr VkDeviceSize kStagingFlushBytes  = 256ull * 1024 * 1024; // Envia os uploads antes de passar disso

// Bloco de memória visível pela CPU, sempre mapeado, alocado linearmente.
struct Arena
{
    struct Block
    {
        VkBuffer      buffer     = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        std::uint8_t* mapped     = nullptr;
        VkDeviceSize  size       = 0;
        VkDeviceSize  used       = 0;
    };

    std::vector<Block> blocks;
    std::size_t        current    = 0;
    VkDeviceSize       block_size = 0;
    VkBufferUsageFlags usage      = 0;
    VkDeviceSize       total_used = 0;

    bool AddBlock(VkDeviceSize size)
    {
        VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        info.size  = size;
        info.usage = usage;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        Block block;
        VmaAllocationInfo result{};
        if (!vk::Check(vmaCreateBuffer(vk::Ctx().allocator, &info, &alloc, &block.buffer, &block.allocation, &result),
                       "vmaCreateBuffer (memória temporária)"))
            return false;
        block.mapped = static_cast<std::uint8_t*>(result.pMappedData);
        block.size   = size;
        blocks.push_back(block);
        return true;
    }

    vk::TransientAllocation Allocate(VkDeviceSize size, VkDeviceSize alignment)
    {
        if (alignment == 0)
            alignment = 1;
        for (; current < blocks.size(); ++current)
        {
            Block& b = blocks[current];
            const VkDeviceSize offset = (b.used + alignment - 1) / alignment * alignment;
            if (offset + size <= b.size)
            {
                b.used = offset + size;
                total_used += size;
                return { b.buffer, offset, b.mapped + offset };
            }
        }
        if (!AddBlock(std::max(block_size, size)))
            return {};
        current = blocks.size() - 1;
        Block& b = blocks[current];
        b.used = size;
        total_used += size;
        return { b.buffer, 0, b.mapped };
    }

    // keep_first: mantém só o primeiro bloco (o staging de um carregamento grande é liberado).
    void Reset(bool keep_first_only)
    {
        if (keep_first_only)
        {
            while (blocks.size() > 1)
            {
                vmaDestroyBuffer(vk::Ctx().allocator, blocks.back().buffer, blocks.back().allocation);
                blocks.pop_back();
            }
        }
        for (Block& b : blocks)
            b.used = 0;
        current    = 0;
        total_used = 0;
    }

    void Destroy()
    {
        for (Block& b : blocks)
            vmaDestroyBuffer(vk::Ctx().allocator, b.buffer, b.allocation);
        blocks.clear();
        current    = 0;
        total_used = 0;
    }
};

struct Frame
{
    VkCommandPool   pool            = VK_NULL_HANDLE;
    VkCommandBuffer cmd             = VK_NULL_HANDLE;
    VkCommandPool   upload_pool     = VK_NULL_HANDLE;
    VkCommandBuffer upload_cmd      = VK_NULL_HANDLE;
    bool            upload_begun    = false;
    VkSemaphore     image_available = VK_NULL_HANDLE;
    VkFence         in_flight       = VK_NULL_HANDLE;
    std::uint64_t   submitted_frame = 0;            // Número do quadro enviado por último neste slot
    Arena           transient;
    Arena           staging;
    std::vector<VkDescriptorPool> descriptor_pools;
    std::size_t     descriptor_pool_index = 0;
};

struct DeferredDestroy
{
    std::uint64_t         frame;
    std::function<void()> destroy;
};

struct DeviceState
{
    vk::Context    ctx;
    bool           initialized = false;
    SDL_Window*    window      = nullptr;

    vkb::Instance  vkb_instance;
    vkb::Device    vkb_device;
    VkSurfaceKHR   surface     = VK_NULL_HANDLE;
    std::string    driver_info;

    vkb::Swapchain           swapchain;
    std::vector<vk::Image>   swapchain_images; // Não são donas da memória
    std::vector<VkSemaphore> render_finished;  // Um por imagem da swapchain
    vk::Image                window_depth;
    bool                     swapchain_dirty = false;
    bool                     full_screen_exclusive_ext = false; // VK_EXT_full_screen_exclusive (Windows)
    bool                     vsync           = true;

    Frame         frames[vk::kFramesInFlight];
    std::uint32_t frame_slot      = 0;
    std::uint64_t frame_number    = 1;          // Quadro sendo gravado (ou o próximo)
    std::uint64_t completed_frame = 0;          // Último quadro que a GPU terminou
    bool          frame_begun     = false;
    bool          image_acquired  = false;
    std::uint32_t image_index     = 0;

    std::vector<DeferredDestroy> deferred;
    std::set<std::string>        warnings;

    glm::vec4     window_clear_color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    std::string   screenshot_path;
};

DeviceState s;
std::atomic<int> s_ValidationMessages{ 0 };

VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data,
                                             void*)
{
    const bool is_error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    if (is_error)
        ++s_ValidationMessages;
    fprintf(stderr, "%s: Vulkan validation: %s\n", is_error ? "ERROR" : "WARNING",
            (data && data->pMessage) ? data->pMessage : "(sem mensagem)");
    return VK_FALSE;
}

bool WantValidation()
{
    if (const char* env = std::getenv("BRANQUINHO_VK_VALIDATION"))
        return env[0] == '1';
#ifdef NDEBUG
    return false;
#else
    return true;
#endif
}

const char* VendorName(std::uint32_t vendor_id)
{
    switch (vendor_id)
    {
        case 0x10DE:  return "NVIDIA";
        case 0x1002:  return "AMD";
        case 0x8086:  return "Intel";
        case 0x13B5:  return "ARM";
        case 0x5143:  return "Qualcomm";
        case 0x106B:  return "Apple";
        case 0x10005: return "Mesa";
        default:      return "Desconhecido";
    }
}

void RunDeferred(bool all)
{
    std::vector<DeferredDestroy> keep;
    std::vector<DeferredDestroy> pending;
    pending.swap(s.deferred);
    for (DeferredDestroy& d : pending)
    {
        if (all || d.frame <= s.completed_frame)
            d.destroy();
        else
            keep.push_back(std::move(d));
    }
    // Destruições pedidas durante as chamadas acima entram depois das que sobraram
    keep.insert(keep.end(), std::make_move_iterator(s.deferred.begin()), std::make_move_iterator(s.deferred.end()));
    s.deferred.swap(keep);
}

// ------------------------------------------------------------- Swapchain ---

void DestroySwapchainResources()
{
    for (VkSemaphore sem : s.render_finished)
        vkDestroySemaphore(s.ctx.device, sem, nullptr);
    s.render_finished.clear();
    std::vector<VkImageView> views;
    for (vk::Image& img : s.swapchain_images)
        views.push_back(img.view);
    if (!views.empty())
        s.swapchain.destroy_image_views(views);
    s.swapchain_images.clear();
    if (s.window_depth.image)
        vk::DestroyImageNow(s.window_depth);
}

bool CreateSwapchain(int width, int height)
{
    vkb::SwapchainBuilder builder(s.vkb_device, s.surface);
    builder.set_desired_format({ VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR })
           .add_fallback_format({ VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR })
           .set_desired_extent(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))
           .set_image_usage_flags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
           .set_desired_min_image_count(vkb::SwapchainBuilder::TRIPLE_BUFFERING)
           .set_old_swapchain(s.swapchain);
#ifdef _WIN32
    // A tela cheia é uma janela sem borda. Sem isto, os drivers do Windows promovem por conta
    // própria a janela que cobre o monitor a "fullscreen exclusive", e cada troca de tela
    // cheia/janela ou de V-Sync (nova swapchain) vira uma troca de modo do monitor: a tela pisca.
    // Com a exclusividade proibida, a apresentação fica com o compositor (independent flip).
    VkSurfaceFullScreenExclusiveInfoEXT exclusive{ VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT };
    exclusive.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;
    if (s.full_screen_exclusive_ext)
        builder.add_pNext(&exclusive);
#endif
    if (s.vsync)
    {
        builder.set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR);
    }
    else
    {
        // Sem V-Sync: IMMEDIATE (pode haver tearing); MAILBOX como alternativa
        builder.set_desired_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR)
               .add_fallback_present_mode(VK_PRESENT_MODE_MAILBOX_KHR)
               .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);
    }

    auto result = builder.build();
    if (!result)
    {
        fprintf(stderr, "ERROR: Vulkan: criação da swapchain falhou (%s).\n", result.error().message().c_str());
        return false;
    }

    DestroySwapchainResources();
    vkb::destroy_swapchain(s.swapchain); // A antiga (já aposentada pela nova)
    s.swapchain = result.value();

    auto images = s.swapchain.get_images();
    auto views  = s.swapchain.get_image_views();
    if (!images || !views)
    {
        fprintf(stderr, "ERROR: Vulkan: imagens da swapchain indisponíveis.\n");
        return false;
    }
    for (std::size_t i = 0; i < images.value().size(); ++i)
    {
        vk::Image img;
        img.image       = images.value()[i];
        img.view        = views.value()[i];
        img.target_view = img.view;
        img.format      = s.swapchain.image_format;
        img.target_format = s.swapchain.image_format;
        img.extent      = s.swapchain.extent;
        img.top_down    = true;
        s.swapchain_images.push_back(img);
    }

    VkSemaphoreCreateInfo sem_info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    s.render_finished.resize(s.swapchain_images.size(), VK_NULL_HANDLE);
    for (VkSemaphore& sem : s.render_finished)
        if (!vk::Check(vkCreateSemaphore(s.ctx.device, &sem_info, nullptr, &sem), "vkCreateSemaphore"))
            return false;

    // Profundidade da janela (usada quando a cena é desenhada direto nela, sem anti-aliasing)
    vk::ImageCreateInfo depth;
    depth.format = s.ctx.depth_format;
    depth.width  = s.swapchain.extent.width;
    depth.height = s.swapchain.extent.height;
    depth.usage  = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!vk::CreateImage(depth, s.window_depth))
        return false;
    s.window_depth.top_down = true;

    s.swapchain_dirty = false;
    return true;
}

// ---------------------------------------------------------------- Quadros ---

bool CreateFrames()
{
    for (Frame& f : s.frames)
    {
        VkCommandPoolCreateInfo pool_info{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pool_info.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pool_info.queueFamilyIndex = s.ctx.queue_family;
        if (!vk::Check(vkCreateCommandPool(s.ctx.device, &pool_info, nullptr, &f.pool), "vkCreateCommandPool") ||
            !vk::Check(vkCreateCommandPool(s.ctx.device, &pool_info, nullptr, &f.upload_pool), "vkCreateCommandPool"))
            return false;

        VkCommandBufferAllocateInfo alloc{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        alloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        alloc.commandPool        = f.pool;
        if (!vk::Check(vkAllocateCommandBuffers(s.ctx.device, &alloc, &f.cmd), "vkAllocateCommandBuffers"))
            return false;
        alloc.commandPool = f.upload_pool;
        if (!vk::Check(vkAllocateCommandBuffers(s.ctx.device, &alloc, &f.upload_cmd), "vkAllocateCommandBuffers"))
            return false;

        VkSemaphoreCreateInfo sem_info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (!vk::Check(vkCreateSemaphore(s.ctx.device, &sem_info, nullptr, &f.image_available), "vkCreateSemaphore"))
            return false;

        VkFenceCreateInfo fence_info{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!vk::Check(vkCreateFence(s.ctx.device, &fence_info, nullptr, &f.in_flight), "vkCreateFence"))
            return false;

        f.transient.block_size = kTransientBlockSize;
        f.transient.usage      = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        f.staging.block_size   = kStagingBlockSize;
        f.staging.usage        = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }
    return true;
}

void DestroyFrames()
{
    for (Frame& f : s.frames)
    {
        f.transient.Destroy();
        f.staging.Destroy();
        for (VkDescriptorPool pool : f.descriptor_pools)
            vkDestroyDescriptorPool(s.ctx.device, pool, nullptr);
        f.descriptor_pools.clear();
        if (f.in_flight)       vkDestroyFence(s.ctx.device, f.in_flight, nullptr);
        if (f.image_available) vkDestroySemaphore(s.ctx.device, f.image_available, nullptr);
        if (f.pool)            vkDestroyCommandPool(s.ctx.device, f.pool, nullptr);
        if (f.upload_pool)     vkDestroyCommandPool(s.ctx.device, f.upload_pool, nullptr);
        f = Frame();
    }
}

void GlobalBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                   VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access)
{
    VkMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    barrier.srcStageMask  = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask  = dst_stage;
    barrier.dstAccessMask = dst_access;
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers    = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

void AcquireWindowImage(Frame& frame)
{
    s.image_acquired = false;
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(s.window, &width, &height);
    if (width <= 0 || height <= 0)
        return; // Janela minimizada: o quadro roda sem imagem da janela

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (s.swapchain_dirty ||
            s.swapchain.extent.width != static_cast<std::uint32_t>(width) ||
            s.swapchain.extent.height != static_cast<std::uint32_t>(height))
        {
            vkDeviceWaitIdle(s.ctx.device);
            if (!CreateSwapchain(width, height))
                return;
        }
        const VkResult acquired = vkAcquireNextImageKHR(s.ctx.device, s.swapchain.swapchain, UINT64_MAX,
                                                        frame.image_available, VK_NULL_HANDLE, &s.image_index);
        if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR)
        {
            s.image_acquired = true;
            s.swapchain_images[s.image_index].layout = VK_IMAGE_LAYOUT_UNDEFINED; // Conteúdo anterior descartado
            return;
        }
        if (acquired != VK_ERROR_OUT_OF_DATE_KHR)
        {
            vk::Check(acquired, "vkAcquireNextImageKHR");
            return;
        }
        s.swapchain_dirty = true;
    }
}

void BeginFrame()
{
    if (s.frame_begun)
        return;
    Frame& frame = s.frames[s.frame_slot];
    vkWaitForFences(s.ctx.device, 1, &frame.in_flight, VK_TRUE, UINT64_MAX);
    s.completed_frame = std::max(s.completed_frame, frame.submitted_frame);
    RunDeferred(false);

    frame.transient.Reset(false);
    frame.staging.Reset(true);
    for (VkDescriptorPool pool : frame.descriptor_pools)
        vkResetDescriptorPool(s.ctx.device, pool, 0);
    frame.descriptor_pool_index = 0;
    vkResetCommandPool(s.ctx.device, frame.pool, 0);
    vkResetCommandPool(s.ctx.device, frame.upload_pool, 0);
    frame.upload_begun = false;

    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(frame.cmd, &begin);
    s.frame_begun = true;
    vk::ResetBoundPipelineState();

    AcquireWindowImage(frame);
}

void EndUploadCmd(Frame& frame)
{
    // Tudo o que foi copiado fica visível para o quadro (e os seguintes)
    GlobalBarrier(frame.upload_cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vkEndCommandBuffer(frame.upload_cmd);
}

// Uploads grandes (carregamento): envia e espera, liberando o staging do quadro.
void FlushUploadsNow()
{
    Frame& frame = s.frames[s.frame_slot];
    if (!frame.upload_begun)
        return;
    EndUploadCmd(frame);
    VkCommandBufferSubmitInfo cmd_info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    cmd_info.commandBuffer = frame.upload_cmd;
    VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos    = &cmd_info;
    vk::Check(vkQueueSubmit2(s.ctx.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2 (uploads)");
    vkQueueWaitIdle(s.ctx.queue);
    vkResetCommandPool(s.ctx.device, frame.upload_pool, 0);
    frame.staging.Reset(true);
    frame.upload_begun = false;
}

void WritePpm(const std::string& path, const std::uint8_t* pixels, std::uint32_t width, std::uint32_t height,
              VkDeviceSize row_pitch, bool bgra)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
    {
        fprintf(stderr, "ERROR: não foi possível gravar a captura \"%s\".\n", path.c_str());
        return;
    }
    std::fprintf(f, "P6 %u %u 255\n", width, height);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(width) * 3);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint8_t* src = pixels + y * row_pitch;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            row[x * 3 + 0] = src[x * 4 + (bgra ? 2 : 0)];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + (bgra ? 0 : 2)];
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    printf("Captura gravada em %s\n", path.c_str());
}

} // namespace

// ============================================================ gfx::vk:: ===

namespace vk
{

const Context& Ctx()
{
    return s.ctx;
}

bool IsInitialized()
{
    return s.initialized;
}

bool Check(VkResult result, const char* what)
{
    if (result == VK_SUCCESS)
        return true;
    fprintf(stderr, "ERROR: Vulkan: %s falhou (%s).\n", what, ResultName(result));
    return false;
}

bool ReadCacheFile(const std::string& name, std::vector<std::uint8_t>& out)
{
    std::ifstream file("shader_cache/" + name, std::ios::binary);
    if (!file)
        return false;
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !out.empty();
}

void WriteCacheFile(const std::string& name, const std::vector<std::uint8_t>& data)
{
    std::error_code ec;
    std::filesystem::create_directories("shader_cache", ec);
    const std::string path = "shader_cache/" + name;
    const std::string temp = path + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file)
            return;
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!file)
            return;
    }
    std::filesystem::rename(temp, path, ec); // Troca atômica: um cache truncado nunca é lido
}

void WarnOnce(const std::string& message)
{
    if (s.warnings.insert(message).second)
        fprintf(stderr, "WARNING: Vulkan: %s\n", message.c_str());
}

const char* ResultName(VkResult result)
{
    switch (result)
    {
        case VK_SUCCESS:                        return "VK_SUCCESS";
        case VK_NOT_READY:                      return "VK_NOT_READY";
        case VK_TIMEOUT:                        return "VK_TIMEOUT";
        case VK_SUBOPTIMAL_KHR:                 return "VK_SUBOPTIMAL_KHR";
        case VK_ERROR_OUT_OF_HOST_MEMORY:       return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:     return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED:    return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST:              return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_LAYER_NOT_PRESENT:        return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT:    return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT:      return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER:      return "VK_ERROR_INCOMPATIBLE_DRIVER";
        case VK_ERROR_OUT_OF_POOL_MEMORY:       return "VK_ERROR_OUT_OF_POOL_MEMORY";
        case VK_ERROR_FRAGMENTED_POOL:          return "VK_ERROR_FRAGMENTED_POOL";
        case VK_ERROR_SURFACE_LOST_KHR:         return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR:          return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
        default:                                return "VkResult desconhecido";
    }
}

std::uint64_t FrameNumber()
{
    return s.frame_number;
}

std::uint64_t CompletedFrame()
{
    for (const Frame& f : s.frames)
        if (f.submitted_frame > s.completed_frame && vkGetFenceStatus(s.ctx.device, f.in_flight) == VK_SUCCESS)
            s.completed_frame = f.submitted_frame;
    return s.completed_frame;
}

VkCommandBuffer FrameCmd()
{
    BeginFrame();
    return s.frames[s.frame_slot].cmd;
}

void DeferDestroy(std::function<void()> destroy)
{
    if (!s.initialized)
    {
        destroy();
        return;
    }
    s.deferred.push_back({ s.frame_number, std::move(destroy) });
}

TransientAllocation AllocateTransient(VkDeviceSize size, VkDeviceSize alignment)
{
    BeginFrame();
    return s.frames[s.frame_slot].transient.Allocate(size, alignment);
}

TransientAllocation AllocateStaging(VkDeviceSize size)
{
    BeginFrame();
    Frame& frame = s.frames[s.frame_slot];
    if (frame.staging.total_used + size > kStagingFlushBytes)
        FlushUploadsNow();
    return frame.staging.Allocate(size, 16);
}

VkCommandBuffer UploadCmd()
{
    BeginFrame();
    Frame& frame = s.frames[s.frame_slot];
    if (!frame.upload_begun)
    {
        VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(frame.upload_cmd, &begin);
        // Espera os quadros anteriores (na ordem da fila) antes de sobrescrever recursos
        GlobalBarrier(frame.upload_cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        frame.upload_begun = true;
    }
    return frame.upload_cmd;
}

Image* WindowColorImage()
{
    BeginFrame();
    return s.image_acquired ? &s.swapchain_images[s.image_index] : nullptr;
}

Image* WindowDepthImage()
{
    BeginFrame();
    return (s.image_acquired && s.window_depth.image) ? &s.window_depth : nullptr;
}

void SetWindowClearColor(const glm::vec4& color)
{
    s.window_clear_color = color;
}

VkDescriptorSet AllocateDescriptorSet(VkDescriptorSetLayout layout)
{
    BeginFrame();
    Frame& frame = s.frames[s.frame_slot];
    for (;;)
    {
        if (frame.descriptor_pool_index >= frame.descriptor_pools.size())
        {
            const VkDescriptorPoolSize sizes[] = {
                { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         4096 },
                { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192 },
            };
            VkDescriptorPoolCreateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
            info.maxSets       = 4096;
            info.poolSizeCount = 2;
            info.pPoolSizes    = sizes;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            if (!Check(vkCreateDescriptorPool(s.ctx.device, &info, nullptr, &pool), "vkCreateDescriptorPool"))
                return VK_NULL_HANDLE;
            frame.descriptor_pools.push_back(pool);
        }
        VkDescriptorSetAllocateInfo alloc{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        alloc.descriptorPool     = frame.descriptor_pools[frame.descriptor_pool_index];
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts        = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult result = vkAllocateDescriptorSets(s.ctx.device, &alloc, &set);
        if (result == VK_SUCCESS)
            return set;
        if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL)
        {
            Check(result, "vkAllocateDescriptorSets");
            return VK_NULL_HANDLE;
        }
        ++frame.descriptor_pool_index;
    }
}

} // namespace vk

// =============================================================== gfx:: ===

bool InitializeDevice(SDL_Window* window)
{
    if (s.initialized)
        return true;
    s.window = window;

    // 1. Loader: vulkan-1.dll / libvulkan.so.1, instalado com o driver da GPU
    if (volkInitialize() != VK_SUCCESS)
    {
        fprintf(stderr, "ERROR: Vulkan não está disponível (driver da GPU sem suporte ou loader ausente).\n");
        return false;
    }

    // 2. Instância (+ validation layers e mensagens de depuração). As extensões de superfície
    //    são as que a SDL pede para a plataforma da janela (Win32, X11 ou Wayland).
    vkb::InstanceBuilder instance_builder(vkGetInstanceProcAddr);
    instance_builder.set_app_name("Branquinho Simulator")
                    .set_engine_name("Branquinho")
                    .require_api_version(1, 3, 0)
                    .set_headless(true);
    Uint32 surface_ext_count = 0;
    const char* const* surface_exts = SDL_Vulkan_GetInstanceExtensions(&surface_ext_count);
    if (!surface_exts)
    {
        fprintf(stderr, "ERROR: Vulkan: a janela não suporta Vulkan (%s).\n", SDL_GetError());
        return false;
    }
    for (Uint32 i = 0; i < surface_ext_count; ++i)
        instance_builder.enable_extension(surface_exts[i]);
    // Necessária para VK_EXT_full_screen_exclusive (opcional, ver CreateSwapchain)
    bool surface_caps2 = false;
    if (auto system = vkb::SystemInfo::get_system_info(vkGetInstanceProcAddr))
    {
        surface_caps2 = system->is_extension_available(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        if (surface_caps2)
            instance_builder.enable_extension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    }
    if (WantValidation())
    {
        auto system = vkb::SystemInfo::get_system_info(vkGetInstanceProcAddr);
        if (system && system->validation_layers_available)
        {
            instance_builder.request_validation_layers(true)
                            .set_debug_callback(DebugCallback)
                            .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
                            .set_debug_messenger_type(VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                                      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT);
            s.ctx.validation = true;
        }
        else
        {
            fprintf(stderr, "WARNING: validation layers do Vulkan não encontradas (instale o Vulkan SDK); "
                            "seguindo sem validação.\n");
        }
    }
    auto instance = instance_builder.build();
    if (!instance)
    {
        fprintf(stderr, "ERROR: Vulkan: criação da instância falhou (%s).\n", instance.error().message().c_str());
        return false;
    }
    s.vkb_instance  = instance.value();
    s.ctx.instance  = s.vkb_instance.instance;
    volkLoadInstance(s.ctx.instance);

    // 3. Superfície da janela
    if (!SDL_Vulkan_CreateSurface(window, s.ctx.instance, nullptr, &s.surface))
    {
        fprintf(stderr, "ERROR: Vulkan: criação da superfície da janela falhou (%s).\n", SDL_GetError());
        return false;
    }

    // 4. GPU: Vulkan 1.3, dynamic rendering, synchronization2, gl_ClipDistance
    //    (reflexo da água), anisotropia e push constants de 256 bytes
    VkPhysicalDeviceVulkan13Features features_13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    features_13.dynamicRendering = VK_TRUE;
    features_13.synchronization2 = VK_TRUE;
    features_13.shaderDemoteToHelperInvocation = VK_TRUE; // "discard" no SPIR-V 1.6 (obrigatório no Vulkan 1.3)
    VkPhysicalDeviceFeatures features{};
    features.shaderClipDistance = VK_TRUE;
    features.samplerAnisotropy  = VK_TRUE;

    vkb::PhysicalDeviceSelector selector(s.vkb_instance);
    selector.set_surface(s.surface)
            .set_minimum_version(1, 3)
            .set_required_features(features)
            .set_required_features_13(features_13)
            .prefer_gpu_device_type(vkb::PreferredDeviceType::discrete);
    auto candidates = selector.select_devices();
    if (!candidates || candidates.value().empty())
    {
        fprintf(stderr, "ERROR: Vulkan: nenhuma GPU com Vulkan 1.3 e os recursos necessários (%s).\n",
                candidates ? "lista vazia" : candidates.error().message().c_str());
        return false;
    }
    vkb::PhysicalDevice physical;
    bool found = false;
    for (const vkb::PhysicalDevice& candidate : candidates.value())
    {
        if (candidate.properties.limits.maxPushConstantsSize >= vk::kRequiredPushConstantBytes)
        {
            physical = candidate;
            found    = true;
            break;
        }
    }
    if (!found)
    {
        fprintf(stderr, "ERROR: Vulkan: nenhuma GPU oferece %u bytes de push constants.\n", vk::kRequiredPushConstantBytes);
        return false;
    }

    // Opcionais: linhas largas (overlay do editor de terreno) e profundidade [-1, 1]
    VkPhysicalDeviceFeatures optional{};
    optional.wideLines = VK_TRUE;
    const bool wide_lines = physical.enable_features_if_present(optional);
    s.ctx.features           = features;
    s.ctx.features.wideLines = wide_lines ? VK_TRUE : VK_FALSE;

    VkPhysicalDeviceDepthClipControlFeaturesEXT clip_control{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT };
    clip_control.depthClipControl = VK_TRUE;
    s.ctx.depth_clip_control = physical.enable_extension_if_present(VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME) &&
                               physical.enable_extension_features_if_present(clip_control);
    if (!s.ctx.depth_clip_control)
        fprintf(stderr, "WARNING: Vulkan: GPU sem VK_EXT_depth_clip_control; a cena 3D terá a profundidade cortada.\n");
#ifdef _WIN32
    s.full_screen_exclusive_ext = surface_caps2 &&
                                  physical.enable_extension_if_present(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
    if (!s.full_screen_exclusive_ext)
        fprintf(stderr, "WARNING: Vulkan: sem VK_EXT_full_screen_exclusive; a tela pode piscar ao trocar tela cheia ou V-Sync.\n");
#else
    (void)surface_caps2;
#endif

    // 5. Device e fila (gráficos + apresentação)
    vkb::DeviceBuilder device_builder(physical);
    auto device = device_builder.build();
    if (!device)
    {
        fprintf(stderr, "ERROR: Vulkan: criação do device falhou (%s).\n", device.error().message().c_str());
        return false;
    }
    s.vkb_device           = device.value();
    s.ctx.device           = s.vkb_device.device;
    s.ctx.physical_device  = physical.physical_device;
    s.ctx.properties       = physical.properties;
    volkLoadDevice(s.ctx.device);

    auto queue        = s.vkb_device.get_queue(vkb::QueueType::graphics);
    auto queue_family = s.vkb_device.get_queue_index(vkb::QueueType::graphics);
    if (!queue || !queue_family)
    {
        fprintf(stderr, "ERROR: Vulkan: fila de gráficos indisponível.\n");
        return false;
    }
    s.ctx.queue        = queue.value();
    s.ctx.queue_family = queue_family.value();
    VkBool32 can_present = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(s.ctx.physical_device, s.ctx.queue_family, s.surface, &can_present);
    if (!can_present)
    {
        fprintf(stderr, "ERROR: Vulkan: a fila de gráficos não apresenta nesta janela (filas separadas não suportadas).\n");
        return false;
    }

    VkPhysicalDeviceDriverProperties driver{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 props2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
    props2.pNext = &driver;
    vkGetPhysicalDeviceProperties2(s.ctx.physical_device, &props2);
    s.driver_info = std::string(driver.driverName) + " " + driver.driverInfo;

    // 6. Alocador de memória (VMA)
    VmaAllocatorCreateInfo allocator_info{};
    allocator_info.vulkanApiVersion = VK_API_VERSION_1_3;
    allocator_info.physicalDevice   = s.ctx.physical_device;
    allocator_info.device           = s.ctx.device;
    allocator_info.instance         = s.ctx.instance;
    VmaVulkanFunctions vma_functions{};
    if (!vk::Check(vmaImportVulkanFunctionsFromVolk(&allocator_info, &vma_functions), "vmaImportVulkanFunctionsFromVolk"))
        return false;
    allocator_info.pVulkanFunctions = &vma_functions;
    if (!vk::Check(vmaCreateAllocator(&allocator_info, &s.ctx.allocator), "vmaCreateAllocator"))
        return false;

    // 7. Cache de pipelines do driver (dados incompatíveis são ignorados pelo próprio driver)
    {
        std::vector<std::uint8_t> data;
        vk::ReadCacheFile("pipelines.bin", data);
        VkPipelineCacheCreateInfo cache_info{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
        cache_info.initialDataSize = data.size();
        cache_info.pInitialData    = data.empty() ? nullptr : data.data();
        if (vkCreatePipelineCache(s.ctx.device, &cache_info, nullptr, &s.ctx.pipeline_cache) != VK_SUCCESS)
        {
            cache_info.initialDataSize = 0;
            cache_info.pInitialData    = nullptr;
            vkCreatePipelineCache(s.ctx.device, &cache_info, nullptr, &s.ctx.pipeline_cache);
        }
    }

    // 8. Swapchain e quadros em voo
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    if (!CreateSwapchain(width > 0 ? width : 1, height > 0 ? height : 1) || !CreateFrames())
        return false;

    s.initialized = true;
    vk::InitTextures();
    printf("Vulkan: %s (%s), validation layers %s, depth_clip_control %s\n", s.ctx.properties.deviceName,
           s.driver_info.c_str(), s.ctx.validation ? "ativas" : "desligadas",
           s.ctx.depth_clip_control ? "sim" : "não");
    return true;
}

void ShutdownDevice()
{
    if (s.ctx.device)
    {
        if (s.frame_begun)
        {
            // Envia o quadro em aberto (sem apresentar) para consumir o semáforo da imagem adquirida
            Frame& frame = s.frames[s.frame_slot];
            vk::EndPass();
            if (frame.upload_begun)
                EndUploadCmd(frame);
            vkEndCommandBuffer(frame.cmd);
            VkCommandBufferSubmitInfo cmds[2] = { { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO },
                                                  { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO } };
            std::uint32_t cmd_count = 0;
            if (frame.upload_begun)
                cmds[cmd_count++].commandBuffer = frame.upload_cmd;
            cmds[cmd_count++].commandBuffer = frame.cmd;
            VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
            wait.semaphore = frame.image_available;
            wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
            submit.waitSemaphoreInfoCount = s.image_acquired ? 1u : 0u;
            submit.pWaitSemaphoreInfos    = &wait;
            submit.commandBufferInfoCount = cmd_count;
            submit.pCommandBufferInfos    = cmds;
            vkQueueSubmit2(s.ctx.queue, 1, &submit, VK_NULL_HANDLE);
            s.frame_begun = false;
        }
        vkDeviceWaitIdle(s.ctx.device);

        vk::ShutdownPipelines();
        if (s.ctx.pipeline_cache)
        {
            std::size_t size = 0;
            if (vkGetPipelineCacheData(s.ctx.device, s.ctx.pipeline_cache, &size, nullptr) == VK_SUCCESS && size > 0)
            {
                std::vector<std::uint8_t> data(size);
                if (vkGetPipelineCacheData(s.ctx.device, s.ctx.pipeline_cache, &size, data.data()) == VK_SUCCESS)
                {
                    data.resize(size);
                    vk::WriteCacheFile("pipelines.bin", data);
                }
            }
            vkDestroyPipelineCache(s.ctx.device, s.ctx.pipeline_cache, nullptr);
        }
        vk::ShutdownPrograms();
        vk::ShutdownRenderTargets();
        vk::ShutdownTextures();
        vk::ShutdownBuffers();
        vk::ShutdownUniformBuffers();
        RunDeferred(true);

        DestroyFrames();
        DestroySwapchainResources();
        vkb::destroy_swapchain(s.swapchain);
        s.swapchain = vkb::Swapchain();
        if (s.ctx.allocator)
            vmaDestroyAllocator(s.ctx.allocator);
        vkb::destroy_device(s.vkb_device);
    }
    if (s.surface)
        vkb::destroy_surface(s.vkb_instance, s.surface);
    if (s.ctx.instance)
        vkb::destroy_instance(s.vkb_instance);
    ShutdownSpirvCompiler();
    s = DeviceState();
}

void Present()
{
    if (!s.initialized)
        return;
    BeginFrame();
    Frame& frame = s.frames[s.frame_slot];
    VkCommandBuffer cmd = frame.cmd;
    vk::EndPass();

    // Captura: imagem da janela copiada para a CPU depois do quadro
    VkBuffer      readback_buffer = VK_NULL_HANDLE;
    VmaAllocation readback_alloc  = VK_NULL_HANDLE;
    std::string   screenshot_path;

    if (s.image_acquired)
    {
        vk::Image& image = s.swapchain_images[s.image_index];
        if (image.layout == VK_IMAGE_LAYOUT_UNDEFINED)
        {
            // Nada desenhado na janela neste quadro: limpa com a última cor de Clear
            vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkClearColorValue color = { { s.window_clear_color.r, s.window_clear_color.g,
                                          s.window_clear_color.b, s.window_clear_color.a } };
            VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdClearColorImage(cmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
        }

        if (!s.screenshot_path.empty())
        {
            VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            info.size  = static_cast<VkDeviceSize>(image.extent.width) * image.extent.height * 4;
            info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            VmaAllocationCreateInfo alloc{};
            alloc.usage = VMA_MEMORY_USAGE_AUTO;
            alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            if (vk::Check(vmaCreateBuffer(s.ctx.allocator, &info, &alloc, &readback_buffer, &readback_alloc, nullptr),
                          "vmaCreateBuffer (captura)"))
            {
                vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                VkBufferImageCopy region{};
                region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                region.imageExtent      = { image.extent.width, image.extent.height, 1 };
                vkCmdCopyImageToBuffer(cmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_buffer, 1, &region);
                screenshot_path = s.screenshot_path;
            }
            s.screenshot_path.clear();
        }

        vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }

    if (frame.upload_begun)
        EndUploadCmd(frame);
    vkEndCommandBuffer(cmd);

    VkCommandBufferSubmitInfo cmds[2] = { { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO },
                                          { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO } };
    std::uint32_t cmd_count = 0;
    if (frame.upload_begun)
        cmds[cmd_count++].commandBuffer = frame.upload_cmd;
    cmds[cmd_count++].commandBuffer = cmd;

    VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    wait.semaphore = frame.image_available;
    wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSemaphoreSubmitInfo signal{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    if (s.image_acquired)
        signal.semaphore = s.render_finished[s.image_index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    submit.waitSemaphoreInfoCount   = s.image_acquired ? 1u : 0u;
    submit.pWaitSemaphoreInfos      = &wait;
    submit.commandBufferInfoCount   = cmd_count;
    submit.pCommandBufferInfos      = cmds;
    submit.signalSemaphoreInfoCount = s.image_acquired ? 1u : 0u;
    submit.pSignalSemaphoreInfos    = &signal;
    vkResetFences(s.ctx.device, 1, &frame.in_flight);
    vk::Check(vkQueueSubmit2(s.ctx.queue, 1, &submit, frame.in_flight), "vkQueueSubmit2");
    frame.submitted_frame = s.frame_number;

    if (s.image_acquired)
    {
        VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores    = &s.render_finished[s.image_index];
        present.swapchainCount     = 1;
        present.pSwapchains        = &s.swapchain.swapchain;
        present.pImageIndices      = &s.image_index;
        const VkResult presented = vkQueuePresentKHR(s.ctx.queue, &present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
            s.swapchain_dirty = true;
        else if (presented != VK_SUCCESS)
            vk::Check(presented, "vkQueuePresentKHR");
    }

    if (readback_buffer)
    {
        vkWaitForFences(s.ctx.device, 1, &frame.in_flight, VK_TRUE, UINT64_MAX);
        VmaAllocationInfo info{};
        vmaGetAllocationInfo(s.ctx.allocator, readback_alloc, &info);
        vmaInvalidateAllocation(s.ctx.allocator, readback_alloc, 0, VK_WHOLE_SIZE);
        const vk::Image& image = s.swapchain_images[s.image_index];
        const bool bgra = image.format == VK_FORMAT_B8G8R8A8_UNORM || image.format == VK_FORMAT_B8G8R8A8_SRGB;
        WritePpm(screenshot_path, static_cast<const std::uint8_t*>(info.pMappedData), image.extent.width,
                 image.extent.height, static_cast<VkDeviceSize>(image.extent.width) * 4, bgra);
        vmaDestroyBuffer(s.ctx.allocator, readback_buffer, readback_alloc);
    }

    s.frame_begun    = false;
    s.image_acquired = false;
    ++s.frame_number;
    s.frame_slot = (s.frame_slot + 1) % vk::kFramesInFlight;
}

void SetVsync(bool enabled)
{
    if (s.vsync != enabled)
    {
        s.vsync           = enabled;
        s.swapchain_dirty = true;
    }
}

void SaveScreenshotOnNextPresent(const std::string& path)
{
    s.screenshot_path = path;
}

DeviceInfo GetDeviceInfo()
{
    DeviceInfo info;
    if (!s.initialized)
        return info;
    const std::uint32_t v = s.ctx.properties.apiVersion;
    info.vendor           = VendorName(s.ctx.properties.vendorID);
    info.renderer         = s.ctx.properties.deviceName;
    info.api              = "Vulkan " + std::to_string(VK_API_VERSION_MAJOR(v)) + "." +
                            std::to_string(VK_API_VERSION_MINOR(v)) + "." + std::to_string(VK_API_VERSION_PATCH(v)) +
                            " (" + s.driver_info + ")";
    info.shading_language = "SPIR-V 1.6";
    return info;
}

void WaitIdle()
{
    if (s.ctx.device)
        vkDeviceWaitIdle(s.ctx.device);
}

bool CheckErrors(const char* where)
{
    const int count = s_ValidationMessages.exchange(0);
    if (count > 0)
        fprintf(stderr, "ERROR: %d erro(s) de validação do Vulkan até %s\n", count, where);
    return count > 0;
}

} // namespace gfx
