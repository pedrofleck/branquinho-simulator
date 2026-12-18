// ============================================================================
// tools/shader_compiler.cpp - Compila os shaders de src/shaders/ para SPIR-V
//
// Executado durante o build (alvo "shaders" do CMakeLists.txt). Para cada par
// vertex/fragment:
//   1. lê o fonte com gfx::LoadShaderSource (mesmos #include do jogo, #version
//      450; o glslang define VULKAN);
//   2. compila e liga os dois estágios com o glslang (Vulkan 1.3 / SPIR-V 1.6),
//      o que confere as interfaces entre estágios (location e tipo);
//   3. confere por reflexão as regras de include/gfx e src/shaders/include/backend.glsl:
//      - blocos de uniforms no set 0, com o binding e o tamanho de
//        gfx/uniform_blocks.h;
//      - samplers no set 1, binding = unidade de textura (< 47, a unidade de
//        trabalho de gfx::texture), sem duas variáveis no mesmo binding;
//      - push constants com no máximo 256 bytes e, no bloco ObjectConstants,
//        os offsets de gfx::ObjectConstants;
//   4. grava <saida>/<nome>.vert.spv e <saida>/<nome>.frag.spv.
//
// Uso: shader_compiler <diretorio_saida> <nome> <vertex.glsl> <fragment.glsl> [<nome> <vs> <fs> ...]
// ============================================================================

#include <cstddef>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <glslang/Include/Types.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include "gfx/object_uniforms.h"
#include "gfx/shader_source.h"
#include "gfx/texture.h"
#include "gfx/uniform_blocks.h"

namespace
{

constexpr int kPushConstantLimit = 256; // mínimo garantido pelo Vulkan é 128; GPUs desktop oferecem 256
constexpr int kUniformBlockSet   = 0;
constexpr int kTextureSet        = 1;

struct BlockInfo
{
    unsigned int binding;
    size_t       size;
};

const std::map<std::string, BlockInfo>& SharedBlocks()
{
    static const std::map<std::string, BlockInfo> blocks = {
        { gfx::kLightingBlockName, { gfx::kLightingBlockBinding, sizeof(gfx::LightingBlock) } },
        { gfx::kCameraBlockName,   { gfx::kCameraBlockBinding,   sizeof(gfx::CameraBlock)   } },
        { gfx::kSceneBlockName,    { gfx::kSceneBlockBinding,    sizeof(gfx::SceneBlock)    } },
        { gfx::kWaterBlockName,    { gfx::kWaterBlockBinding,    sizeof(gfx::WaterBlock)    } },
        { gfx::kSkyBlockName,      { gfx::kSkyBlockBinding,      sizeof(gfx::SkyBlock)      } },
        { gfx::kSmokeBlockName,    { gfx::kSmokeBlockBinding,    sizeof(gfx::SmokeBlock)    } },
    };
    return blocks;
}

// Offsets esperados dos membros de push constants espelhados em C++.
const std::map<std::string, std::map<std::string, size_t>>& PushConstantLayouts()
{
#define MEMBER(name) { #name, offsetof(gfx::ObjectConstants, name) }
    static const std::map<std::string, std::map<std::string, size_t>> layouts = {
        { "ObjectConstants", {
            MEMBER(model), MEMBER(bbox_min), MEMBER(bbox_max), MEMBER(material_Kd), MEMBER(material_metallic),
            MEMBER(prop_tint), MEMBER(prop_alpha), MEMBER(mirror_uv_min), MEMBER(material_roughness),
            MEMBER(mirror_uv_max), MEMBER(material_clearcoat), MEMBER(material_clearcoat_gloss),
            MEMBER(material_alpha_mode), MEMBER(object_id), MEMBER(use_instancing), MEMBER(use_material_texture),
        } },
    };
#undef MEMBER
    return layouts;
}

int SetOf(const glslang::TType* type)
{
    if (type == nullptr || !type->getQualifier().hasSet())
        return -1;
    return static_cast<int>(type->getQualifier().layoutSet);
}

std::string BlockNameOf(const glslang::TObjectReflection& block)
{
    // Blocos sem nome de instância aparecem com o nome do tipo do bloco.
    return block.getType() ? std::string(block.getType()->getTypeName().c_str()) : block.name;
}

bool CheckReflection(glslang::TProgram& program, const std::string& pair_name)
{
    bool ok = true;
    auto fail = [&](const std::string& message) {
        fprintf(stderr, "ERROR: %s: %s\n", pair_name.c_str(), message.c_str());
        ok = false;
    };

    std::map<int, std::string> push_blocks; // índice do bloco -> nome
    for (int i = 0; i < program.getNumUniformBlocks(); ++i)
    {
        const glslang::TObjectReflection& block = program.getUniformBlock(i);
        const std::string name = BlockNameOf(block);
        const glslang::TType* type = block.getType();

        if (type && type->getQualifier().isPushConstant())
        {
            push_blocks[i] = name;
            if (block.size > kPushConstantLimit)
                fail("push constants \"" + name + "\" com " + std::to_string(block.size) +
                     " bytes (limite " + std::to_string(kPushConstantLimit) + ")");
            continue;
        }

        const auto it = SharedBlocks().find(name);
        if (it == SharedBlocks().end())
        {
            fail("bloco \"" + name + "\" não está em gfx/uniform_blocks.h");
            continue;
        }
        if (SetOf(type) != kUniformBlockSet || block.getBinding() != static_cast<int>(it->second.binding))
            fail("bloco \"" + name + "\" deve usar set " + std::to_string(kUniformBlockSet) + ", binding " +
                 std::to_string(it->second.binding) + " (UNIFORM_BLOCK(" + std::to_string(it->second.binding) + "))");
        // A reflexão não conta o padding final do std140 (múltiplo de 16 bytes).
        const size_t shader_size = (static_cast<size_t>(block.size) + 15) / 16 * 16;
        if (shader_size != it->second.size)
            fail("bloco \"" + name + "\" tem " + std::to_string(shader_size) + " bytes no shader e " +
                 std::to_string(it->second.size) + " em C++");
    }

    std::map<int, std::string> texture_bindings;
    for (int i = 0; i < program.getNumUniformVariables(); ++i)
    {
        const glslang::TObjectReflection& var = program.getUniform(i);
        const glslang::TType* type = var.getType();

        const auto push = push_blocks.find(var.index);
        if (push != push_blocks.end())
        {
            const auto layout = PushConstantLayouts().find(push->second);
            if (layout == PushConstantLayouts().end())
                continue;
            const auto member = layout->second.find(var.name);
            if (member == layout->second.end())
                fail("membro \"" + var.name + "\" de " + push->second + " não existe na struct C++");
            else if (static_cast<size_t>(var.offset) != member->second)
                fail(push->second + "." + var.name + " no offset " + std::to_string(var.offset) +
                     " no shader e " + std::to_string(member->second) + " em C++");
            continue;
        }

        if (type == nullptr || type->getBasicType() != glslang::EbtSampler)
            continue;
        const int binding = var.getBinding();
        if (SetOf(type) != kTextureSet || binding < 0)
        {
            fail("sampler \"" + var.name + "\" sem TEXTURE_UNIT(n)");
            continue;
        }
        if (binding >= static_cast<int>(gfx::kScratchTextureUnit))
            fail("sampler \"" + var.name + "\" na unidade " + std::to_string(binding) +
                 " (as unidades >= " + std::to_string(gfx::kScratchTextureUnit) + " são reservadas)");
        const auto other = texture_bindings.find(binding);
        if (other != texture_bindings.end() && other->second != var.name)
            fail("samplers \"" + other->second + "\" e \"" + var.name + "\" na mesma unidade " +
                 std::to_string(binding));
        texture_bindings[binding] = var.name;
    }
    return ok;
}

bool WriteSpirv(const std::string& path, const std::vector<unsigned int>& spirv)
{
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        fprintf(stderr, "ERROR: não foi possível gravar \"%s\".\n", path.c_str());
        return false;
    }
    file.write(reinterpret_cast<const char*>(spirv.data()), static_cast<std::streamsize>(spirv.size() * sizeof(unsigned int)));
    return file.good();
}

// O TShader guarda os ponteiros recebidos (não copia): eles precisam viver até o parse.
struct StageSource
{
    std::string text;
    std::string path;
    const char* text_ptr = nullptr;
    int         length   = 0;
    const char* name_ptr = nullptr;
};

void SetupShader(glslang::TShader& shader, EShLanguage stage, StageSource& source)
{
    source.text_ptr = source.text.c_str();
    source.length   = static_cast<int>(source.text.size());
    source.name_ptr = source.path.c_str();
    shader.setStringsWithLengthsAndNames(&source.text_ptr, &source.length, &source.name_ptr, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_3);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_6);
}

bool CompilePair(const std::string& out_dir, const std::string& name, const std::string& vs_path, const std::string& fs_path)
{
    // Sem saída antiga em caso de erro: o próximo build tenta compilar de novo.
    std::remove((out_dir + "/" + name + ".vert.spv").c_str());
    std::remove((out_dir + "/" + name + ".frag.spv").c_str());

    StageSource vs_source{ std::string(), vs_path };
    StageSource fs_source{ std::string(), fs_path };
    if (!gfx::LoadShaderSource(vs_path, gfx::ShaderTarget::Vulkan, vs_source.text) ||
        !gfx::LoadShaderSource(fs_path, gfx::ShaderTarget::Vulkan, fs_source.text))
        return false;

    const EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    glslang::TShader vs(EShLangVertex);
    glslang::TShader fs(EShLangFragment);
    SetupShader(vs, EShLangVertex, vs_source);
    SetupShader(fs, EShLangFragment, fs_source);

    bool ok = true;
    for (auto* shader : { &vs, &fs })
    {
        const bool parsed = shader->parse(GetDefaultResources(), 450, false, messages);
        const char* log = shader->getInfoLog();
        if (log && *log)
            fprintf(stderr, "%s", log);
        ok = ok && parsed;
    }
    if (!ok)
    {
        fprintf(stderr, "ERROR: %s: falha na compilação para SPIR-V.\n", name.c_str());
        return false;
    }

    glslang::TProgram program;
    program.addShader(&vs);
    program.addShader(&fs);
    if (!program.link(messages))
    {
        fprintf(stderr, "%sERROR: %s: falha na ligação dos estágios.\n", program.getInfoLog(), name.c_str());
        return false;
    }
    if (!program.buildReflection(EShReflectionAllBlockVariables))
    {
        fprintf(stderr, "ERROR: %s: falha na reflexão.\n", name.c_str());
        return false;
    }
    if (!CheckReflection(program, name))
        return false;

    const struct { EShLanguage stage; const char* suffix; } outputs[] = {
        { EShLangVertex,   ".vert.spv" },
        { EShLangFragment, ".frag.spv" },
    };
    for (const auto& output : outputs)
    {
        std::vector<unsigned int> spirv;
        glslang::SpvOptions options;
        options.disableOptimizer = true;
        glslang::GlslangToSpv(*program.getIntermediate(output.stage), spirv, &options);
        if (!WriteSpirv(out_dir + "/" + name + output.suffix, spirv))
            return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5 || (argc - 2) % 3 != 0)
    {
        fprintf(stderr, "Uso: %s <diretorio_saida> <nome> <vertex.glsl> <fragment.glsl> [<nome> <vs> <fs> ...]\n", argv[0]);
        return 2;
    }

    glslang::InitializeProcess();
    const std::string out_dir = argv[1];
    int failures = 0;
    for (int i = 2; i + 2 < argc; i += 3)
    {
        if (!CompilePair(out_dir, argv[i], argv[i + 1], argv[i + 2]))
            ++failures;
    }
    glslang::FinalizeProcess();

    if (failures > 0)
    {
        fprintf(stderr, "ERROR: %d par(es) de shaders com erro.\n", failures);
        return 1;
    }
    return 0;
}
