// ============================================================================
// object_constants.glsl - Estado por objeto do programa principal da cena
//
// Incluído por shader_vertex.glsl e shader_fragment.glsl. Os valores mudam a
// cada draw e são definidos pelos setters de gfx/object_uniforms.h
// (gfx::SetModelMatrix, SetObjectId, SetMaterialKd, SetTint, ...).
//
//   - OpenGL 3.3: uniforms avulsos (um glUniform por setter).
//   - Vulkan: bloco de push constants (layout std430, 180 bytes) espelhado em
//     C++ por gfx::ObjectConstants (include/gfx/object_uniforms.h): ao mudar
//     algo aqui, mude lá também. O shader_compiler confere os offsets.
// ============================================================================

#ifdef VULKAN
layout(push_constant) uniform ObjectConstants
{
    mat4  model;                    // Matriz Model: coordenadas locais -> coordenadas do mundo
    vec4  bbox_min;                 // Menor coordenada XYZ da caixa delimitadora do objeto
    vec4  bbox_max;                 // Maior coordenada XYZ da caixa delimitadora do objeto
    vec3  material_Kd;              // Albedo base (linear); com textura, multiplica a imagem
    float material_metallic;        // Metalicidade [0..1]
    vec3  prop_tint;                // Multiplicador/destaque do editor para props
    float prop_alpha;               // Opacidade do prop (0.55 para preview fantasma)
    vec3  mirror_uv_min;            // Bbox mínima do retrovisor no espaço do modelo
    float material_roughness;       // Rugosidade perceptual [0.04..1.0]
    vec3  mirror_uv_max;            // Bbox máxima do retrovisor no espaço do modelo
    float material_clearcoat;       // Intensidade do verniz [0..1]
    float material_clearcoat_gloss; // Brilho do verniz [0..1]
    int   material_alpha_mode;      // Uso do alfa da textura: 0 = ignora, 1 = recorte, 2 = translúcido (vidro)
    int   object_id;                // Constantes SPHERE, PLANE, BUS, ... de shader_fragment.glsl
    int   use_instancing;           // 1 = usa a matriz por instância (atributo 4) no lugar de model
    int   use_material_texture;     // 1 quando o material atual tem textura ligada em MaterialDiffuseTex
};
#else
uniform mat4  model;
uniform vec4  bbox_min;
uniform vec4  bbox_max;
uniform vec3  material_Kd;
uniform float material_metallic;
uniform vec3  prop_tint;
uniform float prop_alpha;
uniform vec3  mirror_uv_min;
uniform float material_roughness;
uniform vec3  mirror_uv_max;
uniform float material_clearcoat;
uniform float material_clearcoat_gloss;
uniform int   material_alpha_mode;
uniform int   object_id;
uniform int   use_instancing;
uniform int   use_material_texture;
#endif
