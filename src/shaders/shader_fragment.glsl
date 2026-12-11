#version 330 core

// ============================================================================
// shader_fragment.glsl - Fragment Shader Principal (Pipeline de Renderização)
//
// Executado na GPU uma vez para cada fragmento (pixel potencial) gerado pelo
// processo de rasterização dos triângulos. Responsável por:
//
//   1. Coordenadas de Textura (U, V) e Splatting Multi-Material do Terreno:
//      - Combina 8 materiais (splatmap_0 e splatmap_1) com modulação cromática
//        real de alta resolução (macro_albedo 4K) e micro-detalhe seamless.
//      - Preserva o modo de debug via F10 (satelite_2012_low.png via TextureImage2).
//      - Renderiza as árvores 3D instanciadas (TREE_TRUNK e TREE_CANOPY).
//
//   2. Modelo de Iluminação Fotométrico (Disney BRDF / Blinn-Phong):
//      - Difusa de Lambert: espalhamento isotrópico proporcional a dot(n, l).
//      - Especular de Blinn-Phong: reflexo direcionado usando o half-vector h.
//      - Efeito Fresnel de Schlick: reflexão intensificada em ângulos rasantes.
//      - Parâmetros Ks e q dinâmicos por material (água, asfalto, grama/terra).
//
//   3. Névoa Atmosférica Exponencial (Distance Fog) e Correção Gamma (sRGB).
// ============================================================================

// ============================================================================
// PAINEL DE AJUSTE EM TEMPO REAL (HOT-RELOAD: Salve este arquivo e aperte 'R' no jogo!)
// ============================================================================
// --- 1. Postes de Iluminação Pública ---
const vec3  LAMP_COLOR          = vec3(1.00, 0.82, 0.50); // Cor amarela quente (0.0 a 1.0)
const float LAMP_INTENSITY      = 3.0;                    // Potência da luz do poste
const float LAMP_ATT_CONSTANT   = 1.0;
const float LAMP_ATT_LINEAR     = 0.07;                   // Menor = luz alcança mais longe
const float LAMP_ATT_QUADRATIC  = 0.017;                  // Menor = queda mais suave nas bordas
const float LAMP_INNER_COS      = 0.45;                   // Cone central (~63 graus)
const float LAMP_OUTER_COS      = 0.05;                   // Corte horizontal (~87 graus, 0 luz para cima)

// --- 2. Faróis Frontais do Ônibus (Tecla 'L' liga/desliga) ---
const vec3  HEADLIGHT_COLOR           = vec3(1.00, 0.96, 0.88); // Branco halógeno/LED automotivo
const float HEADLIGHT_INTENSITY       = 4.5;                    // Potência do facho dos faróis
const float HEADLIGHT_SPILL_INTENSITY = 0.18;                   // Dispersão periférica larga perto do parachoque
const float HEADLIGHT_SPILL_COS       = 0.45;                   // Abertura do halo periférico (~63 graus)

// --- 3. Emissão Visual das Lâmpadas/Lentes Acesas ---
const vec3  BULB_GLOW_COLOR     = vec3(1.00, 0.92, 0.72);
const float BULB_GLOW_INTENSITY = 1.8;

// --- 4. Textura do Terreno (8 Materiais Placeholder via Texture2DArray) ---
const vec2  TERRAIN_WORLD_METERS        = vec2(1930.0, 1703.0); // 1 pixel = 1.0 metro em vale_processed.png
const float TERRAIN_MACRO_TINT_STRENGTH = 0.30;                 // Modulação cromática suave apenas em áreas naturais
const float TERRAIN_NORMAL_STRENGTH     = 0.85;                 // Força do relevo dos normal maps no terreno
const float TERRAIN_AO_STRENGTH         = 0.75;                 // Intensidade do Ambient Occlusion nos sulcos
const float TERRAIN_SPECULAR_SCALE      = 0.38;                 // Reduz brilho especular artificial em superfícies secas/porosas
// ============================================================================

// ----------------------------------------------------------------------------
// Atributos de Entrada (Interpolados linearmente pelo rasterizador a partir dos vértices)
// ----------------------------------------------------------------------------
in vec4 position_world;  // Posição do ponto no sistema de coordenadas do mundo (World)
in vec4 normal;          // Vetor normal à superfície no ponto atual (World)
in vec4 position_model;  // Posição local do vértice dentro do modelo OBJ original
in vec2 texcoords;       // Coordenadas de textura UV obtidas do arquivo OBJ
in float v_terrain_zone; // +1.0 = asfalto escuro com meio-fio, -1.0 = entorno com meio-fio, 0.0 = junção aberta

// ----------------------------------------------------------------------------
// Uniforms de Transformação (Comuns da cena)
// ----------------------------------------------------------------------------
uniform mat4 model;       // Matriz Model: coordenadas locais -> coordenadas do mundo
uniform mat4 view;        // Matriz View: coordenadas do mundo -> coordenadas da câmera
uniform mat4 projection;  // Matriz Projection: coordenadas da câmera -> NDC
uniform vec4 camera_position; // Posição da câmera no mundo (evita inverse(view) por pixel)

// ----------------------------------------------------------------------------
// Identificador do Objeto e Bounding Box
// ----------------------------------------------------------------------------
#define SPHERE         0
#define BUNNY          1
#define PLANE          2
#define BUS            3
#define LIGHTPOLE      4
#define LIGHTBULB      5
#define HEADLIGHT_LENS 6
#define TREE_TRUNK     7
#define TREE_CANOPY    8
#define CURB           11
#define PROP           12
#define STOP_REQUEST_LIGHT 13
#define TAIL_LIGHT_DIM     14
#define BRAKE_LIGHT_BRIGHT 15
#define BLINKER_LIGHT            16
#define REVERSE_LIGHT            17
#define HEADLIGHT_LENS_WITH_REAR 18
#define BUS_SIGN_LIGHT           19
#define MIRROR                   20
#define TREELINE                 21
#define TREE_FOLIAGE             22
#define BRIDGE_ASPHALT           23
#define BRIDGE_CONCRETE          24
#define SPEED_BUMP               25
uniform int object_id;

uniform vec4 bbox_min;  // Menor coordenada XYZ da caixa delimitadora do objeto
uniform vec4 bbox_max;  // Maior coordenada XYZ da caixa delimitadora do objeto

// ----------------------------------------------------------------------------
// Amostradores de Textura 2D (Unidades de textura ativas da GPU)
// ----------------------------------------------------------------------------
uniform sampler2D      TextureImage0;      // Unit 0: Textura difusa principal (tijolos)
uniform sampler2D      TextureImage1;      // Unit 1: Textura secundária (detalhe rochoso)
uniform sampler2D      TextureImage2;      // Unit 2: Ortofoto satelite_2012_low.png (alternada via F10)
uniform sampler2D      TerrainSplat0;      // Unit 3: Splatmap 0 RGBA (R=Asfalto Prin, G=Asfalto Sec, B=Calçada, A=Grama)
uniform sampler2D      TerrainSplat1;      // Unit 4: Splatmap 1 RGBA (R=Mata, G=Terra, B=Água, A=Prédio)
uniform sampler2D      TerrainMacroAlbedo; // Unit 5: Macro Albedo (sutil variação cromática regional)
uniform sampler2DArray TerrainMaterials;   // Unit 6: 8 texturas seamless placeholder (mat_0..mat_7)
uniform sampler2D      TreeBarkTex;        // Unit 7: Textura placeholder de casca de tronco
uniform sampler2D      TreeFoliageTex;     // Unit 8: Textura placeholder de folhagem de árvore
uniform sampler2DArray TerrainNormals;     // Unit 16: Normal Maps OpenGL lineares (mat_0..mat_7_nor)
uniform sampler2DArray TerrainARM;         // Unit 17: ARM lineares (R=AO, G=Roughness, B=Metallic)
uniform sampler2D      TreelineTex;        // Unit 18: Textura panorâmica RGBA da parede de mata fechada
uniform sampler2D      MaterialDiffuseTex; // Unit 15: textura difusa do material do .obj sendo desenhado (sRGB + alfa)
uniform int            use_material_texture; // 1 quando o material atual tem textura ligada em MaterialDiffuseTex

// Parâmetros do material (Disney Principled BRDF, tabela em bus_materials.cpp / props.cpp)
uniform vec3  material_Kd;              // Albedo base (linear); com textura, multiplica a imagem
uniform float material_metallic;        // Metalicidade [0..1]
uniform float material_roughness;       // Rugosidade perceptual [0.04..1.0]
uniform float material_clearcoat;       // Intensidade do verniz [0..1]
uniform float material_clearcoat_gloss; // Brilho do verniz [0..1]
uniform int   material_alpha_mode;      // Uso do alfa da textura: 0 = ignora, 1 = recorte, 2 = translúcido (vidro)
uniform vec3  prop_tint;           // Multiplicador/destaque do editor para props
uniform float prop_alpha;          // Opacidade do prop (0.55 para preview fantasma)
uniform vec3  mirror_uv_min;       // Bbox mínima do retrovisor no espaço do modelo
uniform vec3  mirror_uv_max;       // Bbox máxima do retrovisor no espaço do modelo

uniform int has_satellite_texture;    // 1 quando o modo de satélite (F10) está ativo
uniform int has_terrain_splatmaps;    // 1 quando os ativos de terreno multi-material foram carregados
uniform int has_terrain_pbr_maps;     // 1 quando TerrainNormals e TerrainARM foram carregados
uniform int has_water_system;         // 1 quando o sistema dedicado de água está ativo
uniform int sidewalk_style;           // 0 = Concreto, 1 = Pedra de Basalto
uniform vec2 tree_lod_fade;           // (start_m, end_m) para crossfade 3D -> impostor 2D
uniform vec2 tree_outer_fade;         // (inner_m, outer_m) para dissolução na borda do raio
uniform vec3 tree_fade_center;        // centro (XZ) da área de desenho das árvores

// ----------------------------------------------------------------------------
// Uniforms do Sistema de Iluminação Solar, Luzes Pontuais e Névoa (lighting.cpp)
// ----------------------------------------------------------------------------
uniform vec4  sun_direction;  // Vetor unitário l que aponta para o Sol (World coordinates)
uniform vec3  sun_color;      // Cor e intensidade da luz solar direta
uniform vec3  ambient_color;  // Intensidade da luz ambiente atmosférica
uniform float street_lamp_factor; // [0..1] intensidade dos postes (acesos à noite e meia-luz)
uniform vec3  fog_color;      // Cor da névoa no horizonte (sincronizada com o céu)
uniform float fog_density;    // Coeficiente de densidade da névoa exponencial

// Estrutura para fontes de luz locais direcionadas (Postes de Luz e Faróis)
struct PointLight
{
    vec3  position;         // Posição no mundo (XYZ)
    vec3  direction;        // Direção principal do feixe (ex.: (0, -1, 0) apontando para baixo)
    vec3  color;            // Cor multiplicadora vinda do C++ (0.0 a 1.0)
    float intensity;        // Intensidade multiplicadora vinda do C++
    float constant;         // Atenuação constante (kc)
    float linear;           // Atenuação linear (kl)
    float quadratic;        // Atenuação quadrática (kq)
    float inner_cutoff_cos; // Cosseno do ângulo interno do cone (iluminação máxima)
    float outer_cutoff_cos; // Cosseno do ângulo externo de corte (0 luz fora dele)
};

#define MAX_POINT_LIGHTS 24
uniform int        num_point_lights;
uniform PointLight point_lights[MAX_POINT_LIGHTS];

// ----------------------------------------------------------------------------
// Saída do Fragment Shader
// ----------------------------------------------------------------------------
out vec4 color;  // Cor RGBA final do fragmento enviada para o Framebuffer

// Constantes matemáticas
#define M_PI   3.14159265358979323846
#define M_PI_2 1.57079632679489661923

float Pow5(float x)
{
    float x2 = x * x;
    return x2 * x2 * x;
}

float G1_GGX(float NdotX, float k)
{
    return NdotX / max(NdotX * (1.0 - k) + k, 0.0001);
}

float TreeBayer4(vec2 p)
{
    int x = int(mod(p.x, 4.0));
    int y = int(mod(p.y, 4.0));
    int idx = y * 4 + x;
    const float m[16] = float[16](
         0.5/16.0,  8.5/16.0,  2.5/16.0, 10.5/16.0,
        12.5/16.0,  4.5/16.0, 14.5/16.0,  6.5/16.0,
         3.5/16.0, 11.5/16.0,  1.5/16.0,  9.5/16.0,
        15.5/16.0,  7.5/16.0, 13.5/16.0,  5.5/16.0
    );
    return m[idx];
}

// ----------------------------------------------------------------------------
// Avalia o modelo Disney Principled BRDF (Burley Diffuse + GTR2/GGX + Smith + Schlick + Clearcoat GTR1)
// Multiplicado por M_PI * NdotL para preservar a calibração de exposição da cena.
// ----------------------------------------------------------------------------
vec3 EvalDisneyBRDF(
    vec3  N,
    vec3  V,
    vec3  L,
    vec3  baseColor,
    float metallic,
    float roughness,
    float clearcoat,
    float clearcoatGloss,
    float specularScale
)
{
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0)
        return vec3(0.0);

    float NdotV = max(dot(N, V), 0.0001);
    vec3  H     = normalize(L + V);
    float NdotH = max(dot(N, H), 0.0);
    float LdotH = max(dot(L, H), 0.0);

    // 1. Difuso de Burley (retro-reflexão em ângulos rasantes; zero em metais)
    float FD90    = 0.5 + 2.0 * roughness * LdotH * LdotH;
    float FdL     = 1.0 + (FD90 - 1.0) * Pow5(1.0 - NdotL);
    float FdV     = 1.0 + (FD90 - 1.0) * Pow5(1.0 - NdotV);
    vec3  diffuse = (baseColor / M_PI) * FdL * FdV * (1.0 - metallic);

    // 2. Especular Microfaceta GTR2 (GGX) + Smith-GGX + Fresnel de Schlick
    float a       = max(0.045, roughness * roughness);
    float a2      = a * a;
    float d_denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D       = a2 / max(M_PI * d_denom * d_denom, 0.00001);

    float r_k = roughness + 1.0;
    float k   = (r_k * r_k) * 0.125;
    float G   = G1_GGX(NdotL, k) * G1_GGX(NdotV, k);

    vec3 F0   = mix(vec3(0.04), baseColor, metallic);
    vec3 F    = F0 + (vec3(1.0) - F0) * Pow5(1.0 - LdotH);
    vec3 spec = ((D * G * F) / max(4.0 * NdotL * NdotV, 0.0001)) * specularScale;

    // 3. Lóbulo de verniz isotrópico (Clearcoat GTR1)
    vec3 coat = vec3(0.0);
    if (clearcoat > 0.001)
    {
        float ac  = mix(0.1, 0.001, clamp(clearcoatGloss, 0.0, 1.0));
        float ac2 = ac * ac;
        float Dc  = (1.0 - ac2) / (M_PI * max(-log(ac2), 0.0001) * max(1.0 + (ac2 - 1.0) * NdotH * NdotH, 0.0001));
        float Gc  = G1_GGX(NdotL, 0.125) * G1_GGX(NdotV, 0.125);
        float Fc  = 0.04 + 0.96 * Pow5(1.0 - LdotH);
        coat      = vec3(0.25 * clearcoat * Dc * Gc * Fc);
    }

    return max(diffuse + spec + coat, vec3(0.0)) * (NdotL * M_PI);
}

// ----------------------------------------------------------------------------
// Calcula a contribuição de uma fonte de luz pontual direcionada (poste ou farol)
// utilizando Disney BRDF e os parâmetros de ajuste em tempo real.
// ----------------------------------------------------------------------------
vec3 CalcPointLight(
    PointLight light,
    vec4       n,
    vec4       p,
    vec4       v,
    vec3       Kd0,
    float      metallic,
    float      roughness,
    float      clearcoat,
    float      clearcoatGloss,
    float      specularScale
)
{
    vec3  light_vec = light.position - p.xyz;
    float dist2     = dot(light_vec, light_vec);
    if (dist2 < 1e-6 || dist2 > 40000.0)
        return vec3(0.0);

    bool is_street_lamp = (light.direction.y < -0.9);
    if (is_street_lamp && (dist2 > 3600.0 || light_vec.y <= 0.0))
        return vec3(0.0);

    float inv_dist = inversesqrt(dist2);
    vec3  l_xyz    = light_vec * inv_dist;
    float NdotL    = dot(n.xyz, l_xyz);
    if (NdotL <= 0.0)
        return vec3(0.0);

    float dist          = dist2 * inv_dist;
    vec3  light_to_frag = -l_xyz;
    vec3  spot_dir      = normalize(light.direction);
    float cos_theta     = dot(light_to_frag, spot_dir);

    float spot_intensity = 0.0;
    float attenuation    = 0.0;
    vec3  final_light_color;

    if (is_street_lamp)
    {
        // Poste de iluminação pública (aponta verticalmente para baixo, 0 luz para cima)
        if (cos_theta <= LAMP_OUTER_COS)
            return vec3(0.0);

        float epsilon  = max(0.0001, LAMP_INNER_COS - LAMP_OUTER_COS);
        spot_intensity = clamp((cos_theta - LAMP_OUTER_COS) / epsilon, 0.0, 1.0);
        attenuation    = 1.0 / (LAMP_ATT_CONSTANT + LAMP_ATT_LINEAR * dist + LAMP_ATT_QUADRATIC * dist2);
        final_light_color = (LAMP_COLOR * light.color) * (LAMP_INTENSITY * light.intensity);
    }
    else if (light.outer_cutoff_cos < 0.0)
    {
        // Luzes automotivas de sinalização/entorno (freio, lanterna, ré, pisca): cone amplo e cor pura
        if (cos_theta <= light.outer_cutoff_cos)
            return vec3(0.0);

        float eps      = max(0.0001, light.inner_cutoff_cos - light.outer_cutoff_cos);
        spot_intensity = clamp((cos_theta - light.outer_cutoff_cos) / eps, 0.0, 1.0);
        spot_intensity = spot_intensity * (0.5 + 0.5 * spot_intensity);
        attenuation    = 1.0 / (light.constant + light.linear * dist + light.quadratic * dist2);
        final_light_color = light.color * (HEADLIGHT_INTENSITY * light.intensity);
    }
    else
    {
        // Farol automotivo do ônibus: combina o facho assimétrico concentrado (core)
        // com uma dispersão periférica suave mais aberta (spill/halo do refletor)
        if (cos_theta <= HEADLIGHT_SPILL_COS)
            return vec3(0.0);

        float core_eps   = max(0.0001, light.inner_cutoff_cos - light.outer_cutoff_cos);
        float core_beam  = clamp((cos_theta - light.outer_cutoff_cos) / core_eps, 0.0, 1.0);
        core_beam        = core_beam * core_beam; // Transição óptica suave no foco principal

        float spill_eps  = max(0.0001, light.outer_cutoff_cos - HEADLIGHT_SPILL_COS);
        float spill_beam = clamp((cos_theta - HEADLIGHT_SPILL_COS) / spill_eps, 0.0, 1.0);

        spot_intensity    = max(core_beam, spill_beam * HEADLIGHT_SPILL_INTENSITY);
        attenuation       = 1.0 / (light.constant + light.linear * dist + light.quadratic * dist2);
        final_light_color = (HEADLIGHT_COLOR * light.color) * (HEADLIGHT_INTENSITY * light.intensity);
    }

    vec3 brdf = EvalDisneyBRDF(n.xyz, v.xyz, l_xyz, Kd0, metallic, roughness, clearcoat, clearcoatGloss, specularScale);
    return brdf * final_light_color * attenuation * spot_intensity;
}

void main()
{
    // ========================================================================
    // 1. Posição da Câmera e Vetores Geométricos de Iluminação
    // ========================================================================
    vec4 p = position_world;
    vec4 n = normalize(normal);
    vec4 l = normalize(sun_direction);
    vec3  cam_to_p      = camera_position.xyz - p.xyz;
    float frag_cam_dist = length(cam_to_p);
    vec4  v             = vec4(cam_to_p / max(frag_cam_dist, 1e-5), 0.0);

    // ========================================================================
    // 2. Mapeamento de Textura e Propriedades Ópticas (Disney BRDF)
    // ========================================================================
    float U = 0.0;
    float V = 0.0;

    vec3  Kd0             = vec3(0.8, 0.8, 0.8);
    float metallic        = 0.0;
    float roughness       = 0.65;
    float clearcoat       = 0.0;
    float clearcoat_gloss = 0.5;
    float surface_ao      = 1.0;
    float specular_scale  = 1.0;
    vec3  emissive        = vec3(0.0, 0.0, 0.0);
    float alpha           = 1.0; // Opacidade final (< 1 só nos materiais translúcidos do ônibus)

    if ( object_id == SPHERE )
    {
        vec4 bbox_center = (bbox_min + bbox_max) / 2.0;
        vec4 d = position_model - bbox_center;

        float rho   = length(d);
        float theta = atan(d.x, d.z);
        float phi   = asin(d.y / rho);

        U = (theta + M_PI) / 2.0 / M_PI;
        V = (phi + M_PI_2) / M_PI;

        Kd0 = texture(TextureImage0, vec2(U, V)).rgb;
    }
    else if ( object_id == BUNNY )
    {
        float minx = bbox_min.x;
        float maxx = bbox_max.x;
        float miny = bbox_min.y;
        float maxy = bbox_max.y;

        U = (position_model.x - minx) / (maxx - minx);
        V = (position_model.y - miny) / (maxy - miny);

        Kd0 = texture(TextureImage0, vec2(U, V)).rgb;
    }
    else if ( object_id == BUS )
    {
        // Um draw por material: os parâmetros vêm da tabela em bus_materials.cpp
        Kd0             = material_Kd;
        metallic        = material_metallic;
        roughness       = material_roughness;
        clearcoat       = material_clearcoat;
        clearcoat_gloss = material_clearcoat_gloss;

        // Com textura, a cor é Kd * imagem. O alfa da imagem recorta a peça
        // (alfa_mode 1) ou define a opacidade do vidro (alfa_mode 2).
        if (use_material_texture == 1)
        {
            vec4 tex = texture(MaterialDiffuseTex, texcoords);
            if (material_alpha_mode == 1 && tex.a < 0.5)
                discard;
            Kd0 *= tex.rgb;
            if (material_alpha_mode == 2)
                alpha = tex.a;
        }
    }
    else if ( object_id == PLANE )
    {
        U = texcoords.x;
        V = texcoords.y;

        // No modo satélite (F10), exibe satelite_2012_low.png (TextureImage2)
        if (has_satellite_texture == 1)
        {
            vec3 detail_color = texture(TextureImage1, vec2(U, V) * 80.0).rgb;
            vec3 sat_color    = texture(TextureImage2, vec2(U, V)).rgb;
            float detail_gain = mix(1.0, (detail_color.r + detail_color.g + detail_color.b) / 1.5, 0.15);
            Kd0 = sat_color * detail_gain;
            metallic  = 0.0;
            roughness = 0.86;
        }
        else if (has_terrain_splatmaps == 1)
        {
            // Lê os pesos dos 8 materiais nos Splatmaps RGBA lineares
            vec4 s0 = texture(TerrainSplat0, vec2(U, V));
            vec4 s1 = texture(TerrainSplat1, vec2(U, V));
            float w_sum = (s0.r + s0.g + s0.b + s0.a) + (s1.r + s1.g + s1.b + s1.a);

            // Descarta fragmentos fora da máscara válida (áreas em preto de bruto_2012_mascara.tiff)
            if (w_sum < 0.02)
                discard;

            s0 /= w_sum;
            s1 /= w_sum;

            float w_asph_main = s0.r;
            float w_asph_sec  = s0.g;
            float w_sidewalk  = s0.b;
            float w_grass     = s0.a;
            float w_forest    = s1.r;
            float w_dirt      = s1.g;
            float w_water     = s1.b;
            float w_building  = s1.a;

            if (v_terrain_zone > 0.001)
            {
                // Dentro do asfalto escuro (lado interno do meio-fio): elimina vazamento de grama/calçada/terra
                // proporcionalmente à força do corte (+1.0 com meio-fio, 0.0 nas junções abertas com concreto s0.g)
                float t_in          = clamp(v_terrain_zone, 0.0, 1.0);
                float keep_non_road = 1.0 - t_in;
                float non_road      = w_sidewalk + w_grass + w_forest + w_dirt + w_water + w_building;
                float removed       = non_road * t_in;
                w_sidewalk *= keep_non_road;
                w_grass    *= keep_non_road;
                w_forest   *= keep_non_road;
                w_dirt     *= keep_non_road;
                w_water    *= keep_non_road;
                w_building *= keep_non_road;
                w_asph_main += removed;
            }
            else if (v_terrain_zone < -0.001)
            {
                // Fora do asfalto escuro (lado externo do meio-fio): remove vazamento de asfalto escuro sobre grama/calçada,
                // mantendo transição suave nas junções abertas com concreto secundário (w_asph_sec / t_out -> 0)
                float t_out           = clamp(-v_terrain_zone, 0.0, 1.0);
                float keep_main_blend = smoothstep(0.15, 0.45, w_asph_sec);
                float target_main     = w_asph_main * mix(1.0, keep_main_blend, t_out);
                float removed_main    = w_asph_main - target_main;
                if (removed_main > 0.0001)
                {
                    float rest = w_asph_sec + w_sidewalk + w_grass + w_forest + w_dirt + w_water + w_building;
                    if (rest > 0.01)
                    {
                        float scale = clamp((1.0 - target_main) / rest, 0.0, 100.0);
                        w_asph_main = target_main;
                        w_asph_sec *= scale;
                        w_sidewalk *= scale;
                        w_grass    *= scale;
                        w_forest   *= scale;
                        w_dirt     *= scale;
                        w_water    *= scale;
                        w_building *= scale;
                    }
                }
            }

            // Renormalização defensiva final garantindo soma unitária estrita
            float w_norm = w_asph_main + w_asph_sec + w_sidewalk + w_grass
                         + w_forest + w_dirt + w_water + w_building;
            if (w_norm > 0.0001)
            {
                float inv_w = 1.0 / w_norm;
                w_asph_main *= inv_w;
                w_asph_sec  *= inv_w;
                w_sidewalk  *= inv_w;
                w_grass     *= inv_w;
                w_forest    *= inv_w;
                w_dirt      *= inv_w;
                w_water     *= inv_w;
                w_building  *= inv_w;
            }

            // Corte nitido da calcada sem transicao borrada para grama
            float sw_non_road = 1.0 - w_asph_main;
            if (w_asph_main < 0.45 && w_sidewalk > 0.01 && sw_non_road > 0.01)
            {
                float sw_frac = w_sidewalk / sw_non_road;
                if (sw_frac >= 0.48)
                {
                    w_sidewalk = sw_non_road;
                    w_asph_sec = 0.0; w_grass = 0.0; w_forest = 0.0;
                    w_dirt     = 0.0; w_water = 0.0; w_building = 0.0;
                }
                else
                {
                    w_grass   += w_sidewalk;
                    w_sidewalk = 0.0;
                }
            }

            // Amostragem métrica condicional das 8 texturas no Texture2DArray
            // Apenas 1 par de derivadas (dx_m, dy_m) para evitar register spilling na GPU
            vec2 world_m = vec2(U, V) * TERRAIN_WORLD_METERS;
            vec2 dx_m    = dFdx(world_m);
            vec2 dy_m    = dFdy(world_m);

            const float inv_road = 1.0 / 4.8;
            const float inv_sw   = 1.0 / 3.6;
            const float inv_org  = 1.0 / 5.5;
            const float inv_wat  = 1.0 / 11.0;
            const float inv_bld  = 1.0 / 6.0;

            vec3  mat_color   = vec3(0.0);
            float w_accum     = 0.0;
            float basalt_seam = 1.0;
            float sw_joint    = 0.0;

            if (w_asph_main > 0.02)
            {
                mat_color += w_asph_main * textureGrad(TerrainMaterials, vec3(world_m * inv_road, 0.0), dx_m * inv_road, dy_m * inv_road).rgb;
                w_accum   += w_asph_main;
            }

            if (w_asph_sec > 0.02)
            {
                mat_color += w_asph_sec * textureGrad(TerrainMaterials, vec3(world_m * inv_road, 1.0), dx_m * inv_road, dy_m * inv_road).rgb;
                w_accum   += w_asph_sec;
            }

            if (w_sidewalk > 0.02)
            {
                vec3 c_sidewalk_base = textureGrad(TerrainMaterials, vec3(world_m * inv_sw, 2.0), dx_m * inv_sw, dy_m * inv_sw).rgb;
                vec3 c_sidewalk      = c_sidewalk_base;

                if (frag_cam_dist < 75.0)
                {
                    // Alinha o padrao de textura da calcada (basalto/juntas) a direcao do asfalto
                    const float sw_eps = 2.0 / 2048.0;
                    float a_px = texture(TerrainSplat0, vec2(U + sw_eps, V)).r;
                    float a_mx = texture(TerrainSplat0, vec2(U - sw_eps, V)).r;
                    float a_pz = texture(TerrainSplat0, vec2(U, V + sw_eps)).r;
                    float a_mz = texture(TerrainSplat0, vec2(U, V - sw_eps)).r;
                    vec2 g_asph = vec2((a_px - a_mx) / 1930.0, (a_pz - a_mz) / 1703.0);
                    vec2 sw_m = world_m;
                    if (dot(g_asph, g_asph) > 1e-10)
                    {
                        vec2 dir_perp = normalize(g_asph);
                        vec2 dir_tang = vec2(-dir_perp.y, dir_perp.x);
                        sw_m = vec2(dot(world_m, dir_tang), dot(world_m, dir_perp));
                    }

                    if (sidewalk_style == 1)
                    {
                        // Pedra de Basalto (lajotas irregulares cinza-azuladas alinhadas ao asfalto)
                        vec2 tile_uv = sw_m / vec2(0.42, 0.56);
                        float row = floor(tile_uv.y);
                        tile_uv.x += mod(row, 2.0) * 0.5;
                        vec2 cell = floor(tile_uv);
                        vec2 f    = fract(tile_uv);
                        float h_stone = fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
                        float seam_x  = smoothstep(0.0, 0.06, f.x) * smoothstep(1.0, 0.94, f.x);
                        float seam_y  = smoothstep(0.0, 0.05, f.y) * smoothstep(1.0, 0.95, f.y);
                        basalt_seam   = seam_x * seam_y;
                        vec3 basalt   = mix(vec3(0.23, 0.25, 0.28), vec3(0.35, 0.37, 0.41), h_stone);
                        float grain   = dot(c_sidewalk_base, vec3(0.333));
                        basalt *= mix(0.84, 1.16, grain);
                        vec3 mortar   = vec3(0.11, 0.11, 0.12);
                        c_sidewalk    = mix(mortar, basalt, basalt_seam);
                    }
                    else
                    {
                        // Concreto com juntas sutis de 1.0 m alinhadas ao asfalto
                        vec2 jc  = abs(fract(sw_m) - 0.5);
                        sw_joint = smoothstep(0.47, 0.50, max(jc.x, jc.y));
                        c_sidewalk = mix(c_sidewalk_base, c_sidewalk_base * 0.78, sw_joint * 0.55);
                    }
                }
                else if (sidewalk_style == 1)
                {
                    float grain = dot(c_sidewalk_base, vec3(0.333));
                    c_sidewalk  = vec3(0.28, 0.30, 0.34) * mix(0.84, 1.16, grain);
                }
                mat_color += w_sidewalk * c_sidewalk;
                w_accum   += w_sidewalk;
            }

            if (w_grass > 0.02)
            {
                mat_color += w_grass * textureGrad(TerrainMaterials, vec3(world_m * inv_org, 3.0), dx_m * inv_org, dy_m * inv_org).rgb;
                w_accum   += w_grass;
            }

            if (w_forest > 0.02)
            {
                mat_color += w_forest * textureGrad(TerrainMaterials, vec3(world_m * inv_org, 4.0), dx_m * inv_org, dy_m * inv_org).rgb;
                w_accum   += w_forest;
            }

            if (w_dirt > 0.02 || (w_water > 0.02 && has_water_system == 1))
            {
                vec3 c_dirt = textureGrad(TerrainMaterials, vec3(world_m * inv_org, 5.0), dx_m * inv_org, dy_m * inv_org).rgb;
                if (w_dirt > 0.02)
                {
                    mat_color += w_dirt * c_dirt;
                    w_accum   += w_dirt;
                }
                if (w_water > 0.02 && has_water_system == 1)
                {
                    mat_color += w_water * (c_dirt * vec3(0.22, 0.26, 0.24));
                    w_accum   += w_water;
                }
            }

            if (w_water > 0.02 && has_water_system == 0)
            {
                mat_color += w_water * textureGrad(TerrainMaterials, vec3(world_m * inv_wat, 6.0), dx_m * inv_wat, dy_m * inv_wat).rgb;
                w_accum   += w_water;
            }

            if (w_building > 0.02)
            {
                mat_color += w_building * textureGrad(TerrainMaterials, vec3(world_m * inv_bld, 7.0), dx_m * inv_bld, dy_m * inv_bld).rgb;
                w_accum   += w_building;
            }

            if (w_accum > 0.001)
                mat_color /= w_accum;

            // Modulação cromática sutil (chroma-only) apenas sobre grama/mata/terra
            float w_organic = clamp(w_grass + w_forest + w_dirt, 0.0, 1.0);
            if (w_organic > 0.02)
            {
                vec2 inv_world   = vec2(1.0) / TERRAIN_WORLD_METERS;
                vec3 macro_col   = textureGrad(TerrainMacroAlbedo, vec2(U, V), dx_m * inv_world, dy_m * inv_world).rgb;
                float macro_lum  = max(dot(macro_col, vec3(0.299, 0.587, 0.114)), 0.015);
                vec3 chroma_tint = clamp(macro_col / macro_lum, vec3(0.75), vec3(1.25));
                Kd0 = mat_color * mix(vec3(1.0), chroma_tint, TERRAIN_MACRO_TINT_STRENGTH * w_organic);
            }
            else
            {
                Kd0 = mat_color;
            }

            // Determina a camada dominante para amostragem única de Normal e ARM (máximo 1 fetch cada)
            int   dom_layer     = 0;
            float dom_w         = w_asph_main;
            float dom_inv_scale = inv_road;
            if (w_asph_sec > dom_w) { dom_w = w_asph_sec; dom_layer = 1; dom_inv_scale = inv_road; }
            if (w_sidewalk > dom_w) { dom_w = w_sidewalk; dom_layer = 2; dom_inv_scale = inv_sw; }
            if (w_grass    > dom_w) { dom_w = w_grass;    dom_layer = 3; dom_inv_scale = inv_org; }
            if (w_forest   > dom_w) { dom_w = w_forest;   dom_layer = 4; dom_inv_scale = inv_org; }
            if (w_dirt     > dom_w) { dom_w = w_dirt;     dom_layer = 5; dom_inv_scale = inv_org; }
            if (w_water    > dom_w)
            {
                dom_w         = w_water;
                dom_layer     = (has_water_system == 1) ? 5 : 6;
                dom_inv_scale = (has_water_system == 1) ? inv_org : inv_wat;
            }
            if (w_building > dom_w) { dom_w = w_building; dom_layer = 7; dom_inv_scale = inv_bld; }

            // Propriedades físicas Disney PBR para o terreno (Normal Map + ARM com corte de distância)
            float w_asph  = w_asph_main + w_asph_sec;
            float w_paved = w_sidewalk + w_building;
            float w_wat   = (has_water_system == 1) ? 0.0 : w_water;
            float w_org   = max(0.0, 1.0 - w_asph - w_paved - w_wat);
            metallic       = 0.0;
            specular_scale = mix(TERRAIN_SPECULAR_SCALE, 1.0, w_wat);
            float min_rough = w_asph * 0.84 + w_paved * 0.76 + w_org * 0.85 + w_wat * 0.12;
            roughness      = clamp(min_rough, 0.12, 0.98);

            if (has_terrain_pbr_maps == 1 && frag_cam_dist < 75.0)
            {
                float cam_dist = frag_cam_dist;
                {
                    vec2 dom_uv = world_m * dom_inv_scale;
                    vec2 dom_dx = dx_m * dom_inv_scale;
                    vec2 dom_dy = dy_m * dom_inv_scale;

                    vec3 nor_ts = textureGrad(TerrainNormals, vec3(dom_uv, float(dom_layer)), dom_dx, dom_dy).xyz * 2.0 - 1.0;
                    if (dom_layer == 2 && sidewalk_style == 1)
                        nor_ts = mix(vec3(0.0, 0.0, 1.0), nor_ts, 0.35 * basalt_seam);
                    if (dot(nor_ts, nor_ts) > 1e-6)
                    {
                        nor_ts = normalize(nor_ts);
                        vec3 N_geom = n.xyz;
                        vec3 T_terr = normalize(vec3(1.0, 0.0, 0.0) - N_geom * N_geom.x);
                        vec3 B_terr = normalize(cross(T_terr, N_geom));
                        float n_str = TERRAIN_NORMAL_STRENGTH * smoothstep(75.0, 15.0, cam_dist);
                        n.xyz = normalize(T_terr * (nor_ts.x * n_str)
                                        + B_terr * (nor_ts.y * n_str)
                                        + N_geom * max(nor_ts.z, 0.05));
                    }

                    vec3 arm = textureGrad(TerrainARM, vec3(dom_uv, float(dom_layer)), dom_dx, dom_dy).rgb;
                    if (dom_layer == 2)
                    {
                        if (sidewalk_style == 1)
                            arm = vec3(mix(0.55, 1.0, basalt_seam), mix(0.95, 0.84, basalt_seam), 0.0);
                        else
                            arm.r *= (1.0 - 0.35 * sw_joint);
                    }
                    float ao_fade = TERRAIN_AO_STRENGTH * smoothstep(75.0, 20.0, cam_dist);
                    surface_ao    = clamp(mix(1.0, arm.r, ao_fade), 0.25, 1.0);
                    roughness     = clamp(max(arm.g, min_rough), 0.12, 0.98);
                }
            }
        }
        else
        {
            Kd0 = texture(TextureImage1, vec2(U, V) * 80.0).rgb;
            metallic  = 0.0;
            roughness = 0.86;
        }
    }
    else if ( object_id == TREE_TRUNK )
    {
        U = texcoords.x * 2.0;
        V = texcoords.y * 3.0;
        Kd0 = texture(TreeBarkTex, vec2(U, V)).rgb;
        metallic  = 0.0;
        roughness = 0.90;
    }
    else if ( object_id == TREE_CANOPY )
    {
        U = texcoords.x * 3.0;
        V = texcoords.y * 3.0;
        vec3 fol_tex = texture(TreeFoliageTex, vec2(U, V)).rgb;

        // Harmoniza sutilmente o tom da copa com o macro_albedo da região onde a árvore está plantada
        vec2 terrain_uv = vec2(p.x / 1930.0 + 0.5, p.z / 1703.0 + 0.5);
        vec3 local_sat  = texture(TerrainMacroAlbedo, clamp(terrain_uv, 0.0, 1.0)).rgb;
        float shade_grad = mix(0.72, 1.14, clamp(n.y * 0.5 + 0.5, 0.0, 1.0));

        Kd0 = mix(fol_tex, local_sat * 1.15, 0.32) * shade_grad;
        metallic  = 0.0;
        roughness = 0.86;
    }
    else if ( object_id == CURB )
    {
        // Meio-fio 3D pré-moldado pintado de branco (geométrico, zero vazamento para o terreno)
        // texcoords.x = distância em metros ao longo da guia; texcoords.y: [0..0.45] topo, [0.50..1.15] parede vertical
        float conc_lum = 0.5;
        if (has_terrain_splatmaps == 1)
        {
            vec2 grain_uv = fract(vec2(texcoords.x * 1.35, texcoords.y * 2.10)) * 0.14 + vec2(0.08);
            vec3 conc_tex = texture(TerrainMaterials, vec3(grain_uv, 2.0)).rgb;
            conc_lum      = dot(conc_tex, vec3(0.333));
        }

        // Junta de dilatação sutil entre peças pré-moldadas de 1.0m ao longo da via
        float frac_m    = fract(texcoords.x);
        float seam_dist = min(frac_m, 1.0 - frac_m);
        float joint     = 1.0 - smoothstep(0.008, 0.024, seam_dist);

        // Leve escurecimento apenas no contato inferior com a sarjeta/asfalto (parede vertical texcoords.y >= 0.48)
        float is_side      = step(0.48, texcoords.y);
        float bottom_grime = smoothstep(0.82, 1.00, clamp(texcoords.y, 0.0, 1.0)) * is_side;

        vec3 curb_paint = vec3(0.80, 0.81, 0.79) * (0.90 + 0.18 * conc_lum);
        curb_paint *= (1.0 - 0.30 * joint);
        curb_paint *= (1.0 - 0.24 * bottom_grime);

        Kd0       = curb_paint;
        metallic  = 0.0;
        roughness = 0.68;
    }
    else if ( object_id == LIGHTPOLE )
    {
        Kd0       = vec3(0.28, 0.30, 0.33);
        metallic  = 0.82;
        roughness = 0.36;
    }
    else if ( object_id == LIGHTBULB )
    {
        Kd0             = mix(vec3(0.45, 0.45, 0.45), BULB_GLOW_COLOR, street_lamp_factor);
        metallic        = 0.10;
        roughness       = 0.15;
        clearcoat       = 0.80;
        clearcoat_gloss = 0.90;
        emissive        = BULB_GLOW_COLOR * (BULB_GLOW_INTENSITY * street_lamp_factor);
    }
    else if ( object_id == HEADLIGHT_LENS || object_id == HEADLIGHT_LENS_WITH_REAR ||
              object_id == TAIL_LIGHT_DIM || object_id == BRAKE_LIGHT_BRIGHT ||
              object_id == BLINKER_LIGHT  || object_id == REVERSE_LIGHT ||
              object_id == BUS_SIGN_LIGHT )
    {
        vec3 base_tex = material_Kd;
        if (use_material_texture == 1)
        {
            vec4 tex = texture(MaterialDiffuseTex, texcoords);
            if (material_alpha_mode == 1 && tex.a < 0.5)
                discard;
            base_tex *= tex.rgb;
        }
        metallic        = material_metallic;
        roughness       = material_roughness;
        clearcoat       = material_clearcoat;
        clearcoat_gloss = material_clearcoat_gloss;

        float tex_lum     = clamp(dot(base_tex, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
        float lens_detail = mix(0.25, 1.15, sqrt(tex_lum));
        vec3  red_pure    = vec3(1.0, 0.006, 0.002);
        vec3  orange_pure = vec3(1.0, 0.11,  0.001);
        vec3  white_rev   = vec3(0.98, 0.98, 1.0);

        if (object_id == HEADLIGHT_LENS || object_id == HEADLIGHT_LENS_WITH_REAR)
        {
            if (position_model.z < -7.75 && position_model.y < 1.50 && abs(position_model.x) < 1.20)
            {
                Kd0      = mix(base_tex, HEADLIGHT_COLOR * lens_detail, 0.55);
                emissive = HEADLIGHT_COLOR * (BULB_GLOW_INTENSITY * 0.95 * lens_detail);
            }
            else if (object_id == HEADLIGHT_LENS_WITH_REAR && position_model.z > 3.0 && position_model.y > 2.5)
            {
                Kd0      = mix(base_tex, red_pure * lens_detail, 0.55);
                emissive = red_pure * (0.65 * lens_detail);
            }
            else
            {
                Kd0 = base_tex;
            }
        }
        else if (object_id == TAIL_LIGHT_DIM)
        {
            if (position_model.y < 1.70)
            {
                Kd0      = mix(base_tex, red_pure * lens_detail, 0.55);
                emissive = red_pure * (0.55 * lens_detail);
            }
            else
            {
                Kd0 = base_tex;
            }
        }
        else if (object_id == BRAKE_LIGHT_BRIGHT)
        {
            Kd0      = mix(base_tex, red_pure * lens_detail, 0.70);
            emissive = red_pure * (1.85 * lens_detail);
        }
        else if (object_id == BLINKER_LIGHT)
        {
            Kd0      = mix(base_tex, orange_pure * lens_detail, 0.70);
            emissive = orange_pure * (1.55 * lens_detail);
        }
        else if (object_id == BUS_SIGN_LIGHT)
        {
            Kd0      = base_tex;
            emissive = base_tex * 1.45;
        }
        else // REVERSE_LIGHT
        {
            Kd0      = mix(base_tex, white_rev * lens_detail, 0.60);
            emissive = white_rev * (1.45 * lens_detail);
        }
    }
    else if ( object_id == STOP_REQUEST_LIGHT )
    {
        Kd0             = vec3(1.0, 0.08, 0.05);
        metallic        = 0.0;
        roughness       = 0.22;
        clearcoat       = 0.60;
        clearcoat_gloss = 0.85;
        emissive        = vec3(1.0, 0.10, 0.06) * 3.5;
    }
    else if ( object_id == MIRROR )
    {
        // Retrovisor (opção B): textura da câmera traseira fixa, espelhada horizontalmente.
        // O FBO guarda cor já em sRGB (com névoa); converte para linear e usa como emissão.
        vec2 ext = max(mirror_uv_max.xy - mirror_uv_min.xy, vec2(1e-4));
        vec2 uv  = clamp((position_model.xy - mirror_uv_min.xy) / ext, 0.0, 1.0);
        vec3 refl = texture(MaterialDiffuseTex, vec2(1.0 - uv.x, uv.y)).rgb;
        vec2 e = min(uv, 1.0 - uv);
        float vignette = smoothstep(0.0, 0.06, min(e.x, e.y));
        Kd0             = vec3(0.0);
        metallic        = 0.0;
        roughness       = 0.06;
        clearcoat       = 0.0;
        clearcoat_gloss = 0.5;
        emissive = pow(refl, vec3(2.2)) * 0.85 * mix(0.55, 1.0, vignette);
    }
    else if ( object_id == BRIDGE_ASPHALT )
    {
        if (!gl_FrontFacing)
            n = -n;

        if (has_terrain_splatmaps == 1)
        {
            vec2 asph_uv = p.xz * (1.0 / 4.8);
            Kd0 = texture(TerrainMaterials, vec3(asph_uv, 0.0)).rgb;
            if (has_terrain_pbr_maps == 1)
            {
                vec3 arm = texture(TerrainARM, vec3(asph_uv, 0.0)).rgb;
                surface_ao = mix(1.0, arm.r, TERRAIN_AO_STRENGTH);
                roughness  = max(0.84, arm.g);
            }
            else
            {
                roughness = 0.88;
            }
        }
        else
        {
            Kd0       = vec3(0.08);
            roughness = 0.88;
        }
        metallic        = 0.0;
        clearcoat       = 0.0;
        clearcoat_gloss = 0.5;
        specular_scale  = TERRAIN_SPECULAR_SCALE;
    }
    else if ( object_id == SPEED_BUMP )
    {
        if (!gl_FrontFacing)
            n = -n;

        if (has_terrain_splatmaps == 1)
        {
            vec2 world_m = p.xz + 0.5 * TERRAIN_WORLD_METERS;
            vec2 asph_uv = world_m * (1.0 / 4.8);
            Kd0 = texture(TerrainMaterials, vec3(asph_uv, 0.0)).rgb;
            roughness = 0.84;

            if (has_terrain_pbr_maps == 1 && frag_cam_dist < 75.0)
            {
                vec3 nor_ts = texture(TerrainNormals, vec3(asph_uv, 0.0)).xyz * 2.0 - 1.0;
                if (dot(nor_ts, nor_ts) > 1e-6)
                {
                    nor_ts = normalize(nor_ts);
                    vec3 N_geom = n.xyz;
                    vec3 T_terr = normalize(vec3(1.0, 0.0, 0.0) - N_geom * N_geom.x);
                    vec3 B_terr = normalize(cross(T_terr, N_geom));
                    float n_str = TERRAIN_NORMAL_STRENGTH * smoothstep(75.0, 15.0, frag_cam_dist);
                    n.xyz = normalize(T_terr * (nor_ts.x * n_str)
                                    + B_terr * (nor_ts.y * n_str)
                                    + N_geom * max(nor_ts.z, 0.05));
                }

                vec3 arm = texture(TerrainARM, vec3(asph_uv, 0.0)).rgb;
                float ao_fade = TERRAIN_AO_STRENGTH * smoothstep(75.0, 20.0, frag_cam_dist);
                surface_ao = clamp(mix(1.0, arm.r, ao_fade), 0.25, 1.0);
                roughness  = clamp(max(arm.g, 0.84), 0.12, 0.98);
            }
        }
        else
        {
            Kd0       = vec3(0.08);
            roughness = 0.88;
        }
        metallic        = 0.0;
        clearcoat       = 0.0;
        clearcoat_gloss = 0.5;
        specular_scale  = TERRAIN_SPECULAR_SCALE;
    }
    else if ( object_id == BRIDGE_CONCRETE )
    {
        if (!gl_FrontFacing)
            n = -n;

        if (has_terrain_splatmaps == 1)
        {
            const float inv_conc = 1.0 / 3.8;
            vec3 tw = pow(abs(n.xyz), vec3(4.0));
            tw /= max(tw.x + tw.y + tw.z, 1e-4);
            vec3 cx = texture(TerrainMaterials, vec3(p.zy * inv_conc, 1.0)).rgb;
            vec3 cy = texture(TerrainMaterials, vec3(p.xz * inv_conc, 1.0)).rgb;
            vec3 cz = texture(TerrainMaterials, vec3(p.xy * inv_conc, 1.0)).rgb;
            Kd0 = (cx * tw.x + cy * tw.y + cz * tw.z) * 1.15;
            if (has_terrain_pbr_maps == 1)
            {
                vec3 ax = texture(TerrainARM, vec3(p.zy * inv_conc, 1.0)).rgb;
                vec3 ay = texture(TerrainARM, vec3(p.xz * inv_conc, 1.0)).rgb;
                vec3 az = texture(TerrainARM, vec3(p.xy * inv_conc, 1.0)).rgb;
                vec3 arm = ax * tw.x + ay * tw.y + az * tw.z;
                surface_ao = mix(1.0, arm.r, TERRAIN_AO_STRENGTH);
                roughness  = clamp(arm.g, 0.72, 0.94);
            }
            else
            {
                roughness = 0.86;
            }
        }
        else
        {
            Kd0       = vec3(0.32);
            roughness = 0.86;
        }
        metallic        = 0.0;
        clearcoat       = 0.0;
        clearcoat_gloss = 0.5;
        specular_scale  = TERRAIN_SPECULAR_SCALE;
    }
    else if ( object_id == PROP )
    {
        if (!gl_FrontFacing)
            n = -n;

        Kd0             = material_Kd;
        metallic        = material_metallic;
        roughness       = material_roughness;
        clearcoat       = material_clearcoat;
        clearcoat_gloss = material_clearcoat_gloss;

        if (use_material_texture == 1)
        {
            vec4 tex = texture(MaterialDiffuseTex, texcoords);
            if (tex.a < 0.5)
                discard;
            Kd0 *= tex.rgb;
        }
    }
    else if ( object_id == TREELINE )
    {
        if (!gl_FrontFacing)
            n = -n;

        vec4 tex = texture(TreelineTex, texcoords);
        if (tex.a < 0.5)
            discard;

        vec2 terrain_uv = vec2(p.x / 1930.0 + 0.5, p.z / 1703.0 + 0.5);
        vec3 local_sat  = texture(TerrainMacroAlbedo, clamp(terrain_uv, 0.0, 1.0)).rgb;
        float height_ao = mix(0.55, 1.05, clamp(texcoords.y, 0.0, 1.0));

        Kd0            = mix(tex.rgb, local_sat * 0.95, 0.18) * height_ao;
        metallic       = 0.0;
        roughness      = 0.94;
        specular_scale = 0.22;
        emissive       = Kd0 * sun_color * (0.14 * pow(max(dot(v.xyz, -l.xyz), 0.0), 3.0) * clamp(texcoords.y, 0.0, 1.0));
    }
    else if ( object_id == TREE_FOLIAGE )
    {
        if (!gl_FrontFacing)
            n = -n;

        float bayer = TreeBayer4(gl_FragCoord.xy);
        if (frag_cam_dist > tree_lod_fade.x)
        {
            float lod_t = clamp((frag_cam_dist - tree_lod_fade.x) / max(tree_lod_fade.y - tree_lod_fade.x, 1.0), 0.0, 1.0);
            if (bayer < lod_t)
                discard;
        }
        float outer_d = length(p.xz - tree_fade_center.xz);
        if (outer_d > tree_outer_fade.x)
        {
            float out_t = clamp((outer_d - tree_outer_fade.x) / max(tree_outer_fade.y - tree_outer_fade.x, 1.0), 0.0, 1.0);
            if (bayer < out_t)
                discard;
        }

        Kd0             = material_Kd;
        metallic        = 0.0;
        roughness       = 0.90;
        clearcoat       = 0.0;
        clearcoat_gloss = 0.5;
        specular_scale  = 0.22;

        if (use_material_texture == 1)
        {
            vec4 tex = texture(MaterialDiffuseTex, texcoords);
            if (tex.a < 0.5)
                discard;
            Kd0 *= tex.rgb;
        }

        // Normal hemisferica suave + AO vertical volumetrico (base/interior sombreado, topo iluminado)
        n.xyz = normalize(mix(n.xyz, vec3(0.0, 1.0, 0.0), 0.58));
        float h_norm = clamp((position_model.y - bbox_min.y) / max(bbox_max.y - bbox_min.y, 0.1), 0.0, 1.0);
        surface_ao = mix(0.45, 1.08, smoothstep(0.0, 0.85, h_norm));

        vec2 terrain_uv = vec2(p.x / 1930.0 + 0.5, p.z / 1703.0 + 0.5);
        vec3 local_sat  = texture(TerrainMacroAlbedo, clamp(terrain_uv, 0.0, 1.0)).rgb;
        Kd0 = mix(Kd0, Kd0 * clamp(local_sat * 1.4, 0.7, 1.3), 0.18);

        // Translucidez solar sutil nas folhas
        emissive = Kd0 * sun_color * (0.28 * h_norm * pow(max(dot(v.xyz, -l.xyz), 0.0), 3.0));
    }

    // ========================================================================
    // 3. Equação de Iluminação Disney Principled BRDF + Ambiente Analítico
    // ========================================================================
    vec3 lit_color = Kd0 * (1.0 - metallic) * ambient_color * surface_ao;
    lit_color     += EvalDisneyBRDF(n.xyz, v.xyz, l.xyz, Kd0, metallic, roughness, clearcoat, clearcoat_gloss, specular_scale) * sun_color * mix(1.0, surface_ao, 0.30);

    bool eval_point_lights = (object_id != TREELINE) &&
                             !((object_id == TREE_FOLIAGE || object_id == TREE_CANOPY || object_id == TREE_TRUNK) && frag_cam_dist > 95.0) &&
                             !(object_id == PLANE && frag_cam_dist > 220.0);
    if (eval_point_lights)
    {
        for (int i = 0; i < num_point_lights; ++i)
        {
            lit_color += CalcPointLight(point_lights[i], n, p, v, Kd0, metallic, roughness, clearcoat, clearcoat_gloss, specular_scale);
        }
    }

    lit_color += emissive;

    if (metallic > 0.01 || clearcoat > 0.01 || roughness < 0.55)
    {
        vec3  r      = reflect(-v.xyz, n.xyz);
        vec3  hor    = pow(fog_color, vec3(2.2));      // fog_color está em sRGB; converte para linear
        vec3  zenith = hor * vec3(0.55, 0.75, 1.30); // azul do céu
        vec3  ground = ambient_color * 0.18;         // chão escuro refletido
        vec3  env    = (r.y >= 0.0) ? mix(hor, zenith, r.y)
                                    : mix(hor, ground, clamp(-r.y * 4.0, 0.0, 1.0));
        float NdotV  = max(0.0, dot(n.xyz, v.xyz));

        // Reflexo ambiente para metais e superfícies lisas (metais têm difusa zero)
        if (metallic > 0.01 || roughness < 0.55)
        {
            vec3 F0_env    = mix(vec3(0.04), Kd0, metallic);
            vec3 F_env     = F0_env + (vec3(1.0) - F0_env) * Pow5(1.0 - NdotV);
            float dielec_env = (metallic > 0.01) ? 1.0 : smoothstep(0.55, 0.15, roughness);
            float env_str  = (1.0 - roughness * 0.85) * (metallic * 0.85 + 0.18) * dielec_env * surface_ao * specular_scale;
            lit_color     += F_env * env * env_str;
        }

        // Reflexo do verniz / vidro
        if (clearcoat > 0.01)
        {
            float F_coat = 0.04 + 0.96 * Pow5(1.0 - NdotV);
            lit_color   += clearcoat * F_coat * env * (0.65 * clearcoat_gloss + 0.20);
            if (material_alpha_mode == 2)
                alpha = alpha + (1.0 - alpha) * F_coat * clearcoat;
        }
    }

    // ========================================================================
    // 4. Correção Gamma (Linear -> sRGB)
    // ========================================================================
    lit_color = pow(max(lit_color, vec3(0.0)), vec3(1.0, 1.0, 1.0) / 2.2);

    // ========================================================================
    // 5. Névoa Atmosférica Exponencial (Distance Fog)
    // ========================================================================
    float fog_factor = exp(-fog_density * frag_cam_dist);
    fog_factor = clamp(fog_factor, 0.0, 1.0);

    color.rgb = mix(fog_color, lit_color, fog_factor);
    if ( object_id == PROP || object_id == BRIDGE_ASPHALT || object_id == BRIDGE_CONCRETE || object_id == SPEED_BUMP || object_id == LIGHTPOLE || object_id == TREE_TRUNK || object_id == TREE_CANOPY )
    {
        float tint_strength = clamp(length(prop_tint - vec3(1.0)), 0.0, 1.0);
        if (tint_strength > 0.001)
            color.rgb = mix(color.rgb, color.rgb * prop_tint + prop_tint * 0.18, tint_strength);
    }
    color.a = (object_id == PROP || object_id == BRIDGE_ASPHALT || object_id == BRIDGE_CONCRETE || object_id == SPEED_BUMP) ? prop_alpha : alpha;
}
