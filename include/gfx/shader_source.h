// ============================================================================
// gfx/shader_source.h - Leitura dos shaders de arquivo (#include)
//
// Os shaders de src/shaders/ são GLSL 450 para Vulkan. Ao carregar um arquivo,
// as diretivas #include "caminho" (relativas ao arquivo que inclui) são
// expandidas aqui, com #line para manter os números de linha dos logs. Um
// #version só é aceito no arquivo principal.
//
// Usado pelo backend Vulkan (via gfx::CompileSpirvProgram) e pela ferramenta
// tools/shader_compiler.cpp, que valida os shaders durante o build.
// ============================================================================

#ifndef _GFX_SHADER_SOURCE_H
#define _GFX_SHADER_SOURCE_H

#include <string>

namespace gfx
{

// Lê o arquivo e expande os #include. Retorna false (e imprime o motivo em
// stderr) se algum arquivo não puder ser aberto ou se um #include estiver malformado.
bool LoadShaderSource(const std::string& path, std::string& out);

} // namespace gfx

#endif // _GFX_SHADER_SOURCE_H
