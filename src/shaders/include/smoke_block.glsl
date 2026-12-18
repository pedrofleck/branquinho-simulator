// ============================================================================
// smoke_block.glsl - Caixa da carroceria do ônibus para o soft-fade da fumaça
//
// Preenchido a cada SmokeSystem::Draw() (particles.cpp) e espelhado em C++ por
// gfx::SmokeBlock (include/gfx/uniform_blocks.h): ao mudar algo aqui, mude lá.
// ============================================================================

UNIFORM_BLOCK(5) SmokeBlock
{
    mat4 bus_inv_model;  // Mundo -> espaço do modelo do ônibus
    vec3 bus_cabin_min;  // AABB da carroceria no espaço do modelo
    vec3 bus_cabin_max;
};
