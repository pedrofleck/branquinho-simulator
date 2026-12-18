// ============================================================================
// gfx/spirv_compiler.cpp - Compilação GLSL -> SPIR-V com o glslang
// ============================================================================

#include "gfx/spirv_compiler.h"

#include <cstdio>
#include <cstring>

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

namespace
{
constexpr std::uint32_t kSerialMagic   = 0x56505342; // "BSPV"
constexpr std::uint32_t kSerialVersion = 1;          // Aumente ao mudar o formato ou a reflexão

struct Writer
{
    std::vector<std::uint8_t>& out;
    void U32(std::uint32_t v) { out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(&v),
                                           reinterpret_cast<const std::uint8_t*>(&v) + 4); }
    void I32(int v) { U32(static_cast<std::uint32_t>(v)); }
    void Str(const std::string& s) { U32(static_cast<std::uint32_t>(s.size())); out.insert(out.end(), s.begin(), s.end()); }
    void Words(const std::vector<std::uint32_t>& w) { U32(static_cast<std::uint32_t>(w.size())); for (std::uint32_t x : w) U32(x); }
};

struct Reader
{
    const std::vector<std::uint8_t>& in;
    std::size_t pos = 0;
    bool ok = true;
    std::uint32_t U32()
    {
        if (pos + 4 > in.size()) { ok = false; return 0; }
        std::uint32_t v;
        std::memcpy(&v, in.data() + pos, 4);
        pos += 4;
        return v;
    }
    int I32() { return static_cast<int>(U32()); }
    std::string Str()
    {
        const std::uint32_t n = U32();
        if (!ok || pos + n > in.size()) { ok = false; return std::string(); }
        std::string s(reinterpret_cast<const char*>(in.data() + pos), n);
        pos += n;
        return s;
    }
    std::vector<std::uint32_t> Words()
    {
        const std::uint32_t n = U32();
        std::vector<std::uint32_t> w;
        if (!ok || pos + static_cast<std::size_t>(n) * 4 > in.size()) { ok = false; return w; }
        w.resize(n);
        std::memcpy(w.data(), in.data() + pos, static_cast<std::size_t>(n) * 4);
        pos += static_cast<std::size_t>(n) * 4;
        return w;
    }
};
} // namespace

void SerializeSpirvProgram(const SpirvProgram& program, std::vector<std::uint8_t>& out)
{
    out.clear();
    Writer w{ out };
    w.U32(kSerialMagic);
    w.U32(kSerialVersion);
    w.Words(program.vertex);
    w.Words(program.fragment);
    const SpirvReflection& r = program.reflection;
    w.U32(static_cast<std::uint32_t>(r.blocks.size()));
    for (const auto& b : r.blocks) { w.Str(b.name); w.I32(b.set); w.I32(b.binding); w.I32(b.size); w.U32(b.push_constant ? 1 : 0); }
    w.U32(static_cast<std::uint32_t>(r.members.size()));
    for (const auto& m : r.members) { w.Str(m.name); w.I32(m.block); w.I32(m.offset); w.I32(m.size); }
    w.U32(static_cast<std::uint32_t>(r.samplers.size()));
    for (const auto& s : r.samplers) { w.Str(s.name); w.I32(s.set); w.I32(s.binding); w.U32(s.is_array ? 1 : 0); }
    w.U32(static_cast<std::uint32_t>(r.vertex_inputs.size()));
    for (const auto& v : r.vertex_inputs) { w.Str(v.name); w.I32(v.location); w.I32(v.locations); }
}

bool DeserializeSpirvProgram(const std::vector<std::uint8_t>& data, SpirvProgram& out)
{
    Reader r{ data };
    if (r.U32() != kSerialMagic || r.U32() != kSerialVersion)
        return false;
    SpirvProgram p;
    p.vertex   = r.Words();
    p.fragment = r.Words();
    const std::uint32_t blocks = r.U32();
    for (std::uint32_t i = 0; r.ok && i < blocks; ++i)
    {
        SpirvReflection::Block b;
        b.name = r.Str(); b.set = r.I32(); b.binding = r.I32(); b.size = r.I32(); b.push_constant = r.U32() != 0;
        p.reflection.blocks.push_back(b);
    }
    const std::uint32_t members = r.U32();
    for (std::uint32_t i = 0; r.ok && i < members; ++i)
    {
        SpirvReflection::Member m;
        m.name = r.Str(); m.block = r.I32(); m.offset = r.I32(); m.size = r.I32();
        if (m.block < 0 || m.block >= static_cast<int>(p.reflection.blocks.size()))
            return false;
        p.reflection.members.push_back(m);
    }
    const std::uint32_t samplers = r.U32();
    for (std::uint32_t i = 0; r.ok && i < samplers; ++i)
    {
        SpirvReflection::Sampler s;
        s.name = r.Str(); s.set = r.I32(); s.binding = r.I32(); s.is_array = r.U32() != 0;
        p.reflection.samplers.push_back(s);
    }
    const std::uint32_t inputs = r.U32();
    for (std::uint32_t i = 0; r.ok && i < inputs; ++i)
    {
        SpirvReflection::VertexInput v;
        v.name = r.Str(); v.location = r.I32(); v.locations = r.I32();
        p.reflection.vertex_inputs.push_back(v);
    }
    if (!r.ok || r.pos != data.size() || p.vertex.empty() || p.fragment.empty())
        return false;
    out = std::move(p);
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
