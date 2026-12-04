#ifndef _BUS_MATERIALS_H
#define _BUS_MATERIALS_H

// ============================================================================
// bus_materials.h - Tabela de materiais do ônibus definida em código
//
// O .obj/.mtl exportado do Blender só fornece o NOME do material de cada face
// (usemtl). Cor, brilho, verniz e textura de cada material vêm da tabela em
// bus_materials.cpp; os valores numéricos do .mtl são ignorados.
// ============================================================================

#include <string>
#include <glm/vec3.hpp>

struct SceneMaterial;

struct BusMaterial
{
    const char* name;      // Nome do material no Blender (usemtl do .obj)
    glm::vec3   Kd;        // Refletância difusa (espaço linear). Com textura, multiplica a imagem.
    glm::vec3   Ks;        // Refletância especular em incidência normal (F0 do Fresnel de Schlick)
    float       q;         // Expoente de brilho de Blinn-Phong (maior = reflexo do sol menor e nítido)
    bool        clearcoat; // Verniz: soma o reflexo do céu/chão (tinta, vidro)
    const char* texture;   // Imagem relativa à pasta do .obj (nullptr = sem textura)
};

// Material da tabela com esse nome, ou nullptr se não estiver na tabela
const BusMaterial* FindBusMaterial(const std::string& name);

// Material da tabela correspondente ao material do .obj (padrão se nulo ou ausente)
const BusMaterial& GetBusMaterial(const SceneMaterial* scene_mat);

// Envia os parâmetros ao shader e liga a textura já carregada em scene_mat (se houver)
void ApplyBusMaterial(const BusMaterial& m, const SceneMaterial* scene_mat);

#endif // _BUS_MATERIALS_H
