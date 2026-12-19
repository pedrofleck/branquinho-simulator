// ============================================================================
// scene_block.glsl - Flags globais/da passada e fade das árvores
//
// Preenchido pelos setters de src/gfx/uniform_buffer.cpp (SetWaterSystemActive,
// SetTreeFade, ...) e espelhado em C++ por gfx::SceneBlock
// (include/gfx/uniform_blocks.h): ao mudar algo aqui, mude lá também.
// ============================================================================

layout(std140, set = 0, binding = 2) uniform SceneBlock
{
    vec2 tree_lod_fade;         // (start_m, end_m) para crossfade 3D -> impostor 2D
    vec2 tree_outer_fade;       // (inner_m, outer_m) para dissolução na borda do raio
    vec3 tree_fade_center;      // centro (XZ) da área de desenho das árvores
    int  has_satellite_texture; // 1 quando o modo de satélite (F10) está ativo
    int  has_terrain_splatmaps; // 1 quando os ativos de terreno multi-material foram carregados
    int  has_terrain_pbr_maps;  // 1 quando TerrainNormals e TerrainARM estão ativos nesta passada
    int  has_water_system;      // 1 quando o sistema dedicado de água está ativo
    int  sidewalk_style;        // 0 = Concreto, 1 = Pedra de Basalto
};
