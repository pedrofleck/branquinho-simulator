// ============================================================================
// gfx/uniform_buffer.h - Buffers de uniforms (UBOs) da GPU
//
// UniformBuffer envia um bloco para um binding point fixo (gfx::UniformBlockBinding).
// O conteúdo vale para os draws seguintes; cada versão vai para a memória
// temporária do quadro (src/gfx/vulkan/uniform_buffer.cpp).
//
// UploadCameraBlock() preenche o CameraBlock (view, projection, posição da
// câmera e plano de recorte) lido por todos os shaders que incluem
// src/shaders/include/camera_block.glsl. Chame no início de cada passada.
//
// Os setters de SceneBlock (src/shaders/include/scene_block.glsl) guardam uma
// cópia na CPU e só reenviam o bloco quando algum valor muda. O valor vale
// para os draws seguintes, como os antigos uniforms avulsos.
// ============================================================================

#ifndef _GFX_UNIFORM_BUFFER_H
#define _GFX_UNIFORM_BUFFER_H

#include <cstddef>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace gfx
{

class UniformBuffer
{
public:
    // Envia 'size' bytes e liga o buffer ao binding point. O buffer é criado no
    // primeiro envio e reespecificado a cada chamada ("orphaning"), para a CPU
    // não esperar a GPU terminar de ler o conteúdo da passada anterior.
    void Upload(const void* data, std::size_t size, unsigned int binding);
    void Destroy();

private:
    unsigned int m_Buffer = 0;
};

void UploadCameraBlock(const glm::mat4& view,
                       const glm::mat4& projection,
                       const glm::vec3& camera_position,
                       const glm::vec4& clip_plane = glm::vec4(0.0f));

void SetSatelliteTerrain(bool active);
void SetTerrainSplatmapsLoaded(bool loaded);
void SetTerrainPbrMaps(bool active);
void SetWaterSystemActive(bool active);
void SetSidewalkStyle(int style);
void SetTreeFade(const glm::vec2& lod_fade, const glm::vec2& outer_fade, const glm::vec3& center);

// Libera os buffers compartilhados deste módulo (chamar antes de destruir o contexto).
void DestroySharedUniformBuffers();

} // namespace gfx

#endif // _GFX_UNIFORM_BUFFER_H
