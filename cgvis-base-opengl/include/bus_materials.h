#ifndef _BUS_MATERIALS_H
#define _BUS_MATERIALS_H

// ============================================================================
// bus_materials.h - Tabela de materiais do ônibus definida em código
//
// O .obj/.mtl exportado do Blender fornece o NOME do material de cada face
// (usemtl) e a textura difusa (map_Kd). Cor, brilho, verniz e transparência de
// cada material vêm da tabela em bus_materials.cpp; os demais valores numéricos
// do .mtl são ignorados.
//
// O Blender numera os materiais repetidos com um sufixo ("Bancos.png-98",
// "Bancos.png-99", ...). A tabela é indexada pelo nome-base, sem esse sufixo;
// uma entrada com o nome completo tem prioridade (exceção para um único material).
// ============================================================================

#include <string>
#include <glm/vec3.hpp>

struct SceneMaterial;

// Como o canal alfa da textura é usado (deve coincidir com o fragment shader)
enum BusAlphaMode
{
    BUS_ALPHA_OPAQUE = 0, // alfa ignorado
    BUS_ALPHA_CUTOUT = 1, // recorte: alfa < 0.5 é descartado (padrão das texturas do modelo)
    BUS_ALPHA_BLEND  = 2  // translúcido (vidros): desenhado depois do resto da cena, com blending
};

struct BusMaterial
{
    const char* name;            // Nome-base do material no Blender (usemtl do .obj, sem o sufixo "-NN")
    glm::vec3   Kd;              // Refletância difusa / albedo base (espaço linear). Com textura, multiplica a imagem.
    float       metallic;        // Metalicidade Disney BRDF [0..1] (0 = dielétrico, 1 = metal puro)
    float       roughness;       // Rugosidade perceptual Disney BRDF [0.04..1.0]
    float       clearcoat;       // Intensidade do verniz (pintura automotiva, vidro, lanternas) [0..1]
    float       clearcoat_gloss; // Brilho do verniz [0..1] (0 = acetinado, 1 = espelhado)
    int         alpha_mode;      // BusAlphaMode
    bool        hidden;          // Não desenhado (ex.: gotas de chuva nos vidros)
    const char* texture;         // nullptr = usa o map_Kd do .mtl; caso contrário, imagem relativa à pasta do .obj
};

// Nome do material sem o sufixo numérico do Blender ("Bancos.png-98" -> "Bancos.png")
std::string BusMaterialBaseName(const std::string& name);

// Material da tabela com esse nome (com ou sem sufixo), ou nullptr se não estiver na tabela
const BusMaterial* FindBusMaterial(const std::string& name);

// Material da tabela correspondente ao material do .obj (padrão se nulo ou ausente)
const BusMaterial& GetBusMaterial(const SceneMaterial* scene_mat);

// Textura a carregar para o material (relativa à pasta do .obj; vazia = sem textura)
std::string GetBusMaterialTexture(const std::string& material_name, const std::string& mtl_texture);

// Envia os parâmetros ao shader e liga a textura já carregada em scene_mat (se houver)
void ApplyBusMaterial(const BusMaterial& m, const SceneMaterial* scene_mat);

#endif // _BUS_MATERIALS_H
