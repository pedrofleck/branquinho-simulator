// ============================================================================
// gfx/vulkan/program.cpp - Programas de shader (backend Vulkan)
//
// Fase 3, passo 1: confere que os arquivos existem (lendo-os com
// gfx::LoadShaderSource, como o OpenGL) e registra o programa. A compilação
// para SPIR-V com o glslang, a reflexão (push constants e bindings) e os
// VkShaderModule entram no próximo passo; até lá não há uniforms.
// ============================================================================

#include "gfx/program.h"

#include <cstdlib>
#include <string>
#include <vector>

#include "gfx/shader_source.h"

namespace gfx
{

namespace
{
struct ProgramRecord
{
    bool        alive = false;
    std::string vertex_path;
    std::string fragment_path;
};

std::vector<ProgramRecord> s_Programs(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreePrograms;
ProgramHandle              s_Current;

ProgramRecord* GetProgram(ProgramHandle h)
{
    return (h.id != 0 && h.id < s_Programs.size() && s_Programs[h.id].alive) ? &s_Programs[h.id] : nullptr;
}

void RequireFile(const char* path)
{
    std::string source;
    if (!LoadShaderSource(path, ShaderTarget::Vulkan, source))
        std::exit(EXIT_FAILURE);
}
} // namespace

ProgramHandle CreateProgramFromFiles(const char* vertex_path, const char* fragment_path)
{
    RequireFile(vertex_path);
    RequireFile(fragment_path);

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
    s_Programs[h.id] = ProgramRecord{ true, vertex_path, fragment_path };
    return h;
}

void DestroyProgram(ProgramHandle& program)
{
    if (ProgramRecord* p = GetProgram(program))
    {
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

UniformLocation GetUniformLocation(ProgramHandle, const char*)
{
    return UniformLocation();
}

void SetUniform(UniformLocation, int)              {}
void SetUniform(UniformLocation, float)            {}
void SetUniform(UniformLocation, const glm::vec2&) {}
void SetUniform(UniformLocation, const glm::vec3&) {}
void SetUniform(UniformLocation, const glm::vec4&) {}
void SetUniform(UniformLocation, const glm::mat3&) {}
void SetUniform(UniformLocation, const glm::mat4&) {}

std::uint32_t GetNativeProgram(ProgramHandle)
{
    return 0; // Só existe no backend OpenGL
}

} // namespace gfx
