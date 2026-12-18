// ============================================================================
// gfx/spirv_compiler.cpp - Compilação GLSL -> SPIR-V com o glslang
// ============================================================================

#include "gfx/spirv_compiler.h"

#include <cstdio>

#include <glslang/Include/Types.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include "gfx/shader_source.h"

namespace gfx
{

namespace
{
bool s_Initialized = false;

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

int SetOf(const glslang::TType* type)
{
    if (type == nullptr || !type->getQualifier().hasSet())
        return -1;
    return static_cast<int>(type->getQualifier().layoutSet);
}

// Bytes de um membro de push constants (std430): escalares/vetores 4 * componentes,
// matrizes com colunas de vec3/vec4 alinhadas a 16 bytes.
int MemberSize(const glslang::TType* type)
{
    if (type == nullptr)
        return 0;
    int size = 4;
    if (type->isMatrix())
    {
        const int rows = type->getMatrixRows();
        size = type->getMatrixCols() * (rows == 2 ? 8 : 16);
    }
    else if (type->isVector())
    {
        size = 4 * type->getVectorSize();
    }
    if (type->isArray() && type->getOuterArraySize() > 0)
        size *= type->getOuterArraySize();
    return size;
}

void Reflect(glslang::TProgram& program, SpirvReflection& out)
{
    out = SpirvReflection();
    for (int i = 0; i < program.getNumUniformBlocks(); ++i)
    {
        const glslang::TObjectReflection& block = program.getUniformBlock(i);
        const glslang::TType* type = block.getType();
        SpirvReflection::Block b;
        // Blocos sem nome de instância aparecem com o nome do tipo do bloco.
        b.name          = type ? std::string(type->getTypeName().c_str()) : block.name;
        b.set           = SetOf(type);
        b.binding       = block.getBinding();
        b.size          = block.size;
        b.push_constant = type && type->getQualifier().isPushConstant();
        out.blocks.push_back(b);
    }
    for (int i = 0; i < program.getNumUniformVariables(); ++i)
    {
        const glslang::TObjectReflection& var = program.getUniform(i);
        const glslang::TType* type = var.getType();
        if (type && type->getBasicType() == glslang::EbtSampler)
        {
            SpirvReflection::Sampler s;
            s.name     = var.name;
            s.set      = SetOf(type);
            s.binding  = var.getBinding();
            s.is_array = type->getSampler().isArrayed();
            out.samplers.push_back(s);
        }
        else if (var.index >= 0 && var.index < static_cast<int>(out.blocks.size()))
        {
            SpirvReflection::Member m;
            m.name   = var.name;
            m.block  = var.index;
            m.offset = var.offset;
            m.size   = MemberSize(type);
            out.members.push_back(m);
        }
    }
    for (int i = 0; i < program.getNumPipeInputs(); ++i)
    {
        const glslang::TObjectReflection& input = program.getPipeInput(i);
        const glslang::TType* type = input.getType();
        if (input.name.rfind("gl_", 0) == 0)
            continue;
        SpirvReflection::VertexInput v;
        v.name      = input.name;
        v.location  = static_cast<int>(input.layoutLocation());
        v.locations = (type && type->isMatrix()) ? type->getMatrixCols() : 1;
        out.vertex_inputs.push_back(v);
    }
}
} // namespace

int SpirvReflection::PushConstantBlock() const
{
    for (size_t i = 0; i < blocks.size(); ++i)
        if (blocks[i].push_constant)
            return static_cast<int>(i);
    return -1;
}

bool CompileSpirvProgram(const std::string& vertex_path, const std::string& fragment_path, SpirvProgram& out)
{
    if (!s_Initialized)
    {
        glslang::InitializeProcess();
        s_Initialized = true;
    }

    StageSource vs_source{ std::string(), vertex_path };
    StageSource fs_source{ std::string(), fragment_path };
    if (!LoadShaderSource(vertex_path, ShaderTarget::Vulkan, vs_source.text) ||
        !LoadShaderSource(fragment_path, ShaderTarget::Vulkan, fs_source.text))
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
        fprintf(stderr, "ERROR: \"%s\" + \"%s\": falha na compilação para SPIR-V.\n", vertex_path.c_str(), fragment_path.c_str());
        return false;
    }

    glslang::TProgram program;
    program.addShader(&vs);
    program.addShader(&fs);
    if (!program.link(messages))
    {
        fprintf(stderr, "%sERROR: \"%s\" + \"%s\": falha na ligação dos estágios.\n", program.getInfoLog(),
                vertex_path.c_str(), fragment_path.c_str());
        return false;
    }
    if (!program.buildReflection(EShReflectionAllBlockVariables | EShReflectionAllIOVariables))
    {
        fprintf(stderr, "ERROR: \"%s\" + \"%s\": falha na reflexão.\n", vertex_path.c_str(), fragment_path.c_str());
        return false;
    }
    Reflect(program, out.reflection);

    glslang::SpvOptions options;
    options.disableOptimizer = true;
    out.vertex.clear();
    out.fragment.clear();
    glslang::GlslangToSpv(*program.getIntermediate(EShLangVertex), out.vertex, &options);
    glslang::GlslangToSpv(*program.getIntermediate(EShLangFragment), out.fragment, &options);
    return true;
}

void ShutdownSpirvCompiler()
{
    if (s_Initialized)
    {
        glslang::FinalizeProcess();
        s_Initialized = false;
    }
}

} // namespace gfx
