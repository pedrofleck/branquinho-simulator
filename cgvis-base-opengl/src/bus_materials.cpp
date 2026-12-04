// ============================================================================
// bus_materials.cpp - Tabela de materiais do ônibus "Branquinho"
//
// Cada entrada associa o nome de um material do Blender (usemtl) aos seus
// parâmetros de iluminação. Para ajustar a aparência de uma peça, altere os
// valores aqui; não é preciso mexer no shader nem reexportar o modelo.
//
// Convenções:
//  - Cores em espaço LINEAR (o shader aplica a correção gamma no final).
//    Evite Kd acima de ~0.85: o branco puro estoura sob o sol.
//  - Com textura, a cor final é Kd * imagem (branco da imagem -> Kd); onde a
//    imagem é transparente (alfa 0), fica só Kd.
//  - Ks é o F0 do Fresnel de Schlick: ~0.04 para tinta, plástico, borracha e
//    vidro (dielétricos); valores altos (0.5+) para metal.
//  - Faces sem material, ou com nome fora da tabela, usam kDefaultBusMaterial.
// ============================================================================

#include "bus_materials.h"

#include <glad/glad.h>

#include "scene.h"

static const BusMaterial kDefaultBusMaterial =
    { "(padrão)", glm::vec3(0.95f), glm::vec3(0.50f), 64.0f, false, nullptr };

static const BusMaterial kBusMaterials[] =
{
    //  nome             Kd                                    Ks                     q        verniz  textura
    // --- Carroceria e decalques (tinta branca sob verniz) ---
    { "Carroceria",    glm::vec3(0.85f),                     glm::vec3(0.04f),      400.0f,  false, "textures/carroceria.png" },
    { "GranVia",       glm::vec3(0.85f),                     glm::vec3(0.04f),      400.0f,  true,  "textures/granvia.png" },
    { "Mascarello",    glm::vec3(0.85f),                     glm::vec3(0.04f),      400.0f,  true,  "textures/Logo Mascarello.png" },
    { "Refletivo",     glm::vec3(0.85f),                     glm::vec3(0.10f),      128.0f,  true,  "textures/refletivo.png" },
    { "MascaraPreta",  glm::vec3(0.010f),                    glm::vec3(0.04f),      400.0f,  false, nullptr }, // preto brilhante
    { "MascaraFarol",  glm::vec3(0.37f),                     glm::vec3(0.50f),      144.0f,  false, nullptr },
    { "Placa",         glm::vec3(0.37f),                     glm::vec3(0.50f),      400.0f,  false, "textures/placa.png" },

    // --- Interior ---
    { "Interna",       glm::vec3(0.5f),                      glm::vec3(0.04f),      400.0f,  false, nullptr },
    { "Suportes",      glm::vec3(0.3f),                      glm::vec3(0.04f),      400.0f,  false, nullptr },
    { "Amarelo",       glm::vec3(0.7f, 0.7f, 0.0f),          glm::vec3(0.04f),      400.0f,  false, nullptr },
    { "Bancos",        glm::vec3(0.08f, 0.19f, 0.36f),       glm::vec3(0.01f),      100.0f,  false, nullptr },
    { "Preferencial",  glm::vec3(0.25f),                     glm::vec3(0.04f),      400.0f,  false, "textires/bancos.png" },
    { "Metal",         glm::vec3(0.35f),                     glm::vec3(1.0f),       1000.0f,  true, nullptr },
    { "Emergencia",    glm::vec3(0.9f, 0.0f, 0.0f),          glm::vec3(0.8f),       400.0f,  false, nullptr },

    // --- Luzes ---
    { "highbeam",      glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "lowbeam",       glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "blinkerL",      glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "blinkerR",      glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "reverse",       glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "brake",         glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },
    { "electric",      glm::vec3(0.85f),                     glm::vec3(0.10f),      800.0f,  true, "textures/lights.png" },

    // --- Vidro (por enquanto opaco: escuro, com reflexo do céu pelo verniz) ---
    { "Vidro",         glm::vec3(0.015f, 0.020f, 0.020f),    glm::vec3(0.04f),     1000.0f,  true,  nullptr },
    { "Parabrisa",     glm::vec3(0.015f, 0.020f, 0.020f),    glm::vec3(0.04f),     1000.0f,  true,  nullptr },

    // --- Borrachas, plásticos e chassi ---
    { "Borracha",      glm::vec3(0.010f),                    glm::vec3(0.04f),        8.0f,  false, nullptr },
    { "Preto",         glm::vec3(0.005f),                    glm::vec3(0.04f),       16.0f,  false, nullptr }, // plástico preto fosco
    { "Chassis_C",     glm::vec3(0.80f),                     glm::vec3(0.04f),       32.0f,  false, nullptr },

    // --- Rodas ---
    { "Pneu",          glm::vec3(0.020f),                    glm::vec3(0.03f),        6.0f,  false, nullptr },
    { "Roda",          glm::vec3(0.30f),                     glm::vec3(0.30f),      128.0f,  false, nullptr }, // aro de aço pintado
    { "CuboRoda",      glm::vec3(0.045f),                    glm::vec3(0.10f),       32.0f,  false, nullptr },
    { "ParafusosRoda", glm::vec3(0.040f),                    glm::vec3(0.50f),       96.0f,  false, nullptr }, // metal
};

const BusMaterial* FindBusMaterial(const std::string& name)
{
    for (const BusMaterial& m : kBusMaterials)
        if (name == m.name)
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

void ApplyBusMaterial(const BusMaterial& m, const SceneMaterial* scene_mat)
{
    glUniform3f(g_material_kd_uniform, m.Kd.x, m.Kd.y, m.Kd.z);
    glUniform3f(g_material_ks_uniform, m.Ks.x, m.Ks.y, m.Ks.z);
    glUniform1f(g_material_q_uniform, m.q);
    glUniform1i(g_material_clearcoat_uniform, m.clearcoat ? 1 : 0);

    // A textura foi carregada a partir de m.texture durante o carregamento do .obj
    BindSceneMaterialTexture(m.texture != nullptr ? scene_mat : nullptr);
}
