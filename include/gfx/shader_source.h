// ============================================================================
// gfx/shader_source.h - Leitura dos shaders de arquivo para cada backend
//
// Os shaders de src/shaders/ têm um único fonte para OpenGL e Vulkan
// (ROADMAP_VULKAN.md, Fase 2). Ao carregar um arquivo:
//   - diretivas #include "caminho" (relativas ao arquivo que inclui) são
//     expandidas aqui, com #line para manter os números de linha dos logs;
//   - a linha #version do arquivo principal é trocada pela do alvo:
//     "#version 330 core" no OpenGL e "#version 450" no Vulkan (onde o
//     glslang define a macro VULKAN; ver src/shaders/include/backend.glsl).
//
// Não depende do OpenGL: é usado também pela ferramenta tools/shader_compiler.cpp,
// que gera o SPIR-V durante o build.
// ============================================================================

#ifndef _GFX_SHADER_SOURCE_H
#define _GFX_SHADER_SOURCE_H

#include <string>

namespace gfx
{

enum class ShaderTarget
{
    OpenGL33,
    Vulkan,
};

// Linha #version usada para o alvo (sem a quebra de linha).
const char* ShaderVersionLine(ShaderTarget target);

// Lê o arquivo, expande os #include e ajusta o #version. Retorna false (e
// imprime o motivo em stderr) se algum arquivo não puder ser aberto ou se um
// #include estiver malformado.
bool LoadShaderSource(const std::string& path, ShaderTarget target, std::string& out);

} // namespace gfx

#endif // _GFX_SHADER_SOURCE_H
