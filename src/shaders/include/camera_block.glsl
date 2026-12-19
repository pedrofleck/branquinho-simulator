// ============================================================================
// camera_block.glsl - Câmera da passada atual (view, projection, posição, recorte)
//
// Incluído com #include pelos shaders da cena. Preenchido no início de cada
// passada por gfx::UploadCameraBlock() (src/gfx/uniform_buffer.cpp) e
// espelhado em C++ por gfx::CameraBlock (include/gfx/uniform_blocks.h): ao
// mudar algo aqui, mude lá também.
// ============================================================================

layout(std140, set = 0, binding = 1) uniform CameraBlock
{
    mat4 view;            // Matriz View: coordenadas do mundo -> coordenadas da câmera
    mat4 projection;      // Matriz Projection: coordenadas da câmera -> clip space
    vec4 camera_position; // Posição da câmera no mundo (w = 1; evita inverse(view) por pixel)
    vec4 clip_plane;      // Plano de recorte do reflexo da água (zero = sem recorte)
};
