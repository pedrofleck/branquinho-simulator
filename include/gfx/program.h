// ============================================================================
// gfx/program.h - Programas de shader (vertex + fragment) e uniforms avulsos
//
//   gfx::ProgramHandle prog = gfx::CreateProgramFromFiles("../../src/shaders/a_vertex.glsl",
//                                                         "../../src/shaders/a_fragment.glsl");
//   gfx::UniformLocation u_alpha = gfx::GetUniformLocation(prog, "u_alpha");
//   gfx::UseProgram(prog);
//   gfx::SetUniform(u_alpha, 0.5f);           // vale para o programa em uso
//
// Todos os shaders ficam em arquivos de src/shaders/ (fonte único OpenGL 3.3 /
// Vulkan, ver gfx/shader_source.h e src/shaders/include/backend.glsl) e entram
// na validação SPIR-V do build (SHADER_PROGRAMS no CMakeLists.txt). Podem usar
// #include "caminho" (relativo ao arquivo) e os blocos compartilhados de
// gfx/uniform_blocks.h são ligados automaticamente.
//
// Backend OpenGL: programa GLSL 330 e glUniform*.
// Backend Vulkan (futuro): o par de shaders vira módulos SPIR-V de um pipeline;
// os uniforms avulsos de cada shader formam um bloco de push constants e
// SetUniform escreve no offset do membro (obtido por reflexão do SPIR-V).
// ============================================================================

#ifndef _GFX_PROGRAM_H
#define _GFX_PROGRAM_H

#include <cstdint>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace gfx
{

struct ProgramHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(const ProgramHandle& o) const { return id == o.id; }
    bool operator!=(const ProgramHandle& o) const { return id != o.id; }
};

struct UniformLocation
{
    std::int32_t value = -1;
    explicit operator bool() const { return value >= 0; }
};

// Retornam o handle nulo (e registram o log) se a compilação ou a ligação falhar.
// Arquivo ausente encerra o programa, como antes.
ProgramHandle   CreateProgramFromFiles(const char* vertex_path, const char* fragment_path);
void            DestroyProgram(ProgramHandle& program);

// Programa usado pelos próximos draws (nulo = nenhum).
void            UseProgram(ProgramHandle program);
ProgramHandle   GetCurrentProgram();

// Uniform que não existe (ou que o compilador eliminou) gera uma localização nula; SetUniform a ignora.
UniformLocation GetUniformLocation(ProgramHandle program, const char* name);

// Os setters valem para o programa em uso (UseProgram).
void SetUniform(UniformLocation loc, int value);
void SetUniform(UniformLocation loc, float value);
void SetUniform(UniformLocation loc, const glm::vec2& value);
void SetUniform(UniformLocation loc, const glm::vec3& value);
void SetUniform(UniformLocation loc, const glm::vec4& value);
void SetUniform(UniformLocation loc, const glm::mat3& value);
void SetUniform(UniformLocation loc, const glm::mat4& value);

// Identificador nativo (GLuint), usado internamente pela camada gfx.
std::uint32_t   GetNativeProgram(ProgramHandle program);

} // namespace gfx

#endif // _GFX_PROGRAM_H
