// ============================================================================
// gfx/vulkan/pipeline.cpp - Pipelines, descriptors e gravação dos draws (Vulkan)
//
// Cada draw:
//   1. prepara as texturas do set 1 (layout de leitura; fecha a passada se
//      precisar trocar layout) e resolve vértices, índices e UBOs do quadro;
//   2. garante a passada do alvo ligado (render_target.cpp);
//   3. busca o VkPipeline no cache pela chave: programa, layout de vértices,
//      topologia, blend, máscara de cor e formatos/amostras do alvo. Cull,
//      front face, profundidade, depth bias, largura de linha, viewport e
//      scissor são estados dinâmicos (Vulkan 1.3);
//   4. liga descriptor sets (cache por conteúdo dentro do quadro), push
//      constants, buffers e desenha.
// Atributos que o shader declara e a malha não fornece (zona do terreno nas
// treelines, matriz por instância nas malhas não instanciadas) leem (0,0,0,1)
// de um buffer neutro com stride 0.
// ============================================================================

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "context.h"

namespace gfx
{

namespace
{
struct PipelineEntry
{
    VkPipeline    pipeline   = VK_NULL_HANDLE;
    std::uint32_t program_id = 0;
};

std::unordered_map<std::string, PipelineEntry>   s_Pipelines;
std::unordered_map<std::string, VkDescriptorSet> s_DescriptorCache;
std::uint64_t                                    s_DescriptorCacheFrame = 0;

struct BoundState
{
    VkPipeline       pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout   = VK_NULL_HANDLE;
    VkDescriptorSet  sets[2]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
};
BoundState s_Bound;

template <typename T>
void AppendBytes(std::string& key, const T& value)
{
    key.append(reinterpret_cast<const char*>(&value), sizeof(T));
}

VkFormat ToVertexFormat(VertexFormat f)
{
    switch (f)
    {
        case VertexFormat::Float1: return VK_FORMAT_R32_SFLOAT;
        case VertexFormat::Float2: return VK_FORMAT_R32G32_SFLOAT;
        case VertexFormat::Float3: return VK_FORMAT_R32G32B32_SFLOAT;
        case VertexFormat::Float4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
    return VK_FORMAT_R32G32B32A32_SFLOAT;
}

VkPrimitiveTopology ToTopology(Topology t)
{
    switch (t)
    {
        case Topology::Triangles:     return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        case Topology::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        case Topology::Lines:         return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

VkCompareOp ToCompare(CompareOp op)
{
    switch (op)
    {
        case CompareOp::Less:      return VK_COMPARE_OP_LESS;
        case CompareOp::LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
        case CompareOp::Always:    return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_LESS;
}

VkPipelineColorBlendAttachmentState ToBlend(BlendMode mode, bool color_write)
{
    VkPipelineColorBlendAttachmentState b{};
    b.colorWriteMask = color_write ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT) : 0;
    b.colorBlendOp = VK_BLEND_OP_ADD;
    b.alphaBlendOp = VK_BLEND_OP_ADD;
    auto set = [&](VkBlendFactor src, VkBlendFactor dst, VkBlendFactor src_a, VkBlendFactor dst_a) {
        b.blendEnable         = VK_TRUE;
        b.srcColorBlendFactor = src;
        b.dstColorBlendFactor = dst;
        b.srcAlphaBlendFactor = src_a;
        b.dstAlphaBlendFactor = dst_a;
    };
    switch (mode)
    {
        case BlendMode::Opaque:
            break;
        case BlendMode::Alpha:
            set(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
            break;
        case BlendMode::AlphaKeepDstAlpha:
            set(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE);
            break;
        case BlendMode::Additive:
            set(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE);
            break;
        case BlendMode::AlphaAdditive:
            set(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE);
            break;
        case BlendMode::Premultiplied:
            set(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
            break;
    }
    return b;
}

struct VertexLayout
{
    std::vector<VkVertexInputBindingDescription>   bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<BufferHandle>                      buffers;   // Paralelo a bindings (nulo = neutro)
    std::vector<VkDeviceSize>                      offsets;   // Deslocamento inicial do binding
};

// Casa os atributos do shader com os da malha; os ausentes vão para o binding neutro.
void BuildVertexLayout(const SpirvReflection& reflection, const MeshDesc& mesh, VertexLayout& out)
{
    bool needs_neutral = false;
    for (const SpirvReflection::VertexInput& input : reflection.vertex_inputs)
    {
        for (int i = 0; i < input.locations; ++i)
        {
            const std::uint32_t location = static_cast<std::uint32_t>(input.location + i);
            const auto attr = std::find_if(mesh.attributes.begin(), mesh.attributes.end(),
                                           [&](const VertexAttribute& a) { return a.location == location; });
            const VertexBinding* binding = nullptr;
            if (attr != mesh.attributes.end())
            {
                for (const VertexBinding& b : mesh.bindings)
                    if (b.binding == attr->binding && b.buffer)
                        binding = &b;
            }
            if (binding == nullptr)
            {
                out.attributes.push_back({ location, vk::kNeutralVertexBinding, VK_FORMAT_R32G32B32A32_SFLOAT, 0 });
                needs_neutral = true;
                continue;
            }
            out.attributes.push_back({ location, binding->binding, ToVertexFormat(attr->format), attr->offset });
            const bool known = std::any_of(out.bindings.begin(), out.bindings.end(),
                                           [&](const VkVertexInputBindingDescription& d) { return d.binding == binding->binding; });
            if (!known)
            {
                out.bindings.push_back({ binding->binding, binding->stride,
                                         binding->per_instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX });
                out.buffers.push_back(binding->buffer);
                out.offsets.push_back(binding->offset);
            }
        }
    }
    if (needs_neutral)
    {
        out.bindings.push_back({ vk::kNeutralVertexBinding, 0, VK_VERTEX_INPUT_RATE_VERTEX });
        out.buffers.push_back(BufferHandle());
        out.offsets.push_back(0);
    }
}

VkPipeline CreatePipeline(const vk::ProgramInfo& program, const VertexLayout& layout, Topology topology,
                          const vk::RenderStateDesc& state, const vk::PassInfo& pass)
{
    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
    };
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = program.vertex;
    stages[0].pName  = "main";
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = program.fragment;
    stages[1].pName  = "main";

    VkPipelineVertexInputStateCreateInfo vertex{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vertex.vertexBindingDescriptionCount   = static_cast<std::uint32_t>(layout.bindings.size());
    vertex.pVertexBindingDescriptions      = layout.bindings.data();
    vertex.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(layout.attributes.size());
    vertex.pVertexAttributeDescriptions    = layout.attributes.data();

    VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    assembly.topology = ToTopology(topology);

    VkPipelineViewportDepthClipControlCreateInfoEXT clip_control{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT };
    clip_control.negativeOneToOne = VK_TRUE;
    VkPipelineViewportStateCreateInfo viewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    viewport.viewportCount = 1;
    viewport.scissorCount  = 1;
    if (vk::Ctx().depth_clip_control)
        viewport.pNext = &clip_control;

    VkPipelineRasterizationStateCreateInfo raster{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    multisample.rasterizationSamples = pass.samples;

    VkPipelineDepthStencilStateCreateInfo depth{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    depth.minDepthBounds = 0.0f;
    depth.maxDepthBounds = 1.0f;

    const VkPipelineColorBlendAttachmentState blend_attachment = ToBlend(state.blend, state.color_write);
    VkPipelineColorBlendStateCreateInfo blend{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    blend.attachmentCount = (pass.color_format != VK_FORMAT_UNDEFINED) ? 1u : 0u;
    blend.pAttachments    = &blend_attachment;

    const VkDynamicState dynamic_states[] = {
        VK_DYNAMIC_STATE_VIEWPORT,          VK_DYNAMIC_STATE_SCISSOR,          VK_DYNAMIC_STATE_LINE_WIDTH,
        VK_DYNAMIC_STATE_DEPTH_BIAS,        VK_DYNAMIC_STATE_CULL_MODE,        VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
        VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
    };
    VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(sizeof(dynamic_states) / sizeof(dynamic_states[0]));
    dynamic.pDynamicStates    = dynamic_states;

    VkPipelineRenderingCreateInfo rendering{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    rendering.colorAttachmentCount    = blend.attachmentCount;
    rendering.pColorAttachmentFormats = &pass.color_format;
    rendering.depthAttachmentFormat   = pass.depth_format;

    VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    info.pNext               = &rendering;
    info.stageCount          = 2;
    info.pStages             = stages;
    info.pVertexInputState   = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState      = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState   = &multisample;
    info.pDepthStencilState  = &depth;
    info.pColorBlendState    = &blend;
    info.pDynamicState       = &dynamic;
    info.layout              = program.pipeline_layout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    vk::Check(vkCreateGraphicsPipelines(vk::Ctx().device, vk::Ctx().pipeline_cache, 1, &info, nullptr, &pipeline),
              "vkCreateGraphicsPipelines");
    return pipeline;
}

// Descriptor set do quadro para o conteúdo dado (reaproveitado entre draws iguais).
VkDescriptorSet GetDescriptorSet(VkDescriptorSetLayout layout, const std::vector<VkWriteDescriptorSet>& writes,
                                 const std::string& key)
{
    if (s_DescriptorCacheFrame != vk::FrameNumber())
    {
        s_DescriptorCache.clear();
        s_DescriptorCacheFrame = vk::FrameNumber();
    }
    const auto it = s_DescriptorCache.find(key);
    if (it != s_DescriptorCache.end())
        return it->second;
    VkDescriptorSet set = vk::AllocateDescriptorSet(layout);
    if (set == VK_NULL_HANDLE)
        return VK_NULL_HANDLE;
    std::vector<VkWriteDescriptorSet> final_writes = writes;
    for (VkWriteDescriptorSet& w : final_writes)
        w.dstSet = set;
    if (!final_writes.empty())
        vkUpdateDescriptorSets(vk::Ctx().device, static_cast<std::uint32_t>(final_writes.size()),
                               final_writes.data(), 0, nullptr);
    s_DescriptorCache[key] = set;
    return set;
}
} // namespace

namespace vk
{

void ResetBoundPipelineState()
{
    s_Bound = BoundState();
}

void DestroyPipelinesOfProgram(std::uint32_t program_id)
{
    for (auto it = s_Pipelines.begin(); it != s_Pipelines.end();)
    {
        if (it->second.program_id == program_id)
        {
            VkPipeline pipeline = it->second.pipeline;
            DeferDestroy([pipeline]() { vkDestroyPipeline(Ctx().device, pipeline, nullptr); });
            it = s_Pipelines.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void ShutdownPipelines()
{
    printf("Vulkan: %zu pipelines criados nesta execução\n", s_Pipelines.size());
    for (auto& [key, entry] : s_Pipelines)
        if (entry.pipeline)
            vkDestroyPipeline(Ctx().device, entry.pipeline, nullptr);
    s_Pipelines.clear();
    s_DescriptorCache.clear();
    s_Bound = BoundState();
}

void RecordDraw(MeshHandle mesh, const DrawCall& call)
{
    if (!IsInitialized())
        return;
    const ProgramInfo* program = CurrentProgram();
    const MeshDesc*    desc    = GetMeshDesc(mesh);
    if (program == nullptr || desc == nullptr)
        return;
    VkCommandBuffer cmd = FrameCmd();

    // 1a. Texturas do set 1 (troca de layout fora da passada)
    struct TextureWrite { std::uint32_t binding; VkImageView view; VkSampler sampler; };
    std::vector<TextureWrite> textures;
    for (const SpirvReflection::Sampler& sampler : program->reflection.samplers)
    {
        if (sampler.set != 1 || sampler.binding < 0)
            continue;
        const TextureUnit& unit = GetTextureUnit(static_cast<std::uint32_t>(sampler.binding));
        Image*    image  = GetTextureImage(unit.texture);
        VkSampler vk_sampler = VK_NULL_HANDLE;
        if (image && image->is_array != sampler.is_array)
        {
            WarnOnce("textura 2D/array incompatível com o sampler \"" + sampler.name + "\" em " + program->name);
            image = nullptr;
        }
        if (image == nullptr)
        {
            image      = &NeutralTexture(sampler.is_array);
            vk_sampler = NeutralSampler();
        }
        else
        {
            vk_sampler = GetTextureSampler(unit.texture, unit.sampler);
        }
        if (image->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        {
            EndPass();
            TransitionImage(cmd, *image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        image->last_use = FrameNumber();
        textures.push_back({ static_cast<std::uint32_t>(sampler.binding), image->view, vk_sampler });
    }

    // 1b. Vértices, índices e blocos de uniforms deste quadro
    VertexLayout layout;
    BuildVertexLayout(program->reflection, *desc, layout);
    std::vector<VkBuffer>     vertex_buffers(layout.bindings.size(), VK_NULL_HANDLE);
    std::vector<VkDeviceSize> vertex_offsets(layout.bindings.size(), 0);
    for (std::size_t i = 0; i < layout.bindings.size(); ++i)
    {
        if (!layout.buffers[i])
        {
            vertex_buffers[i] = NeutralVertexBuffer();
            continue;
        }
        BufferBinding b;
        if (!ResolveBuffer(layout.buffers[i], b))
            return; // Buffer vazio: nada a desenhar (como um VBO sem dados)
        vertex_buffers[i] = b.buffer;
        vertex_offsets[i] = b.offset + layout.offsets[i];
    }
    BufferBinding index_buffer;
    if (call.indexed && !ResolveBuffer(desc->index_buffer, index_buffer))
        return;

    std::vector<VkDescriptorBufferInfo> uniforms(program->uniform_bindings.size());
    for (std::size_t i = 0; i < program->uniform_bindings.size(); ++i)
    {
        if (!ResolveUniformBinding(program->uniform_bindings[i], uniforms[i]))
        {
            // Bloco nunca enviado: zeros (no OpenGL o binding vazio também não tem dados úteis)
            const VkDeviceSize size = std::max<VkDeviceSize>(program->uniform_sizes[i], 16);
            TransientAllocation zero = AllocateTransient(size, Ctx().properties.limits.minUniformBufferOffsetAlignment);
            std::memset(zero.ptr, 0, size);
            uniforms[i] = { zero.buffer, zero.offset, size };
        }
    }

    // 2. Passada do alvo ligado
    PassInfo pass;
    if (!BeginPassForDraw(cmd, pass))
        return;

    // 3. Pipeline
    const RenderStateDesc& state = CurrentRenderState();
    std::string key;
    AppendBytes(key, program->id);
    AppendBytes(key, program->generation);
    AppendBytes(key, desc->topology);
    AppendBytes(key, state.blend);
    AppendBytes(key, state.color_write);
    AppendBytes(key, pass.color_format);
    AppendBytes(key, pass.depth_format);
    AppendBytes(key, pass.samples);
    for (const auto& b : layout.bindings)
        AppendBytes(key, b);
    for (const auto& a : layout.attributes)
        AppendBytes(key, a);
    auto found = s_Pipelines.find(key);
    if (found == s_Pipelines.end())
    {
        const VkPipeline pipeline = CreatePipeline(*program, layout, desc->topology, state, pass);
        found = s_Pipelines.emplace(key, PipelineEntry{ pipeline, program->id }).first;
    }
    if (found->second.pipeline == VK_NULL_HANDLE)
        return;
    if (s_Bound.pipeline != found->second.pipeline)
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, found->second.pipeline);
        s_Bound.pipeline = found->second.pipeline;
    }

    // Estados dinâmicos
    const VkViewport viewport = CurrentViewport(pass);
    const VkRect2D   scissor  = { { 0, 0 }, pass.extent };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdSetLineWidth(cmd, Ctx().features.wideLines ? std::max(1.0f, state.line_width) : 1.0f);
    vkCmdSetCullMode(cmd, state.cull == CullMode::Back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(cmd, pass.top_down ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
    const bool has_depth = pass.depth_format != VK_FORMAT_UNDEFINED;
    vkCmdSetDepthTestEnable(cmd, (has_depth && state.depth_test) ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthWriteEnable(cmd, (has_depth && state.depth_test && state.depth_write) ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, ToCompare(state.depth_compare));
    vkCmdSetDepthBiasEnable(cmd, state.depth_bias ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthBias(cmd, state.bias_units, 0.0f, state.bias_factor);

    // 4. Descriptor sets
    const VkDescriptorSetLayout set_layouts[2] = { program->set_layouts[0], program->set_layouts[1] };
    VkDescriptorSet sets[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    {
        std::vector<VkWriteDescriptorSet> writes;
        std::string set_key;
        AppendBytes(set_key, set_layouts[0]);
        for (std::size_t i = 0; i < uniforms.size(); ++i)
        {
            VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            w.dstBinding      = program->uniform_bindings[i];
            w.descriptorCount = 1;
            w.descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.pBufferInfo     = &uniforms[i];
            writes.push_back(w);
            AppendBytes(set_key, w.dstBinding);
            AppendBytes(set_key, uniforms[i]);
        }
        sets[0] = GetDescriptorSet(set_layouts[0], writes, set_key);
    }
    {
        std::vector<VkDescriptorImageInfo> images(textures.size());
        std::vector<VkWriteDescriptorSet>  writes;
        std::string set_key;
        AppendBytes(set_key, set_layouts[1]);
        for (std::size_t i = 0; i < textures.size(); ++i)
        {
            images[i] = { textures[i].sampler, textures[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            w.dstBinding      = textures[i].binding;
            w.descriptorCount = 1;
            w.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo      = &images[i];
            writes.push_back(w);
            AppendBytes(set_key, textures[i].binding);
            AppendBytes(set_key, textures[i].view);
            AppendBytes(set_key, textures[i].sampler);
        }
        sets[1] = GetDescriptorSet(set_layouts[1], writes, set_key);
    }
    if (sets[0] == VK_NULL_HANDLE || sets[1] == VK_NULL_HANDLE)
        return;
    if (s_Bound.layout != program->pipeline_layout || s_Bound.sets[0] != sets[0] || s_Bound.sets[1] != sets[1])
    {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, program->pipeline_layout, 0, 2, sets, 0, nullptr);
        s_Bound.layout  = program->pipeline_layout;
        s_Bound.sets[0] = sets[0];
        s_Bound.sets[1] = sets[1];
    }

    // Push constants
    if (program->push_size > 0)
    {
        const void* data = program->uses_object_constants ? static_cast<const void*>(&CurrentObjectConstants())
                                                          : static_cast<const void*>(program->push_data.data());
        const std::uint32_t size = program->uses_object_constants
                                       ? std::min<std::uint32_t>(program->push_size, sizeof(ObjectConstants) / 4 * 4)
                                       : program->push_size;
        vkCmdPushConstants(cmd, program->pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, size, data);
    }

    // Buffers e draw
    for (std::size_t i = 0; i < layout.bindings.size(); ++i)
        vkCmdBindVertexBuffers(cmd, layout.bindings[i].binding, 1, &vertex_buffers[i], &vertex_offsets[i]);
    if (call.indexed)
        vkCmdBindIndexBuffer(cmd, index_buffer.buffer, index_buffer.offset, VK_INDEX_TYPE_UINT32);

    if (call.multi_count > 0)
    {
        for (std::uint32_t i = 0; i < call.multi_count; ++i)
            if (call.multi_counts[i] > 0)
                vkCmdDrawIndexed(cmd, static_cast<std::uint32_t>(call.multi_counts[i]), 1, call.multi_firsts[i], 0, 0);
    }
    else if (call.indexed)
    {
        vkCmdDrawIndexed(cmd, call.count, call.instance_count, call.first, 0, 0);
    }
    else
    {
        vkCmdDraw(cmd, call.count, call.instance_count, call.first, 0);
    }
}

} // namespace vk

} // namespace gfx
