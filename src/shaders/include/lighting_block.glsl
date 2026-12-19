// ============================================================================
// lighting_block.glsl - Iluminação compartilhada (Sol, ambiente, névoa, luzes)
//
// Incluído com #include pelos shaders que iluminam a cena. Preenchido uma vez
// por passada por Lighting::UploadUniformBlock() (lighting.cpp) e espelhado em
// C++ por gfx::LightingBlock (include/gfx/uniform_blocks.h): ao mudar algo
// aqui, mude lá também (os static_assert de lá conferem o layout std140).
//
// O bloco não tem nome de instância, então os membros são acessados direto
// (sun_color, point_lights[i], ...), como os antigos uniforms avulsos.
// ============================================================================

// Fonte de luz local direcionada (postes, faróis, lanternas, piscas)
struct PointLight
{
    vec3  position;         // Posição no mundo (XYZ)
    float intensity;        // Intensidade multiplicadora
    vec3  direction;        // Direção principal do feixe (ex.: (0, -1, 0) apontando para baixo)
    float constant;         // Atenuação constante (kc)
    vec3  color;            // Cor multiplicadora (0.0 a 1.0)
    float linear;           // Atenuação linear (kl)
    float quadratic;        // Atenuação quadrática (kq)
    float inner_cutoff_cos; // Cosseno do ângulo interno do cone (iluminação máxima)
    float outer_cutoff_cos; // Cosseno do ângulo externo de corte (0 luz fora dele)
};

#define MAX_POINT_LIGHTS 24

layout(std140, set = 0, binding = 0) uniform LightingBlock
{
    vec4       sun_direction;      // Vetor unitário l que aponta para o Sol (World coordinates)
    vec3       sun_color;          // Cor e intensidade da luz solar direta
    float      street_lamp_factor; // [0..1] intensidade dos postes (acesos à noite e meia-luz)
    vec3       ambient_color;      // Intensidade da luz ambiente atmosférica
    float      fog_density;        // Coeficiente de densidade da névoa exponencial (0 = sem névoa)
    vec3       fog_color;          // Cor da névoa no horizonte (sincronizada com o céu)
    int        num_point_lights;   // Quantas entradas de point_lights[] são válidas
    PointLight point_lights[MAX_POINT_LIGHTS];
};
