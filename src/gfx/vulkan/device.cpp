// ============================================================================
// gfx/vulkan/device.cpp - Instância, device, swapchain e quadros (backend Vulkan)
//
// - Vulkan 1.3 com dynamic rendering e synchronization2 (sem VkRenderPass);
// - validation layers ligadas no Debug quando instaladas (Vulkan SDK / pacote
//   vulkan-validationlayers); a variável de ambiente BRANQUINHO_VK_VALIDATION=0/1
//   força desligar/ligar em qualquer build;
// - dois quadros em voo; o quadro começa ao adquirir a imagem da swapchain em
//   gfx::Present e termina com a apresentação. A swapchain é recriada quando o
//   tamanho da janela ou o V-Sync mudam.
// ============================================================================

#include "gfx/device.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <VkBootstrap.h>
#include <GLFW/glfw3.h>

#include "context.h"

namespace gfx
{

namespace
{

struct Frame
{
    VkCommandPool   pool            = VK_NULL_HANDLE;
    VkCommandBuffer cmd             = VK_NULL_HANDLE;
    VkSemaphore     image_available = VK_NULL_HANDLE;
    VkFence         in_flight       = VK_NULL_HANDLE;
};

struct DeviceState
{
    vk::Context    ctx;
    bool           initialized = false;
    GLFWwindow*    window      = nullptr;

    vkb::Instance  vkb_instance;
    vkb::Device    vkb_device;
    VkSurfaceKHR   surface     = VK_NULL_HANDLE;
    std::string    driver_info;

    vkb::Swapchain           swapchain;
    std::vector<VkImage>     swapchain_images;
    std::vector<VkImageView> swapchain_views;
    std::vector<VkSemaphore> render_finished; // Um por imagem da swapchain
    bool                     swapchain_dirty = false;
    bool                     vsync           = true;

    Frame         frames[vk::kFramesInFlight];
    std::uint32_t frame_index = 0;

    glm::vec4     window_clear_color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
};

DeviceState s;
std::atomic<int> s_ValidationMessages{ 0 };

bool Check(VkResult result, const char* what)
{
    if (result == VK_SUCCESS)
        return true;
    fprintf(stderr, "ERROR: Vulkan: %s falhou (%s).\n", what, vk::ResultName(result));
    return false;
}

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

// ------------------------------------------------------------- Swapchain ---

void DestroySwapchainResources()
{
    for (VkSemaphore sem : s.render_finished)
        vkDestroySemaphore(s.ctx.device, sem, nullptr);
    s.render_finished.clear();
    if (!s.swapchain_views.empty())
        s.swapchain.destroy_image_views(s.swapchain_views);
    s.swapchain_views.clear();
    s.swapchain_images.clear();
}

bool CreateSwapchain(int width, int height)
{
    vkb::SwapchainBuilder builder(s.vkb_device, s.surface);
    builder.set_desired_format({ VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR })
           .add_fallback_format({ VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR })
           .set_desired_extent(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))
           .set_image_usage_flags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
           .set_desired_min_image_count(vkb::SwapchainBuilder::TRIPLE_BUFFERING)
           .set_old_swapchain(s.swapchain);
    if (s.vsync)
    {
        builder.set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR);
    }
    else
    {
        // Sem V-Sync: como glfwSwapInterval(0) (pode haver tearing); MAILBOX como alternativa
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
    s.swapchain_images = images.value();
    s.swapchain_views  = views.value();

    VkSemaphoreCreateInfo sem_info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    s.render_finished.resize(s.swapchain_images.size(), VK_NULL_HANDLE);
    for (VkSemaphore& sem : s.render_finished)
        if (!Check(vkCreateSemaphore(s.ctx.device, &sem_info, nullptr, &sem), "vkCreateSemaphore"))
            return false;

    s.swapchain_dirty = false;
    return true;
}

bool RecreateSwapchain(int width, int height)
{
    vkDeviceWaitIdle(s.ctx.device);
    return CreateSwapchain(width, height);
}

// ---------------------------------------------------------------- Quadros ---

bool CreateFrames()
{
    for (Frame& f : s.frames)
    {
        VkCommandPoolCreateInfo pool_info{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pool_info.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pool_info.queueFamilyIndex = s.ctx.queue_family;
        if (!Check(vkCreateCommandPool(s.ctx.device, &pool_info, nullptr, &f.pool), "vkCreateCommandPool"))
            return false;

        VkCommandBufferAllocateInfo alloc{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        alloc.commandPool        = f.pool;
        alloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        if (!Check(vkAllocateCommandBuffers(s.ctx.device, &alloc, &f.cmd), "vkAllocateCommandBuffers"))
            return false;

        VkSemaphoreCreateInfo sem_info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (!Check(vkCreateSemaphore(s.ctx.device, &sem_info, nullptr, &f.image_available), "vkCreateSemaphore"))
            return false;

        VkFenceCreateInfo fence_info{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!Check(vkCreateFence(s.ctx.device, &fence_info, nullptr, &f.in_flight), "vkCreateFence"))
            return false;
    }
    return true;
}

void DestroyFrames()
{
    for (Frame& f : s.frames)
    {
        if (f.in_flight)       vkDestroyFence(s.ctx.device, f.in_flight, nullptr);
        if (f.image_available) vkDestroySemaphore(s.ctx.device, f.image_available, nullptr);
        if (f.pool)            vkDestroyCommandPool(s.ctx.device, f.pool, nullptr);
        f = Frame();
    }
}

void ImageBarrier(VkCommandBuffer cmd, VkImage image,
                  VkImageLayout old_layout, VkImageLayout new_layout,
                  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                  VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access)
{
    VkImageMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    barrier.srcStageMask        = src_stage;
    barrier.srcAccessMask       = src_access;
    barrier.dstStageMask        = dst_stage;
    barrier.dstAccessMask       = dst_access;
    barrier.oldLayout           = old_layout;
    barrier.newLayout           = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image               = image;
    barrier.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers    = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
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

void SetWindowClearColor(const glm::vec4& color)
{
    s.window_clear_color = color;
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
        case VK_ERROR_SURFACE_LOST_KHR:         return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR:          return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
        default:                                return "VkResult desconhecido";
    }
}

} // namespace vk

// =============================================================== gfx:: ===

Backend GetBackend()
{
    return Backend::Vulkan;
}

const char* GetBackendName()
{
    return "Vulkan";
}

void ConfigureWindowHints()
{
    // Sem contexto OpenGL: a superfície Vulkan é criada sobre a janela
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
}

bool InitializeDevice(GLFWwindow* window)
{
    if (s.initialized)
        return true;
    s.window = window;

    // 1. Loader: vulkan-1.dll / libvulkan.so.1, instalado com o driver da GPU
    if (volkInitialize() != VK_SUCCESS || !glfwVulkanSupported())
    {
        fprintf(stderr, "ERROR: Vulkan não está disponível (driver da GPU sem suporte ou loader ausente).\n");
        return false;
    }

    // 2. Instância (+ validation layers e mensagens de depuração)
    vkb::InstanceBuilder instance_builder(vkGetInstanceProcAddr);
    instance_builder.set_app_name("Branquinho Simulator")
                    .set_engine_name("Branquinho")
                    .require_api_version(1, 3, 0);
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
                                                      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);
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
    if (!Check(glfwCreateWindowSurface(s.ctx.instance, window, nullptr, &s.surface), "glfwCreateWindowSurface"))
        return false;

    // 4. GPU: Vulkan 1.3, dynamic rendering, synchronization2, gl_ClipDistance
    //    (reflexo da água), anisotropia e push constants de 256 bytes
    VkPhysicalDeviceVulkan13Features features_13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    features_13.dynamicRendering = VK_TRUE;
    features_13.synchronization2 = VK_TRUE;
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

    // Opcionais: linhas largas (overlay do editor de terreno)
    VkPhysicalDeviceFeatures optional{};
    optional.wideLines = VK_TRUE;
    const bool wide_lines = physical.enable_features_if_present(optional);
    s.ctx.features           = features;
    s.ctx.features.wideLines = wide_lines ? VK_TRUE : VK_FALSE;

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

    // 6. Swapchain e quadros em voo
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    if (!CreateSwapchain(width > 0 ? width : 1, height > 0 ? height : 1) || !CreateFrames())
        return false;

    s.initialized = true;
    printf("Vulkan: %s (%s), validation layers %s\n", s.ctx.properties.deviceName, s.driver_info.c_str(),
           s.ctx.validation ? "ativas" : "desligadas");
    return true;
}

void ShutdownDevice()
{
    if (s.ctx.device)
    {
        vkDeviceWaitIdle(s.ctx.device);
        DestroyFrames();
        DestroySwapchainResources();
        vkb::destroy_swapchain(s.swapchain);
        s.swapchain = vkb::Swapchain();
        vkb::destroy_device(s.vkb_device);
    }
    if (s.surface)
        vkb::destroy_surface(s.vkb_instance, s.surface);
    if (s.ctx.instance)
        vkb::destroy_instance(s.vkb_instance);
    s = DeviceState();
}

void Present(GLFWwindow* window)
{
    if (!s.initialized)
        return;

    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    if (width <= 0 || height <= 0)
        return; // Janela minimizada: nada a apresentar

    if (s.swapchain_dirty ||
        s.swapchain.extent.width != static_cast<std::uint32_t>(width) ||
        s.swapchain.extent.height != static_cast<std::uint32_t>(height))
    {
        if (!RecreateSwapchain(width, height))
            return;
    }

    Frame& frame = s.frames[s.frame_index];
    vkWaitForFences(s.ctx.device, 1, &frame.in_flight, VK_TRUE, UINT64_MAX);

    std::uint32_t image_index = 0;
    VkResult acquired = vkAcquireNextImageKHR(s.ctx.device, s.swapchain.swapchain, UINT64_MAX,
                                              frame.image_available, VK_NULL_HANDLE, &image_index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
    {
        s.swapchain_dirty = true;
        return;
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
    {
        Check(acquired, "vkAcquireNextImageKHR");
        return;
    }
    vkResetFences(s.ctx.device, 1, &frame.in_flight);

    // Gravação: por enquanto só limpa a janela (os draws entram nos próximos passos da Fase 3)
    vkResetCommandPool(s.ctx.device, frame.pool, 0);
    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(frame.cmd, &begin);

    VkImage image = s.swapchain_images[image_index];
    ImageBarrier(frame.cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    VkRenderingAttachmentInfo color{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    color.imageView   = s.swapchain_views[image_index];
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = { { s.window_clear_color.r, s.window_clear_color.g,
                                 s.window_clear_color.b, s.window_clear_color.a } };
    VkRenderingInfo rendering{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea           = { { 0, 0 }, s.swapchain.extent };
    rendering.layerCount           = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments    = &color;
    vkCmdBeginRendering(frame.cmd, &rendering);
    vkCmdEndRendering(frame.cmd);

    ImageBarrier(frame.cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_NONE, 0);
    vkEndCommandBuffer(frame.cmd);

    VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    wait.semaphore = frame.image_available;
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
    signal.semaphore = s.render_finished[image_index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo cmd_info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    cmd_info.commandBuffer = frame.cmd;
    VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    submit.waitSemaphoreInfoCount   = 1;
    submit.pWaitSemaphoreInfos      = &wait;
    submit.commandBufferInfoCount   = 1;
    submit.pCommandBufferInfos      = &cmd_info;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos    = &signal;
    if (!Check(vkQueueSubmit2(s.ctx.queue, 1, &submit, frame.in_flight), "vkQueueSubmit2"))
        return;

    VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores    = &s.render_finished[image_index];
    present.swapchainCount     = 1;
    present.pSwapchains        = &s.swapchain.swapchain;
    present.pImageIndices      = &image_index;
    const VkResult presented = vkQueuePresentKHR(s.ctx.queue, &present);
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
        s.swapchain_dirty = true;
    else if (presented != VK_SUCCESS)
        Check(presented, "vkQueuePresentKHR");

    s.frame_index = (s.frame_index + 1) % vk::kFramesInFlight;
}

void SetVsync(bool enabled)
{
    if (s.vsync != enabled)
    {
        s.vsync           = enabled;
        s.swapchain_dirty = true;
    }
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
