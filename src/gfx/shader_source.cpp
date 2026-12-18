// ============================================================================
// gfx/shader_source.cpp - Leitura dos shaders de arquivo (#include e #version)
// ============================================================================

#include "gfx/shader_source.h"

#include <cstdio>
#include <fstream>

namespace gfx
{

namespace
{
bool StartsWithDirective(const std::string& line, const char* directive, size_t& first)
{
    first = line.find_first_not_of(" \t");
    if (first == std::string::npos)
        return false;
    const std::string d(directive);
    return line.compare(first, d.size(), d) == 0;
}

// A sintaxe do #include é a mesma do glslc (GL_GOOGLE_include_directive), mas a
// expansão é feita aqui para os dois backends.
bool ReadWithIncludes(const std::string& path, ShaderTarget target, std::string& out, int depth)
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

        size_t first = 0;
        if (StartsWithDirective(line, "#version", first))
        {
            if (depth > 0)
            {
                fprintf(stderr, "ERROR: #version em arquivo incluído \"%s\":%d.\n", path.c_str(), line_number);
                return false;
            }
            out += ShaderVersionLine(target);
            out += '\n';
            continue;
        }

        if (StartsWithDirective(line, "#include", first))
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
            if (!ReadWithIncludes(inc_path, target, out, depth + 1))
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
} // namespace

const char* ShaderVersionLine(ShaderTarget target)
{
    return (target == ShaderTarget::Vulkan) ? "#version 450" : "#version 330 core";
}

bool LoadShaderSource(const std::string& path, ShaderTarget target, std::string& out)
{
    out.clear();
    if (!ReadWithIncludes(path, target, out, 0))
    {
        fprintf(stderr, "ERROR: Cannot open file \"%s\".\n", path.c_str());
        return false;
    }
    return true;
}

} // namespace gfx
