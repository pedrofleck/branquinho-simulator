// ============================================================================
// gfx/program.cpp - Programas de shader e uniforms avulsos (backend OpenGL)
// ============================================================================

#include "gfx/program.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include <glad/glad.h>
#include <glm/gtc/type_ptr.hpp>

#include "gfx/uniform_blocks.h"

namespace gfx
{

namespace
{
std::vector<GLuint>        s_Programs(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreePrograms;
ProgramHandle              s_Current;

GLuint Native(ProgramHandle h)
{
    return (h.id != 0 && h.id < s_Programs.size()) ? s_Programs[h.id] : 0;
}

// Lê um arquivo de shader expandindo diretivas #include "caminho" (relativas ao
// diretório do arquivo que inclui). Diretivas #line mantêm os números de linha
// dos logs de compilação corretos dentro de cada arquivo. A sintaxe é a mesma
// aceita pelo glslc (GL_GOOGLE_include_directive), para o futuro porte a SPIR-V.
bool ReadShaderSourceWithIncludes(const std::string& path, std::string& out, int depth)
{
    if (depth > 8)
    {
        fprintf(stderr, "ERROR: #include aninhado demais (ciclo?) em \"%s\".\n", path.c_str());
        return false;
    }

    std::ifstream file(path, std::ios::in | std::ios::binary);
    if (!file.is_open())
        return false;

    const size_t slash = path.find_last_of("/\\");
    const std::string dir = (slash == std::string::npos) ? std::string() : path.substr(0, slash + 1);

    std::string line;
    int line_number = 0;
    while (std::getline(file, line))
    {
        ++line_number;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        const size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line.compare(first, 8, "#include") == 0)
        {
            const size_t q0 = line.find('"', first + 8);
            const size_t q1 = (q0 == std::string::npos) ? std::string::npos : line.find('"', q0 + 1);
            if (q1 == std::string::npos)
            {
                fprintf(stderr, "ERROR: #include malformado em \"%s\":%d.\n", path.c_str(), line_number);
                return false;
            }
            const std::string inc_path = dir + line.substr(q0 + 1, q1 - q0 - 1);
            out += "#line 1\n";
            if (!ReadShaderSourceWithIncludes(inc_path, out, depth + 1))
            {
                fprintf(stderr, "ERROR: Cannot open included file \"%s\" (from \"%s\":%d).\n",
                        inc_path.c_str(), path.c_str(), line_number);
                return false;
            }
            out += "#line " + std::to_string(line_number + 1) + "\n";
            continue;
        }

        out += line;
        out += '\n';
    }
    return true;
}


// Compila um estágio e imprime o log (avisos inclusive). Retorna 0 em caso de erro.
GLuint CompileStage(GLenum type, const std::string& source, const char* name)
{
    GLuint shader = glCreateShader(type);
    const GLchar* text   = source.c_str();
    const GLint   length = static_cast<GLint>(source.length());
    glShaderSource(shader, 1, &text, &length);
    glCompileShader(shader);

    GLint compiled_ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled_ok);
    GLint log_length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_length);
    if (log_length > 1)
    {
        std::vector<GLchar> log(static_cast<size_t>(log_length));
        glGetShaderInfoLog(shader, log_length, nullptr, log.data());
        fprintf(stderr, "%s: OpenGL compilation of \"%s\"%s.\n== Start of compilation log\n%s== End of compilation log\n",
                compiled_ok ? "WARNING" : "ERROR", name, compiled_ok ? "" : " failed", log.data());
    }
    if (!compiled_ok)
    {
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

// Liga os blocos de uniforms compartilhados (gfx/uniform_blocks.h) aos seus
// binding points. Programas que não declaram um bloco simplesmente o ignoram.
void BindSharedBlocks(GLuint program_id)
{
    static const struct { const char* name; GLuint binding; } kSharedBlocks[] = {
        { kLightingBlockName, kLightingBlockBinding },
        { kCameraBlockName,   kCameraBlockBinding   },
        { kSceneBlockName,    kSceneBlockBinding    },
        { kWaterBlockName,    kWaterBlockBinding    },
        { kSkyBlockName,      kSkyBlockBinding      },
        { kSmokeBlockName,    kSmokeBlockBinding    },
    };
    for (const auto& block : kSharedBlocks)
    {
        const GLuint index = glGetUniformBlockIndex(program_id, block.name);
        if (index != GL_INVALID_INDEX)
            glUniformBlockBinding(program_id, index, block.binding);
    }
}

ProgramHandle Link(GLuint vs, GLuint fs, const char* name)
{
    if (vs == 0 || fs == 0)
    {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return ProgramHandle();
    }

    GLuint program_id = glCreateProgram();
    glAttachShader(program_id, vs);
    glAttachShader(program_id, fs);
    glLinkProgram(program_id);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked_ok = GL_FALSE;
    glGetProgramiv(program_id, GL_LINK_STATUS, &linked_ok);
    if (linked_ok == GL_FALSE)
    {
        GLint log_length = 0;
        glGetProgramiv(program_id, GL_INFO_LOG_LENGTH, &log_length);
        std::vector<GLchar> log(static_cast<size_t>(log_length > 1 ? log_length : 1), 0);
        glGetProgramInfoLog(program_id, static_cast<GLsizei>(log.size()), nullptr, log.data());
        fprintf(stderr, "ERROR: OpenGL linking of program \"%s\" failed.\n== Start of link log\n%s\n== End of link log\n",
                name, log.data());
        glDeleteProgram(program_id);
        return ProgramHandle();
    }

    BindSharedBlocks(program_id);

    ProgramHandle h;
    if (!s_FreePrograms.empty())
    {
        h.id = s_FreePrograms.back();
        s_FreePrograms.pop_back();
        s_Programs[h.id] = program_id;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Programs.size());
        s_Programs.push_back(program_id);
    }
    return h;
}

std::string ReadShaderFileOrExit(const char* path)
{
    std::string source;
    if (!ReadShaderSourceWithIncludes(path, source, 0))
    {
        fprintf(stderr, "ERROR: Cannot open file \"%s\".\n", path);
        std::exit(EXIT_FAILURE);
    }
    return source;
}
} // namespace

ProgramHandle CreateProgramFromFiles(const char* vertex_path, const char* fragment_path)
{
    const GLuint vs = CompileStage(GL_VERTEX_SHADER,   ReadShaderFileOrExit(vertex_path),   vertex_path);
    const GLuint fs = CompileStage(GL_FRAGMENT_SHADER, ReadShaderFileOrExit(fragment_path), fragment_path);
    return Link(vs, fs, fragment_path);
}

ProgramHandle CreateProgramFromSource(const char* vertex_source, const char* fragment_source, const char* debug_name)
{
    const std::string vs_name = std::string(debug_name) + " (vertex)";
    const std::string fs_name = std::string(debug_name) + " (fragment)";
    const GLuint vs = CompileStage(GL_VERTEX_SHADER,   vertex_source,   vs_name.c_str());
    const GLuint fs = CompileStage(GL_FRAGMENT_SHADER, fragment_source, fs_name.c_str());
    return Link(vs, fs, debug_name);
}

void DestroyProgram(ProgramHandle& program)
{
    const GLuint id = Native(program);
    if (id != 0)
    {
        if (s_Current.id == program.id)
        {
            glUseProgram(0);
            s_Current = ProgramHandle();
        }
        glDeleteProgram(id);
        s_Programs[program.id] = 0;
        s_FreePrograms.push_back(program.id);
    }
    program = ProgramHandle();
}

void UseProgram(ProgramHandle program)
{
    s_Current = (Native(program) != 0) ? program : ProgramHandle();
    glUseProgram(Native(s_Current));
}

ProgramHandle GetCurrentProgram()
{
    return s_Current;
}

UniformLocation GetUniformLocation(ProgramHandle program, const char* name)
{
    UniformLocation loc;
    const GLuint id = Native(program);
    if (id != 0)
        loc.value = glGetUniformLocation(id, name);
    return loc;
}

void SetUniform(UniformLocation loc, int value)                { if (loc) glUniform1i(loc.value, value); }
void SetUniform(UniformLocation loc, float value)              { if (loc) glUniform1f(loc.value, value); }
void SetUniform(UniformLocation loc, const glm::vec2& value)   { if (loc) glUniform2f(loc.value, value.x, value.y); }
void SetUniform(UniformLocation loc, const glm::vec3& value)   { if (loc) glUniform3f(loc.value, value.x, value.y, value.z); }
void SetUniform(UniformLocation loc, const glm::vec4& value)   { if (loc) glUniform4f(loc.value, value.x, value.y, value.z, value.w); }
void SetUniform(UniformLocation loc, const glm::mat3& value)   { if (loc) glUniformMatrix3fv(loc.value, 1, GL_FALSE, glm::value_ptr(value)); }
void SetUniform(UniformLocation loc, const glm::mat4& value)   { if (loc) glUniformMatrix4fv(loc.value, 1, GL_FALSE, glm::value_ptr(value)); }

std::uint32_t GetNativeProgram(ProgramHandle program)
{
    return Native(program);
}

} // namespace gfx
