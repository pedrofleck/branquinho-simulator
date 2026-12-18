// ============================================================================
// backend.glsl - Qualificadores que dependem do backend gráfico
//
// Incluído logo após o #version por todos os shaders de arquivo. O mesmo fonte
// compila para os dois backends:
//   - OpenGL 3.3: gfx::CreateProgramFromFiles mantém "#version 330 core". As
//     variáveis entre estágios são casadas pelo nome, os blocos são ligados
//     pelo nome (BindSharedBlocks) e cada sampler recebe sua unidade de textura
//     por SetUniform.
//   - Vulkan: o #version vira 450 e o glslang define VULKAN. Variáveis entre
//     estágios têm location explícita, os blocos compartilhados ficam no set 0
//     (binding = binding point de gfx/uniform_blocks.h) e os samplers no set 1
//     (binding = unidade de textura usada no OpenGL). Os uniforms avulsos
//     formam o bloco de push constants de cada shader.
//
// Uso:
//   IO_LOCATION(0) out vec2 v_uv;                     (vertex)
//   IO_LOCATION(0) in  vec2 v_uv;                     (fragment)
//   UNIFORM_BLOCK(1) CameraBlock { ... };             (binding point)
//   TEXTURE_UNIT(5) sampler2D TerrainMacroAlbedo;     (unidade de textura)
//   VERTEX_INDEX                                      (gl_VertexID / gl_VertexIndex)
// ============================================================================

#ifdef VULKAN
#define IO_LOCATION(n)   layout(location = n)
#define UNIFORM_BLOCK(n) layout(std140, set = 0, binding = n) uniform
#define TEXTURE_UNIT(n)  layout(set = 1, binding = n) uniform
#define VERTEX_INDEX     gl_VertexIndex
#else
#define IO_LOCATION(n)
#define UNIFORM_BLOCK(n) layout(std140) uniform
#define TEXTURE_UNIT(n)  uniform
#define VERTEX_INDEX     gl_VertexID
#endif
