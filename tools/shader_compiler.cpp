// ============================================================================
// tools/shader_compiler.cpp - Compila os shaders de src/shaders/ para SPIR-V
//
// Executado durante o build (alvo "shaders" do CMakeLists.txt). Para cada par
// vertex/fragment:
//   1-2. compila e liga os dois estágios com gfx::CompileSpirvProgram (o mesmo
//      caminho do backend Vulkan em tempo de execução: gfx::LoadShaderSource,
//      #version 450, glslang com Vulkan 1.3 / SPIR-V 1.6), o que confere as
//      interfaces entre estágios (location e tipo);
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

#include "gfx/object_uniforms.h"
#include "gfx/spirv_compiler.h"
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

bool CheckReflection(const gfx::SpirvReflection& reflection, const std::string& pair_name)
{
    bool ok = true;
    auto fail = [&](const std::string& message) {
        fprintf(stderr, "ERROR: %s: %s\n", pair_name.c_str(), message.c_str());
        ok = false;
    };

    for (const gfx::SpirvReflection::Block& block : reflection.blocks)
    {
        if (block.push_constant)
        {
            if (block.size > kPushConstantLimit)
                fail("push constants \"" + block.name + "\" com " + std::to_string(block.size) +
                     " bytes (limite " + std::to_string(kPushConstantLimit) + ")");
            continue;
        }

        const auto it = SharedBlocks().find(block.name);
        if (it == SharedBlocks().end())
        {
            fail("bloco \"" + block.name + "\" não está em gfx/uniform_blocks.h");
            continue;
        }
        if (block.set != kUniformBlockSet || block.binding != static_cast<int>(it->second.binding))
            fail("bloco \"" + block.name + "\" deve usar set " + std::to_string(kUniformBlockSet) + ", binding " +
                 std::to_string(it->second.binding) + " (UNIFORM_BLOCK(" + std::to_string(it->second.binding) + "))");
        // A reflexão não conta o padding final do std140 (múltiplo de 16 bytes).
        const size_t shader_size = (static_cast<size_t>(block.size) + 15) / 16 * 16;
        if (shader_size != it->second.size)
            fail("bloco \"" + block.name + "\" tem " + std::to_string(shader_size) + " bytes no shader e " +
                 std::to_string(it->second.size) + " em C++");
    }

    for (const gfx::SpirvReflection::Member& member : reflection.members)
    {
        const gfx::SpirvReflection::Block& block = reflection.blocks[static_cast<size_t>(member.block)];
        if (!block.push_constant)
            continue;
        const auto layout = PushConstantLayouts().find(block.name);
        if (layout == PushConstantLayouts().end())
            continue;
        const auto expected = layout->second.find(member.name);
        if (expected == layout->second.end())
            fail("membro \"" + member.name + "\" de " + block.name + " não existe na struct C++");
        else if (static_cast<size_t>(member.offset) != expected->second)
            fail(block.name + "." + member.name + " no offset " + std::to_string(member.offset) +
                 " no shader e " + std::to_string(expected->second) + " em C++");
    }

    std::map<int, std::string> texture_bindings;
    for (const gfx::SpirvReflection::Sampler& sampler : reflection.samplers)
    {
        if (sampler.set != kTextureSet || sampler.binding < 0)
        {
            fail("sampler \"" + sampler.name + "\" sem TEXTURE_UNIT(n)");
            continue;
        }
        if (sampler.binding >= static_cast<int>(gfx::kScratchTextureUnit))
            fail("sampler \"" + sampler.name + "\" na unidade " + std::to_string(sampler.binding) +
                 " (as unidades >= " + std::to_string(gfx::kScratchTextureUnit) + " são reservadas)");
        const auto other = texture_bindings.find(sampler.binding);
        if (other != texture_bindings.end() && other->second != sampler.name)
            fail("samplers \"" + other->second + "\" e \"" + sampler.name + "\" na mesma unidade " +
                 std::to_string(sampler.binding));
        texture_bindings[sampler.binding] = sampler.name;
    }
    return ok;
}

bool WriteSpirv(const std::string& path, const std::vector<std::uint32_t>& spirv)
{
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        fprintf(stderr, "ERROR: não foi possível gravar \"%s\".\n", path.c_str());
        return false;
    }
    file.write(reinterpret_cast<const char*>(spirv.data()), static_cast<std::streamsize>(spirv.size() * sizeof(std::uint32_t)));
    return file.good();
}

bool CompilePair(const std::string& out_dir, const std::string& name, const std::string& vs_path, const std::string& fs_path)
{
    // Sem saída antiga em caso de erro: o próximo build tenta compilar de novo.
    std::remove((out_dir + "/" + name + ".vert.spv").c_str());
    std::remove((out_dir + "/" + name + ".frag.spv").c_str());

    gfx::SpirvProgram program;
    if (!gfx::CompileSpirvProgram(vs_path, fs_path, program))
    {
        fprintf(stderr, "ERROR: %s: falha na compilação para SPIR-V.\n", name.c_str());
        return false;
    }
    if (!CheckReflection(program.reflection, name))
        return false;
    return WriteSpirv(out_dir + "/" + name + ".vert.spv", program.vertex) &&
           WriteSpirv(out_dir + "/" + name + ".frag.spv", program.fragment);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5 || (argc - 2) % 3 != 0)
    {
        fprintf(stderr, "Uso: %s <diretorio_saida> <nome> <vertex.glsl> <fragment.glsl> [<nome> <vs> <fs> ...]\n", argv[0]);
        return 2;
    }

    const std::string out_dir = argv[1];
    int failures = 0;
    for (int i = 2; i + 2 < argc; i += 3)
    {
        if (!CompilePair(out_dir, argv[i], argv[i + 1], argv[i + 2]))
            ++failures;
    }
    gfx::ShutdownSpirvCompiler();

    if (failures > 0)
    {
        fprintf(stderr, "ERROR: %d par(es) de shaders com erro.\n", failures);
        return 1;
    }
    return 0;
}
