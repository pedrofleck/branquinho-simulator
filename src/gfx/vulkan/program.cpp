// ============================================================================
// gfx/vulkan/program.cpp - Programas de shader (backend Vulkan)
//
// Os shaders de src/shaders/ são compilados em tempo de execução com o glslang
// (gfx::CompileSpirvProgram, o mesmo caminho do alvo "shaders" do build), o que
// mantém o recarregamento da tecla R. A reflexão do SPIR-V define:
//   - set 0: blocos de uniforms (binding = binding point de gfx/uniform_blocks.h);
//   - set 1: samplers (binding = unidade de textura);
//   - push constants: os uniforms avulsos do programa. GetUniformLocation
//     devolve o índice do membro e SetUniform escreve no offset dele; o bloco
//     ObjectConstants do programa principal vem de gfx::Set* (object_uniforms).
// ============================================================================

#include "gfx/program.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "gfx/shader_source.h"
#include "context.h"

namespace gfx
{

namespace
{
constexpr std::int32_t kSamplerLocationBase = 0x10000; // Locations de samplers (binding + base)

struct ProgramRecord
{
    bool            alive = false;
    vk::ProgramInfo info;
};

// Estatísticas de carregamento (impressas no fim)
int    s_CompiledPrograms = 0;
int    s_CachedPrograms   = 0;
double s_ProgramMillis    = 0.0;

std::vector<ProgramRecord> s_Programs(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreePrograms;
std::uint32_t              s_Generation = 0;
ProgramHandle              s_Current;

ProgramRecord* GetProgram(ProgramHandle h)
{
    return (h.id != 0 && h.id < s_Programs.size() && s_Programs[h.id].alive) ? &s_Programs[h.id] : nullptr;
}

std::string RequireFile(const char* path)
{
    std::string source;
    if (!LoadShaderSource(path, ShaderTarget::Vulkan, source))
        std::exit(EXIT_FAILURE); // Como no OpenGL: arquivo de shader ausente encerra o jogo
    return source;
}

// Nome do arquivo de cache: hash (FNV-1a 64) do fonte já com os #include expandidos.
// Mudar um shader (inclusive pela tecla R) gera outra chave; entradas antigas só ocupam disco.
std::string CacheName(const std::string& vertex_source, const std::string& fragment_source)
{
    std::uint64_t hash = 1469598103934665603ull;
    auto mix = [&](const std::string& s) {
        for (unsigned char c : s)
        {
            hash ^= c;
            hash *= 1099511628211ull;
        }
        hash ^= 0xFFu;
        hash *= 1099511628211ull;
    };
    mix("glslang-16.7.0/vulkan1.3/spv1.6"); // Muda se o compilador ou o alvo mudarem
    mix(vertex_source);
    mix(fragment_source);
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.prog", static_cast<unsigned long long>(hash));
    return name;
}

VkShaderModule CreateModule(const std::vector<std::uint32_t>& code)
{
    VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    info.codeSize = code.size() * sizeof(std::uint32_t);
    info.pCode    = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    vk::Check(vkCreateShaderModule(vk::Ctx().device, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

VkDescriptorSetLayout CreateSetLayout(const std::vector<VkDescriptorSetLayoutBinding>& bindings)
{
    VkDescriptorSetLayoutCreateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    info.pBindings    = bindings.data();
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    vk::Check(vkCreateDescriptorSetLayout(vk::Ctx().device, &info, nullptr, &layout), "vkCreateDescriptorSetLayout");
    return layout;
}

void DestroyInfo(vk::ProgramInfo& info)
{
    VkShaderModule        vs     = info.vertex;
    VkShaderModule        fs     = info.fragment;
    VkDescriptorSetLayout set0   = info.set_layouts[0];
    VkDescriptorSetLayout set1   = info.set_layouts[1];
    VkPipelineLayout      layout = info.pipeline_layout;
    vk::DeferDestroy([vs, fs, set0, set1, layout]() {
        VkDevice device = vk::Ctx().device;
        if (vs)     vkDestroyShaderModule(device, vs, nullptr);
        if (fs)     vkDestroyShaderModule(device, fs, nullptr);
        if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
        if (set0)   vkDestroyDescriptorSetLayout(device, set0, nullptr);
        if (set1)   vkDestroyDescriptorSetLayout(device, set1, nullptr);
    });
    info = vk::ProgramInfo();
}

vk::ProgramInfo* Current()
{
    ProgramRecord* p = GetProgram(s_Current);
    return p ? &p->info : nullptr;
}

// Escreve 'size' bytes no membro de push constants 'loc' do programa em uso.
void WritePush(UniformLocation loc, const void* data, int size)
{
    vk::ProgramInfo* info = Current();
    if (info == nullptr || !loc || loc.value >= kSamplerLocationBase)
        return;
    const auto& members = info->reflection.members;
    if (loc.value >= static_cast<std::int32_t>(members.size()))
        return;
    const SpirvReflection::Member& m = members[static_cast<std::size_t>(loc.value)];
    if (m.offset < 0 || m.offset + size > static_cast<int>(info->push_data.size()))
        return;
    std::memcpy(info->push_data.data() + m.offset, data, static_cast<std::size_t>(size));
}
} // namespace

// ============================================================ gfx::vk:: ===

namespace vk
{

const ProgramInfo* CurrentProgram()
{
    return Current();
}

void ShutdownPrograms()
{
    printf("Vulkan: programas de shader: %d compilados pelo glslang, %d do cache (%.0f ms no total)\n",
           s_CompiledPrograms, s_CachedPrograms, s_ProgramMillis);
    for (ProgramRecord& p : s_Programs)
        if (p.alive)
            DestroyInfo(p.info);
    s_Programs.assign(1, ProgramRecord());
    s_FreePrograms.clear();
    s_Current = ProgramHandle();
}

} // namespace vk

// =============================================================== gfx:: ===

ProgramHandle CreateProgramFromFiles(const char* vertex_path, const char* fragment_path)
{
    const std::string vertex_source   = RequireFile(vertex_path);
    const std::string fragment_source = RequireFile(fragment_path);
    if (!vk::IsInitialized())
        return ProgramHandle();

    // SPIR-V + reflexão do cache em disco; senão compila com o glslang e grava
    const auto start = std::chrono::steady_clock::now();
    const std::string cache_name = CacheName(vertex_source, fragment_source);
    SpirvProgram spirv;
    std::vector<std::uint8_t> cached;
    if (vk::ReadCacheFile(cache_name, cached) && DeserializeSpirvProgram(cached, spirv))
    {
        ++s_CachedPrograms;
    }
    else
    {
        if (!CompileSpirvProgram(vertex_path, fragment_path, spirv))
            return ProgramHandle();
        std::vector<std::uint8_t> data;
        SerializeSpirvProgram(spirv, data);
        vk::WriteCacheFile(cache_name, data);
        ++s_CompiledPrograms;
    }
    s_ProgramMillis += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

    vk::ProgramInfo info;
    info.name       = fragment_path;
    info.reflection = std::move(spirv.reflection);
    info.vertex     = CreateModule(spirv.vertex);
    info.fragment   = CreateModule(spirv.fragment);

    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    std::vector<VkDescriptorSetLayoutBinding> set0, set1;
    for (const SpirvReflection::Block& block : info.reflection.blocks)
    {
        if (block.push_constant)
        {
            info.push_size = static_cast<std::uint32_t>((block.size + 3) / 4 * 4);
            info.uses_object_constants = (block.name == "ObjectConstants");
            continue;
        }
        if (block.set != 0 || block.binding < 0)
            continue;
        set0.push_back({ static_cast<std::uint32_t>(block.binding), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, stages, nullptr });
        info.uniform_bindings.push_back(static_cast<std::uint32_t>(block.binding));
        info.uniform_sizes.push_back(static_cast<std::uint32_t>(block.size));
    }
    for (const SpirvReflection::Sampler& sampler : info.reflection.samplers)
    {
        if (sampler.set != 1 || sampler.binding < 0)
            continue;
        set1.push_back({ static_cast<std::uint32_t>(sampler.binding), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                         stages, nullptr });
    }
    info.set_layouts[0] = CreateSetLayout(set0);
    info.set_layouts[1] = CreateSetLayout(set1);
    info.push_data.assign(info.push_size, 0);
    if (info.uses_object_constants && info.push_size < sizeof(ObjectConstants))
        info.uses_object_constants = false; // Layout inesperado: usa os valores de SetUniform

    VkPushConstantRange range{ stages, 0, info.push_size };
    VkPipelineLayoutCreateInfo layout_info{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    layout_info.setLayoutCount         = 2;
    layout_info.pSetLayouts            = info.set_layouts;
    layout_info.pushConstantRangeCount = info.push_size > 0 ? 1u : 0u;
    layout_info.pPushConstantRanges    = &range;
    vk::Check(vkCreatePipelineLayout(vk::Ctx().device, &layout_info, nullptr, &info.pipeline_layout), "vkCreatePipelineLayout");

    if (!info.vertex || !info.fragment || !info.pipeline_layout)
    {
        DestroyInfo(info);
        return ProgramHandle();
    }

    ProgramHandle h;
    if (!s_FreePrograms.empty())
    {
        h.id = s_FreePrograms.back();
        s_FreePrograms.pop_back();
    }
    else
    {
        s_Programs.emplace_back();
        h.id = static_cast<std::uint32_t>(s_Programs.size() - 1);
    }
    info.id         = h.id;
    info.generation = ++s_Generation;
    s_Programs[h.id] = ProgramRecord{ true, std::move(info) };
    return h;
}

void DestroyProgram(ProgramHandle& program)
{
    if (ProgramRecord* p = GetProgram(program))
    {
        vk::DestroyPipelinesOfProgram(program.id);
        DestroyInfo(p->info);
        *p = ProgramRecord();
        s_FreePrograms.push_back(program.id);
        if (s_Current.id == program.id)
            s_Current = ProgramHandle();
    }
    program = ProgramHandle();
}

void UseProgram(ProgramHandle program)
{
    s_Current = GetProgram(program) ? program : ProgramHandle();
}

ProgramHandle GetCurrentProgram()
{
    return s_Current;
}

UniformLocation GetUniformLocation(ProgramHandle program, const char* name)
{
    UniformLocation loc;
    const ProgramRecord* p = GetProgram(program);
    if (p == nullptr || name == nullptr)
        return loc;
    const SpirvReflection& r = p->info.reflection;
    for (std::size_t i = 0; i < r.members.size(); ++i)
    {
        if (r.members[i].name == name && r.blocks[static_cast<std::size_t>(r.members[i].block)].push_constant)
        {
            loc.value = static_cast<std::int32_t>(i);
            return loc;
        }
    }
    for (const SpirvReflection::Sampler& s : r.samplers)
    {
        if (s.name == name)
        {
            loc.value = kSamplerLocationBase + s.binding;
            return loc;
        }
    }
    return loc;
}

void SetUniform(UniformLocation loc, int value)
{
    if (loc && loc.value >= kSamplerLocationBase)
    {
        // Sampler: no Vulkan o binding é fixo no shader (TEXTURE_UNIT); confere com a unidade do C++
        const int binding = loc.value - kSamplerLocationBase;
        if (binding != value)
        {
            const vk::ProgramInfo* info = Current();
            vk::WarnOnce("sampler no binding " + std::to_string(binding) + " recebeu a unidade " +
                         std::to_string(value) + " em " + (info ? info->name : std::string("?")));
        }
        return;
    }
    WritePush(loc, &value, 4);
}

void SetUniform(UniformLocation loc, float value)            { WritePush(loc, &value, 4); }
void SetUniform(UniformLocation loc, const glm::vec2& value) { WritePush(loc, glm::value_ptr(value), 8); }
void SetUniform(UniformLocation loc, const glm::vec3& value) { WritePush(loc, glm::value_ptr(value), 12); }
void SetUniform(UniformLocation loc, const glm::vec4& value) { WritePush(loc, glm::value_ptr(value), 16); }
void SetUniform(UniformLocation loc, const glm::mat4& value) { WritePush(loc, glm::value_ptr(value), 64); }

void SetUniform(UniformLocation loc, const glm::mat3& value)
{
    // std430: cada coluna de um mat3 ocupa 16 bytes
    float padded[12] = {};
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r)
            padded[c * 4 + r] = value[c][r];
    WritePush(loc, padded, 48);
}

std::uint32_t GetNativeProgram(ProgramHandle)
{
    return 0; // Só existe no backend OpenGL
}

} // namespace gfx
