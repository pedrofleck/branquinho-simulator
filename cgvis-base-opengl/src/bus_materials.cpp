// ============================================================================
// bus_materials.cpp - Tabela de materiais do ônibus "Branquinho" (modelo v2)
//
// Cada entrada associa o nome-base de um material do Blender (usemtl, sem o
// sufixo "-NN") aos seus parâmetros de iluminação. A textura de cada material
// vem do map_Kd do .mtl (pasta data/branquinho_v2/Texture). Para ajustar a
// aparência de uma peça, altere os valores aqui; não é preciso mexer no shader
// nem reexportar o modelo.
//
// Convenções:
//  - Cores em espaço LINEAR (o shader aplica a correção gamma no final).
//    Evite Kd acima de ~0.85: o branco puro estoura sob o sol.
//  - Com textura, a cor final é Kd * imagem.
//  - O alfa das texturas do modelo é recorte (BUS_ALPHA_CUTOUT): áreas com
//    alfa < 0.5 não são desenhadas. Só os vidros usam BUS_ALPHA_BLEND.
//  - Ks é o F0 do Fresnel de Schlick: ~0.04 para tinta, plástico, borracha e
//    vidro (dielétricos); valores altos (0.5+) para metal.
//  - Materiais fora da tabela usam kDefaultBusMaterial (a maior parte do
//    interior e do painel, cuja aparência vem toda da textura).
// ============================================================================

#include "bus_materials.h"

#include <cctype>
#include <glad/glad.h>

#include "scene.h"

static const BusMaterial kDefaultBusMaterial =
    { "(padrão)", glm::vec3(0.85f), glm::vec3(0.04f), 64.0f, false, BUS_ALPHA_CUTOUT, false, nullptr };

static const BusMaterial kBusMaterials[] =
{
    //  nome                            Kd                       Ks                q       verniz  alfa              oculto textura
    // --- Carroceria, decalques e acabamentos externos ---
    { "Carroceria.png",               glm::vec3(0.85f),        glm::vec3(0.04f),  400.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "Carroceria.png-68",            glm::vec3(0.85f),        glm::vec3(0.04f),  400.0f, false, BUS_ALPHA_CUTOUT, true,  nullptr }, // plaquinha do painel (interno_Plaquinha): sem arte, aparece como um retângulo preto
    { "Carroceria.png-mascara-farol", glm::vec3(0.85f),        glm::vec3(0.04f),  400.0f, true,  BUS_ALPHA_CUTOUT, false, nullptr }, // preto brilhante dos faróis
    { "Adesivos.png",                 glm::vec3(0.85f),        glm::vec3(0.04f),  400.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "Portas.png",                   glm::vec3(0.85f),        glm::vec3(0.04f),  400.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "FerroJanela.png",              glm::vec3(0.85f),        glm::vec3(0.04f),  128.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "Retrovisores.png",             glm::vec3(0.85f),        glm::vec3(0.04f),  128.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "SoporteLetreiro.png",          glm::vec3(0.85f),        glm::vec3(0.04f),   64.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "crome.png",                    glm::vec3(0.60f),        glm::vec3(0.60f),  256.0f, true,  BUS_ALPHA_OPAQUE, false, nullptr }, // metal cromado

    // --- Lanternas e faróis (lentes) ---
    { "Carroceria_Lanternas.png",     glm::vec3(0.85f),        glm::vec3(0.10f),  800.0f, true,  BUS_ALPHA_OPAQUE, false, nullptr },

    // --- Vidros (translúcidos, com reflexo do céu pelo verniz) ---
    { "vidro.tga",                    glm::vec3(1.0f),         glm::vec3(0.04f), 1000.0f, true,  BUS_ALPHA_BLEND,  false, nullptr },
    { "regen.tga",                    glm::vec3(1.0f),         glm::vec3(0.04f), 1000.0f, false, BUS_ALPHA_BLEND,  true,  nullptr }, // gotas de chuva (CH_X_*): ocultas

    // --- Espelhos dos retrovisores (sem textura no .mtl) ---
    { "reflexion0.bmp",               glm::vec3(0.02f),        glm::vec3(0.90f), 1000.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "reflexion1.bmp",               glm::vec3(0.02f),        glm::vec3(0.90f), 1000.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "reflexion2.bmp",               glm::vec3(0.02f),        glm::vec3(0.90f), 1000.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "reflexion5.bmp",               glm::vec3(0.02f),        glm::vec3(0.90f), 1000.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "reflexion6.bmp",               glm::vec3(0.02f),        glm::vec3(0.90f), 1000.0f, true,  BUS_ALPHA_OPAQUE, false, "" },

    // --- Letreiros e displays (sem textura no .mtl): tela apagada ---
    { "vmatrix_voll.bmp",             glm::vec3(0.015f),       glm::vec3(0.04f),  400.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "matrix-fonte.bmp",             glm::vec3(0.015f),       glm::vec3(0.04f),  400.0f, true,  BUS_ALPHA_OPAQUE, false, "" },
    { "D_wagennummer.bmp",            glm::vec3(0.015f),       glm::vec3(0.04f),  400.0f, false, BUS_ALPHA_OPAQUE, false, "" },
    { "placalateral.bmp",             glm::vec3(0.70f),        glm::vec3(0.04f),   64.0f, false, BUS_ALPHA_OPAQUE, false, "" },

    // --- Borrachas, pneus, chassi e limpadores ---
    { "Borrachas.png",                glm::vec3(0.85f),        glm::vec3(0.04f),    8.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "Pneu_Dianteiro.png",           glm::vec3(0.85f),        glm::vec3(0.04f),   16.0f, false, BUS_ALPHA_OPAQUE, false, nullptr },
    { "Pneu_Traseiro_STD.png",        glm::vec3(0.85f),        glm::vec3(0.04f),   16.0f, false, BUS_ALPHA_OPAQUE, false, nullptr },
    { "Chassis.png",                  glm::vec3(0.85f),        glm::vec3(0.04f),   32.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "17230OD.png",                  glm::vec3(0.85f),        glm::vec3(0.04f),   32.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "partes_escuras.bmp",           glm::vec3(0.85f),        glm::vec3(0.04f),   32.0f, false, BUS_ALPHA_OPAQUE, false, nullptr },

    // --- Interior: balaústres metálicos ---
    { "Balaustres.png",               glm::vec3(0.85f),        glm::vec3(0.30f),  256.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },
    { "GarraBalaustre.png",           glm::vec3(0.85f),        glm::vec3(0.30f),  256.0f, false, BUS_ALPHA_CUTOUT, false, nullptr },

    // --- Material sem textura do validador (Kd azul no .mtl) ---
    { "",                             glm::vec3(0.02f, 0.05f, 0.30f), glm::vec3(0.04f), 64.0f, false, BUS_ALPHA_OPAQUE, false, "" },
};

std::string BusMaterialBaseName(const std::string& name)
{
    // Remove um sufixo "-<dígitos>" no final do nome, se houver
    const size_t dash = name.find_last_of('-');
    if (dash == std::string::npos || dash + 1 >= name.size())
        return name;
    for (size_t i = dash + 1; i < name.size(); ++i)
        if (!std::isdigit((unsigned char)name[i]))
            return name;
    return name.substr(0, dash);
}

const BusMaterial* FindBusMaterial(const std::string& name)
{
    // Primeiro o nome exato (exceções pontuais, ex.: "Carroceria.png-68"), depois o nome-base
    for (const BusMaterial& m : kBusMaterials)
        if (name == m.name)
            return &m;
    const std::string base = BusMaterialBaseName(name);
    for (const BusMaterial& m : kBusMaterials)
        if (base == m.name)
            return &m;
    return nullptr;
}

const BusMaterial& GetBusMaterial(const SceneMaterial* scene_mat)
{
    if (scene_mat == nullptr)
        return kDefaultBusMaterial;
    const BusMaterial* m = FindBusMaterial(scene_mat->name);
    return m ? *m : kDefaultBusMaterial;
}

std::string GetBusMaterialTexture(const std::string& material_name, const std::string& mtl_texture)
{
    const BusMaterial* m = FindBusMaterial(material_name);
    if (m != nullptr && m->hidden)
        return std::string(); // não desenhado: não ocupa memória de textura
    if (m != nullptr && m->texture != nullptr)
        return m->texture;
    return mtl_texture;
}

void ApplyBusMaterial(const BusMaterial& m, const SceneMaterial* scene_mat)
{
    glUniform3f(g_material_kd_uniform, m.Kd.x, m.Kd.y, m.Kd.z);
    glUniform3f(g_material_ks_uniform, m.Ks.x, m.Ks.y, m.Ks.z);
    glUniform1f(g_material_q_uniform, m.q);
    glUniform1i(g_material_clearcoat_uniform, m.clearcoat ? 1 : 0);
    glUniform1i(g_material_alpha_mode_uniform, m.alpha_mode);

    // A textura foi carregada durante o carregamento do .obj (map_Kd ou tabela)
    BindSceneMaterialTexture(scene_mat);
}
