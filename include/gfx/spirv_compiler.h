// ============================================================================
// gfx/spirv_compiler.h - Compilação dos shaders de arquivo para SPIR-V (glslang)
//
// Usado pela ferramenta de build tools/shader_compiler.cpp (validação dos
// shaders) e pelo backend Vulkan em tempo de execução (gfx::CreateProgramFromFiles,
// inclusive o recarregamento da tecla R). O fonte vem de gfx::LoadShaderSource
// com o alvo Vulkan (#version 450, macro VULKAN).
// ============================================================================

#ifndef _GFX_SPIRV_COMPILER_H
#define _GFX_SPIRV_COMPILER_H

#include <cstdint>
#include <string>
#include <vector>

namespace gfx
{

struct SpirvReflection
{
    struct Block
    {
        std::string name;               // Nome do tipo do bloco (ex.: CameraBlock, ObjectConstants)
        int         set           = -1;
        int         binding       = -1;
        int         size          = 0;  // Bytes até o fim do último membro (sem o padding final)
        bool        push_constant = false;
    };
    struct Member
    {
        std::string name;
        int         block  = -1;        // Índice em blocks
        int         offset = 0;
        int         size   = 0;         // Bytes ocupados (mat3 em std430 = 3 colunas de 16 bytes)
    };
    struct Sampler
    {
        std::string name;
        int         set      = -1;
        int         binding  = -1;
        bool        is_array = false;   // sampler2DArray
    };
    struct VertexInput
    {
        std::string name;
        int         location  = -1;
        int         locations = 1;      // mat4 ocupa 4 locations
    };

    std::vector<Block>       blocks;
    std::vector<Member>      members;   // Membros de todos os blocos (inclusive os inativos)
    std::vector<Sampler>     samplers;
    std::vector<VertexInput> vertex_inputs;

    // Índice em blocks do bloco de push constants (-1 se não houver).
    int PushConstantBlock() const;
};

struct SpirvProgram
{
    std::vector<std::uint32_t> vertex;
    std::vector<std::uint32_t> fragment;
    SpirvReflection            reflection;
};

// Compila e liga o par vertex/fragment (Vulkan 1.3 / SPIR-V 1.6). Em caso de
// erro imprime o log do glslang em stderr e retorna false.
bool CompileSpirvProgram(const std::string& vertex_path, const std::string& fragment_path, SpirvProgram& out);

// Serialização (cache em disco do backend Vulkan). Deserialize retorna false se os dados
// estiverem truncados ou forem de outra versão do formato.
void SerializeSpirvProgram(const SpirvProgram& program, std::vector<std::uint8_t>& out);
bool DeserializeSpirvProgram(const std::vector<std::uint8_t>& data, SpirvProgram& out);

// Libera o glslang (opcional; chamar no fim do programa).
void ShutdownSpirvCompiler();

} // namespace gfx

#endif // _GFX_SPIRV_COMPILER_H
