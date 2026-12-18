// ============================================================================
// scene.cpp - Cena virtual, terreno multi-material e infraestrutura de GPU
//
// Responsável por:
//   - Definir as variáveis globais da cena virtual (g_VirtualScene), da pilha
//     de matrizes (g_MatrixStack) e dos identificadores de programa/uniforms
//     da GPU;
//   - Carregar modelos .obj (ObjModel, via tinyobjloader), calcular normais
//     quando ausentes e enviar a geometria para a GPU (VAO/VBOs), registrando
//     cada shape como um SceneObject desenhável por nome (DrawVirtualObject);
//   - Construir a malha do terreno 16-bit descartando as áreas em preto da
//     máscara (`valid_mask.png`) e instanciar a floresta de árvores 3D usando
//     exclusivamente as matrizes de `matrices.h`;
//   - Carregar texturas RGB (sRGB) e Splatmaps RGBA (Lineares);
//   - Ler, compilar e linkar os shaders GLSL (vertex/fragment) e obter as
//     localizações das variáveis uniform utilizadas na renderização.
// ============================================================================

#include "scene.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cassert>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <set>
#include <limits>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include <cstring>
#include <functional>
#include <queue>
#include <atomic>
#include <thread>

#include <stb_image.h>
#include <glm/common.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bus_materials.h"
#include "collisions.h"
#include "gfx/uniform_blocks.h"
#include "lighting.h"
#include "matrices.h"
#include "utils.h"

// Definições de variáveis globais de cena e GPU
std::map<std::string, SceneObject> g_VirtualScene;
std::stack<glm::mat4>              g_MatrixStack;

// Dados de altimetria do terreno carregado via PNG 16-bit para consulta de altura O(1) na CPU
static std::vector<float> g_TerrainHeights;
static std::vector<float> g_TerrainHeightsBase;
static std::vector<float> g_TerrainAsphaltMask;
static std::vector<float> g_TerrainSidewalkMask;
static std::vector<float> g_TerrainRecessFactor;
static int                g_TerrainGridW       = 0;
static int                g_TerrainGridH       = 0;
static float              g_TerrainGridSpacing = 1.0f;
static float              g_TerrainWorldWidth  = 100.0f;
static float              g_TerrainWorldDepth  = 100.0f;

static std::vector<unsigned char> g_TerrainValidMask;
static std::vector<unsigned char> g_TerrainInAsph;
static float                      g_TerrainMinAltitude = 33.0f;
static float                      g_TerrainDeltaH      = 104.043f;
static float                      g_TerrainUvTile      = 1.0f;
static std::string                g_TerrainObjectName  = "terrain";
static GLuint                     g_TerrainVAO         = 0;
static GLuint                     g_TerrainVBO         = 0;
static GLuint                     g_TerrainEBO         = 0;
static GLuint                     g_RoadCurbsVAO       = 0;
static GLuint                     g_RoadCurbsVBO       = 0;
static GLuint                     g_RoadCurbsEBO       = 0;
static GLuint                     g_Splat0TexID        = 0;
static GLuint                     g_Splat1TexID        = 0;

static const float kCurbHeight  = 0.10f;
static const float kCurbWidth   = 0.16f;
static const float kAsphaltIso  = 0.45f;

// Controle das árvores instanciadas no terreno (SpatialGrid2D + Hardware Instancing)
struct TreeInstanceData
{
    glm::vec3 position;
    float     base_scale = 1.0f;
    float     scale;
    float     yaw;
    int       species_index = -1;
    glm::mat4 model;
};
struct ForestSpeciesData
{
    std::string              id;
    float                    min_scale    = 0.85f;
    float                    max_scale    = 1.20f;
    float                    weight       = 1.0f;
    bool                     is_understory = false;
    std::vector<std::string> shape_names;
    GLuint                   instance_vbo = 0;
    size_t                   instance_vbo_capacity = 0;
    std::vector<glm::mat4>   visible_matrices;
    glm::vec3                bbox_min = glm::vec3(-2.5f, 0.0f, -2.5f);
    glm::vec3                bbox_max = glm::vec3( 2.5f, 8.0f,  2.5f);
    float                    impostor_half_w = 2.5f;
    float                    impostor_y_min  = 0.0f;
    float                    impostor_y_max  = 8.0f;
};
struct TreeImpostorInstance
{
    glm::vec4 pos_scale; // xyz = world base, w = final_scale
    glm::vec4 dim_layer; // x = half_w, y = y_min, z = y_max, w = signed (layer + 1)
};
static bool                          g_TreeLoaded          = false;
static std::vector<TreeInstanceData> g_TreeInstances;
static std::vector<ForestSpeciesData> g_ForestSpecies;
static int                           g_SelectedTreeIndex   = -1;
static std::string                   g_TreesFilePath       = "../../data/terrain/trees.txt";
static std::vector<std::string>      g_TreeTrunkShapes;
static std::vector<std::string>      g_TreeCanopyShapes;
static SpatialGrid2D                 g_TreeSpatialGrid;
static GLuint                        g_TreeInstanceVBO     = 0;
static std::vector<glm::mat4>        g_VisibleTreeMatrices;
static bool                          g_TreeCullCacheValid  = false;
static bool                          g_TreeLastRenderAll   = false;
static glm::vec2                     g_TreeLastCullCenter(0.0f, 0.0f);
static float                         g_TreeLastCullRadius  = -1.0f;
static size_t                        g_LastVisibleTreeCount = 0;

// Atlas de impostors 2D por espécie para árvores distantes
static const GLuint                  kTreeImpostorTextureUnit = 19;
static GLuint                        g_TreeImpostorTexArray = 0;
static GLuint                        g_TreeImpostorProgram  = 0;
static GLuint                        g_TreeImpostorVAO      = 0;
static GLuint                        g_TreeImpostorQuadVBO  = 0;
static GLuint                        g_TreeImpostorInstVBO  = 0;
static size_t                        g_TreeImpostorInstCap  = 0;
static std::vector<TreeImpostorInstance> g_VisibleImpostors;
static GLint                         g_ImpLocView           = -1;
static GLint                         g_ImpLocProj           = -1;
static GLint                         g_ImpLocClipPlane      = -1;
static GLint                         g_ImpLocAtlas          = -1;
static GLint                         g_ImpLocMacroAlbedo    = -1;
static GLint                         g_ImpLocCamPos         = -1;
static GLint                         g_ImpLocLodFade        = -1;
static GLint                         g_ImpLocOuterFade      = -1;
static GLint                         g_ImpLocFadeCenter     = -1;

// Paredes de mata fechada (Treelines)
static std::vector<TreelineRibbon>   g_Treelines;
static GLuint                        g_TreelineVAO         = 0;
static GLuint                        g_TreelineVBO         = 0;
static GLuint                        g_TreelineEBO         = 0;
static GLsizei                       g_TreelineIndexCount  = 0;
static GLuint                        g_TreelineTexID       = 0;

GLuint g_GpuProgramID = 0;
GLint  g_model_uniform;
GLint  g_view_uniform;
GLint  g_projection_uniform;
GLint  g_object_id_uniform;
GLint  g_bbox_min_uniform;
GLint  g_bbox_max_uniform;
GLint  g_use_instancing_uniform = -1;
GLint  g_use_material_texture_uniform = -1;
GLint  g_material_kd_uniform        = -1;
GLint  g_material_ks_uniform        = -1;
GLint  g_material_q_uniform         = -1;
GLint  g_material_clearcoat_uniform       = -1;
GLint  g_material_metallic_uniform        = -1;
GLint  g_material_roughness_uniform       = -1;
GLint  g_material_clearcoat_gloss_uniform = -1;
GLint  g_material_alpha_mode_uniform      = -1;
GLint  g_prop_tint_uniform           = -1;
GLint  g_prop_alpha_uniform          = -1;
GLint  g_clip_plane_uniform          = -1;
GLint  g_has_water_system_uniform    = -1;
GLint  g_sidewalk_style_uniform      = -1;
GLint  g_camera_pos_uniform          = -1;
GLint  g_has_satellite_texture_uniform = -1;
static GLint  g_has_terrain_pbr_maps_uniform = -1;
static GLint  g_tree_lod_fade_uniform        = -1;
static GLint  g_tree_outer_fade_uniform      = -1;
static GLint  g_tree_fade_center_uniform     = -1;
static GLuint g_TerrainMaterialsSamplerID  = 0;
static int g_SidewalkStyle           = 0;
std::vector<SceneMaterial> g_SceneMaterials;
glm::vec3 g_BusOriginShift = glm::vec3(0.0f);
float  g_TreeDrawRadius         = kTreeRadiusMed;
GLuint g_NumLoadedTextures   = 0;
bool   g_HasSatelliteTexture = false;
bool   g_SatelliteTerrainMode = false;
bool   g_HasTerrainSplatmaps = false;
bool   g_HasTerrainPbrMaps   = false;
bool   g_TerrainPbrEnabled   = true;

// Construtor do ObjModel
ObjModel::ObjModel(const char* filename, const char* basepath, bool triangulate)
{
    printf("Carregando objetos do arquivo \"%s\"...\n", filename);

    std::string fullpath(filename);
    std::string dirname;
    if (basepath == NULL)
    {
        auto i = fullpath.find_last_of("/");
        if (i != std::string::npos)
        {
            dirname = fullpath.substr(0, i + 1);
            basepath = dirname.c_str();
        }
    }
    this->basepath = basepath ? basepath : "";

    std::string warn;
    std::string err;
    bool ret = tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, filename, basepath, triangulate);

    if (!err.empty())
        fprintf(stderr, "\n%s\n", err.c_str());

    if (!ret)
        throw std::runtime_error("Erro ao carregar modelo.");

    for (size_t shape = 0; shape < shapes.size(); ++shape)
    {
        if (shapes[shape].name.empty())
        {
            fprintf(stderr,
                    "*********************************************\n"
                    "Erro: Objeto sem nome dentro do arquivo '%s'.\n"
                    "*********************************************\n",
                    filename);
            throw std::runtime_error("Objeto sem nome.");
        }
        printf("- Objeto '%s'\n", shapes[shape].name.c_str());
    }

    printf("OK.\n");
}

void PushMatrix(glm::mat4 M)
{
    g_MatrixStack.push(M);
}

void PopMatrix(glm::mat4& M)
{
    if (g_MatrixStack.empty())
    {
        M = Matrix_Identity();
    }
    else
    {
        M = g_MatrixStack.top();
        g_MatrixStack.pop();
    }
}

void ComputeNormals(ObjModel* model)
{
    if (!model->attrib.normals.empty())
        return;

    std::set<unsigned int> sgroup_ids;
    for (size_t shape = 0; shape < model->shapes.size(); ++shape)
    {
        size_t num_triangles = model->shapes[shape].mesh.num_face_vertices.size();
        assert(model->shapes[shape].mesh.smoothing_group_ids.size() == num_triangles);

        for (size_t triangle = 0; triangle < num_triangles; ++triangle)
        {
            assert(model->shapes[shape].mesh.num_face_vertices[triangle] == 3);
            unsigned int sgroup = model->shapes[shape].mesh.smoothing_group_ids[triangle];
            assert(sgroup >= 0);
            sgroup_ids.insert(sgroup);
        }
    }

    size_t num_vertices = model->attrib.vertices.size() / 3;
    model->attrib.normals.reserve(3 * num_vertices);

    for (const unsigned int& sgroup : sgroup_ids)
    {
        std::vector<int> num_triangles_per_vertex(num_vertices, 0);
        std::vector<glm::vec4> vertex_normals(num_vertices, glm::vec4(0.0f, 0.0f, 0.0f, 0.0f));

        for (size_t shape = 0; shape < model->shapes.size(); ++shape)
        {
            size_t num_triangles = model->shapes[shape].mesh.num_face_vertices.size();

            for (size_t triangle = 0; triangle < num_triangles; ++triangle)
            {
                unsigned int sgroup_tri = model->shapes[shape].mesh.smoothing_group_ids[triangle];
                if (sgroup_tri != sgroup)
                    continue;

                glm::vec4 vertices[3];
                for (size_t vertex = 0; vertex < 3; ++vertex)
                {
                    tinyobj::index_t idx = model->shapes[shape].mesh.indices[3 * triangle + vertex];
                    const float vx = model->attrib.vertices[3 * idx.vertex_index + 0];
                    const float vy = model->attrib.vertices[3 * idx.vertex_index + 1];
                    const float vz = model->attrib.vertices[3 * idx.vertex_index + 2];
                    vertices[vertex] = glm::vec4(vx, vy, vz, 1.0f);
                }

                const glm::vec4 a = vertices[0];
                const glm::vec4 b = vertices[1];
                const glm::vec4 c = vertices[2];

                const glm::vec4 n = crossproduct(b - a, c - a);

                for (size_t vertex = 0; vertex < 3; ++vertex)
                {
                    tinyobj::index_t idx = model->shapes[shape].mesh.indices[3 * triangle + vertex];
                    num_triangles_per_vertex[idx.vertex_index] += 1;
                    vertex_normals[idx.vertex_index] += n;
                }
            }
        }

        std::vector<size_t> normal_indices(num_vertices, 0);

        for (size_t vertex_index = 0; vertex_index < vertex_normals.size(); ++vertex_index)
        {
            if (num_triangles_per_vertex[vertex_index] == 0)
                continue;

            glm::vec4 n = vertex_normals[vertex_index] / (float)num_triangles_per_vertex[vertex_index];
            n /= norm(n);

            model->attrib.normals.push_back(n.x);
            model->attrib.normals.push_back(n.y);
            model->attrib.normals.push_back(n.z);

            size_t normal_index = (model->attrib.normals.size() / 3) - 1;
            normal_indices[vertex_index] = normal_index;
        }

        for (size_t shape = 0; shape < model->shapes.size(); ++shape)
        {
            size_t num_triangles = model->shapes[shape].mesh.num_face_vertices.size();

            for (size_t triangle = 0; triangle < num_triangles; ++triangle)
            {
                unsigned int sgroup_tri = model->shapes[shape].mesh.smoothing_group_ids[triangle];
                if (sgroup_tri != sgroup)
                    continue;

                for (size_t vertex = 0; vertex < 3; ++vertex)
                {
                    tinyobj::index_t idx = model->shapes[shape].mesh.indices[3 * triangle + vertex];
                    model->shapes[shape].mesh.indices[3 * triangle + vertex].normal_index =
                        normal_indices[idx.vertex_index];
                }
            }
        }
    }
}

// Translada todos os vértices do ônibus para que a origem do modelo fique no
// centro do eixo traseiro, ao nível do chão (convenção usada por bus.cpp, pela
// câmera e pelos faróis). O centro do eixo é o ponto médio das caixas
// delimitadoras de wheel_rl e wheel_rr; a altura não é alterada (base das rodas em y = 0).
static void MoveBusOriginToRearAxle(ObjModel* model)
{
    const float maxval = std::numeric_limits<float>::max();
    glm::vec3 rear_min(maxval), rear_max(-maxval);
    bool found = false;

    for (const tinyobj::shape_t& shape : model->shapes)
    {
        if (shape.name != "wheel_rl" && shape.name != "wheel_rr")
            continue;
        for (const tinyobj::index_t& idx : shape.mesh.indices)
        {
            const glm::vec3 v(model->attrib.vertices[3 * idx.vertex_index + 0],
                              model->attrib.vertices[3 * idx.vertex_index + 1],
                              model->attrib.vertices[3 * idx.vertex_index + 2]);
            rear_min = glm::min(rear_min, v);
            rear_max = glm::max(rear_max, v);
            found = true;
        }
    }

    if (!found)
    {
        fprintf(stderr, "AVISO: wheel_rl/wheel_rr nao encontradas; origem do onibus mantida.\n");
        return;
    }

    const glm::vec3 axle = (rear_min + rear_max) * 0.5f;
    for (size_t i = 0; i + 2 < model->attrib.vertices.size(); i += 3)
    {
        model->attrib.vertices[i + 0] -= axle.x;
        model->attrib.vertices[i + 2] -= axle.z;
    }
    g_BusOriginShift = glm::vec3(-axle.x, 0.0f, -axle.z);
    printf("Origem do onibus movida para o eixo traseiro (deslocamento x = %.3f, z = %.3f).\n", -axle.x, -axle.z);
}

struct PreparedTexture2D
{
    int                        width     = 0;
    int                        height    = 0;
    GLint                      wrap_mode = GL_REPEAT;
    bool                       is_rgba   = false;
    bool                       valid     = false;
    std::vector<unsigned char> pixels;
};

// Definidas mais abaixo, junto das demais funções de textura
static PreparedTexture2D PrepareTexture2DCPU(const char* filename, bool flip_vertically, GLint wrap_mode,
                                             bool optional, bool is_rgba, int max_tex_size, std::string* error_out);
static GLuint UploadMaterialTextureGPU(const PreparedTexture2D& tex);

struct PreparedObjMesh
{
    std::vector<GLuint>            indices;
    std::vector<float>             model_coefficients;
    std::vector<float>             normal_coefficients;
    std::vector<float>             texture_coefficients;
    std::vector<SceneObject>       objects;
    std::vector<SceneMaterial>     materials;         // Um por material do .mtl (mesma ordem do tinyobj)
    std::vector<PreparedTexture2D> textures;          // Texturas distintas (cada arquivo é lido uma única vez)
    std::vector<int>               material_texture;  // Índice em textures de cada material (-1 = sem textura)
    bool                           valid = false;
};

// Dado um material do .obj, retorna o caminho da sua textura difusa (relativo
// à pasta do .obj) ou uma string vazia se o material não tem textura.
typedef std::function<std::string(const tinyobj::material_t& material)> MaterialTextureResolver;

// texture_for_material: quando fornecido, lê do disco a textura de cada material
// (sRGB + alfa, origem do UV embaixo como no Blender). Quem decide a textura é o
// código (ex.: bus_materials.cpp usa o map_Kd do .mtl); para props genéricos,
// load_mtl_textures = true carrega map_Kd diretamente do .mtl. Materiais que
// apontam para o mesmo arquivo compartilham uma única textura na GPU.
static PreparedObjMesh PrepareObjMeshCPU(
    ObjModel*               model,
    MaterialTextureResolver texture_for_material = nullptr,
    bool                    load_mtl_textures    = false,
    const std::string&      shape_name_prefix    = ""
)
{
    PreparedObjMesh mesh;
    if (!model)
        return mesh;

    std::map<std::string, int> texture_by_path;
    for (const tinyobj::material_t& m : model->materials)
    {
        SceneMaterial mat;
        mat.name = m.name;

        float kd_sum = m.diffuse[0] + m.diffuse[1] + m.diffuse[2];
        if (kd_sum < 0.01f && !m.diffuse_texname.empty())
        {
            mat.Kd = glm::vec3(0.88f);
        }
        else
        {
            auto clamp_kd = [](float c) -> float {
                return std::max(0.015f, std::min(0.95f, c));
            };
            mat.Kd = glm::vec3(
                clamp_kd(m.diffuse[0]),
                clamp_kd(m.diffuse[1]),
                clamp_kd(m.diffuse[2])
            );
        }

        float ks_scale = (m.illum == 3) ? 0.45f : 0.18f;
        auto clamp_ks = [ks_scale](float c) -> float {
            return std::max(0.02f, std::min(0.45f, c * ks_scale));
        };
        mat.Ks = glm::vec3(
            clamp_ks(m.specular[0]),
            clamp_ks(m.specular[1]),
            clamp_ks(m.specular[2])
        );

        mat.Ns    = (m.shininess > 0.0f) ? std::max(4.0f, std::min(256.0f, m.shininess)) : 32.0f;
        mat.alpha = (m.dissolve > 0.0f) ? std::min(1.0f, m.dissolve) : 1.0f;

        mesh.materials.push_back(mat);

        int tex_index = -1;
        std::string texname = texture_for_material ? texture_for_material(m) : std::string();
        if (texname.empty() && load_mtl_textures && !m.diffuse_texname.empty())
        {
            texname = m.diffuse_texname;
            std::replace(texname.begin(), texname.end(), '\\', '/');
        }
        if (!texname.empty())
        {
            const std::string path = model->basepath + texname;
            auto it = texture_by_path.find(path);
            if (it != texture_by_path.end())
            {
                tex_index = it->second;
            }
            else
            {
                PreparedTexture2D tex = PrepareTexture2DCPU(path.c_str(), true, GL_REPEAT, true, true, 0, nullptr);
                if (tex.valid)
                {
                    tex_index = (int)mesh.textures.size();
                    mesh.textures.push_back(std::move(tex));
                }
                texture_by_path[path] = tex_index; // não tenta de novo um arquivo ausente
            }
        }
        mesh.material_texture.push_back(tex_index);
    }

    for (size_t shape = 0; shape < model->shapes.size(); ++shape)
    {
        const tinyobj::mesh_t& shape_mesh = model->shapes[shape].mesh;
        size_t first_index = mesh.indices.size();
        size_t num_triangles = shape_mesh.num_face_vertices.size();

        const float minval = std::numeric_limits<float>::lowest();
        const float maxval = std::numeric_limits<float>::max();

        glm::vec3 bbox_min = glm::vec3(maxval, maxval, maxval);
        glm::vec3 bbox_max = glm::vec3(minval, minval, minval);

        // Ordena os triângulos por material (estável) para que cada material vire
        // um único trecho contíguo do index buffer -> um draw call por material.
        std::vector<size_t> tri_order(num_triangles);
        for (size_t t = 0; t < num_triangles; ++t)
            tri_order[t] = t;
        auto material_of = [&](size_t t) -> int {
            if (t >= shape_mesh.material_ids.size()) return -1;
            const int id = shape_mesh.material_ids[t];
            return (id >= 0 && id < (int)model->materials.size()) ? id : -1;
        };
        std::stable_sort(tri_order.begin(), tri_order.end(),
                         [&](size_t a, size_t b) { return material_of(a) < material_of(b); });

        std::vector<SceneSubMesh> submeshes;

        for (size_t k = 0; k < num_triangles; ++k)
        {
            const size_t triangle = tri_order[k];
            assert(shape_mesh.num_face_vertices[triangle] == 3);

            const int material = material_of(triangle);
            if (submeshes.empty() || submeshes.back().material_index != material)
                submeshes.push_back(SceneSubMesh{ material, first_index + 3 * k, 0 });
            submeshes.back().num_indices += 3;

            for (size_t vertex = 0; vertex < 3; ++vertex)
            {
                tinyobj::index_t idx = shape_mesh.indices[3 * triangle + vertex];

                mesh.indices.push_back(static_cast<GLuint>(first_index + 3 * k + vertex));

                const float vx = model->attrib.vertices[3 * idx.vertex_index + 0];
                const float vy = model->attrib.vertices[3 * idx.vertex_index + 1];
                const float vz = model->attrib.vertices[3 * idx.vertex_index + 2];

                mesh.model_coefficients.push_back(vx);
                mesh.model_coefficients.push_back(vy);
                mesh.model_coefficients.push_back(vz);
                mesh.model_coefficients.push_back(1.0f);

                bbox_min.x = std::min(bbox_min.x, vx);
                bbox_min.y = std::min(bbox_min.y, vy);
                bbox_min.z = std::min(bbox_min.z, vz);
                bbox_max.x = std::max(bbox_max.x, vx);
                bbox_max.y = std::max(bbox_max.y, vy);
                bbox_max.z = std::max(bbox_max.z, vz);

                if (idx.normal_index != -1)
                {
                    const float nx = model->attrib.normals[3 * idx.normal_index + 0];
                    const float ny = model->attrib.normals[3 * idx.normal_index + 1];
                    const float nz = model->attrib.normals[3 * idx.normal_index + 2];
                    mesh.normal_coefficients.push_back(nx);
                    mesh.normal_coefficients.push_back(ny);
                    mesh.normal_coefficients.push_back(nz);
                    mesh.normal_coefficients.push_back(0.0f);
                }

                if (idx.texcoord_index != -1)
                {
                    const float u = model->attrib.texcoords[2 * idx.texcoord_index + 0];
                    const float v = model->attrib.texcoords[2 * idx.texcoord_index + 1];
                    mesh.texture_coefficients.push_back(u);
                    mesh.texture_coefficients.push_back(v);
                }
                else if (!model->attrib.texcoords.empty())
                {
                    // Face sem UV num arquivo que tem UVs (ex.: BorrachaVentarolaD): preenche com (0,0)
                    // para o buffer de UV continuar alinhado vértice a vértice com o de posições.
                    mesh.texture_coefficients.push_back(0.0f);
                    mesh.texture_coefficients.push_back(0.0f);
                }
            }
        }

        size_t last_index = mesh.indices.size() - 1;

        SceneObject theobject;
        theobject.name                   = shape_name_prefix + model->shapes[shape].name;
        theobject.first_index            = first_index;
        theobject.num_indices            = last_index - first_index + 1;
        theobject.rendering_mode         = GL_TRIANGLES;
        theobject.vertex_array_object_id = 0;
        theobject.bbox_min               = bbox_min;
        theobject.bbox_max               = bbox_max;
        theobject.submeshes              = std::move(submeshes);

        mesh.objects.push_back(theobject);
    }

    mesh.valid = true;
    return mesh;
}

static void UploadObjMeshGPU(const PreparedObjMesh& mesh)
{
    if (!mesh.valid)
        return;

    // Registra os materiais deste .obj na lista global; os índices locais do
    // tinyobj passam a ser deslocados por material_base.
    std::vector<GLuint> texture_ids;
    for (const PreparedTexture2D& tex : mesh.textures)
        texture_ids.push_back(UploadMaterialTextureGPU(tex));

    const int material_base = (int)g_SceneMaterials.size();
    for (size_t m = 0; m < mesh.materials.size(); ++m)
    {
        SceneMaterial mat = mesh.materials[m];
        const int tex_index = (m < mesh.material_texture.size()) ? mesh.material_texture[m] : -1;
        if (tex_index >= 0)
            mat.diffuse_texture = texture_ids[tex_index];
        g_SceneMaterials.push_back(mat);
    }

    GLuint vertex_array_object_id;
    glGenVertexArrays(1, &vertex_array_object_id);
    glBindVertexArray(vertex_array_object_id);

    for (size_t i = 0; i < mesh.objects.size(); ++i)
    {
        SceneObject theobject = mesh.objects[i];
        theobject.vertex_array_object_id = vertex_array_object_id;
        for (SceneSubMesh& sub : theobject.submeshes)
            if (sub.material_index >= 0)
                sub.material_index += material_base;
        g_VirtualScene[theobject.name] = theobject;
    }

    GLuint VBO_model_coefficients_id;
    glGenBuffers(1, &VBO_model_coefficients_id);
    glBindBuffer(GL_ARRAY_BUFFER, VBO_model_coefficients_id);
    glBufferData(GL_ARRAY_BUFFER, mesh.model_coefficients.size() * sizeof(float), NULL, GL_STATIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, mesh.model_coefficients.size() * sizeof(float), mesh.model_coefficients.data());
    GLuint location = 0;
    GLint  number_of_dimensions = 4;
    glVertexAttribPointer(location, number_of_dimensions, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(location);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (!mesh.normal_coefficients.empty())
    {
        GLuint VBO_normal_coefficients_id;
        glGenBuffers(1, &VBO_normal_coefficients_id);
        glBindBuffer(GL_ARRAY_BUFFER, VBO_normal_coefficients_id);
        glBufferData(GL_ARRAY_BUFFER, mesh.normal_coefficients.size() * sizeof(float), NULL, GL_STATIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, mesh.normal_coefficients.size() * sizeof(float), mesh.normal_coefficients.data());
        location = 1;
        number_of_dimensions = 4;
        glVertexAttribPointer(location, number_of_dimensions, GL_FLOAT, GL_FALSE, 0, 0);
        glEnableVertexAttribArray(location);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    if (!mesh.texture_coefficients.empty())
    {
        GLuint VBO_texture_coefficients_id;
        glGenBuffers(1, &VBO_texture_coefficients_id);
        glBindBuffer(GL_ARRAY_BUFFER, VBO_texture_coefficients_id);
        glBufferData(GL_ARRAY_BUFFER, mesh.texture_coefficients.size() * sizeof(float), NULL, GL_STATIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, mesh.texture_coefficients.size() * sizeof(float), mesh.texture_coefficients.data());
        location = 2;
        number_of_dimensions = 2;
        glVertexAttribPointer(location, number_of_dimensions, GL_FLOAT, GL_FALSE, 0, 0);
        glEnableVertexAttribArray(location);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    GLuint indices_id;
    glGenBuffers(1, &indices_id);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_id);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.indices.size() * sizeof(GLuint), NULL, GL_STATIC_DRAW);
    glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, mesh.indices.size() * sizeof(GLuint), mesh.indices.data());

    glBindVertexArray(0);
}

void BuildTrianglesAndAddToVirtualScene(ObjModel* model)
{
    PreparedObjMesh mesh = PrepareObjMeshCPU(model);
    UploadObjMeshGPU(mesh);
}

bool LoadPropModelToVirtualScene(
    const char*               filename,
    const std::string&        name_prefix,
    std::vector<std::string>& out_shape_names,
    glm::vec3&                out_bbox_min,
    glm::vec3&                out_bbox_max
)
{
    out_shape_names.clear();
    const float maxval = std::numeric_limits<float>::max();
    const float minval = std::numeric_limits<float>::lowest();
    out_bbox_min = glm::vec3(maxval, maxval, maxval);
    out_bbox_max = glm::vec3(minval, minval, minval);

    try
    {
        ObjModel model(filename);
        ComputeNormals(&model);
        PreparedObjMesh prepared = PrepareObjMeshCPU(&model, nullptr, true, name_prefix);
        if (!prepared.valid || prepared.objects.empty())
            return false;

        for (size_t i = 0; i < prepared.objects.size(); ++i)
        {
            const SceneObject& obj = prepared.objects[i];
            out_shape_names.push_back(obj.name);
            out_bbox_min.x = std::min(out_bbox_min.x, obj.bbox_min.x);
            out_bbox_min.y = std::min(out_bbox_min.y, obj.bbox_min.y);
            out_bbox_min.z = std::min(out_bbox_min.z, obj.bbox_min.z);
            out_bbox_max.x = std::max(out_bbox_max.x, obj.bbox_max.x);
            out_bbox_max.y = std::max(out_bbox_max.y, obj.bbox_max.y);
            out_bbox_max.z = std::max(out_bbox_max.z, obj.bbox_max.z);
        }

        UploadObjMeshGPU(prepared);
        return true;
    }
    catch (const std::exception& e)
    {
        fprintf(stderr, "WARNING: Failed to load prop model '%s': %s\n", filename, e.what());
        return false;
    }
}

// Desenha o intervalo [first_index, first_index + num_indices) do index buffer do objeto
static void DrawVirtualObjectRange(const SceneObject& obj, size_t first_index, size_t num_indices)
{
    glBindVertexArray(obj.vertex_array_object_id);

    glm::vec3 bbox_min = obj.bbox_min;
    glm::vec3 bbox_max = obj.bbox_max;
    glUniform4f(g_bbox_min_uniform, bbox_min.x, bbox_min.y, bbox_min.z, 1.0f);
    glUniform4f(g_bbox_max_uniform, bbox_max.x, bbox_max.y, bbox_max.z, 1.0f);

    glDrawElements(
        obj.rendering_mode,
        (GLsizei)num_indices,
        GL_UNSIGNED_INT,
        (void*)(first_index * sizeof(GLuint))
    );

    glBindVertexArray(0);
}

void DrawVirtualObject(const char* object_name)
{
    auto it = g_VirtualScene.find(object_name);
    if (it == g_VirtualScene.end())
        return;

    const SceneObject& obj = it->second;
    DrawVirtualObjectRange(obj, obj.first_index, obj.num_indices);
}

void DrawVirtualSubMesh(const SceneObject& obj, const SceneSubMesh& sub)
{
    DrawVirtualObjectRange(obj, sub.first_index, sub.num_indices);
}

const SceneMaterial* GetSceneMaterial(int material_index)
{
    if (material_index < 0 || material_index >= (int)g_SceneMaterials.size())
        return nullptr;
    return &g_SceneMaterials[material_index];
}

void BindSceneMaterialTexture(const SceneMaterial* mat)
{
    const bool has_texture = (mat != nullptr && mat->diffuse_texture != 0);
    glUniform1i(g_use_material_texture_uniform, has_texture ? 1 : 0);
    if (!has_texture)
        return;

    glActiveTexture(GL_TEXTURE0 + kMaterialTextureUnit);
    glBindTexture(GL_TEXTURE_2D, mat->diffuse_texture);
    glBindSampler(kMaterialTextureUnit, 0); // usa os parâmetros de filtragem da própria textura
}

void DrawVirtualObjectInstanced(const char* object_name, GLsizei instance_count)
{
    if (instance_count <= 0)
        return;

    auto it = g_VirtualScene.find(object_name);
    if (it == g_VirtualScene.end())
        return;

    const SceneObject& obj = it->second;
    glBindVertexArray(obj.vertex_array_object_id);

    glm::vec3 bbox_min = obj.bbox_min;
    glm::vec3 bbox_max = obj.bbox_max;
    glUniform4f(g_bbox_min_uniform, bbox_min.x, bbox_min.y, bbox_min.z, 1.0f);
    glUniform4f(g_bbox_max_uniform, bbox_max.x, bbox_max.y, bbox_max.z, 1.0f);

    glDrawElementsInstanced(
        obj.rendering_mode,
        static_cast<GLsizei>(obj.num_indices),
        GL_UNSIGNED_INT,
        reinterpret_cast<const void*>(obj.first_index * sizeof(GLuint)),
        instance_count
    );

    glBindVertexArray(0);
}

static void DrawVirtualObjectInstancedWithMaterials(const char* object_name, GLsizei instance_count)
{
    if (instance_count <= 0)
        return;

    auto it = g_VirtualScene.find(object_name);
    if (it == g_VirtualScene.end())
        return;

    const SceneObject& obj = it->second;
    glBindVertexArray(obj.vertex_array_object_id);

    glm::vec3 bbox_min = obj.bbox_min;
    glm::vec3 bbox_max = obj.bbox_max;
    glUniform4f(g_bbox_min_uniform, bbox_min.x, bbox_min.y, bbox_min.z, 1.0f);
    glUniform4f(g_bbox_max_uniform, bbox_max.x, bbox_max.y, bbox_max.z, 1.0f);

    if (obj.submeshes.empty())
    {
        if (g_use_material_texture_uniform >= 0)
            glUniform1i(g_use_material_texture_uniform, 0);
        if (g_material_kd_uniform >= 0)
            glUniform3f(g_material_kd_uniform, 0.25f, 0.45f, 0.18f);
        if (g_material_metallic_uniform >= 0)
            glUniform1f(g_material_metallic_uniform, 0.0f);
        if (g_material_roughness_uniform >= 0)
            glUniform1f(g_material_roughness_uniform, 0.88f);
        if (g_material_clearcoat_uniform >= 0)
            glUniform1f(g_material_clearcoat_uniform, 0.0f);

        glDrawElementsInstanced(
            obj.rendering_mode,
            static_cast<GLsizei>(obj.num_indices),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(obj.first_index * sizeof(GLuint)),
            instance_count
        );
    }
    else
    {
        for (size_t s = 0; s < obj.submeshes.size(); ++s)
        {
            const SceneSubMesh& sm = obj.submeshes[s];
            bool has_tex = false;
            glm::vec3 kd(1.0f, 1.0f, 1.0f);
            if (sm.material_index >= 0 && sm.material_index < static_cast<int>(g_SceneMaterials.size()))
            {
                const SceneMaterial& mat = g_SceneMaterials[sm.material_index];
                kd = mat.Kd;
                if (mat.diffuse_texture != 0)
                {
                    BindSceneMaterialTexture(&mat);
                    has_tex = true;
                }
            }
            if (g_use_material_texture_uniform >= 0)
                glUniform1i(g_use_material_texture_uniform, has_tex ? 1 : 0);
            if (g_material_kd_uniform >= 0)
                glUniform3f(g_material_kd_uniform, std::pow(kd.r, 2.2f), std::pow(kd.g, 2.2f), std::pow(kd.b, 2.2f));
            if (g_material_metallic_uniform >= 0)
                glUniform1f(g_material_metallic_uniform, 0.0f);
            if (g_material_roughness_uniform >= 0)
                glUniform1f(g_material_roughness_uniform, 0.88f);
            if (g_material_clearcoat_uniform >= 0)
                glUniform1f(g_material_clearcoat_uniform, 0.0f);
            if (g_material_clearcoat_gloss_uniform >= 0)
                glUniform1f(g_material_clearcoat_gloss_uniform, 0.5f);

            glDrawElementsInstanced(
                obj.rendering_mode,
                static_cast<GLsizei>(sm.num_indices),
                GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(sm.first_index * sizeof(GLuint)),
                instance_count
            );
        }
    }

    if (g_use_material_texture_uniform >= 0)
        glUniform1i(g_use_material_texture_uniform, 0);
    glBindVertexArray(0);
}

// Amostra a altura exata sobre a triangulação do grid (i00, i01, i10) / (i10, i01, i11)
static float SampleHeightGridTriangle(
    const std::vector<float>& grid,
    int                       W,
    int                       H,
    float                     grid_spacing,
    float                     world_x,
    float                     world_z
)
{
    if (grid.empty() || W < 2 || H < 2 || grid_spacing <= 0.0f)
        return 0.0f;

    float fx = (world_x + 0.5f * g_TerrainWorldWidth) / grid_spacing;
    float fz = (world_z + 0.5f * g_TerrainWorldDepth) / grid_spacing;

    fx = std::max(0.0f, std::min(static_cast<float>(W - 1), fx));
    fz = std::max(0.0f, std::min(static_cast<float>(H - 1), fz));

    int x0 = std::min(W - 2, static_cast<int>(std::floor(fx)));
    int z0 = std::min(H - 2, static_cast<int>(std::floor(fz)));
    int x1 = x0 + 1;
    int z1 = z0 + 1;

    float tx = fx - static_cast<float>(x0);
    float tz = fz - static_cast<float>(z0);

    float h00 = grid[static_cast<size_t>(z0) * static_cast<size_t>(W) + static_cast<size_t>(x0)];
    float h10 = grid[static_cast<size_t>(z0) * static_cast<size_t>(W) + static_cast<size_t>(x1)];
    float h01 = grid[static_cast<size_t>(z1) * static_cast<size_t>(W) + static_cast<size_t>(x0)];
    float h11 = grid[static_cast<size_t>(z1) * static_cast<size_t>(W) + static_cast<size_t>(x1)];

    if (tx + tz <= 1.0f)
        return h00 + tx * (h10 - h00) + tz * (h01 - h00);
    else
        return h11 + (1.0f - tx) * (h01 - h11) + (1.0f - tz) * (h10 - h11);
}

// ----------------------------------------------------------------------------
// GetTerrainHeight()
// Retorna a altura Y (em metros) do terreno nas coordenadas (world_x, world_z)
// usando interpolação sobre a grade 1:1 e aplicando o rebaixamento (-10 cm)
// exatamente sobre o campo de asfalto limpo.
// ----------------------------------------------------------------------------
float GetTerrainHeight(float world_x, float world_z)
{
    if (g_TerrainHeights.empty() || g_TerrainGridW < 2 || g_TerrainGridH < 2)
        return 0.0f;

    if (!g_TerrainHeightsBase.empty() && g_TerrainAsphaltMask.size() == g_TerrainHeightsBase.size())
    {
        float h_base = SampleHeightGridTriangle(
            g_TerrainHeightsBase, g_TerrainGridW, g_TerrainGridH, g_TerrainGridSpacing, world_x, world_z);

        float fx = (world_x + 0.5f * g_TerrainWorldWidth) / g_TerrainGridSpacing;
        float fz = (world_z + 0.5f * g_TerrainWorldDepth) / g_TerrainGridSpacing;
        fx = std::max(0.0f, std::min(static_cast<float>(g_TerrainGridW - 1), fx));
        fz = std::max(0.0f, std::min(static_cast<float>(g_TerrainGridH - 1), fz));

        int x0 = std::min(g_TerrainGridW - 2, static_cast<int>(std::floor(fx)));
        int z0 = std::min(g_TerrainGridH - 2, static_cast<int>(std::floor(fz)));
        float tx = fx - static_cast<float>(x0);
        float tz = fz - static_cast<float>(z0);

        float a00 = g_TerrainAsphaltMask[static_cast<size_t>(z0) * g_TerrainGridW + x0];
        float a10 = g_TerrainAsphaltMask[static_cast<size_t>(z0) * g_TerrainGridW + (x0 + 1)];
        float a01 = g_TerrainAsphaltMask[static_cast<size_t>(z0 + 1) * g_TerrainGridW + x0];
        float a11 = g_TerrainAsphaltMask[static_cast<size_t>(z0 + 1) * g_TerrainGridW + (x0 + 1)];
        float a0  = a00 * (1.0f - tx) + a10 * tx;
        float a1  = a01 * (1.0f - tx) + a11 * tx;
        float asph = a0 * (1.0f - tz) + a1 * tz;

        float rf = 1.0f;
        if (g_TerrainRecessFactor.size() == g_TerrainHeightsBase.size())
        {
            float r00 = g_TerrainRecessFactor[static_cast<size_t>(z0) * g_TerrainGridW + x0];
            float r10 = g_TerrainRecessFactor[static_cast<size_t>(z0) * g_TerrainGridW + (x0 + 1)];
            float r01 = g_TerrainRecessFactor[static_cast<size_t>(z0 + 1) * g_TerrainGridW + x0];
            float r11 = g_TerrainRecessFactor[static_cast<size_t>(z0 + 1) * g_TerrainGridW + (x0 + 1)];
            float r0  = r00 * (1.0f - tx) + r10 * tx;
            float r1  = r01 * (1.0f - tx) + r11 * tx;
            rf = r0 * (1.0f - tz) + r1 * tz;
        }

        return (asph >= kAsphaltIso) ? (h_base - kCurbHeight * rf) : h_base;
    }

    // Fallback bilinear caso a máscara de asfalto não esteja carregada
    float fx = (world_x + 0.5f * g_TerrainWorldWidth) / g_TerrainGridSpacing;
    float fz = (world_z + 0.5f * g_TerrainWorldDepth) / g_TerrainGridSpacing;

    fx = std::max(0.0f, std::min((float)(g_TerrainGridW - 1), fx));
    fz = std::max(0.0f, std::min((float)(g_TerrainGridH - 1), fz));

    int x0 = (int)std::floor(fx);
    int z0 = (int)std::floor(fz);
    int x1 = std::min(x0 + 1, g_TerrainGridW - 1);
    int z1 = std::min(z0 + 1, g_TerrainGridH - 1);

    float tx = fx - (float)x0;
    float tz = fz - (float)z0;

    float h00 = g_TerrainHeights[(size_t)z0 * (size_t)g_TerrainGridW + (size_t)x0];
    float h10 = g_TerrainHeights[(size_t)z0 * (size_t)g_TerrainGridW + (size_t)x1];
    float h01 = g_TerrainHeights[(size_t)z1 * (size_t)g_TerrainGridW + (size_t)x0];
    float h11 = g_TerrainHeights[(size_t)z1 * (size_t)g_TerrainGridW + (size_t)x1];

    float h0 = h00 * (1.0f - tx) + h10 * tx;
    float h1 = h01 * (1.0f - tx) + h11 * tx;

    return h0 * (1.0f - tz) + h1 * tz;
}

// Estrutura de vértice intercalado (Posição vec3, Normal vec3, UV vec2, Zona float) para o VBO único do terreno
struct TerrainVertex
{
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    float     zone; // +1.0 = asfalto escuro com meio-fio, -1.0 = entorno com meio-fio, 0.0 = junção aberta
};

static std::vector<TerrainVertex> g_TerrainVerticesCache;

static float SampleHeightGridBilinear(
    const std::vector<float>& grid,
    int                       W,
    int                       H,
    float                     grid_spacing,
    float                     world_x,
    float                     world_z
)
{
    if (grid.empty() || W < 2 || H < 2 || grid_spacing <= 0.0f)
        return 0.0f;

    float fx = (world_x + 0.5f * g_TerrainWorldWidth) / grid_spacing;
    float fz = (world_z + 0.5f * g_TerrainWorldDepth) / grid_spacing;

    fx = std::max(0.0f, std::min(static_cast<float>(W - 1), fx));
    fz = std::max(0.0f, std::min(static_cast<float>(H - 1), fz));

    int x0 = std::min(W - 2, static_cast<int>(std::floor(fx)));
    int z0 = std::min(H - 2, static_cast<int>(std::floor(fz)));
    int x1 = x0 + 1;
    int z1 = z0 + 1;

    float tx = fx - static_cast<float>(x0);
    float tz = fz - static_cast<float>(z0);

    float h00 = grid[static_cast<size_t>(z0) * static_cast<size_t>(W) + static_cast<size_t>(x0)];
    float h10 = grid[static_cast<size_t>(z0) * static_cast<size_t>(W) + static_cast<size_t>(x1)];
    float h01 = grid[static_cast<size_t>(z1) * static_cast<size_t>(W) + static_cast<size_t>(x0)];
    float h11 = grid[static_cast<size_t>(z1) * static_cast<size_t>(W) + static_cast<size_t>(x1)];

    float a = h00 * (1.0f - tx) + h10 * tx;
    float b = h01 * (1.0f - tx) + h11 * tx;
    return a * (1.0f - tz) + b * tz;
}

static float Smoothstep(float edge0, float edge1, float x)
{
    float t = (x - edge0) / (edge1 - edge0);
    t = std::max(0.0f, std::min(1.0f, t));
    return t * t * (3.0f - 2.0f * t);
}

// Suaviza o terreno em float32 dentro das vias (`splatmap_0.r + splatmap_0.g`),
// isola o asfalto escuro (`splatmap_0.r`) para meio-fio/rebaixamento e extrapola a superfície suave da pista.
static void PrepareRoadsAndSmoothTerrainFromMemory(
    const std::vector<float>&         h_orig,
    int                               W,
    int                               H,
    float                             grid_spacing,
    const unsigned char*              splat0,
    int                               sw,
    int                               sh,
    const unsigned char*              splat1,
    int                               sw1,
    int                               sh1,
    const std::vector<unsigned char>& valid_mask,
    const std::vector<unsigned char>& valid_eroded,
    std::vector<float>&               w_asph_smooth,
    std::vector<unsigned char>&       in_asph,
    std::vector<float>&               w_g_raw,
    std::vector<float>&               dist_to_sec,
    std::vector<float>&               recess_factor,
    std::vector<float>&               h_road,
    std::vector<float>&               h_road_extrap
)
{
    const size_t N = static_cast<size_t>(W) * static_cast<size_t>(H);
    w_asph_smooth.assign(N, 0.0f);
    g_TerrainSidewalkMask.assign(N, 0.0f);
    in_asph.assign(N, 0);
    w_g_raw.assign(N, 0.0f);
    dist_to_sec.assign(N, 1e9f);
    recess_factor.assign(N, 1.0f);
    h_road = h_orig;
    h_road_extrap = h_orig;

    if (splat0 == NULL || sw < 2 || sh < 2)
        return;

    std::vector<float> w_r_raw(N, 0.0f);
    for (int y = 0; y < H; ++y)
    {
        float v  = (H > 1) ? (static_cast<float>(y) / static_cast<float>(H - 1)) : 0.0f;
        float sy = v * static_cast<float>(sh) - 0.5f;
        sy = std::max(0.0f, std::min(static_cast<float>(sh - 1), sy));
        int y0 = static_cast<int>(sy);
        int y1 = std::min(sh - 1, y0 + 1);
        float ty = sy - static_cast<float>(y0);

        for (int x = 0; x < W; ++x)
        {
            size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
            if (valid_mask[idx] == 0)
                continue;

            float u  = (W > 1) ? (static_cast<float>(x) / static_cast<float>(W - 1)) : 0.0f;
            float sx = u * static_cast<float>(sw) - 0.5f;
            sx = std::max(0.0f, std::min(static_cast<float>(sw - 1), sx));
            int x0 = static_cast<int>(sx);
            int x1 = std::min(sw - 1, x0 + 1);
            float tx = sx - static_cast<float>(x0);

            const unsigned char* p00 = &splat0[(static_cast<size_t>(y0) * sw + x0) * 4];
            const unsigned char* p10 = &splat0[(static_cast<size_t>(y0) * sw + x1) * 4];
            const unsigned char* p01 = &splat0[(static_cast<size_t>(y1) * sw + x0) * 4];
            const unsigned char* p11 = &splat0[(static_cast<size_t>(y1) * sw + x1) * 4];

            float r0 = p00[0] * (1.0f - tx) + p10[0] * tx;
            float r1 = p01[0] * (1.0f - tx) + p11[0] * tx;
            w_r_raw[idx] = std::max(0.0f, std::min(1.0f, (r0 * (1.0f - ty) + r1 * ty) / 255.0f));

            float g0 = p00[1] * (1.0f - tx) + p10[1] * tx;
            float g1 = p01[1] * (1.0f - tx) + p11[1] * tx;
            w_g_raw[idx] = std::max(0.0f, std::min(1.0f, (g0 * (1.0f - ty) + g1 * ty) / 255.0f));

            float b0_sw = p00[2] * (1.0f - tx) + p10[2] * tx;
            float b1_sw = p01[2] * (1.0f - tx) + p11[2] * tx;
            g_TerrainSidewalkMask[idx] = std::max(0.0f, std::min(1.0f, (b0_sw * (1.0f - ty) + b1_sw * ty) / 255.0f));
        }
    }

    // Amostra o canal B de splatmap_1 (água) para abrir passagens sob pontes sem meio-fio transversal
    std::vector<float> w_water_raw(N, 0.0f);
    if (splat1 != NULL && sw1 >= 2 && sh1 >= 2)
    {
        for (int y = 0; y < H; ++y)
        {
            float v  = (H > 1) ? (static_cast<float>(y) / static_cast<float>(H - 1)) : 0.0f;
            float sy = v * static_cast<float>(sh1) - 0.5f;
            sy = std::max(0.0f, std::min(static_cast<float>(sh1 - 1), sy));
            int y0 = static_cast<int>(sy);
            int y1 = std::min(sh1 - 1, y0 + 1);
            float ty = sy - static_cast<float>(y0);

            for (int x = 0; x < W; ++x)
            {
                size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                if (valid_mask[idx] == 0)
                    continue;

                float u  = (W > 1) ? (static_cast<float>(x) / static_cast<float>(W - 1)) : 0.0f;
                float sx = u * static_cast<float>(sw1) - 0.5f;
                sx = std::max(0.0f, std::min(static_cast<float>(sw1 - 1), sx));
                int x0 = static_cast<int>(sx);
                int x1 = std::min(sw1 - 1, x0 + 1);
                float tx = sx - static_cast<float>(x0);

                const unsigned char* p00 = &splat1[(static_cast<size_t>(y0) * sw1 + x0) * 4];
                const unsigned char* p10 = &splat1[(static_cast<size_t>(y0) * sw1 + x1) * 4];
                const unsigned char* p01 = &splat1[(static_cast<size_t>(y1) * sw1 + x0) * 4];
                const unsigned char* p11 = &splat1[(static_cast<size_t>(y1) * sw1 + x1) * 4];

                float b0 = p00[2] * (1.0f - tx) + p10[2] * tx;
                float b1 = p01[2] * (1.0f - tx) + p11[2] * tx;
                w_water_raw[idx] = std::max(0.0f, std::min(1.0f, (b0 * (1.0f - ty) + b1 * ty) / 255.0f));
            }
        }
    }

    // 1. Suavização leve (1 passagem 3x3) sobre w_r_raw (somente asfalto escuro) ignorando valid_mask == 0
    static const float kMaskKernel[3][3] = {
        { 1.0f, 2.0f, 1.0f },
        { 2.0f, 8.0f, 2.0f },
        { 1.0f, 2.0f, 1.0f }
    };

    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
            if (valid_mask[idx] == 0)
            {
                w_asph_smooth[idx] = 0.0f;
                continue;
            }
            float num = 0.0f;
            float den = 0.0f;
            for (int dy = -1; dy <= 1; ++dy)
            {
                int ny = y + dy;
                if (ny < 0 || ny >= H) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = x + dx;
                    if (nx < 0 || nx >= W) continue;
                    size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(W) + static_cast<size_t>(nx);
                    if (valid_mask[nidx] == 0)
                        continue;
                    float kw = kMaskKernel[dy + 1][dx + 1];
                    num += kw * w_r_raw[nidx];
                    den += kw;
                }
            }
            w_asph_smooth[idx] = (den > 1e-5f) ? (num / den) : 0.0f;
        }
    }

    // 2. Limpeza morfológica 4-conexa em asfalto escuro: remove ilhas espúrias (< 6 px) e fecha micro-buracos (< 4 px)
    for (size_t i = 0; i < N; ++i)
        in_asph[i] = (w_asph_smooth[i] >= kAsphaltIso && valid_mask[i] > 0) ? 1 : 0;

    std::vector<unsigned char> visited(N, 0);
    std::vector<size_t> comp;
    std::queue<size_t> bfs;
    static const int kDX[4] = { 1, -1, 0, 0 };
    static const int kDY[4] = { 0, 0, 1, -1 };

    for (size_t i = 0; i < N; ++i)
    {
        if (!in_asph[i] || visited[i])
            continue;
        comp.clear();
        visited[i] = 1;
        bfs.push(i);
        while (!bfs.empty())
        {
            size_t cur = bfs.front();
            bfs.pop();
            comp.push_back(cur);
            int cx = static_cast<int>(cur % static_cast<size_t>(W));
            int cy = static_cast<int>(cur / static_cast<size_t>(W));
            for (int d = 0; d < 4; ++d)
            {
                int nx = cx + kDX[d];
                int ny = cy + kDY[d];
                if (nx < 0 || nx >= W || ny < 0 || ny >= H) continue;
                size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(W) + static_cast<size_t>(nx);
                if (in_asph[ni] && !visited[ni])
                {
                    visited[ni] = 1;
                    bfs.push(ni);
                }
            }
        }
        if (comp.size() < 6)
        {
            for (size_t ci : comp)
            {
                in_asph[ci] = 0;
                w_asph_smooth[ci] = 0.0f;
            }
        }
    }

    std::fill(visited.begin(), visited.end(), 0);
    for (size_t i = 0; i < N; ++i)
    {
        if (in_asph[i] || valid_mask[i] == 0 || visited[i])
            continue;
        comp.clear();
        bool all_eroded = true;
        visited[i] = 1;
        bfs.push(i);
        while (!bfs.empty())
        {
            size_t cur = bfs.front();
            bfs.pop();
            comp.push_back(cur);
            if (valid_eroded[cur] == 0)
                all_eroded = false;
            int cx = static_cast<int>(cur % static_cast<size_t>(W));
            int cy = static_cast<int>(cur / static_cast<size_t>(W));
            for (int d = 0; d < 4; ++d)
            {
                int nx = cx + kDX[d];
                int ny = cy + kDY[d];
                if (nx < 0 || nx >= W || ny < 0 || ny >= H)
                {
                    all_eroded = false;
                    continue;
                }
                size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(W) + static_cast<size_t>(nx);
                if (!in_asph[ni] && valid_mask[ni] > 0 && !visited[ni])
                {
                    visited[ni] = 1;
                    bfs.push(ni);
                }
            }
        }
        if (all_eroded && comp.size() < 4)
        {
            for (size_t ci : comp)
            {
                in_asph[ci] = 1;
                w_asph_smooth[ci] = 1.0f;
            }
        }
    }

    // 2b. Distância Chamfer até o asfalto secundário de concreto (`w_g_raw >= 0.25f`) para abrir acessos sem degrau
    std::vector<size_t> sec_wave;
    std::vector<size_t> sec_next;
    sec_wave.reserve(N / 32);
    for (size_t i = 0; i < N; ++i)
    {
        if (valid_mask[i] > 0 && (w_g_raw[i] >= 0.25f || w_water_raw[i] >= 0.25f))
        {
            dist_to_sec[i] = 0.0f;
            sec_wave.push_back(i);
        }
    }
    for (int ring = 0; ring < 6 && !sec_wave.empty(); ++ring)
    {
        sec_next.clear();
        for (size_t wi = 0; wi < sec_wave.size(); ++wi)
        {
            size_t cur = sec_wave[wi];
            int cx = static_cast<int>(cur % static_cast<size_t>(W));
            int cz = static_cast<int>(cur / static_cast<size_t>(W));
            for (int dz = -1; dz <= 1; ++dz)
            {
                int nz = cz + dz;
                if (nz < 0 || nz >= H) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (dx == 0 && dz == 0) continue;
                    int nx = cx + dx;
                    if (nx < 0 || nx >= W) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(W) + static_cast<size_t>(nx);
                    if (valid_mask[nidx] == 0)
                        continue;
                    float step = ((dx != 0 && dz != 0) ? 1.41421356f : 1.0f) * grid_spacing;
                    float nd   = dist_to_sec[cur] + step;
                    if (nd <= 5.0f && nd + 1e-5f < dist_to_sec[nidx])
                    {
                        dist_to_sec[nidx] = nd;
                        sec_next.push_back(nidx);
                    }
                }
            }
        }
        sec_wave.swap(sec_next);
    }

    for (size_t i = 0; i < N; ++i)
        recess_factor[i] = (dist_to_sec[i] >= 4.0f) ? 1.0f : Smoothstep(2.7f, 4.0f, dist_to_sec[i]);

    // 3. Difusão geodésica 3x3 (45 iterações) sobre todas as vias (asfalto escuro + secundário)
    std::vector<unsigned char> in_any_road(N, 0);
    for (size_t i = 0; i < N; ++i)
        in_any_road[i] = (in_asph[i] || (w_g_raw[i] >= kAsphaltIso && valid_mask[i] > 0)) ? 1 : 0;

    std::vector<unsigned char> in_geo(N, 0);
    std::vector<size_t> active_indices;
    active_indices.reserve(N / 8);

    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
            if (!in_any_road[idx])
                continue;

            bool has_L = (x > 0     && in_any_road[idx - 1]);
            bool has_R = (x < W - 1 && in_any_road[idx + 1]);
            float dx = 0.0f;
            if (has_L && has_R) dx = 0.5f * (h_orig[idx + 1] - h_orig[idx - 1]);
            else if (has_R)     dx = h_orig[idx + 1] - h_orig[idx];
            else if (has_L)     dx = h_orig[idx] - h_orig[idx - 1];

            bool has_U = (y > 0     && in_any_road[idx - W]);
            bool has_D = (y < H - 1 && in_any_road[idx + W]);
            float dy = 0.0f;
            if (has_U && has_D) dy = 0.5f * (h_orig[idx + W] - h_orig[idx - W]);
            else if (has_D)     dy = h_orig[idx + W] - h_orig[idx];
            else if (has_U)     dy = h_orig[idx] - h_orig[idx - W];

            if (std::hypot(dx, dy) <= 0.85f)
            {
                in_geo[idx] = 1;
                active_indices.push_back(idx);
            }
        }
    }

    std::vector<float> w_node(N, 0.0f);
    for (size_t idx : active_indices)
    {
        int x = static_cast<int>(idx % static_cast<size_t>(W));
        int y = static_cast<int>(idx / static_cast<size_t>(W));
        bool all_inner = true;
        for (int dy = -1; dy <= 1 && all_inner; ++dy)
        {
            int ny = std::max(0, std::min(H - 1, y + dy));
            for (int dx = -1; dx <= 1; ++dx)
            {
                int nx = std::max(0, std::min(W - 1, x + dx));
                if (!in_geo[static_cast<size_t>(ny) * static_cast<size_t>(W) + nx])
                {
                    all_inner = false;
                    break;
                }
            }
        }
        w_node[idx] = all_inner ? 1.0f : 0.10f;
    }

    std::vector<float> h_cur(h_orig);
    std::vector<float> h_next(h_orig);
    static const float kGeoKernel[3][3] = {
        { 0.7f, 1.0f, 0.7f },
        { 1.0f, 1.2f, 1.0f },
        { 0.7f, 1.0f, 0.7f }
    };

    for (int it = 0; it < 45; ++it)
    {
        for (size_t idx : active_indices)
        {
            int x = static_cast<int>(idx % static_cast<size_t>(W));
            int y = static_cast<int>(idx / static_cast<size_t>(W));
            double num = 0.0;
            double den = 0.0;
            for (int dy = -1; dy <= 1; ++dy)
            {
                int ny = std::max(0, std::min(H - 1, y + dy));
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = std::max(0, std::min(W - 1, x + dx));
                    size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(W) + nx;
                    double kw = static_cast<double>(kGeoKernel[dy + 1][dx + 1]) * static_cast<double>(w_node[nidx]);
                    num += kw * static_cast<double>(h_cur[nidx]);
                    den += kw;
                }
            }
            if (den > 1e-5)
                h_next[idx] = static_cast<float>(num / den);
        }
        h_cur.swap(h_next);
    }

    h_road = h_orig;
    for (size_t idx : active_indices)
        h_road[idx] = h_cur[idx];

    // 4. Extrapolação estritamente a partir de in_geo em 4 anéis (elimina picos LIDAR na borda)
    h_road_extrap = h_road;
    std::vector<unsigned char> has_road = in_geo;
    std::vector<unsigned char> next_has = has_road;
    std::vector<float> next_ext = h_road_extrap;

    for (int ring = 0; ring < 4; ++ring)
    {
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                if (has_road[idx] || valid_mask[idx] == 0)
                    continue;
                double sum = 0.0;
                int cnt = 0;
                for (int dy = -1; dy <= 1; ++dy)
                {
                    int ny = y + dy;
                    if (ny < 0 || ny >= H) continue;
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0) continue;
                        int nx = x + dx;
                        if (nx < 0 || nx >= W) continue;
                        size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(W) + static_cast<size_t>(nx);
                        if (has_road[nidx])
                        {
                            sum += static_cast<double>(h_road_extrap[nidx]);
                            cnt++;
                        }
                    }
                }
                if (cnt > 0)
                {
                    next_ext[idx] = static_cast<float>(sum / static_cast<double>(cnt));
                    next_has[idx] = 1;
                }
            }
        }
        h_road_extrap.swap(next_ext);
        has_road.swap(next_has);
    }

    for (size_t i = 0; i < N; ++i)
    {
        if (in_any_road[i] && !in_geo[i] && has_road[i])
            h_road[i] = h_road_extrap[i];
    }

    printf("Suavizacao geodesica e extrapolacao viaria aplicadas (%zu vertices de asfalto).\n", active_indices.size());
}

static void PrepareRoadsAndSmoothTerrain(
    const std::vector<float>&         h_orig,
    int                               W,
    int                               H,
    float                             grid_spacing,
    const char*                       splat0_filename,
    const std::vector<unsigned char>& valid_mask,
    const std::vector<unsigned char>& valid_eroded,
    std::vector<float>&               w_asph_smooth,
    std::vector<unsigned char>&       in_asph,
    std::vector<float>&               w_g_raw,
    std::vector<float>&               dist_to_sec,
    std::vector<float>&               recess_factor,
    std::vector<float>&               h_road,
    std::vector<float>&               h_road_extrap
)
{
    int sw = 0, sh = 0, sc = 0;
    stbi_set_flip_vertically_on_load(false);
    unsigned char* splat0 = stbi_load(splat0_filename, &sw, &sh, &sc, 4);

    int sw1 = 0, sh1 = 0, sc1 = 0;
    unsigned char* splat1 = NULL;
    if (splat0_filename != NULL)
    {
        std::string splat1_filename(splat0_filename);
        size_t pos_s0 = splat1_filename.rfind("splatmap_0.png");
        if (pos_s0 != std::string::npos)
        {
            splat1_filename.replace(pos_s0, 14, "splatmap_1.png");
            splat1 = stbi_load(splat1_filename.c_str(), &sw1, &sh1, &sc1, 4);
        }
    }

    PrepareRoadsAndSmoothTerrainFromMemory(
        h_orig, W, H, grid_spacing,
        splat0, sw, sh,
        splat1, sw1, sh1,
        valid_mask, valid_eroded,
        w_asph_smooth, in_asph, w_g_raw, dist_to_sec,
        recess_factor, h_road, h_road_extrap
    );

    if (splat0 != NULL) stbi_image_free(splat0);
    if (splat1 != NULL) stbi_image_free(splat1);
}

// ============================================================================
// Meio-Fio 3D Geométrico com Split Exato de Malha e Nivelamento do Entorno
// ============================================================================
struct EdgeCrossInfo
{
    GLuint    v_top_idx;
    GLuint    v_bot_idx;
    glm::vec2 pos_xz;
    float     h_curb;
    float     recess;
    int       gx0, gz0, gx1, gz1;
};

struct DirectedCurbEdge
{
    uint64_t  k0;
    uint64_t  k1;
    glm::vec2 p0;
    glm::vec2 p1;
};

struct CurbChain
{
    std::vector<uint64_t>  keys;
    std::vector<glm::vec2> pts;
    std::vector<float>     y_curb;
    bool                   closed;
};

static uint64_t MakeGridEdgeKey(int x0, int z0, int x1, int z1)
{
    if (x0 > x1 || z0 > z1)
    {
        std::swap(x0, x1);
        std::swap(z0, z1);
    }
    uint64_t is_vert = (z0 != z1) ? 1ULL : 0ULL;
    return (is_vert << 62) |
           (static_cast<uint64_t>(static_cast<uint32_t>(z0)) << 31) |
           static_cast<uint64_t>(static_cast<uint32_t>(x0));
}

static void EmitUpwardTriangle(
    std::vector<GLuint>&              indices,
    const std::vector<TerrainVertex>& vertices,
    GLuint                            a,
    GLuint                            b,
    GLuint                            c
)
{
    const glm::vec3& pa = vertices[a].position;
    const glm::vec3& pb = vertices[b].position;
    const glm::vec3& pc = vertices[c].position;
    glm::vec3 e1 = pb - pa;
    glm::vec3 e2 = pc - pa;
    float cross_y = e1.z * e2.x - e1.x * e2.z;
    if (cross_y >= 0.0f)
    {
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
    }
    else
    {
        indices.push_back(a);
        indices.push_back(c);
        indices.push_back(b);
    }
}

static void AddCurbQuadSmooth(
    std::vector<TerrainVertex>& verts,
    std::vector<GLuint>&        indices,
    glm::vec3&                  bbox_min,
    glm::vec3&                  bbox_max,
    const glm::vec3&            p0, const glm::vec3& n0, const glm::vec2& uv0,
    const glm::vec3&            p1, const glm::vec3& n1, const glm::vec2& uv1,
    const glm::vec3&            p2, const glm::vec3& n2, const glm::vec2& uv2,
    const glm::vec3&            p3, const glm::vec3& n3, const glm::vec2& uv3
)
{
    auto expand_bb = [&](const glm::vec3& p) {
        bbox_min.x = std::min(bbox_min.x, p.x);
        bbox_min.y = std::min(bbox_min.y, p.y);
        bbox_min.z = std::min(bbox_min.z, p.z);
        bbox_max.x = std::max(bbox_max.x, p.x);
        bbox_max.y = std::max(bbox_max.y, p.y);
        bbox_max.z = std::max(bbox_max.z, p.z);
    };

    GLuint base = static_cast<GLuint>(verts.size());
    verts.push_back({ p0, n0, uv0, 0.0f });
    verts.push_back({ p1, n1, uv1, 0.0f });
    verts.push_back({ p2, n2, uv2, 0.0f });
    verts.push_back({ p3, n3, uv3, 0.0f });
    expand_bb(p0); expand_bb(p1); expand_bb(p2); expand_bb(p3);

    glm::vec3 avg_n = n0 + n1 + n2 + n3;
    glm::vec3 e1 = p1 - p0;
    glm::vec3 e2 = p2 - p0;
    glm::vec3 cross_n(
        e1.y * e2.z - e1.z * e2.y,
        e1.z * e2.x - e1.x * e2.z,
        e1.x * e2.y - e1.y * e2.x
    );
    float d = cross_n.x * avg_n.x + cross_n.y * avg_n.y + cross_n.z * avg_n.z;
    if (d >= 0.0f)
    {
        indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
    }
    else
    {
        indices.push_back(base + 0); indices.push_back(base + 3); indices.push_back(base + 2);
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 1);
    }
}

struct PreparedCurbMesh
{
    std::vector<TerrainVertex> curb_verts;
    std::vector<GLuint>        curb_indices;
    std::vector<CurbSegment>   curb_segments;
    glm::vec3                  bbox_min = glm::vec3(0.0f);
    glm::vec3                  bbox_max = glm::vec3(0.0f);
    size_t                     chain_count = 0;
    bool                       valid = false;
};

static PreparedCurbMesh PrepareRoadCurbsMeshCPU(
    const std::vector<CurbChain>& chains,
    const std::vector<float>&     h_road_extrap,
    const std::vector<float>&     recess_factor,
    int                           width,
    int                           height,
    float                         grid_spacing
)
{
    PreparedCurbMesh result;
    if (chains.empty())
        return result;

    std::vector<TerrainVertex>& curb_verts = result.curb_verts;
    std::vector<GLuint>&        curb_indices = result.curb_indices;
    glm::vec3 bbox_min(std::numeric_limits<float>::max());
    glm::vec3 bbox_max(std::numeric_limits<float>::lowest());

    for (size_t ci = 0; ci < chains.size(); ++ci)
    {
        const std::vector<glm::vec2>& pts    = chains[ci].pts;
        const std::vector<float>&     y_curb = chains[ci].y_curb;
        bool   closed   = chains[ci].closed;
        size_t M        = pts.size();
        size_t num_segs = M - 1;
        size_t num_u    = closed ? num_segs : M;
        if (num_segs < 1)
            continue;

        std::vector<float> arc_s(M, 0.0f);
        std::vector<glm::vec2> seg_nout(num_segs);
        for (size_t i = 0; i < num_segs; ++i)
        {
            glm::vec2 d = pts[i + 1] - pts[i];
            float len = std::hypot(d.x, d.y);
            arc_s[i + 1] = arc_s[i] + len;
            glm::vec2 t = (len > 1e-6f) ? (d / len) : glm::vec2(1.0f, 0.0f);
            seg_nout[i] = glm::vec2(-t.y, t.x);
        }

        // Borda externa p_out = pts (borda exata do asfalto), borda interna p_in = 16 cm para dentro do asfalto
        std::vector<glm::vec2> p_out(M), p_in(M);
        std::vector<glm::vec3> v_ntop(M), v_nin(M), v_nout(M);

        auto outward_of = [](const glm::vec2& a, const glm::vec2& b) -> glm::vec2 {
            glm::vec2 d = b - a;
            float len = std::hypot(d.x, d.y);
            if (len < 1e-6f) return glm::vec2(0.0f, 0.0f);
            return glm::vec2(-d.y / len, d.x / len);
        };

        for (size_t i = 0; i < num_u; ++i)
        {
            size_t bi_idx = i;
            size_t fi_idx = i;
            bool has_back = false;
            bool has_fwd  = false;

            if (closed)
            {
                for (size_t step = 1; step <= num_u / 2; ++step)
                {
                    size_t bi = (i + num_u - step) % num_u;
                    if (std::hypot(pts[i].x - pts[bi].x, pts[i].y - pts[bi].y) >= 0.45f || step == num_u / 2)
                    {
                        bi_idx = bi;
                        has_back = true;
                        break;
                    }
                }
                for (size_t step = 1; step <= num_u / 2; ++step)
                {
                    size_t fi = (i + step) % num_u;
                    if (std::hypot(pts[fi].x - pts[i].x, pts[fi].y - pts[i].y) >= 0.45f || step == num_u / 2)
                    {
                        fi_idx = fi;
                        has_fwd = true;
                        break;
                    }
                }
            }
            else
            {
                if (i > 0)
                {
                    for (size_t step = 1; step <= i; ++step)
                    {
                        size_t bi = i - step;
                        if (std::hypot(pts[i].x - pts[bi].x, pts[i].y - pts[bi].y) >= 0.45f || bi == 0)
                        {
                            bi_idx = bi;
                            has_back = true;
                            break;
                        }
                    }
                }
                if (i + 1 < M)
                {
                    for (size_t step = 1; i + step < M; ++step)
                    {
                        size_t fi = i + step;
                        if (std::hypot(pts[fi].x - pts[i].x, pts[fi].y - pts[i].y) >= 0.45f || fi == M - 1)
                        {
                            fi_idx = fi;
                            has_fwd = true;
                            break;
                        }
                    }
                }
            }

            glm::vec2 p_back = pts[bi_idx];
            glm::vec2 p_fwd  = pts[fi_idx];
            float y_back     = y_curb[bi_idx];
            float y_fwd      = y_curb[fi_idx];

            glm::vec2 n_prev = has_back ? outward_of(p_back, pts[i]) : glm::vec2(0.0f, 0.0f);
            glm::vec2 n_next = has_fwd  ? outward_of(pts[i], p_fwd)  : glm::vec2(0.0f, 0.0f);
            if (!has_back) { n_prev = n_next; p_back = pts[i]; y_back = y_curb[i]; }
            if (!has_fwd)  { n_next = n_prev; p_fwd  = pts[i]; y_fwd  = y_curb[i]; }

            glm::vec2 n_sum = n_prev + n_next;
            float slen = std::hypot(n_sum.x, n_sum.y);
            glm::vec2 mdir = (slen > 1e-4f) ? (n_sum / slen) : seg_nout[std::min(i, num_segs - 1)];
            float cos_m = mdir.x * n_next.x + mdir.y * n_next.y;
            float mscale = 1.0f / std::max(0.60f, cos_m);
            mscale = std::min(1.50f, mscale);

            p_out[i] = pts[i];
            p_in[i]  = pts[i] - mdir * (kCurbWidth * mscale);

            v_nin[i]  = glm::vec3(-mdir.x, 0.0f, -mdir.y);
            v_nout[i] = glm::vec3( mdir.x, 0.0f,  mdir.y);

            glm::vec3 m3(mdir.x, 0.0f, mdir.y);
            glm::vec3 t3(p_fwd.x - p_back.x, y_fwd - y_back, p_fwd.y - p_back.y);
            glm::vec4 n4(
                m3.y * t3.z - m3.z * t3.y,
                m3.z * t3.x - m3.x * t3.z,
                m3.x * t3.y - m3.y * t3.x,
                0.0f
            );
            float tlen = norm(n4);
            glm::vec3 nt = (tlen > 1e-6f)
                         ? glm::vec3(n4.x / tlen, n4.y / tlen, n4.z / tlen)
                         : glm::vec3(0.0f, 1.0f, 0.0f);
            if (nt.y < 0.0f) nt = -nt;
            v_ntop[i] = nt;
        }
        if (closed)
        {
            p_out[M - 1]  = p_out[0];
            p_in[M - 1]   = p_in[0];
            v_ntop[M - 1] = v_ntop[0];
            v_nin[M - 1]  = v_nin[0];
            v_nout[M - 1] = v_nout[0];
        }

        std::vector<float> y_in_bot(M), y_out_bot(M);
        for (size_t i = 0; i < M; ++i)
        {
            float rf_i      = SampleHeightGridBilinear(recess_factor, width, height, grid_spacing, p_in[i].x, p_in[i].y);
            float h_asph_in = SampleHeightGridBilinear(h_road_extrap, width, height, grid_spacing, p_in[i].x, p_in[i].y) - kCurbHeight * rf_i;
            y_in_bot[i]  = std::min(y_curb[i] - kCurbHeight * rf_i, h_asph_in) - 0.04f;
            y_out_bot[i] = y_curb[i] - 0.18f;
        }

        for (size_t i = 0; i < num_segs; ++i)
        {
            glm::vec2 d_out = pts[i + 1] - pts[i];
            glm::vec2 d_in  = p_in[i + 1] - p_in[i];
            glm::vec2 i0_xz = p_in[i];
            glm::vec2 i1_xz = p_in[i + 1];
            glm::vec3 nt0 = v_ntop[i], nt1 = v_ntop[i + 1];
            glm::vec3 ni0 = v_nin[i],  ni1 = v_nin[i + 1];

            // Guarda anti-dobra para curvas internas muito fechadas
            if (d_in.x * d_out.x + d_in.y * d_out.y <= 1e-5f)
            {
                i0_xz = pts[i]     - seg_nout[i] * kCurbWidth;
                i1_xz = pts[i + 1] - seg_nout[i] * kCurbWidth;
                ni0 = ni1 = glm::vec3(-seg_nout[i].x, 0.0f, -seg_nout[i].y);
                glm::vec3 dw(p_out[i].x - i0_xz.x, 0.0f, p_out[i].y - i0_xz.y);
                glm::vec3 da(i1_xz.x - i0_xz.x, y_curb[i + 1] - y_curb[i], i1_xz.y - i0_xz.y);
                glm::vec4 n4(
                    dw.y * da.z - dw.z * da.y,
                    dw.z * da.x - dw.x * da.z,
                    dw.x * da.y - dw.y * da.x,
                    0.0f
                );
                float nl = norm(n4);
                glm::vec3 nseg = (nl > 1e-6f) ? glm::vec3(n4.x / nl, n4.y / nl, n4.z / nl) : glm::vec3(0.0f, 1.0f, 0.0f);
                if (nseg.y < 0.0f) nseg = -nseg;
                nt0 = nt1 = nseg;
            }

            // Segmento 2D da parede interna (voltada para o asfalto)
            glm::vec2 seg_d = i1_xz - i0_xz;
            float seg_len = std::hypot(seg_d.x, seg_d.y);
            if (seg_len > 1e-4f) // garante que o vetor não é 0 ou quase 0
            {
                // Normal perpendicular ao segmento, orientada para o mesmo lado de (ni0 + ni1) (para dentro da pista)
                glm::vec2 n_cand(-seg_d.y / seg_len, seg_d.x / seg_len);
                glm::vec2 n_ref(ni0.x + ni1.x, ni0.z + ni1.z);
                if (n_cand.x * n_ref.x + n_cand.y * n_ref.y < 0.0f)
                    n_cand = -n_cand;

                CurbSegment seg;
                seg.p0     = glm::vec4(i0_xz.x, 0.0f, i0_xz.y, 1.0f); 
                seg.p1     = glm::vec4(i1_xz.x, 0.0f, i1_xz.y, 1.0f);
                seg.normal = glm::vec4(n_cand.x, 0.0f, n_cand.y, 0.0f);
                seg.bbox.min_x = std::min(i0_xz.x, i1_xz.x);
                seg.bbox.max_x = std::max(i0_xz.x, i1_xz.x);
                seg.bbox.min_z = std::min(i0_xz.y, i1_xz.y);
                seg.bbox.max_z = std::max(i0_xz.y, i1_xz.y);
                result.curb_segments.push_back(seg);
            }

            glm::vec3 i_top0(i0_xz.x,      y_curb[i],     i0_xz.y);
            glm::vec3 i_top1(i1_xz.x,      y_curb[i + 1], i1_xz.y);
            glm::vec3 o_top0(p_out[i].x,   y_curb[i],     p_out[i].y);
            glm::vec3 o_top1(p_out[i+1].x, y_curb[i + 1], p_out[i+1].y);

            glm::vec3 i_bot0(i0_xz.x,      y_in_bot[i],     i0_xz.y);
            glm::vec3 i_bot1(i1_xz.x,      y_in_bot[i + 1], i1_xz.y);
            glm::vec3 o_bot0(p_out[i].x,   y_out_bot[i],    p_out[i].y);
            glm::vec3 o_bot1(p_out[i+1].x, y_out_bot[i + 1],p_out[i+1].y);

            float s0 = arc_s[i];
            float s1 = arc_s[i + 1];

            // 1. Face Superior lisa e nivelada (y_in_top == y_out_top == y_curb)
            AddCurbQuadSmooth(curb_verts, curb_indices, bbox_min, bbox_max,
                              i_top0, nt0, glm::vec2(s0, 0.45f),
                              i_top1, nt1, glm::vec2(s1, 0.45f),
                              o_top1, nt1, glm::vec2(s1, 0.00f),
                              o_top0, nt0, glm::vec2(s0, 0.00f));

            // 2. Parede Lateral Interna vertical (10 cm acima do asfalto rebaixado, ancorada abaixo)
            AddCurbQuadSmooth(curb_verts, curb_indices, bbox_min, bbox_max,
                              i_top0, ni0, glm::vec2(s0, 0.50f),
                              i_bot0, ni0, glm::vec2(s0, 1.20f),
                              i_bot1, ni1, glm::vec2(s1, 1.20f),
                              i_top1, ni1, glm::vec2(s1, 0.50f));

            // 3. Face Externa de ancoragem no terreno
            AddCurbQuadSmooth(curb_verts, curb_indices, bbox_min, bbox_max,
                              o_top0, v_nout[i],   glm::vec2(s0, 0.50f),
                              o_top1, v_nout[i+1], glm::vec2(s1, 0.50f),
                              o_bot1, v_nout[i+1], glm::vec2(s1, 1.00f),
                              o_bot0, v_nout[i],   glm::vec2(s0, 1.00f));
        }

        // Tampas nas extremidades abertas (bordas do recorte do mapa)
        if (!closed)
        {
            glm::vec2 t0 = pts[1] - pts[0];
            float l0 = std::hypot(t0.x, t0.y);
            if (l0 > 1e-5f)
            {
                glm::vec3 n_cap0(-t0.x / l0, 0.0f, -t0.y / l0);
                AddCurbQuadSmooth(curb_verts, curb_indices, bbox_min, bbox_max,
                                  glm::vec3(p_in[0].x,  y_curb[0],    p_in[0].y),  n_cap0, glm::vec2(0.0f, 0.50f),
                                  glm::vec3(p_out[0].x, y_curb[0],    p_out[0].y), n_cap0, glm::vec2(0.2f, 0.50f),
                                  glm::vec3(p_out[0].x, y_out_bot[0], p_out[0].y), n_cap0, glm::vec2(0.2f, 1.00f),
                                  glm::vec3(p_in[0].x,  y_in_bot[0],  p_in[0].y),  n_cap0, glm::vec2(0.0f, 1.00f));
            }
            size_t e = M - 1;
            glm::vec2 te = pts[e] - pts[e - 1];
            float le = std::hypot(te.x, te.y);
            if (le > 1e-5f)
            {
                glm::vec3 n_cape(te.x / le, 0.0f, te.y / le);
                AddCurbQuadSmooth(curb_verts, curb_indices, bbox_min, bbox_max,
                                  glm::vec3(p_in[e].x,  y_curb[e],    p_in[e].y),  n_cape, glm::vec2(0.0f, 0.50f),
                                  glm::vec3(p_in[e].x,  y_in_bot[e],  p_in[e].y),  n_cape, glm::vec2(0.0f, 1.00f),
                                  glm::vec3(p_out[e].x, y_out_bot[e], p_out[e].y), n_cape, glm::vec2(0.2f, 1.00f),
                                  glm::vec3(p_out[e].x, y_curb[e],    p_out[e].y), n_cape, glm::vec2(0.2f, 0.50f));
            }
        }
    }

    if (curb_indices.empty())
        return result;

    result.bbox_min    = bbox_min;
    result.bbox_max    = bbox_max;
    result.chain_count = chains.size();
    result.valid       = true;
    return result;
}

static void UploadRoadCurbsMeshGPU(const PreparedCurbMesh& mesh)
{
    if (g_RoadCurbsVAO != 0) { glDeleteVertexArrays(1, &g_RoadCurbsVAO); g_RoadCurbsVAO = 0; }
    if (g_RoadCurbsVBO != 0) { glDeleteBuffers(1, &g_RoadCurbsVBO); g_RoadCurbsVBO = 0; }
    if (g_RoadCurbsEBO != 0) { glDeleteBuffers(1, &g_RoadCurbsEBO); g_RoadCurbsEBO = 0; }

    if (!mesh.valid || mesh.curb_indices.empty())
    {
        g_VirtualScene.erase("road_curb");
        return;
    }

    GLuint vao = 0, vbo = 0, ebo = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);

    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, mesh.curb_verts.size() * sizeof(TerrainVertex), mesh.curb_verts.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, zone));
    glEnableVertexAttribArray(3);

    glGenBuffers(1, &ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.curb_indices.size() * sizeof(GLuint), mesh.curb_indices.data(), GL_STATIC_DRAW);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    SceneObject curb_obj;
    curb_obj.name                   = "road_curb";
    curb_obj.first_index            = 0;
    curb_obj.num_indices            = mesh.curb_indices.size();
    curb_obj.rendering_mode         = GL_TRIANGLES;
    curb_obj.vertex_array_object_id = vao;
    curb_obj.bbox_min               = mesh.bbox_min;
    curb_obj.bbox_max               = mesh.bbox_max;
    g_VirtualScene["road_curb"]     = curb_obj;
    g_RoadCurbsVAO = vao;
    g_RoadCurbsVBO = vbo;
    g_RoadCurbsEBO = ebo;

    printf("Malha 3D do meio-fio construida: %zu linhas, %zu triangulos (sobre a borda do asfalto, topo liso).\n",
           mesh.chain_count, mesh.curb_indices.size() / 3);
}

void DrawRoadCurbs()
{
    if (g_VirtualScene.find("road_curb") == g_VirtualScene.end())
        return;

    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-0.5f, -1.0f);

    glm::mat4 model = Matrix_Identity();
    glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(model));
    glUniform1i(g_object_id_uniform, CURB);
    DrawVirtualObject("road_curb");

    glDisable(GL_POLYGON_OFFSET_FILL);
}

static void EnsureTreelineTextureLoaded()
{
    if (g_TreelineTexID != 0)
        return;

    stbi_set_flip_vertically_on_load(true);
    int w = 0, h = 0, ch = 0;
    unsigned char* data = stbi_load("../../data/terrain/treeline_strip.png", &w, &h, &ch, 4);
    if (!data)
    {
        printf("Aviso: treeline_strip.png nao encontrado.\n");
        return;
    }

    glGenTextures(1, &g_TreelineTexID);
    glActiveTexture(GL_TEXTURE0 + kTreelineTextureUnit);
    glBindSampler(kTreelineTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D, g_TreelineTexID);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    stbi_image_free(data);
    printf("Treeline texture loaded (%dx%d RGBA) on unit %u.\n", w, h, kTreelineTextureUnit);
}

std::vector<TreelineRibbon>& GetTreelines()
{
    return g_Treelines;
}

void RebuildTreelinesGPU()
{
    std::vector<TerrainVertex> verts;
    std::vector<GLuint>        indices;

    const float kTileMeters = 45.0f;
    const float kStepMeters = 8.0f;

    for (size_t r = 0; r < g_Treelines.size(); ++r)
    {
        const TreelineRibbon& rib = g_Treelines[r];
        if (rib.points.size() < 2)
            continue;

        float acc_u = 0.0f;
        std::vector<glm::vec2> sub_pts;
        sub_pts.push_back(rib.points[0]);
        for (size_t i = 1; i < rib.points.size(); ++i)
        {
            glm::vec2 a = rib.points[i - 1];
            glm::vec2 b = rib.points[i];
            float seg_len = glm::length(b - a);
            int n_sub = std::max(1, static_cast<int>(std::ceil(seg_len / kStepMeters)));
            for (int k = 1; k <= n_sub; ++k)
            {
                float t = static_cast<float>(k) / static_cast<float>(n_sub);
                sub_pts.push_back(a + (b - a) * t);
            }
        }

        const GLuint base_v = static_cast<GLuint>(verts.size());
        for (size_t i = 0; i < sub_pts.size(); ++i)
        {
            if (i > 0)
                acc_u += glm::length(sub_pts[i] - sub_pts[i - 1]) / kTileMeters;

            glm::vec2 tang(1.0f, 0.0f);
            if (i + 1 < sub_pts.size() && i > 0)
                tang = sub_pts[i + 1] - sub_pts[i - 1];
            else if (i + 1 < sub_pts.size())
                tang = sub_pts[i + 1] - sub_pts[i];
            else if (i > 0)
                tang = sub_pts[i] - sub_pts[i - 1];

            float tlen = glm::length(tang);
            if (tlen > 1e-4f)
                tang /= tlen;
            glm::vec3 nrm(-tang.y, 0.25f, tang.x);
            nrm = glm::normalize(nrm);

            float wx = sub_pts[i].x;
            float wz = sub_pts[i].y;
            float wy = GetTerrainHeight(wx, wz);

            TerrainVertex v_bot;
            v_bot.position = glm::vec3(wx, wy, wz);
            v_bot.normal   = nrm;
            v_bot.uv       = glm::vec2(acc_u, 0.0f);

            TerrainVertex v_top;
            v_top.position = glm::vec3(wx, wy + rib.height, wz);
            v_top.normal   = nrm;
            v_top.uv       = glm::vec2(acc_u, 1.0f);

            verts.push_back(v_bot);
            verts.push_back(v_top);

            if (i > 0)
            {
                GLuint i0 = base_v + static_cast<GLuint>((i - 1) * 2);
                GLuint i1 = i0 + 1;
                GLuint i2 = i0 + 2;
                GLuint i3 = i0 + 3;
                indices.push_back(i0);
                indices.push_back(i2);
                indices.push_back(i1);
                indices.push_back(i1);
                indices.push_back(i2);
                indices.push_back(i3);
            }
        }
    }

    g_TreelineIndexCount = static_cast<GLsizei>(indices.size());
    if (g_TreelineIndexCount == 0)
        return;

    if (g_TreelineVAO == 0)
    {
        glGenVertexArrays(1, &g_TreelineVAO);
        glGenBuffers(1, &g_TreelineVBO);
        glGenBuffers(1, &g_TreelineEBO);
    }

    glBindVertexArray(g_TreelineVAO);
    glBindBuffer(GL_ARRAY_BUFFER, g_TreelineVBO);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(TerrainVertex), verts.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_TreelineEBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), reinterpret_cast<const void*>(offsetof(TerrainVertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), reinterpret_cast<const void*>(offsetof(TerrainVertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), reinterpret_cast<const void*>(offsetof(TerrainVertex, uv)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void LoadTreelines(const char* filepath)
{
    EnsureTreelineTextureLoaded();
    g_Treelines.clear();

    std::ifstream file(filepath);
    if (file.is_open())
    {
        std::string line;
        TreelineRibbon current;
        bool in_ribbon = false;
        while (std::getline(file, line))
        {
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream iss(line);
            std::string tok;
            if (!(iss >> tok))
                continue;
            if (tok == "TREELINE")
            {
                if (in_ribbon && current.points.size() >= 2)
                    g_Treelines.push_back(current);
                current = TreelineRibbon();
                if (!(iss >> current.height))
                    current.height = 22.0f;
                in_ribbon = true;
            }
            else if (in_ribbon)
            {
                float wx = static_cast<float>(std::atof(tok.c_str()));
                float wz = 0.0f;
                if (iss >> wz)
                    current.points.push_back(glm::vec2(wx, wz));
            }
        }
        if (in_ribbon && current.points.size() >= 2)
            g_Treelines.push_back(current);
    }

    RebuildTreelinesGPU();
    printf("Treelines carregadas: %zu faixas (%d indices).\n", g_Treelines.size(), g_TreelineIndexCount);
}

bool SaveTreelines(const char* filepath)
{
    std::ofstream file(filepath);
    if (!file.is_open())
        return false;

    file << "# Treelines (paredes de mata fechada)\n";
    file << "# Formato:\n";
    file << "#   TREELINE <height_m>\n";
    file << "#     <world_x> <world_z>\n";
    for (size_t r = 0; r < g_Treelines.size(); ++r)
    {
        const TreelineRibbon& rib = g_Treelines[r];
        if (rib.points.size() < 2)
            continue;
        file << "TREELINE " << rib.height << "\n";
        for (size_t i = 0; i < rib.points.size(); ++i)
            file << "  " << rib.points[i].x << " " << rib.points[i].y << "\n";
    }
    return true;
}

void DrawTreelines()
{
    if (g_TreelineVAO == 0 || g_TreelineIndexCount <= 0 || g_TreelineTexID == 0)
        return;

    glActiveTexture(GL_TEXTURE0 + kTreelineTextureUnit);
    glBindSampler(kTreelineTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D, g_TreelineTexID);
    glActiveTexture(GL_TEXTURE0);

    glm::mat4 model = Matrix_Identity();
    glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(model));
    glUniform1i(g_object_id_uniform, 21); // TREELINE

    glDisable(GL_CULL_FACE);
    glBindVertexArray(g_TreelineVAO);
    glDrawElements(GL_TRIANGLES, g_TreelineIndexCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glEnable(GL_CULL_FACE);
}

// ----------------------------------------------------------------------------
// BuildHeightmapAndAddToVirtualScene()
// Carrega o mapa topográfico do Campus do Vale (SIRGAS 2000 / UTM 22S - EPSG:31982)
// em PNG 16-bit via stbi_load_16():
//   - Escala horizontal 1:1 (1 pixel = grid_spacing = 1.0 metro), centralizado na origem;
//   - Calibração altimétrica: y = min_altitude + (pixel_uint16 / 65535.0f) * delta_h;
//   - Suaviza asfalto + meio-fio liso sobre a borda e nivela entorno plano;
//   - Split exato nos quads de borda do asfalto (rebaixado -10 cm).
// ----------------------------------------------------------------------------
struct TerrainChunk
{
    int       cx0, cz0, cx1, cz1;
    glm::vec3 bbox_min;
    glm::vec3 bbox_max;
    size_t    first_index[3];
    GLsizei   num_indices[3];
};

static std::vector<TerrainChunk> g_TerrainChunks;

struct PreparedHeightmapData
{
    std::string                object_name;
    std::vector<TerrainVertex> vertices;
    std::vector<GLuint>        indices;
    std::vector<TerrainChunk>  chunks;
    std::vector<GLuint>        chunk_indices;
    glm::vec3                  bbox_min = glm::vec3(0.0f);
    glm::vec3                  bbox_max = glm::vec3(0.0f);
    PreparedCurbMesh           curbs;
    bool                       valid = false;
};

static void EmitTerrainLodIndices(
    std::vector<GLuint>&              out_indices,
    const std::vector<TerrainVertex>& vertices,
    const std::vector<unsigned char>& valid_mask,
    int                               width,
    int                               cx0,
    int                               cz0,
    int                               cx1,
    int                               cz1,
    int                               step
)
{
    const int fine = step / 2;
    auto vid = [width](int x, int z) -> GLuint {
        return static_cast<GLuint>(static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x));
    };

    for (int z = cz0; z < cz1; z += step)
    {
        const int z_next = std::min(z + step, cz1);
        for (int x = cx0; x < cx1; x += step)
        {
            const int x_next = std::min(x + step, cx1);

            const GLuint v00 = vid(x, z);
            const GLuint v10 = vid(x_next, z);
            const GLuint v01 = vid(x, z_next);
            const GLuint v11 = vid(x_next, z_next);

            if (valid_mask[v00] == 0 && valid_mask[v10] == 0 &&
                valid_mask[v01] == 0 && valid_mask[v11] == 0)
            {
                continue;
            }

            const bool on_border = (x == cx0 || x_next == cx1 || z == cz0 || z_next == cz1);
            if (on_border && (x_next - x == step) && (z_next - z == step) && fine >= 1)
            {
                const GLuint v_center = vid(x + fine, z + fine);
                GLuint ring[8];
                int    ring_n = 0;

                ring[ring_n++] = v00;
                if (x == cx0)
                    ring[ring_n++] = vid(x, z + fine);
                ring[ring_n++] = v01;
                if (z_next == cz1)
                    ring[ring_n++] = vid(x + fine, z_next);
                ring[ring_n++] = v11;
                if (x_next == cx1)
                    ring[ring_n++] = vid(x_next, z + fine);
                ring[ring_n++] = v10;
                if (z == cz0)
                    ring[ring_n++] = vid(x + fine, z);

                for (int k = 0; k < ring_n; ++k)
                    EmitUpwardTriangle(out_indices, vertices, v_center, ring[k], ring[(k + 1) % ring_n]);
            }
            else
            {
                EmitUpwardTriangle(out_indices, vertices, v00, v01, v10);
                EmitUpwardTriangle(out_indices, vertices, v10, v01, v11);
            }
        }
    }
}

static void BuildTerrainChunksCPU(
    PreparedHeightmapData&            data,
    const std::vector<unsigned char>& valid_mask,
    int                               width,
    int                               height,
    float                             grid_spacing
)
{
    data.chunks.clear();
    data.chunk_indices.clear();
    if (width < 2 || height < 2 || data.indices.empty())
        return;

    const int kChunkCells = 64;
    const int chunksX = (width  - 1 + kChunkCells - 1) / kChunkCells;
    const int chunksZ = (height - 1 + kChunkCells - 1) / kChunkCells;
    const int numChunks = chunksX * chunksZ;

    std::vector<std::vector<GLuint>> lod0_per_chunk(static_cast<size_t>(numChunks));
    const float big = std::numeric_limits<float>::max();
    std::vector<glm::vec3> bmin(static_cast<size_t>(numChunks), glm::vec3( big));
    std::vector<glm::vec3> bmax(static_cast<size_t>(numChunks), glm::vec3(-big));

    const float half_w = 0.5f * static_cast<float>(width - 1)  * grid_spacing;
    const float half_h = 0.5f * static_cast<float>(height - 1) * grid_spacing;
    const float inv_sp = 1.0f / grid_spacing;

    const size_t num_tris = data.indices.size() / 3;
    for (size_t t = 0; t < num_tris; ++t)
    {
        const GLuint i0 = data.indices[t * 3 + 0];
        const GLuint i1 = data.indices[t * 3 + 1];
        const GLuint i2 = data.indices[t * 3 + 2];

        const glm::vec3& p0 = data.vertices[i0].position;
        const glm::vec3& p1 = data.vertices[i1].position;
        const glm::vec3& p2 = data.vertices[i2].position;

        const float cx_pos = (p0.x + p1.x + p2.x) * (1.0f / 3.0f);
        const float cz_pos = (p0.z + p1.z + p2.z) * (1.0f / 3.0f);

        const int gx = static_cast<int>((cx_pos + half_w) * inv_sp);
        const int gz = static_cast<int>((cz_pos + half_h) * inv_sp);
        const int cx = std::max(0, std::min(chunksX - 1, gx / kChunkCells));
        const int cz = std::max(0, std::min(chunksZ - 1, gz / kChunkCells));
        const size_t c = static_cast<size_t>(cz) * static_cast<size_t>(chunksX) + static_cast<size_t>(cx);

        lod0_per_chunk[c].push_back(i0);
        lod0_per_chunk[c].push_back(i1);
        lod0_per_chunk[c].push_back(i2);

        bmin[c] = glm::min(bmin[c], glm::min(p0, glm::min(p1, p2)));
        bmax[c] = glm::max(bmax[c], glm::max(p0, glm::max(p1, p2)));
    }

    data.chunks.reserve(static_cast<size_t>(numChunks));
    data.chunk_indices.reserve(data.indices.size() + data.indices.size() / 3);

    size_t total_lod0 = 0, total_lod1 = 0, total_lod2 = 0;
    for (int cz = 0; cz < chunksZ; ++cz)
    {
        const int z0 = cz * kChunkCells;
        const int z1 = std::min(height - 1, z0 + kChunkCells);
        for (int cx = 0; cx < chunksX; ++cx)
        {
            const size_t c = static_cast<size_t>(cz) * static_cast<size_t>(chunksX) + static_cast<size_t>(cx);
            if (lod0_per_chunk[c].empty())
                continue;

            const int x0 = cx * kChunkCells;
            const int x1 = std::min(width - 1, x0 + kChunkCells);

            TerrainChunk chunk;
            chunk.cx0      = x0;
            chunk.cz0      = z0;
            chunk.cx1      = x1;
            chunk.cz1      = z1;
            chunk.bbox_min = bmin[c] - glm::vec3(0.0f, 0.5f, 0.0f);
            chunk.bbox_max = bmax[c] + glm::vec3(0.0f, 0.5f, 0.0f);

            // LOD 0 (1 m, com Marching Squares completo)
            chunk.first_index[0] = data.chunk_indices.size();
            chunk.num_indices[0] = static_cast<GLsizei>(lod0_per_chunk[c].size());
            data.chunk_indices.insert(data.chunk_indices.end(), lod0_per_chunk[c].begin(), lod0_per_chunk[c].end());
            total_lod0 += static_cast<size_t>(chunk.num_indices[0]);

            // LOD 1 (2 m com costura de borda 1 m)
            chunk.first_index[1] = data.chunk_indices.size();
            EmitTerrainLodIndices(data.chunk_indices, data.vertices, valid_mask, width, x0, z0, x1, z1, 2);
            chunk.num_indices[1] = static_cast<GLsizei>(data.chunk_indices.size() - chunk.first_index[1]);
            if (chunk.num_indices[1] == 0)
            {
                chunk.first_index[1] = chunk.first_index[0];
                chunk.num_indices[1] = chunk.num_indices[0];
            }
            total_lod1 += static_cast<size_t>(chunk.num_indices[1]);

            // LOD 2 (4 m com costura de borda 2 m)
            chunk.first_index[2] = data.chunk_indices.size();
            EmitTerrainLodIndices(data.chunk_indices, data.vertices, valid_mask, width, x0, z0, x1, z1, 4);
            chunk.num_indices[2] = static_cast<GLsizei>(data.chunk_indices.size() - chunk.first_index[2]);
            if (chunk.num_indices[2] == 0)
            {
                chunk.first_index[2] = chunk.first_index[1];
                chunk.num_indices[2] = chunk.num_indices[1];
            }
            total_lod2 += static_cast<size_t>(chunk.num_indices[2]);

            data.chunks.push_back(chunk);
        }
    }

    printf("Terreno em chunks: %zu blocos ativos (LOD0: %zu tris, LOD1: %zu tris, LOD2: %zu tris).\n",
           data.chunks.size(), total_lod0 / 3, total_lod1 / 3, total_lod2 / 3);
}

static PreparedHeightmapData PrepareHeightmapCPU(
    const char*         filename,
    const char*         object_name,
    float               grid_spacing,
    float               min_altitude,
    float               delta_h,
    float               uv_tile,
    const char*         mask_filename,
    std::atomic<float>* progress_out = nullptr,
    float               p_start      = 0.0f,
    float               p_end        = 0.0f,
    std::string*        error_out    = nullptr
)
{
    PreparedHeightmapData result;
    result.object_name = object_name ? object_name : "terrain";

    printf("Carregando heightmap 16-bit \"%s\"... ", filename);

    // Garante que não haja inversão vertical ao carregar o heightmap (X cresce p/ Leste, Z cresce p/ Sul)
    stbi_set_flip_vertically_on_load(false);
    int width = 0, height = 0, channels = 0;
    unsigned short* raw_pixels = stbi_load_16(filename, &width, &height, &channels, 1);

    if (raw_pixels == NULL)
    {
        // Fallback automático para data/vale.png caso vale_processed.png ainda não exista
        const char* fallback = "../../data/vale.png";
        printf("\n  -> Aviso: \"%s\" nao encontrado, usando \"%s\"... ", filename, fallback);
        raw_pixels = stbi_load_16(fallback, &width, &height, &channels, 1);
        if (raw_pixels == NULL)
        {
            if (error_out)
            {
                *error_out = std::string("Nao foi possivel abrir o heightmap 16-bit \"") + filename + "\".";
                return result;
            }
            fprintf(stderr, "ERROR: Nao foi possivel abrir o heightmap 16-bit \"%s\".\n", filename);
            std::exit(EXIT_FAILURE);
        }
    }

    g_TerrainGridW       = width;
    g_TerrainGridH       = height;
    g_TerrainGridSpacing = grid_spacing;
    g_TerrainWorldWidth  = static_cast<float>(width)  * grid_spacing;
    g_TerrainWorldDepth  = static_cast<float>(height) * grid_spacing;

    size_t num_vertices = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float> h_orig(num_vertices);
    g_TerrainHeightsBase.resize(num_vertices);
    g_TerrainHeights.resize(num_vertices);

    // 1. Converte os valores UInt16 (0..65535) para altitude real em metros:
    //    y = 33.0f + (float(pixel_uint16) / 65535.0f) * 104.043f
    for (size_t i = 0; i < num_vertices; ++i)
    {
        float t = static_cast<float>(raw_pixels[i]) / 65535.0f;
        h_orig[i] = min_altitude + t * delta_h;
    }

    stbi_image_free(raw_pixels);

    printf("OK (%dx%dm, altitude [%.1fm .. %.3fm]).\n",
           width, height, min_altitude, min_altitude + delta_h);

    // Carrega a máscara de área válida (gerada a partir de bruto_2012_mascara.tiff) antes do processamento das vias
    std::vector<unsigned char> valid_mask(num_vertices, 255);
    if (mask_filename != NULL)
    {
        int mw = 0, mh = 0, mc = 0;
        stbi_set_flip_vertically_on_load(false);
        unsigned char* mdata = stbi_load(mask_filename, &mw, &mh, &mc, 1);
        if (mdata != NULL)
        {
            if (mw == width && mh == height)
            {
                std::copy(mdata, mdata + num_vertices, valid_mask.begin());
            }
            else
            {
                for (int z = 0; z < height; ++z)
                {
                    int sz = std::min(mh - 1, static_cast<int>((static_cast<size_t>(z) * static_cast<size_t>(mh)) / static_cast<size_t>(height)));
                    for (int x = 0; x < width; ++x)
                    {
                        int sx = std::min(mw - 1, static_cast<int>((static_cast<size_t>(x) * static_cast<size_t>(mw)) / static_cast<size_t>(width)));
                        valid_mask[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)] = mdata[static_cast<size_t>(sz) * static_cast<size_t>(mw) + static_cast<size_t>(sx)];
                    }
                }
            }
            stbi_image_free(mdata);
            printf("Mascara de recorte do terreno \"%s\" aplicada (areas pretas removidas da malha).\n", mask_filename);
        }
    }

    // Erosão 5x5 da máscara válida para não gerar meio-fio fechando entradas/saídas na borda do recorte do mapa
    g_TerrainValidMask   = valid_mask;
    g_TerrainMinAltitude = min_altitude;
    g_TerrainDeltaH      = delta_h;
    g_TerrainUvTile      = uv_tile;
    g_TerrainObjectName  = result.object_name;

    std::vector<unsigned char> valid_eroded(num_vertices, 0);
    for (int z = 2; z < height - 2; ++z)
    {
        for (int x = 2; x < width - 2; ++x)
        {
            bool ok = true;
            for (int dz = -2; dz <= 2 && ok; ++dz)
            {
                for (int dx = -2; dx <= 2; ++dx)
                {
                    if (valid_mask[static_cast<size_t>(z + dz) * static_cast<size_t>(width) + static_cast<size_t>(x + dx)] == 0)
                    {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok)
                valid_eroded[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)] = 1;
        }
    }

    // Suaviza vias em float32, isola asfalto escuro (`s0.r`), calcula acesso ao secundário (`s0.g`) e gera h_road_extrap
    std::vector<unsigned char> in_asph;
    std::vector<float> w_g_raw;
    std::vector<float> dist_to_sec;
    std::vector<float> h_road;
    std::vector<float> h_road_extrap;
    PrepareRoadsAndSmoothTerrain(
        h_orig,
        width,
        height,
        grid_spacing,
        "../../data/terrain/splatmap_0.png",
        valid_mask,
        valid_eroded,
        g_TerrainAsphaltMask,
        in_asph,
        w_g_raw,
        dist_to_sec,
        g_TerrainRecessFactor,
        h_road,
        h_road_extrap
    );

    float half_w = 0.5f * g_TerrainWorldWidth;
    float half_h = 0.5f * g_TerrainWorldDepth;

    // Fase 1: Extrai cruzamentos nas arestas do grid (inicializados com h_road_extrap) e arestas dirigidas do meio-fio
    std::unordered_map<uint64_t, EdgeCrossInfo> edge_cache;
    edge_cache.reserve(static_cast<size_t>(width + height) * 8);
    std::vector<DirectedCurbEdge> curb_edges;
    curb_edges.reserve(static_cast<size_t>(width + height) * 4);

    auto get_or_create_cross_meta = [&](int x0, int z0, int x1, int z1, uint64_t& out_key) -> EdgeCrossInfo {
        if (x0 > x1 || z0 > z1)
        {
            std::swap(x0, x1);
            std::swap(z0, z1);
        }
        out_key = MakeGridEdgeKey(x0, z0, x1, z1);
        std::unordered_map<uint64_t, EdgeCrossInfo>::const_iterator it = edge_cache.find(out_key);
        if (it != edge_cache.end())
            return it->second;

        size_t ia = static_cast<size_t>(z0) * static_cast<size_t>(width) + static_cast<size_t>(x0);
        size_t ib = static_cast<size_t>(z1) * static_cast<size_t>(width) + static_cast<size_t>(x1);

        float sa = g_TerrainAsphaltMask[ia];
        float sb = g_TerrainAsphaltMask[ib];
        float den = sb - sa;
        float t = (std::fabs(den) < 1e-6f) ? 0.5f : (kAsphaltIso - sa) / den;
        t = std::max(0.02f, std::min(0.98f, t));

        float fx = static_cast<float>(x0) + t * static_cast<float>(x1 - x0);
        float fz = static_cast<float>(z0) + t * static_cast<float>(z1 - z0);
        float px = fx * grid_spacing - half_w;
        float pz = fz * grid_spacing - half_h;

        EdgeCrossInfo info;
        info.v_top_idx = 0;
        info.v_bot_idx = 0;
        info.pos_xz    = glm::vec2(px, pz);
        info.h_curb    = SampleHeightGridBilinear(h_road_extrap, width, height, grid_spacing, px, pz);
        info.recess    = g_TerrainRecessFactor[ia] * (1.0f - t) + g_TerrainRecessFactor[ib] * t;
        info.gx0       = x0;
        info.gz0       = z0;
        info.gx1       = x1;
        info.gz1       = z1;
        edge_cache[out_key] = info;
        return info;
    };

    for (int z = 0; z < height - 1; ++z)
    {
        for (int x = 0; x < width - 1; ++x)
        {
            size_t i00 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i10 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            size_t i01 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i11 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x + 1);

            if (valid_mask[i00] == 0 && valid_mask[i10] == 0 &&
                valid_mask[i01] == 0 && valid_mask[i11] == 0)
            {
                continue;
            }

            const size_t ccw[4] = { i00, i01, i11, i10 };
            const int    cx[4]  = { x, x, x + 1, x + 1 };
            const int    cz[4]  = { z, z + 1, z + 1, z };

            bool in_c[4];
            for (int k = 0; k < 4; ++k)
                in_c[k] = (in_asph[ccw[k]] > 0);

            if (in_c[0] == in_c[1] && in_c[1] == in_c[2] && in_c[2] == in_c[3])
                continue;

            bool all_eroded = (valid_eroded[i00] > 0 && valid_eroded[i10] > 0 &&
                               valid_eroded[i01] > 0 && valid_eroded[i11] > 0);
            bool allow_curb = all_eroded &&
                              (dist_to_sec[i00] > 1.2f && dist_to_sec[i10] > 1.2f &&
                               dist_to_sec[i01] > 1.2f && dist_to_sec[i11] > 1.2f);

            bool has_cross[4] = { false, false, false, false };
            EdgeCrossInfo ec[4];
            uint64_t      ek[4] = { 0, 0, 0, 0 };
            int num_cross = 0;

            for (int k = 0; k < 4; ++k)
            {
                int kn = (k + 1) & 3;
                if (in_c[k] != in_c[kn])
                {
                    has_cross[k] = true;
                    ec[k] = get_or_create_cross_meta(cx[k], cz[k], cx[kn], cz[kn], ek[k]);
                    num_cross++;
                }
            }

            if (num_cross == 2 && allow_curb)
            {
                int exit_e = -1, enter_e = -1;
                for (int k = 0; k < 4; ++k)
                {
                    if (has_cross[k])
                    {
                        if (in_c[k]) exit_e = k;
                        else         enter_e = k;
                    }
                }
                if (exit_e >= 0 && enter_e >= 0)
                    curb_edges.push_back({ ek[exit_e], ek[enter_e], ec[exit_e].pos_xz, ec[enter_e].pos_xz });
            }
            else if (num_cross == 4 && allow_curb)
            {
                float s_center = 0.25f * (g_TerrainAsphaltMask[i00] + g_TerrainAsphaltMask[i10] +
                                          g_TerrainAsphaltMask[i01] + g_TerrainAsphaltMask[i11]);
                bool all_valid_quad = (valid_mask[i00] > 0 && valid_mask[i10] > 0 &&
                                       valid_mask[i01] > 0 && valid_mask[i11] > 0);
                bool center_in = (s_center >= kAsphaltIso && all_valid_quad);

                if (center_in)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        if (!in_c[k])
                        {
                            int prev_e = (k + 3) & 3;
                            int curr_e = k;
                            curb_edges.push_back({ ek[prev_e], ek[curr_e], ec[prev_e].pos_xz, ec[curr_e].pos_xz });
                        }
                    }
                }
                else
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        if (in_c[k])
                        {
                            int prev_e = (k + 3) & 3;
                            int curr_e = k;
                            curb_edges.push_back({ ek[curr_e], ek[prev_e], ec[curr_e].pos_xz, ec[prev_e].pos_xz });
                        }
                    }
                }
            }
        }
    }

    std::unordered_set<uint64_t> curbed_edge_keys;
    curbed_edge_keys.reserve(curb_edges.size() * 2);
    for (size_t i = 0; i < curb_edges.size(); ++i)
    {
        curbed_edge_keys.insert(curb_edges[i].k0);
        curbed_edge_keys.insert(curb_edges[i].k1);
    }

    // Fase 2: Encadeia arestas em polilinhas e suaviza y_curb longitudinalmente (12 passagens)
    std::vector<CurbChain> chains;
    if (!curb_edges.empty())
    {
        std::unordered_map<uint64_t, std::vector<int>> out_adj;
        std::unordered_map<uint64_t, int> in_deg;
        out_adj.reserve(curb_edges.size());
        in_deg.reserve(curb_edges.size());

        for (size_t i = 0; i < curb_edges.size(); ++i)
        {
            out_adj[curb_edges[i].k0].push_back(static_cast<int>(i));
            in_deg[curb_edges[i].k1] += 1;
            if (in_deg.find(curb_edges[i].k0) == in_deg.end())
                in_deg[curb_edges[i].k0] = 0;
        }

        std::vector<unsigned char> used(curb_edges.size(), 0);
        for (int pass = 0; pass < 2; ++pass)
        {
            for (size_t i = 0; i < curb_edges.size(); ++i)
            {
                if (used[i])
                    continue;
                const DirectedCurbEdge& E0 = curb_edges[i];
                if (pass == 0 && in_deg[E0.k0] != 0)
                    continue;

                used[i] = 1;
                std::vector<uint64_t>  keys;
                std::vector<glm::vec2> pts;
                keys.push_back(E0.k0);
                pts.push_back(E0.p0);
                keys.push_back(E0.k1);
                pts.push_back(E0.p1);

                uint64_t start_k = E0.k0;
                uint64_t cur_k   = E0.k1;
                bool closed      = false;

                while (true)
                {
                    if (cur_k == start_k && pts.size() >= 4)
                    {
                        closed = true;
                        break;
                    }
                    int next_ei = -1;
                    std::unordered_map<uint64_t, std::vector<int>>::const_iterator it = out_adj.find(cur_k);
                    if (it != out_adj.end())
                    {
                        for (size_t j = 0; j < it->second.size(); ++j)
                        {
                            int cand = it->second[j];
                            if (!used[cand])
                            {
                                next_ei = cand;
                                break;
                            }
                        }
                    }
                    if (next_ei == -1)
                        break;

                    used[next_ei] = 1;
                    const DirectedCurbEdge& NE = curb_edges[next_ei];
                    keys.push_back(NE.k1);
                    pts.push_back(NE.p1);
                    cur_k = NE.k1;
                }

                if (pts.size() < 2)
                    continue;

                size_t M     = pts.size();
                size_t num_u = closed ? (M - 1) : M;
                std::vector<float> y_raw(M), y_curb(M);
                for (size_t k = 0; k < M; ++k)
                    y_raw[k] = y_curb[k] = edge_cache[keys[k]].h_curb;

                if (num_u >= 4)
                {
                    for (size_t k = 0; k < num_u; ++k)
                    {
                        double S0 = 1.0;
                        double S1 = 0.0;
                        double S2 = 0.0;
                        double Y0 = static_cast<double>(y_raw[k]);
                        double Y1 = 0.0;

                        // Caminha para trás ao longo do arco (até |ds| <= 3.5 m, parando em degraus > 0.45 m)
                        float ds_back = 0.0f;
                        size_t prev_j = k;
                        size_t max_steps = closed ? (num_u / 2) : k;
                        for (size_t step = 1; step <= max_steps; ++step)
                        {
                            size_t j = closed ? ((k + num_u - step) % num_u) : (k - step);
                            if (std::fabs(y_raw[j] - y_raw[prev_j]) > 0.45f)
                                break;
                            float seg_d = std::hypot(pts[prev_j].x - pts[j].x, pts[prev_j].y - pts[j].y);
                            ds_back -= seg_d;
                            if (ds_back < -3.5f)
                                break;
                            double ds = static_cast<double>(ds_back);
                            double w  = std::exp(-0.5 * (ds / 1.8) * (ds / 1.8));
                            S0 += w;
                            S1 += w * ds;
                            S2 += w * ds * ds;
                            Y0 += w * static_cast<double>(y_raw[j]);
                            Y1 += w * ds * static_cast<double>(y_raw[j]);
                            prev_j = j;
                        }

                        // Caminha para frente ao longo do arco (até ds <= 3.5 m, parando em degraus > 0.45 m)
                        float ds_fwd = 0.0f;
                        prev_j = k;
                        size_t max_fwd = closed ? ((num_u - 1) / 2) : (num_u - 1 - k);
                        for (size_t step = 1; step <= max_fwd; ++step)
                        {
                            size_t j = closed ? ((k + step) % num_u) : (k + step);
                            if (std::fabs(y_raw[j] - y_raw[prev_j]) > 0.45f)
                                break;
                            float seg_d = std::hypot(pts[j].x - pts[prev_j].x, pts[j].y - pts[prev_j].y);
                            ds_fwd += seg_d;
                            if (ds_fwd > 3.5f)
                                break;
                            double ds = static_cast<double>(ds_fwd);
                            double w  = std::exp(-0.5 * (ds / 1.8) * (ds / 1.8));
                            S0 += w;
                            S1 += w * ds;
                            S2 += w * ds * ds;
                            Y0 += w * static_cast<double>(y_raw[j]);
                            Y1 += w * ds * static_cast<double>(y_raw[j]);
                            prev_j = j;
                        }

                        double det = S0 * S2 - S1 * S1;
                        y_curb[k] = (det > 1e-6)
                                  ? static_cast<float>((S2 * Y0 - S1 * Y1) / det)
                                  : static_cast<float>(Y0 / S0);
                    }
                }
                for (size_t k = 0; k < num_u; ++k)
                    edge_cache[keys[k]].h_curb = y_curb[k];
                if (closed)
                    y_curb[M - 1] = y_curb[0];

                chains.push_back({ std::move(keys), std::move(pts), std::move(y_curb), closed });
            }
        }
    }

    // Fase 3: Nivelamento suave do terreno no entorno plano (dist <= 4.5 m), preservando subidas e descidas
    std::vector<float> h_base = h_orig;
    for (size_t i = 0; i < num_vertices; ++i)
    {
        if (in_asph[i] || (w_g_raw[i] >= kAsphaltIso && valid_mask[i] > 0))
            h_base[i] = h_road[i];
    }

    std::vector<float> seed_sum(num_vertices, 0.0f);
    std::vector<int>   seed_cnt(num_vertices, 0);
    for (std::unordered_map<uint64_t, EdgeCrossInfo>::const_iterator it = edge_cache.begin(); it != edge_cache.end(); ++it)
    {
        const EdgeCrossInfo& ec = it->second;
        size_t ia = static_cast<size_t>(ec.gz0) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx0);
        size_t ib = static_cast<size_t>(ec.gz1) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx1);
        if (in_asph[ia]) { seed_sum[ia] += ec.h_curb; seed_cnt[ia] += 1; }
        if (in_asph[ib]) { seed_sum[ib] += ec.h_curb; seed_cnt[ib] += 1; }
    }

    std::vector<float> dist(num_vertices, 1e9f);
    std::vector<float> y_ref(num_vertices, 0.0f);
    std::vector<size_t> active_wave;
    std::vector<size_t> next_wave;
    std::vector<size_t> halo_pixels;
    std::vector<unsigned char> in_halo(num_vertices, 0);
    active_wave.reserve(num_vertices / 16);
    halo_pixels.reserve(num_vertices / 10);

    for (int z = 0; z < height; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);
            if (!in_asph[idx])
                continue;
            dist[idx]  = 0.0f;
            y_ref[idx] = (seed_cnt[idx] > 0) ? (seed_sum[idx] / static_cast<float>(seed_cnt[idx])) : h_road[idx];

            bool near_out = false;
            for (int dz = -1; dz <= 1 && !near_out; ++dz)
            {
                int nz = z + dz;
                if (nz < 0 || nz >= height) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = x + dx;
                    if (nx < 0 || nx >= width) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (!in_asph[nidx] && valid_mask[nidx] > 0)
                    {
                        near_out = true;
                        break;
                    }
                }
            }
            if (near_out)
                active_wave.push_back(idx);
        }
    }

    for (int ring = 0; ring < 6 && !active_wave.empty(); ++ring)
    {
        next_wave.clear();
        for (size_t wi = 0; wi < active_wave.size(); ++wi)
        {
            size_t cur = active_wave[wi];
            int cx = static_cast<int>(cur % static_cast<size_t>(width));
            int cz = static_cast<int>(cur / static_cast<size_t>(width));
            for (int dz = -1; dz <= 1; ++dz)
            {
                int nz = cz + dz;
                if (nz < 0 || nz >= height) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (dx == 0 && dz == 0) continue;
                    int nx = cx + dx;
                    if (nx < 0 || nx >= width) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (in_asph[nidx] || valid_mask[nidx] == 0)
                        continue;

                    float step = ((dx != 0 && dz != 0) ? 1.41421356f : 1.0f) * grid_spacing;
                    float nd   = dist[cur] + step;
                    if (nd <= 4.5f && nd + 1e-5f < dist[nidx])
                    {
                        if (!in_halo[nidx])
                        {
                            in_halo[nidx] = 1;
                            halo_pixels.push_back(nidx);
                        }
                        dist[nidx]  = nd;
                        y_ref[nidx] = y_ref[cur];
                        next_wave.push_back(nidx);
                    }
                }
            }
        }
        active_wave.swap(next_wave);
    }

    // Suaviza y_ref em 6 passagens no halo (mantendo bordas da pista fixas)
    std::vector<float> y_ref_next = y_ref;
    for (int p = 0; p < 6; ++p)
    {
        for (size_t hi = 0; hi < halo_pixels.size(); ++hi)
        {
            size_t q = halo_pixels[hi];
            int qx = static_cast<int>(q % static_cast<size_t>(width));
            int qz = static_cast<int>(q / static_cast<size_t>(width));
            double sum = 0.0;
            int cnt = 0;
            for (int dz = -1; dz <= 1; ++dz)
            {
                int nz = qz + dz;
                if (nz < 0 || nz >= height) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = qx + dx;
                    if (nx < 0 || nx >= width) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (dist[nidx] <= 4.5f)
                    {
                        sum += static_cast<double>(y_ref[nidx]);
                        cnt++;
                    }
                }
            }
            if (cnt > 0)
                y_ref_next[q] = static_cast<float>(sum / static_cast<double>(cnt));
        }
        for (size_t hi = 0; hi < halo_pixels.size(); ++hi)
        {
            size_t q = halo_pixels[hi];
            y_ref[q] = y_ref_next[q];
        }
    }

    // Aplica nivelamento adaptativo: plano (R = 4.0 m) vs encosta/subida/descida (R = 1.1 m)
    for (size_t hi = 0; hi < halo_pixels.size(); ++hi)
    {
        size_t q = halo_pixels[hi];
        if (w_g_raw[q] >= 0.25f)
            continue;
        int qx = static_cast<int>(q % static_cast<size_t>(width));
        int qz = static_cast<int>(q / static_cast<size_t>(width));

        bool has_L = (qx > 0         && !in_asph[q - 1]     && valid_mask[q - 1]     > 0);
        bool has_R = (qx < width - 1 && !in_asph[q + 1]     && valid_mask[q + 1]     > 0);
        float dx = 0.0f;
        if (has_L && has_R) dx = (h_orig[q + 1] - h_orig[q - 1]) / (2.0f * grid_spacing);
        else if (has_R)     dx = (h_orig[q + 1] - h_orig[q])     / grid_spacing;
        else if (has_L)     dx = (h_orig[q]     - h_orig[q - 1]) / grid_spacing;

        bool has_U = (qz > 0          && !in_asph[q - width] && valid_mask[q - width] > 0);
        bool has_D = (qz < height - 1 && !in_asph[q + width] && valid_mask[q + width] > 0);
        float dy = 0.0f;
        if (has_U && has_D) dy = (h_orig[q + width] - h_orig[q - width]) / (2.0f * grid_spacing);
        else if (has_D)     dy = (h_orig[q + width] - h_orig[q])         / grid_spacing;
        else if (has_U)     dy = (h_orig[q]         - h_orig[q - width]) / grid_spacing;

        float grad_orig = std::hypot(dx, dy);
        float dh        = h_orig[q] - y_ref[q];
        float slope_mag = std::max(grad_orig / 0.22f, std::fabs(dh) / 0.35f);
        float is_slope  = Smoothstep(0.45f, 1.0f, slope_mag);
        float R         = 4.0f * (1.0f - is_slope) + 1.1f * is_slope;
        float u         = std::max(0.0f, std::min(1.0f, dist[q] / R));
        float w_level   = 1.0f - (3.0f * u * u - 2.0f * u * u * u);

        h_base[q] = h_orig[q] * (1.0f - w_level) + y_ref[q] * w_level;
    }

    g_TerrainHeightsBase = h_base;
    g_TerrainInAsph      = in_asph;
    for (size_t i = 0; i < num_vertices; ++i)
        g_TerrainHeights[i] = in_asph[i] ? (g_TerrainHeightsBase[i] - kCurbHeight * g_TerrainRecessFactor[i]) : g_TerrainHeightsBase[i];

    if (progress_out)
        progress_out->store(p_start + (p_end - p_start) * 0.45f);

    // 2. Normais separadas (pista suave de h_road_extrap; entorno de h_base) e vértices do grid
    std::vector<glm::vec3> normals_in(num_vertices);
    std::vector<glm::vec3> normals_out(num_vertices);
    std::vector<TerrainVertex>& vertices = result.vertices;
    vertices.resize(num_vertices);

    const float minval = std::numeric_limits<float>::lowest();
    const float maxval = std::numeric_limits<float>::max();
    glm::vec3 bbox_min = glm::vec3(maxval, maxval, maxval);
    glm::vec3 bbox_max = glm::vec3(minval, minval, minval);

    auto compute_grid_normal = [&](const std::vector<float>& grid, int x, int z) -> glm::vec3 {
        int xL = std::max(0, x - 1);
        int xR = std::min(width - 1, x + 1);
        int zU = std::max(0, z - 1);
        int zD = std::min(height - 1, z + 1);
        float hL = grid[static_cast<size_t>(z)  * static_cast<size_t>(width) + static_cast<size_t>(xL)];
        float hR = grid[static_cast<size_t>(z)  * static_cast<size_t>(width) + static_cast<size_t>(xR)];
        float hU = grid[static_cast<size_t>(zU) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        float hD = grid[static_cast<size_t>(zD) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        glm::vec4 n(hL - hR, 2.0f * grid_spacing, hU - hD, 0.0f);
        n = n / norm(n);
        return glm::vec3(n.x, n.y, n.z);
    };

    for (int z = 0; z < height; ++z)
    {
        float vz = static_cast<float>(z) * grid_spacing - half_h;
        float v  = (static_cast<float>(z) / static_cast<float>(height - 1)) * uv_tile;

        for (int x = 0; x < width; ++x)
        {
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);

            float vx = static_cast<float>(x) * grid_spacing - half_w;
            float vy = g_TerrainHeights[idx];
            float u  = (static_cast<float>(x) / static_cast<float>(width - 1)) * uv_tile;

            normals_in[idx]        = compute_grid_normal(h_road_extrap, x, z);
            normals_out[idx]       = compute_grid_normal(g_TerrainHeightsBase, x, z);
            vertices[idx].position = glm::vec3(vx, vy, vz);
            vertices[idx].normal   = in_asph[idx] ? normals_in[idx] : normals_out[idx];
            vertices[idx].uv       = glm::vec2(u, v);
            float cut_w = (dist_to_sec[idx] >= 2.5f) ? 1.0f : Smoothstep(1.2f, 2.5f, dist_to_sec[idx]);
            vertices[idx].zone     = in_asph[idx] ? cut_w : -cut_w;

            if (valid_mask[idx] > 0)
            {
                bbox_min.x = std::min(bbox_min.x, vx);
                bbox_min.y = std::min(bbox_min.y, vy);
                bbox_min.z = std::min(bbox_min.z, vz);
                bbox_max.x = std::max(bbox_max.x, vx);
                bbox_max.y = std::max(bbox_max.y, vy);
                bbox_max.z = std::max(bbox_max.z, vz);
            }
        }
    }

    // Aloca vértices v_top / v_bot de todos os cruzamentos com a cota final suavizada h_curb
    for (std::unordered_map<uint64_t, EdgeCrossInfo>::iterator it = edge_cache.begin(); it != edge_cache.end(); ++it)
    {
        EdgeCrossInfo& ec = it->second;
        bool is_curbed = (curbed_edge_keys.find(it->first) != curbed_edge_keys.end());
        if (!is_curbed)
            ec.recess = 0.0f;

        size_t ia = static_cast<size_t>(ec.gz0) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx0);
        size_t ib = static_cast<size_t>(ec.gz1) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx1);

        float sa = g_TerrainAsphaltMask[ia];
        float sb = g_TerrainAsphaltMask[ib];
        float den = sb - sa;
        float t = (std::fabs(den) < 1e-6f) ? 0.5f : (kAsphaltIso - sa) / den;
        t = std::max(0.02f, std::min(0.98f, t));

        float fx = static_cast<float>(ec.gx0) + t * static_cast<float>(ec.gx1 - ec.gx0);
        float fz = static_cast<float>(ec.gz0) + t * static_cast<float>(ec.gz1 - ec.gz0);
        float u_c = (fx / static_cast<float>(width - 1)) * uv_tile;
        float v_c = (fz / static_cast<float>(height - 1)) * uv_tile;

        auto interp_norm = [&](const std::vector<glm::vec3>& nvec) -> glm::vec3 {
            glm::vec3 nl = nvec[ia] * (1.0f - t) + nvec[ib] * t;
            glm::vec4 n4(nl.x, nl.y, nl.z, 0.0f);
            float nlen = norm(n4);
            return (nlen > 1e-6f) ? glm::vec3(n4.x / nlen, n4.y / nlen, n4.z / nlen) : glm::vec3(0.0f, 1.0f, 0.0f);
        };

        float ec_cut = 0.0f;
        if (is_curbed)
        {
            float d_cross = dist_to_sec[ia] * (1.0f - t) + dist_to_sec[ib] * t;
            ec_cut = (d_cross >= 2.5f) ? 1.0f : Smoothstep(1.2f, 2.5f, d_cross);
        }

        ec.v_top_idx = static_cast<GLuint>(vertices.size());
        vertices.push_back({ glm::vec3(ec.pos_xz.x, ec.h_curb, ec.pos_xz.y), interp_norm(normals_out), glm::vec2(u_c, v_c), -ec_cut });

        float y_bot = ec.h_curb - kCurbHeight * ec.recess;
        ec.v_bot_idx = static_cast<GLuint>(vertices.size());
        vertices.push_back({ glm::vec3(ec.pos_xz.x, y_bot, ec.pos_xz.y), interp_norm(normals_in), glm::vec2(u_c, v_c), ec_cut });

        bbox_min.y = std::min(bbox_min.y, y_bot);
        bbox_max.y = std::max(bbox_max.y, ec.h_curb);
    }

    // Fase 4: Emite o EBO com split exato nos quads de borda
    std::vector<GLuint> indices;
    indices.reserve(static_cast<size_t>(width - 1) * static_cast<size_t>(height - 1) * 2);

    auto emit_vertical_skirt = [&](const EdgeCrossInfo& e_from, const EdgeCrossInfo& e_to) {
        if (e_to.recess > 1e-4f)
        {
            indices.push_back(e_from.v_top_idx);
            indices.push_back(e_to.v_top_idx);
            indices.push_back(e_to.v_bot_idx);
        }
        if (e_from.recess > 1e-4f)
        {
            indices.push_back(e_from.v_top_idx);
            indices.push_back(e_to.v_bot_idx);
            indices.push_back(e_from.v_bot_idx);
        }
    };

    for (int z = 0; z < height - 1; ++z)
    {
        for (int x = 0; x < width - 1; ++x)
        {
            size_t i00 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i10 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            size_t i01 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i11 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x + 1);

            if (valid_mask[i00] == 0 && valid_mask[i10] == 0 &&
                valid_mask[i01] == 0 && valid_mask[i11] == 0)
            {
                continue;
            }

            const size_t ccw[4] = { i00, i01, i11, i10 };
            const int    cx[4]  = { x, x, x + 1, x + 1 };
            const int    cz[4]  = { z, z + 1, z + 1, z };

            bool in_c[4];
            for (int k = 0; k < 4; ++k)
                in_c[k] = (in_asph[ccw[k]] > 0);

            if (in_c[0] == in_c[1] && in_c[1] == in_c[2] && in_c[2] == in_c[3])
            {
                EmitUpwardTriangle(indices, vertices, static_cast<GLuint>(i00), static_cast<GLuint>(i01), static_cast<GLuint>(i10));
                EmitUpwardTriangle(indices, vertices, static_cast<GLuint>(i10), static_cast<GLuint>(i01), static_cast<GLuint>(i11));
                continue;
            }

            bool all_eroded = (valid_eroded[i00] > 0 && valid_eroded[i10] > 0 &&
                               valid_eroded[i01] > 0 && valid_eroded[i11] > 0);
            bool allow_curb = all_eroded &&
                              (dist_to_sec[i00] > 1.2f && dist_to_sec[i10] > 1.2f &&
                               dist_to_sec[i01] > 1.2f && dist_to_sec[i11] > 1.2f);

            bool has_cross[4] = { false, false, false, false };
            EdgeCrossInfo ec[4];
            int num_cross = 0;

            for (int k = 0; k < 4; ++k)
            {
                int kn = (k + 1) & 3;
                if (in_c[k] != in_c[kn])
                {
                    has_cross[k] = true;
                    ec[k] = edge_cache[MakeGridEdgeKey(cx[k], cz[k], cx[kn], cz[kn])];
                    num_cross++;
                }
            }

            if (num_cross == 2)
            {
                std::vector<GLuint> poly_in;
                std::vector<GLuint> poly_out;
                poly_in.reserve(5);
                poly_out.reserve(5);

                for (int k = 0; k < 4; ++k)
                {
                    if (in_c[k])
                        poly_in.push_back(static_cast<GLuint>(ccw[k]));
                    else
                        poly_out.push_back(static_cast<GLuint>(ccw[k]));

                    if (has_cross[k])
                    {
                        poly_in.push_back(ec[k].v_bot_idx);
                        poly_out.push_back(ec[k].v_top_idx);
                    }
                }

                for (size_t j = 1; j + 1 < poly_in.size(); ++j)
                    EmitUpwardTriangle(indices, vertices, poly_in[0], poly_in[j], poly_in[j + 1]);
                for (size_t j = 1; j + 1 < poly_out.size(); ++j)
                    EmitUpwardTriangle(indices, vertices, poly_out[0], poly_out[j], poly_out[j + 1]);

                if (!allow_curb)
                {
                    int exit_e = -1, enter_e = -1;
                    for (int k = 0; k < 4; ++k)
                    {
                        if (has_cross[k])
                        {
                            if (in_c[k]) exit_e = k;
                            else         enter_e = k;
                        }
                    }
                    if (exit_e >= 0 && enter_e >= 0)
                        emit_vertical_skirt(ec[exit_e], ec[enter_e]);
                }
            }
            else if (num_cross == 4)
            {
                float s_center = 0.25f * (g_TerrainAsphaltMask[i00] + g_TerrainAsphaltMask[i10] +
                                          g_TerrainAsphaltMask[i01] + g_TerrainAsphaltMask[i11]);
                bool all_valid_quad = (valid_mask[i00] > 0 && valid_mask[i10] > 0 &&
                                       valid_mask[i01] > 0 && valid_mask[i11] > 0);
                bool center_in = (s_center >= kAsphaltIso && all_valid_quad);

                float fx_c = static_cast<float>(x) + 0.5f;
                float fz_c = static_cast<float>(z) + 0.5f;
                float px_c = fx_c * grid_spacing - half_w;
                float pz_c = fz_c * grid_spacing - half_h;
                float h_c_base = 0.25f * (g_TerrainHeightsBase[i00] + g_TerrainHeightsBase[i10] +
                                          g_TerrainHeightsBase[i01] + g_TerrainHeightsBase[i11]);
                float rf_c = 0.25f * (g_TerrainRecessFactor[i00] + g_TerrainRecessFactor[i10] +
                                      g_TerrainRecessFactor[i01] + g_TerrainRecessFactor[i11]);
                float h_c_y = center_in ? (h_c_base - kCurbHeight * rf_c) : h_c_base;
                float u_c = (fx_c / static_cast<float>(width - 1)) * uv_tile;
                float v_c = (fz_c / static_cast<float>(height - 1)) * uv_tile;

                const std::vector<glm::vec3>& nsrc = center_in ? normals_in : normals_out;
                glm::vec3 n_sum = nsrc[i00] + nsrc[i10] + nsrc[i01] + nsrc[i11];
                glm::vec4 n4(n_sum.x, n_sum.y, n_sum.z, 0.0f);
                float nlen = norm(n4);
                glm::vec3 n_c = (nlen > 1e-6f) ? glm::vec3(n4.x / nlen, n4.y / nlen, n4.z / nlen) : glm::vec3(0.0f, 1.0f, 0.0f);

                float d_c   = 0.25f * (dist_to_sec[i00] + dist_to_sec[i10] + dist_to_sec[i01] + dist_to_sec[i11]);
                float cut_c = (d_c >= 2.5f) ? 1.0f : Smoothstep(1.2f, 2.5f, d_c);
                GLuint center_idx = static_cast<GLuint>(vertices.size());
                vertices.push_back({ glm::vec3(px_c, h_c_y, pz_c), n_c, glm::vec2(u_c, v_c), center_in ? cut_c : -cut_c });

                std::vector<GLuint> ring;
                ring.reserve(6);

                if (center_in)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        if (!in_c[k])
                        {
                            int prev_e = (k + 3) & 3;
                            int curr_e = k;
                            EmitUpwardTriangle(indices, vertices,
                                               static_cast<GLuint>(ccw[k]), ec[curr_e].v_top_idx, ec[prev_e].v_top_idx);
                            if (!allow_curb)
                                emit_vertical_skirt(ec[prev_e], ec[curr_e]);
                        }
                        else
                        {
                            ring.push_back(static_cast<GLuint>(ccw[k]));
                        }
                        ring.push_back(ec[k].v_bot_idx);
                    }
                }
                else
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        if (in_c[k])
                        {
                            int prev_e = (k + 3) & 3;
                            int curr_e = k;
                            EmitUpwardTriangle(indices, vertices,
                                               static_cast<GLuint>(ccw[k]), ec[curr_e].v_bot_idx, ec[prev_e].v_bot_idx);
                            if (!allow_curb)
                                emit_vertical_skirt(ec[curr_e], ec[prev_e]);
                        }
                        else
                        {
                            ring.push_back(static_cast<GLuint>(ccw[k]));
                        }
                        ring.push_back(ec[k].v_top_idx);
                    }
                }

                for (size_t j = 0; j < ring.size(); ++j)
                    EmitUpwardTriangle(indices, vertices, center_idx, ring[j], ring[(j + 1) % ring.size()]);
            }
        }
    }

    printf("Malha do terreno construida: %zu triangulos ativos.\n", indices.size() / 3);

    result.indices  = std::move(indices);
    result.bbox_min = bbox_min;
    result.bbox_max = bbox_max;
    BuildTerrainChunksCPU(result, valid_mask, width, height, grid_spacing);
    result.curbs    = PrepareRoadCurbsMeshCPU(chains, h_road_extrap, g_TerrainRecessFactor, width, height, grid_spacing);
    result.valid    = true;

    if (progress_out)
        progress_out->store(p_end);

    return result;
}

static void UploadHeightmapGPU(const PreparedHeightmapData& data)
{
    if (!data.valid)
        return;

    if (g_TerrainVAO != 0) { glDeleteVertexArrays(1, &g_TerrainVAO); g_TerrainVAO = 0; }
    if (g_TerrainVBO != 0) { glDeleteBuffers(1, &g_TerrainVBO); g_TerrainVBO = 0; }
    if (g_TerrainEBO != 0) { glDeleteBuffers(1, &g_TerrainEBO); g_TerrainEBO = 0; }

    g_TerrainVerticesCache = data.vertices;

    // 4. Configura VAO, VBO único intercalado e EBO na GPU
    GLuint vertex_array_object_id;
    glGenVertexArrays(1, &vertex_array_object_id);
    glBindVertexArray(vertex_array_object_id);

    GLuint vbo_id;
    glGenBuffers(1, &vbo_id);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_id);
    glBufferData(GL_ARRAY_BUFFER, data.vertices.size() * sizeof(TerrainVertex), data.vertices.data(), GL_STATIC_DRAW);

    // Atributo 0: Posição (vec3 -> expandido pela GPU para vec4 com w = 1.0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, position));
    glEnableVertexAttribArray(0);

    // Atributo 1: Normal (vec3)
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, normal));
    glEnableVertexAttribArray(1);

    // Atributo 2: Coordenadas UV (vec2)
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, uv));
    glEnableVertexAttribArray(2);

    // Atributo 3: Zona do terreno (1.0 = asfalto escuro, 0.0 = entorno/outros)
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(TerrainVertex), (void*)offsetof(TerrainVertex, zone));
    glEnableVertexAttribArray(3);

    const std::vector<GLuint>& ebo_indices = data.chunk_indices.empty() ? data.indices : data.chunk_indices;
    GLuint ebo_id;
    glGenBuffers(1, &ebo_id);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_id);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, ebo_indices.size() * sizeof(GLuint), ebo_indices.data(), GL_STATIC_DRAW);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    SceneObject theobject;
    theobject.name                   = data.object_name;
    theobject.first_index            = 0;
    theobject.num_indices            = data.indices.size();
    theobject.rendering_mode         = GL_TRIANGLES;
    theobject.vertex_array_object_id = vertex_array_object_id;
    theobject.bbox_min               = data.bbox_min;
    theobject.bbox_max               = data.bbox_max;

    g_VirtualScene[data.object_name] = theobject;
    g_TerrainVAO = vertex_array_object_id;
    g_TerrainVBO = vbo_id;
    g_TerrainEBO = ebo_id;
    g_TerrainChunks = data.chunks;

    // 5. Envia para a GPU a geometria 3D real do meio-fio sobre a borda interna do asfalto escuro
    UploadRoadCurbsMeshGPU(data.curbs);

    // 6. Constrói a BVH de colisão para o meio-fio
    Collisions::BuildCurbBVH(data.curbs.curb_segments);
}

bool GetTerrainDimensions(int& out_w, int& out_h, float& out_grid_spacing, float& out_min_alt, float& out_delta_h)
{
    if (g_TerrainGridW < 2 || g_TerrainGridH < 2)
        return false;
    out_w            = g_TerrainGridW;
    out_h            = g_TerrainGridH;
    out_grid_spacing = g_TerrainGridSpacing;
    out_min_alt      = g_TerrainMinAltitude;
    out_delta_h      = g_TerrainDeltaH;
    return true;
}

bool IsPointOnSidewalk(float world_x, float world_z)
{
    if (g_TerrainGridW < 2 || g_TerrainGridH < 2 || g_TerrainSidewalkMask.size() != static_cast<size_t>(g_TerrainGridW) * static_cast<size_t>(g_TerrainGridH))
        return false;

    float fx = (world_x + 0.5f * g_TerrainWorldWidth) / g_TerrainGridSpacing;
    float fz = (world_z + 0.5f * g_TerrainWorldDepth) / g_TerrainGridSpacing;
    if (fx < 0.0f || fz < 0.0f || fx > static_cast<float>(g_TerrainGridW - 1) || fz > static_cast<float>(g_TerrainGridH - 1))
        return false;

    float sw_w = SampleHeightGridBilinear(g_TerrainSidewalkMask, g_TerrainGridW, g_TerrainGridH, g_TerrainGridSpacing, world_x, world_z);
    if (sw_w < 0.45f)
        return false;

    if (g_TerrainAsphaltMask.size() == g_TerrainSidewalkMask.size())
    {
        float asph = SampleHeightGridBilinear(g_TerrainAsphaltMask, g_TerrainGridW, g_TerrainGridH, g_TerrainGridSpacing, world_x, world_z);
        if (asph >= kAsphaltIso)
            return false;
    }
    return true;
}

void SetSidewalkStyle(int style)
{
    g_SidewalkStyle = (style == 1) ? 1 : 0;
    if (g_GpuProgramID != 0 && g_sidewalk_style_uniform >= 0)
    {
        GLint prev_prog = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
        glUseProgram(g_GpuProgramID);
        glUniform1i(g_sidewalk_style_uniform, g_SidewalkStyle);
        glUseProgram(static_cast<GLuint>(prev_prog));
    }
}

int GetSidewalkStyle()
{
    return g_SidewalkStyle;
}

void UpdateTerrainSplatmapRegionGPU(
    int                  splat_index,
    int                  x0,
    int                  y0,
    int                  w,
    int                  h,
    const unsigned char* rgba_full,
    int                  full_w,
    int                  full_h
)
{
    if (rgba_full == NULL || w <= 0 || h <= 0 || full_w <= 0 || full_h <= 0)
        return;
    x0 = std::max(0, std::min(full_w - 1, x0));
    y0 = std::max(0, std::min(full_h - 1, y0));
    w  = std::min(w, full_w - x0);
    h  = std::min(h, full_h - y0);
    if (w <= 0 || h <= 0)
        return;

    const GLuint unit = (splat_index == 0) ? 3u : 4u;
    GLint prev_active = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active);
    glActiveTexture(GL_TEXTURE0 + unit);

    GLint tex_id = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex_id);
    if (tex_id == 0)
    {
        glActiveTexture(prev_active);
        return;
    }

    std::vector<unsigned char> patch(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    for (int row = 0; row < h; ++row)
    {
        const unsigned char* src = &rgba_full[(static_cast<size_t>(y0 + row) * static_cast<size_t>(full_w) + static_cast<size_t>(x0)) * 4u];
        unsigned char*       dst = &patch[static_cast<size_t>(row) * static_cast<size_t>(w) * 4u];
        std::copy(src, src + static_cast<size_t>(w) * 4u, dst);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, patch.data());
    glGenerateMipmap(GL_TEXTURE_2D);

    glActiveTexture(prev_active);

    // Sincroniza a máscara de calçada na CPU para consulta de caminhabilidade de pedestres
    if (splat_index == 0 && g_TerrainGridW >= 2 && g_TerrainGridH >= 2 &&
        g_TerrainSidewalkMask.size() == static_cast<size_t>(g_TerrainGridW) * static_cast<size_t>(g_TerrainGridH))
    {
        int gx0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(x0) / static_cast<float>(full_w - 1) * static_cast<float>(g_TerrainGridW - 1))) - 1);
        int gx1 = std::min(g_TerrainGridW - 1, static_cast<int>(std::ceil(static_cast<float>(x0 + w - 1) / static_cast<float>(full_w - 1) * static_cast<float>(g_TerrainGridW - 1))) + 1);
        int gz0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(y0) / static_cast<float>(full_h - 1) * static_cast<float>(g_TerrainGridH - 1))) - 1);
        int gz1 = std::min(g_TerrainGridH - 1, static_cast<int>(std::ceil(static_cast<float>(y0 + h - 1) / static_cast<float>(full_h - 1) * static_cast<float>(g_TerrainGridH - 1))) + 1);
        for (int gz = gz0; gz <= gz1; ++gz)
        {
            float v  = static_cast<float>(gz) / static_cast<float>(g_TerrainGridH - 1);
            float sy = std::max(0.0f, std::min(static_cast<float>(full_h - 1), v * static_cast<float>(full_h) - 0.5f));
            int sy0  = static_cast<int>(sy);
            int sy1  = std::min(full_h - 1, sy0 + 1);
            float ty = sy - static_cast<float>(sy0);
            for (int gx = gx0; gx <= gx1; ++gx)
            {
                float u  = static_cast<float>(gx) / static_cast<float>(g_TerrainGridW - 1);
                float sx = std::max(0.0f, std::min(static_cast<float>(full_w - 1), u * static_cast<float>(full_w) - 0.5f));
                int sx0  = static_cast<int>(sx);
                int sx1  = std::min(full_w - 1, sx0 + 1);
                float tx = sx - static_cast<float>(sx0);
                float b00 = rgba_full[(static_cast<size_t>(sy0) * full_w + sx0) * 4u + 2u];
                float b10 = rgba_full[(static_cast<size_t>(sy0) * full_w + sx1) * 4u + 2u];
                float b01 = rgba_full[(static_cast<size_t>(sy1) * full_w + sx0) * 4u + 2u];
                float b11 = rgba_full[(static_cast<size_t>(sy1) * full_w + sx1) * 4u + 2u];
                float b0  = b00 * (1.0f - tx) + b10 * tx;
                float b1  = b01 * (1.0f - tx) + b11 * tx;
                g_TerrainSidewalkMask[static_cast<size_t>(gz) * static_cast<size_t>(g_TerrainGridW) + static_cast<size_t>(gx)] =
                    std::max(0.0f, std::min(1.0f, (b0 * (1.0f - ty) + b1 * ty) / 255.0f));
            }
        }
    }
}

void UpdateTerrainHeightPatchGPU(int x0, int z0, int x1, int z1, const std::vector<float>& heights_orig)
{
    const int W = g_TerrainGridW;
    const int H = g_TerrainGridH;
    if (W < 2 || H < 2 || g_TerrainVBO == 0 || g_TerrainVerticesCache.size() < static_cast<size_t>(W) * static_cast<size_t>(H))
        return;
    if (heights_orig.size() != static_cast<size_t>(W) * static_cast<size_t>(H))
        return;

    x0 = std::max(0, std::min(W - 1, x0));
    x1 = std::max(0, std::min(W - 1, x1));
    z0 = std::max(0, std::min(H - 1, z0));
    z1 = std::max(0, std::min(H - 1, z1));
    if (x0 > x1 || z0 > z1)
        return;

    float min_edited_y = std::numeric_limits<float>::max();
    float max_edited_y = std::numeric_limits<float>::lowest();
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(W) + static_cast<size_t>(x);
            g_TerrainHeightsBase[idx] = heights_orig[idx];
            bool in_a = (!g_TerrainInAsph.empty() && g_TerrainInAsph[idx] > 0);
            float rf  = (!g_TerrainRecessFactor.empty()) ? g_TerrainRecessFactor[idx] : 1.0f;
            float hy  = in_a ? (g_TerrainHeightsBase[idx] - kCurbHeight * rf) : g_TerrainHeightsBase[idx];
            g_TerrainHeights[idx] = hy;
            g_TerrainVerticesCache[idx].position.y = hy;
            min_edited_y = std::min(min_edited_y, hy);
            max_edited_y = std::max(max_edited_y, hy);
        }
    }

    for (TerrainChunk& chunk : g_TerrainChunks)
    {
        if (chunk.cx1 >= x0 && chunk.cx0 <= x1 && chunk.cz1 >= z0 && chunk.cz0 <= z1)
        {
            chunk.bbox_min.y = std::min(chunk.bbox_min.y, min_edited_y - 0.5f);
            chunk.bbox_max.y = std::max(chunk.bbox_max.y, max_edited_y + 0.5f);
        }
    }

    int nx0 = std::max(0, x0 - 1);
    int nx1 = std::min(W - 1, x1 + 1);
    int nz0 = std::max(0, z0 - 1);
    int nz1 = std::min(H - 1, z1 + 1);
    for (int z = nz0; z <= nz1; ++z)
    {
        int zU = std::max(0, z - 1);
        int zD = std::min(H - 1, z + 1);
        for (int x = nx0; x <= nx1; ++x)
        {
            int xL = std::max(0, x - 1);
            int xR = std::min(W - 1, x + 1);
            float hL = g_TerrainHeights[static_cast<size_t>(z)  * static_cast<size_t>(W) + static_cast<size_t>(xL)];
            float hR = g_TerrainHeights[static_cast<size_t>(z)  * static_cast<size_t>(W) + static_cast<size_t>(xR)];
            float hU = g_TerrainHeights[static_cast<size_t>(zU) * static_cast<size_t>(W) + static_cast<size_t>(x)];
            float hD = g_TerrainHeights[static_cast<size_t>(zD) * static_cast<size_t>(W) + static_cast<size_t>(x)];
            glm::vec4 n(hL - hR, 2.0f * g_TerrainGridSpacing, hU - hD, 0.0f);
            float nlen = norm(n);
            if (nlen > 1e-6f) n = n / nlen;
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(W) + static_cast<size_t>(x);
            g_TerrainVerticesCache[idx].normal = glm::vec3(n.x, n.y, n.z);
        }
    }

    glBindBuffer(GL_ARRAY_BUFFER, g_TerrainVBO);
    const size_t row_count = static_cast<size_t>(nx1 - nx0 + 1);
    for (int z = nz0; z <= nz1; ++z)
    {
        size_t start_idx = static_cast<size_t>(z) * static_cast<size_t>(W) + static_cast<size_t>(nx0);
        glBufferSubData(
            GL_ARRAY_BUFFER,
            static_cast<GLintptr>(start_idx * sizeof(TerrainVertex)),
            static_cast<GLsizeiptr>(row_count * sizeof(TerrainVertex)),
            &g_TerrainVerticesCache[start_idx]
        );
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void RebuildTerrainFromMemory(
    const std::vector<float>& heights_orig,
    int                       hm_w,
    int                       hm_h,
    const unsigned char*      splat0_rgba,
    int                       sp_w,
    int                       sp_h,
    const unsigned char*      splat1_rgba
)
{
    if (hm_w < 2 || hm_h < 2 || heights_orig.size() != static_cast<size_t>(hm_w) * static_cast<size_t>(hm_h))
        return;
    if (splat0_rgba == NULL || sp_w < 2 || sp_h < 2)
        return;

    const int width  = hm_w;
    const int height = hm_h;
    const size_t num_vertices = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float grid_spacing = g_TerrainGridSpacing;
    const float uv_tile      = g_TerrainUvTile;

    std::vector<unsigned char> valid_mask = g_TerrainValidMask;
    if (valid_mask.size() != num_vertices)
        valid_mask.assign(num_vertices, 255);

    std::vector<unsigned char> valid_eroded(num_vertices, 0);
    for (int z = 2; z < height - 2; ++z)
    {
        for (int x = 2; x < width - 2; ++x)
        {
            bool ok = true;
            for (int dz = -2; dz <= 2 && ok; ++dz)
                for (int dx = -2; dx <= 2; ++dx)
                    if (valid_mask[static_cast<size_t>(z + dz) * static_cast<size_t>(width) + static_cast<size_t>(x + dx)] == 0)
                    { ok = false; break; }
            if (ok)
                valid_eroded[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)] = 1;
        }
    }

    std::vector<unsigned char> in_asph;
    std::vector<float> w_g_raw;
    std::vector<float> dist_to_sec;
    std::vector<float> h_road;
    std::vector<float> h_road_extrap;
    PrepareRoadsAndSmoothTerrainFromMemory(
        heights_orig, width, height, grid_spacing,
        splat0_rgba, sp_w, sp_h,
        splat1_rgba, sp_w, sp_h,
        valid_mask, valid_eroded,
        g_TerrainAsphaltMask, in_asph, w_g_raw, dist_to_sec,
        g_TerrainRecessFactor, h_road, h_road_extrap
    );

    float half_w = 0.5f * g_TerrainWorldWidth;
    float half_h = 0.5f * g_TerrainWorldDepth;

    std::unordered_map<uint64_t, EdgeCrossInfo> edge_cache;
    edge_cache.reserve(static_cast<size_t>(width + height) * 8);
    std::vector<DirectedCurbEdge> curb_edges;
    curb_edges.reserve(static_cast<size_t>(width + height) * 4);

    auto get_or_create_cross_meta = [&](int x0, int z0, int x1, int z1, uint64_t& out_key) -> EdgeCrossInfo {
        if (x0 > x1 || z0 > z1) { std::swap(x0, x1); std::swap(z0, z1); }
        out_key = MakeGridEdgeKey(x0, z0, x1, z1);
        auto it = edge_cache.find(out_key);
        if (it != edge_cache.end())
            return it->second;
        size_t ia = static_cast<size_t>(z0) * static_cast<size_t>(width) + static_cast<size_t>(x0);
        size_t ib = static_cast<size_t>(z1) * static_cast<size_t>(width) + static_cast<size_t>(x1);
        float sa = g_TerrainAsphaltMask[ia];
        float sb = g_TerrainAsphaltMask[ib];
        float den = sb - sa;
        float t = (std::fabs(den) < 1e-6f) ? 0.5f : (kAsphaltIso - sa) / den;
        t = std::max(0.02f, std::min(0.98f, t));
        float fx = static_cast<float>(x0) + t * static_cast<float>(x1 - x0);
        float fz = static_cast<float>(z0) + t * static_cast<float>(z1 - z0);
        float px = fx * grid_spacing - half_w;
        float pz = fz * grid_spacing - half_h;
        EdgeCrossInfo info;
        info.v_top_idx = 0; info.v_bot_idx = 0;
        info.pos_xz = glm::vec2(px, pz);
        info.h_curb = SampleHeightGridBilinear(h_road_extrap, width, height, grid_spacing, px, pz);
        info.recess = g_TerrainRecessFactor[ia] * (1.0f - t) + g_TerrainRecessFactor[ib] * t;
        info.gx0 = x0; info.gz0 = z0; info.gx1 = x1; info.gz1 = z1;
        edge_cache[out_key] = info;
        return info;
    };

    for (int z = 0; z < height - 1; ++z)
    {
        for (int x = 0; x < width - 1; ++x)
        {
            size_t i00 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i10 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            size_t i01 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i11 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            if (valid_mask[i00] == 0 && valid_mask[i10] == 0 && valid_mask[i01] == 0 && valid_mask[i11] == 0)
                continue;
            const size_t ccw[4] = { i00, i01, i11, i10 };
            const int cx[4] = { x, x, x + 1, x + 1 };
            const int cz[4] = { z, z + 1, z + 1, z };
            bool in_c[4];
            for (int k = 0; k < 4; ++k) in_c[k] = (in_asph[ccw[k]] > 0);
            if (in_c[0] == in_c[1] && in_c[1] == in_c[2] && in_c[2] == in_c[3])
                continue;
            bool allow_curb = (valid_eroded[i00] > 0 && valid_eroded[i10] > 0 &&
                               valid_eroded[i01] > 0 && valid_eroded[i11] > 0) &&
                              (dist_to_sec[i00] > 1.2f && dist_to_sec[i10] > 1.2f &&
                               dist_to_sec[i01] > 1.2f && dist_to_sec[i11] > 1.2f);
            bool has_cross[4] = { false, false, false, false };
            EdgeCrossInfo ec[4];
            uint64_t ek[4] = { 0, 0, 0, 0 };
            int num_cross = 0;
            for (int k = 0; k < 4; ++k)
            {
                int kn = (k + 1) & 3;
                if (in_c[k] != in_c[kn])
                {
                    has_cross[k] = true;
                    ec[k] = get_or_create_cross_meta(cx[k], cz[k], cx[kn], cz[kn], ek[k]);
                    num_cross++;
                }
            }
            if (num_cross == 2 && allow_curb)
            {
                int exit_e = -1, enter_e = -1;
                for (int k = 0; k < 4; ++k)
                    if (has_cross[k]) { if (in_c[k]) exit_e = k; else enter_e = k; }
                if (exit_e >= 0 && enter_e >= 0)
                    curb_edges.push_back({ ek[exit_e], ek[enter_e], ec[exit_e].pos_xz, ec[enter_e].pos_xz });
            }
            else if (num_cross == 4 && allow_curb)
            {
                float s_center = 0.25f * (g_TerrainAsphaltMask[i00] + g_TerrainAsphaltMask[i10] +
                                          g_TerrainAsphaltMask[i01] + g_TerrainAsphaltMask[i11]);
                bool center_in = (s_center >= kAsphaltIso);
                for (int k = 0; k < 4; ++k)
                {
                    if ((center_in && !in_c[k]) || (!center_in && in_c[k]))
                    {
                        int prev_e = (k + 3) & 3;
                        int curr_e = k;
                        if (center_in) curb_edges.push_back({ ek[prev_e], ek[curr_e], ec[prev_e].pos_xz, ec[curr_e].pos_xz });
                        else           curb_edges.push_back({ ek[curr_e], ek[prev_e], ec[curr_e].pos_xz, ec[prev_e].pos_xz });
                    }
                }
            }
        }
    }

    std::unordered_set<uint64_t> curbed_edge_keys;
    curbed_edge_keys.reserve(curb_edges.size() * 2);
    for (size_t i = 0; i < curb_edges.size(); ++i)
    {
        curbed_edge_keys.insert(curb_edges[i].k0);
        curbed_edge_keys.insert(curb_edges[i].k1);
    }

    std::vector<CurbChain> chains;
    if (!curb_edges.empty())
    {
        std::unordered_map<uint64_t, std::vector<int>> out_adj;
        std::unordered_map<uint64_t, int> in_deg;
        out_adj.reserve(curb_edges.size());
        in_deg.reserve(curb_edges.size());
        for (size_t i = 0; i < curb_edges.size(); ++i)
        {
            out_adj[curb_edges[i].k0].push_back(static_cast<int>(i));
            in_deg[curb_edges[i].k1] += 1;
            if (in_deg.find(curb_edges[i].k0) == in_deg.end())
                in_deg[curb_edges[i].k0] = 0;
        }
        std::vector<unsigned char> used(curb_edges.size(), 0);
        auto trace_chain = [&](int start_e) {
            std::vector<uint64_t> keys;
            std::vector<glm::vec2> pts;
            uint64_t start_k = curb_edges[start_e].k0;
            keys.push_back(start_k);
            pts.push_back(curb_edges[start_e].p0);
            int cur_e = start_e;
            bool closed = false;
            while (cur_e >= 0 && !used[cur_e])
            {
                used[cur_e] = 1;
                uint64_t next_k = curb_edges[cur_e].k1;
                keys.push_back(next_k);
                pts.push_back(curb_edges[cur_e].p1);
                if (next_k == start_k) { closed = true; break; }
                int nxt = -1;
                auto adj_it = out_adj.find(next_k);
                if (adj_it != out_adj.end())
                    for (int cand : adj_it->second)
                        if (!used[cand]) { nxt = cand; break; }
                cur_e = nxt;
            }
            if (keys.size() >= 2)
            {
                size_t M = keys.size();
                size_t num_u = closed ? (M - 1) : M;
                std::vector<float> y_curb(M, 0.0f);
                for (size_t k = 0; k < M; ++k) y_curb[k] = edge_cache[keys[k]].h_curb;
                std::vector<float> y_tmp(num_u);
                for (int pass = 0; pass < 12; ++pass)
                {
                    for (size_t k = 0; k < num_u; ++k)
                    {
                        if (!closed && (k == 0 || k + 1 == num_u)) { y_tmp[k] = y_curb[k]; continue; }
                        size_t kp = (k + num_u - 1) % num_u;
                        size_t kn = (k + 1) % num_u;
                        y_tmp[k] = 0.25f * y_curb[kp] + 0.50f * y_curb[k] + 0.25f * y_curb[kn];
                    }
                    for (size_t k = 0; k < num_u; ++k) y_curb[k] = y_tmp[k];
                }
                for (size_t k = 0; k < num_u; ++k) edge_cache[keys[k]].h_curb = y_curb[k];
                if (closed) y_curb[M - 1] = y_curb[0];
                chains.push_back({ std::move(keys), std::move(pts), std::move(y_curb), closed });
            }
        };
        for (size_t i = 0; i < curb_edges.size(); ++i)
            if (!used[i] && in_deg[curb_edges[i].k0] == 0) trace_chain(static_cast<int>(i));
        for (size_t i = 0; i < curb_edges.size(); ++i)
            if (!used[i]) trace_chain(static_cast<int>(i));
    }

    std::vector<float> h_base = heights_orig;
    for (size_t i = 0; i < num_vertices; ++i)
        if (in_asph[i] || (w_g_raw[i] >= kAsphaltIso && valid_mask[i] > 0))
            h_base[i] = h_road[i];

    std::vector<float> seed_sum(num_vertices, 0.0f);
    std::vector<int>   seed_cnt(num_vertices, 0);
    for (auto it = edge_cache.begin(); it != edge_cache.end(); ++it)
    {
        const EdgeCrossInfo& ec = it->second;
        size_t ia = static_cast<size_t>(ec.gz0) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx0);
        size_t ib = static_cast<size_t>(ec.gz1) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx1);
        if (in_asph[ia]) { seed_sum[ia] += ec.h_curb; seed_cnt[ia] += 1; }
        if (in_asph[ib]) { seed_sum[ib] += ec.h_curb; seed_cnt[ib] += 1; }
    }

    std::vector<float> dist(num_vertices, 1e9f);
    std::vector<float> y_ref(num_vertices, 0.0f);
    std::vector<size_t> active_wave, next_wave, halo_pixels;
    std::vector<unsigned char> in_halo(num_vertices, 0);
    for (int z = 0; z < height; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);
            if (!in_asph[idx]) continue;
            dist[idx] = 0.0f;
            y_ref[idx] = (seed_cnt[idx] > 0) ? (seed_sum[idx] / static_cast<float>(seed_cnt[idx])) : h_road[idx];
            bool near_out = false;
            for (int dz = -1; dz <= 1 && !near_out; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nx >= width || nz < 0 || nz >= height) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (!in_asph[nidx] && valid_mask[nidx] > 0) { near_out = true; break; }
                }
            if (near_out) active_wave.push_back(idx);
        }
    }
    for (int ring = 0; ring < 6 && !active_wave.empty(); ++ring)
    {
        next_wave.clear();
        for (size_t cur : active_wave)
        {
            int cx = static_cast<int>(cur % static_cast<size_t>(width));
            int cz = static_cast<int>(cur / static_cast<size_t>(width));
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (dx == 0 && dz == 0) continue;
                    int nx = cx + dx, nz = cz + dz;
                    if (nx < 0 || nx >= width || nz < 0 || nz >= height) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (in_asph[nidx] || valid_mask[nidx] == 0) continue;
                    float step = ((dx != 0 && dz != 0) ? 1.41421356f : 1.0f) * grid_spacing;
                    float nd = dist[cur] + step;
                    if (nd <= 4.5f && nd + 1e-5f < dist[nidx])
                    {
                        if (!in_halo[nidx]) { in_halo[nidx] = 1; halo_pixels.push_back(nidx); }
                        dist[nidx] = nd;
                        y_ref[nidx] = y_ref[cur];
                        next_wave.push_back(nidx);
                    }
                }
        }
        active_wave.swap(next_wave);
    }
    std::vector<float> y_ref_next = y_ref;
    for (int p = 0; p < 6; ++p)
    {
        for (size_t q : halo_pixels)
        {
            int qx = static_cast<int>(q % static_cast<size_t>(width));
            int qz = static_cast<int>(q / static_cast<size_t>(width));
            double sum = 0.0; int cnt = 0;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = qx + dx, nz = qz + dz;
                    if (nx < 0 || nx >= width || nz < 0 || nz >= height) continue;
                    size_t nidx = static_cast<size_t>(nz) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                    if (in_asph[nidx] || in_halo[nidx]) { sum += static_cast<double>(y_ref[nidx]); cnt++; }
                }
            if (cnt > 0) y_ref_next[q] = static_cast<float>(sum / static_cast<double>(cnt));
        }
        y_ref.swap(y_ref_next);
    }
    for (size_t q : halo_pixels)
    {
        int qx = static_cast<int>(q % static_cast<size_t>(width));
        int qz = static_cast<int>(q / static_cast<size_t>(width));
        float dx = 0.0f, dy = 0.0f;
        bool has_L = (qx > 0 && !in_asph[q - 1] && valid_mask[q - 1] > 0);
        bool has_R = (qx < width - 1 && !in_asph[q + 1] && valid_mask[q + 1] > 0);
        if (has_L && has_R) dx = (heights_orig[q + 1] - heights_orig[q - 1]) / (2.0f * grid_spacing);
        else if (has_R)     dx = (heights_orig[q + 1] - heights_orig[q]) / grid_spacing;
        else if (has_L)     dx = (heights_orig[q] - heights_orig[q - 1]) / grid_spacing;
        bool has_U = (qz > 0 && !in_asph[q - width] && valid_mask[q - width] > 0);
        bool has_D = (qz < height - 1 && !in_asph[q + width] && valid_mask[q + width] > 0);
        if (has_U && has_D) dy = (heights_orig[q + width] - heights_orig[q - width]) / (2.0f * grid_spacing);
        else if (has_D)     dy = (heights_orig[q + width] - heights_orig[q]) / grid_spacing;
        else if (has_U)     dy = (heights_orig[q] - heights_orig[q - width]) / grid_spacing;
        float grad_orig = std::hypot(dx, dy);
        float dh = heights_orig[q] - y_ref[q];
        float slope_mag = std::max(grad_orig / 0.22f, std::fabs(dh) / 0.35f);
        float is_slope = Smoothstep(0.45f, 1.0f, slope_mag);
        float R = 4.0f * (1.0f - is_slope) + 1.1f * is_slope;
        float u = std::max(0.0f, std::min(1.0f, dist[q] / R));
        float w_level = 1.0f - (3.0f * u * u - 2.0f * u * u * u);
        h_base[q] = heights_orig[q] * (1.0f - w_level) + y_ref[q] * w_level;
    }

    g_TerrainHeightsBase = h_base;
    g_TerrainInAsph      = in_asph;
    for (size_t i = 0; i < num_vertices; ++i)
        g_TerrainHeights[i] = in_asph[i] ? (g_TerrainHeightsBase[i] - kCurbHeight * g_TerrainRecessFactor[i]) : g_TerrainHeightsBase[i];

    PreparedHeightmapData result;
    result.object_name = g_TerrainObjectName;
    std::vector<glm::vec3> normals_in(num_vertices), normals_out(num_vertices);
    result.vertices.resize(num_vertices);

    const float minval = std::numeric_limits<float>::lowest();
    const float maxval = std::numeric_limits<float>::max();
    glm::vec3 bbox_min(maxval), bbox_max(minval);

    auto compute_grid_normal = [&](const std::vector<float>& grid, int x, int z) -> glm::vec3 {
        int xL = std::max(0, x - 1), xR = std::min(width - 1, x + 1);
        int zU = std::max(0, z - 1), zD = std::min(height - 1, z + 1);
        float hL = grid[static_cast<size_t>(z)  * static_cast<size_t>(width) + static_cast<size_t>(xL)];
        float hR = grid[static_cast<size_t>(z)  * static_cast<size_t>(width) + static_cast<size_t>(xR)];
        float hU = grid[static_cast<size_t>(zU) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        float hD = grid[static_cast<size_t>(zD) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        glm::vec4 n(hL - hR, 2.0f * grid_spacing, hU - hD, 0.0f);
        n = n / norm(n);
        return glm::vec3(n.x, n.y, n.z);
    };

    for (int z = 0; z < height; ++z)
    {
        float vz = static_cast<float>(z) * grid_spacing - half_h;
        float v  = (static_cast<float>(z) / static_cast<float>(height - 1)) * uv_tile;
        for (int x = 0; x < width; ++x)
        {
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);
            float vx = static_cast<float>(x) * grid_spacing - half_w;
            float vy = g_TerrainHeights[idx];
            float u  = (static_cast<float>(x) / static_cast<float>(width - 1)) * uv_tile;
            normals_in[idx]  = compute_grid_normal(h_road_extrap, x, z);
            normals_out[idx] = compute_grid_normal(g_TerrainHeightsBase, x, z);
            result.vertices[idx].position = glm::vec3(vx, vy, vz);
            result.vertices[idx].normal   = in_asph[idx] ? normals_in[idx] : normals_out[idx];
            result.vertices[idx].uv       = glm::vec2(u, v);
            float cut_w = (dist_to_sec[idx] >= 2.5f) ? 1.0f : Smoothstep(1.2f, 2.5f, dist_to_sec[idx]);
            result.vertices[idx].zone = in_asph[idx] ? cut_w : -cut_w;
            if (valid_mask[idx] > 0)
            {
                bbox_min = glm::min(bbox_min, result.vertices[idx].position);
                bbox_max = glm::max(bbox_max, result.vertices[idx].position);
            }
        }
    }

    for (auto it = edge_cache.begin(); it != edge_cache.end(); ++it)
    {
        EdgeCrossInfo& ec = it->second;
        if (curbed_edge_keys.find(it->first) == curbed_edge_keys.end())
            ec.recess = 0.0f;
        size_t ia = static_cast<size_t>(ec.gz0) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx0);
        size_t ib = static_cast<size_t>(ec.gz1) * static_cast<size_t>(width) + static_cast<size_t>(ec.gx1);
        float sa = g_TerrainAsphaltMask[ia], sb = g_TerrainAsphaltMask[ib], den = sb - sa;
        float t = (std::fabs(den) < 1e-6f) ? 0.5f : (kAsphaltIso - sa) / den;
        t = std::max(0.02f, std::min(0.98f, t));
        float fx = static_cast<float>(ec.gx0) + t * static_cast<float>(ec.gx1 - ec.gx0);
        float fz = static_cast<float>(ec.gz0) + t * static_cast<float>(ec.gz1 - ec.gz0);
        float u_c = (fx / static_cast<float>(width - 1)) * uv_tile;
        float v_c = (fz / static_cast<float>(height - 1)) * uv_tile;
        float cut_c = (dist_to_sec[ia] * (1.0f - t) + dist_to_sec[ib] * t >= 2.5f) ? 1.0f : Smoothstep(1.2f, 2.5f, dist_to_sec[ia] * (1.0f - t) + dist_to_sec[ib] * t);
        glm::vec3 n_in_c  = normals_in[ia]  * (1.0f - t) + normals_in[ib]  * t;
        glm::vec3 n_out_c = normals_out[ia] * (1.0f - t) + normals_out[ib] * t;
        float ni_len = std::sqrt(n_in_c.x*n_in_c.x + n_in_c.y*n_in_c.y + n_in_c.z*n_in_c.z);
        if (ni_len > 1e-6f) n_in_c /= ni_len;
        float no_len = std::sqrt(n_out_c.x*n_out_c.x + n_out_c.y*n_out_c.y + n_out_c.z*n_out_c.z);
        if (no_len > 1e-6f) n_out_c /= no_len;
        float y_bot = ec.h_curb - kCurbHeight * ec.recess;
        ec.v_top_idx = static_cast<GLuint>(result.vertices.size());
        result.vertices.push_back({ glm::vec3(ec.pos_xz.x, ec.h_curb, ec.pos_xz.y), n_out_c, glm::vec2(u_c, v_c), -cut_c });
        ec.v_bot_idx = static_cast<GLuint>(result.vertices.size());
        result.vertices.push_back({ glm::vec3(ec.pos_xz.x, y_bot, ec.pos_xz.y), n_in_c, glm::vec2(u_c, v_c), cut_c });
    }

    result.indices.reserve(num_vertices * 6 + static_cast<size_t>(width + height) * 16);
    for (int z = 0; z < height - 1; ++z)
    {
        for (int x = 0; x < width - 1; ++x)
        {
            size_t i00 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i10 = static_cast<size_t>(z)     * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            size_t i01 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x);
            size_t i11 = static_cast<size_t>(z + 1) * static_cast<size_t>(width) + static_cast<size_t>(x + 1);
            if (valid_mask[i00] == 0 && valid_mask[i10] == 0 && valid_mask[i01] == 0 && valid_mask[i11] == 0)
                continue;
            const GLuint ccw_v[4] = { static_cast<GLuint>(i00), static_cast<GLuint>(i01), static_cast<GLuint>(i11), static_cast<GLuint>(i10) };
            const int cx[4] = { x, x, x + 1, x + 1 };
            const int cz[4] = { z, z + 1, z + 1, z };
            bool in_c[4];
            for (int k = 0; k < 4; ++k) in_c[k] = (in_asph[ccw_v[k]] > 0);
            int num_in = (in_c[0]?1:0) + (in_c[1]?1:0) + (in_c[2]?1:0) + (in_c[3]?1:0);
            if (num_in == 0 || num_in == 4)
            {
                EmitUpwardTriangle(result.indices, result.vertices, static_cast<GLuint>(i00), static_cast<GLuint>(i01), static_cast<GLuint>(i10));
                EmitUpwardTriangle(result.indices, result.vertices, static_cast<GLuint>(i10), static_cast<GLuint>(i01), static_cast<GLuint>(i11));
                continue;
            }
            bool has_cross[4] = { false, false, false, false };
            EdgeCrossInfo ec[4];
            int num_cross = 0;
            for (int k = 0; k < 4; ++k)
            {
                int kn = (k + 1) & 3;
                if (in_c[k] != in_c[kn]) { uint64_t dummy; has_cross[k] = true; ec[k] = get_or_create_cross_meta(cx[k], cz[k], cx[kn], cz[kn], dummy); num_cross++; }
            }
            if (num_cross == 2)
            {
                std::vector<GLuint> poly_in, poly_out;
                for (int k = 0; k < 4; ++k)
                {
                    if (in_c[k]) poly_in.push_back(ccw_v[k]); else poly_out.push_back(ccw_v[k]);
                    if (has_cross[k]) { poly_in.push_back(ec[k].v_bot_idx); poly_out.push_back(ec[k].v_top_idx); }
                }
                for (size_t t = 1; t + 1 < poly_in.size(); ++t) EmitUpwardTriangle(result.indices, result.vertices, poly_in[0], poly_in[t], poly_in[t + 1]);
                for (size_t t = 1; t + 1 < poly_out.size(); ++t) EmitUpwardTriangle(result.indices, result.vertices, poly_out[0], poly_out[t], poly_out[t + 1]);
            }
            else if (num_cross == 4)
            {
                float s_center = 0.25f * (g_TerrainAsphaltMask[i00] + g_TerrainAsphaltMask[i10] + g_TerrainAsphaltMask[i01] + g_TerrainAsphaltMask[i11]);
                bool center_in = (s_center >= kAsphaltIso);
                float fx_c = static_cast<float>(x) + 0.5f, fz_c = static_cast<float>(z) + 0.5f;
                float px_c = fx_c * grid_spacing - half_w, pz_c = fz_c * grid_spacing - half_h;
                float h_c_base = SampleHeightGridBilinear(h_road_extrap, width, height, grid_spacing, px_c, pz_c);
                float rf_c = SampleHeightGridBilinear(g_TerrainRecessFactor, width, height, grid_spacing, px_c, pz_c);
                float h_c_y = center_in ? (h_c_base - kCurbHeight * rf_c) : h_c_base;
                glm::vec3 n_c = 0.25f * (center_in ? (normals_in[i00]+normals_in[i10]+normals_in[i01]+normals_in[i11]) : (normals_out[i00]+normals_out[i10]+normals_out[i01]+normals_out[i11]));
                float nl = std::sqrt(n_c.x*n_c.x + n_c.y*n_c.y + n_c.z*n_c.z);
                if (nl > 1e-6f) n_c /= nl;
                GLuint v_center = static_cast<GLuint>(result.vertices.size());
                result.vertices.push_back({ glm::vec3(px_c, h_c_y, pz_c), n_c, glm::vec2((fx_c / static_cast<float>(width - 1)) * uv_tile, (fz_c / static_cast<float>(height - 1)) * uv_tile), center_in ? 1.0f : -1.0f });
                for (int k = 0; k < 4; ++k)
                {
                    int prev_e = (k + 3) & 3, curr_e = k;
                    if (in_c[k] == center_in)
                    {
                        GLuint v_prev = center_in ? ec[prev_e].v_bot_idx : ec[prev_e].v_top_idx;
                        GLuint v_curr = center_in ? ec[curr_e].v_bot_idx : ec[curr_e].v_top_idx;
                        EmitUpwardTriangle(result.indices, result.vertices, v_center, v_prev, ccw_v[k]);
                        EmitUpwardTriangle(result.indices, result.vertices, v_center, ccw_v[k], v_curr);
                    }
                    else
                    {
                        GLuint v_prev_out = center_in ? ec[prev_e].v_top_idx : ec[prev_e].v_bot_idx;
                        GLuint v_curr_out = center_in ? ec[curr_e].v_top_idx : ec[curr_e].v_bot_idx;
                        EmitUpwardTriangle(result.indices, result.vertices, v_prev_out, ccw_v[k], v_curr_out);
                        GLuint v_prev_c = center_in ? ec[prev_e].v_bot_idx : ec[prev_e].v_top_idx;
                        GLuint v_curr_c = center_in ? ec[curr_e].v_bot_idx : ec[curr_e].v_top_idx;
                        EmitUpwardTriangle(result.indices, result.vertices, v_center, v_prev_c, v_curr_c);
                    }
                }
            }
        }
    }

    result.bbox_min = bbox_min;
    result.bbox_max = bbox_max;
    BuildTerrainChunksCPU(result, valid_mask, width, height, grid_spacing);
    result.curbs    = PrepareRoadCurbsMeshCPU(chains, h_road_extrap, g_TerrainRecessFactor, width, height, grid_spacing);
    result.valid    = true;
    UploadHeightmapGPU(result);
}

void DrawTerrain(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cam_pos,
    bool             reduced_detail,
    bool             water_reflection
)
{
    if (g_has_terrain_pbr_maps_uniform >= 0)
    {
        const bool use_pbr = g_HasTerrainPbrMaps && g_TerrainPbrEnabled && !reduced_detail && !water_reflection;
        glUniform1i(g_has_terrain_pbr_maps_uniform, use_pbr ? 1 : 0);
    }

    if (g_TerrainVAO == 0 || g_TerrainChunks.empty())
    {
        DrawVirtualObject("terrain");
        return;
    }

    // Extrai os 6 planos do frustum (Gribb & Hartmann) em aritmética pura sobre VP = projection * view
    const glm::mat4 vp = projection * view;
    const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

    glm::vec4 planes[6] = {
        row3 + row0, // Esquerda
        row3 - row0, // Direita
        row3 + row1, // Inferior
        row3 - row1, // Superior
        row3 + row2, // Near
        row3 - row2  // Far
    };
    for (int p = 0; p < 6; ++p)
    {
        const float len = std::sqrt(planes[p].x * planes[p].x + planes[p].y * planes[p].y + planes[p].z * planes[p].z);
        if (len > 1e-6f)
            planes[p] /= len;
    }

    static std::vector<GLsizei>     s_counts;
    static std::vector<const void*> s_offsets;
    s_counts.clear();
    s_offsets.clear();

    const float kMirrorMaxDist2 = 420.0f * 420.0f;
    const float kWaterLod1Dist2 = 260.0f * 260.0f;
    const float kLod0Dist2      = 220.0f * 220.0f;
    const float kLod1Dist2      = 500.0f * 500.0f;

    for (size_t i = 0; i < g_TerrainChunks.size(); ++i)
    {
        const TerrainChunk& ch = g_TerrainChunks[i];

        // Frustum culling AABB (p-vertex)
        bool visible = true;
        for (int p = 0; p < 6; ++p)
        {
            const glm::vec4& pl = planes[p];
            const float px = (pl.x >= 0.0f) ? ch.bbox_max.x : ch.bbox_min.x;
            const float py = (pl.y >= 0.0f) ? ch.bbox_max.y : ch.bbox_min.y;
            const float pz = (pl.z >= 0.0f) ? ch.bbox_max.z : ch.bbox_min.z;
            if (pl.x * px + pl.y * py + pl.z * pz + pl.w < 0.0f)
            {
                visible = false;
                break;
            }
        }
        if (!visible)
            continue;

        // Distância horizontal mínima da câmera à AABB do chunk
        const float dx = std::max(0.0f, std::max(ch.bbox_min.x - cam_pos.x, cam_pos.x - ch.bbox_max.x));
        const float dz = std::max(0.0f, std::max(ch.bbox_min.z - cam_pos.z, cam_pos.z - ch.bbox_max.z));
        const float dist2 = dx * dx + dz * dz;

        int lod = 2;
        if (reduced_detail)
        {
            if (dist2 > kMirrorMaxDist2)
                continue;
            lod = 2;
        }
        else if (water_reflection)
        {
            lod = (dist2 < kWaterLod1Dist2) ? 1 : 2;
        }
        else
        {
            if (dist2 < kLod0Dist2)      lod = 0;
            else if (dist2 < kLod1Dist2) lod = 1;
            else                         lod = 2;
        }

        if (ch.num_indices[lod] <= 0)
            continue;

        s_counts.push_back(ch.num_indices[lod]);
        s_offsets.push_back(reinterpret_cast<const void*>(ch.first_index[lod] * sizeof(GLuint)));
    }

    if (s_counts.empty())
        return;

    glBindVertexArray(g_TerrainVAO);
    glMultiDrawElements(
        GL_TRIANGLES,
        s_counts.data(),
        GL_UNSIGNED_INT,
        s_offsets.data(),
        static_cast<GLsizei>(s_counts.size())
    );
    glBindVertexArray(0);
}

void BuildHeightmapAndAddToVirtualScene(
    const char* filename,
    const char* object_name,
    float       grid_spacing,
    float       min_altitude,
    float       delta_h,
    float       uv_tile,
    const char* mask_filename
)
{
    PreparedHeightmapData data = PrepareHeightmapCPU(
        filename, object_name, grid_spacing, min_altitude, delta_h, uv_tile, mask_filename);
    UploadHeightmapGPU(data);
}

// ----------------------------------------------------------------------------
// BuildTreeForestAndAddToVirtualScene()
// Carrega o modelo 3D de árvore (`data/trees/models/tree.obj`) e a lista de instâncias
// (`data/terrain/trees.txt`), pré-calculando a matriz Model de cada árvore
// exclusivamente com `Matrix_Translate`, `Matrix_Rotate_Y` e `Matrix_Scale`
// de `matrices.h`, e organizando as posições numa grade espacial 2D para
// renderização por Hardware Instancing (`glDrawElementsInstanced`) dentro
// de um raio configurável ao redor do ônibus.
// ----------------------------------------------------------------------------
struct PreparedForestSpecies
{
    std::string              id;
    float                    min_scale     = 0.85f;
    float                    max_scale     = 1.20f;
    float                    weight        = 1.0f;
    bool                     is_understory = false;
    PreparedObjMesh          mesh;
    std::vector<std::string> shape_names;
};

struct PreparedTreeForestData
{
    PreparedObjMesh                    tree_obj_mesh;
    std::vector<std::string>           trunk_shapes;
    std::vector<std::string>           canopy_shapes;
    std::vector<PreparedForestSpecies> species;
    std::vector<TreeInstanceData>      instances;
    SpatialGrid2D                      spatial_grid;
    bool                               loaded = false;
};

static uint32_t HashTreePos(float wx, float wz)
{
    int32_t ix = static_cast<int32_t>(std::floor(wx * 10.0f));
    int32_t iz = static_cast<int32_t>(std::floor(wz * 10.0f));
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iz) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float ComputeSpeciesScaleFactor(float wx, float wz, float min_scale, float max_scale)
{
    uint32_t h = HashTreePos(wx, wz);
    float t_sc = static_cast<float>((h >> 16) & 0xFFFFu) / 65535.0f;
    return min_scale + t_sc * (max_scale - min_scale);
}

static float ComputeTreeRenderScale(float base_scale, int sp_idx, float wx, float wz)
{
    if (sp_idx >= 0 && sp_idx < static_cast<int>(g_ForestSpecies.size()))
    {
        const ForestSpeciesData& sp = g_ForestSpecies[sp_idx];
        return base_scale * ComputeSpeciesScaleFactor(wx, wz, sp.min_scale, sp.max_scale);
    }
    return base_scale;
}

static PreparedTreeForestData PrepareTreeForestCPU(
    const char* obj_filename,
    const char* instances_filename
)
{
    PreparedTreeForestData result;

    std::ifstream inst_file(instances_filename);
    if (!inst_file.is_open())
    {
        printf("Aviso: Lista de arvores \"%s\" nao encontrada.\n", instances_filename);
        return result;
    }

    // Tenta carregar o catalogo multi-especie em data/trees/forest_catalog.txt
    float total_weight = 0.0f;
    {
        std::ifstream cat_file("../../data/trees/forest_catalog.txt");
        if (cat_file.is_open())
        {
            std::string cline;
            while (std::getline(cat_file, cline))
            {
                if (cline.empty() || cline[0] == '#')
                    continue;
                std::istringstream iss(cline);
                PreparedForestSpecies sp;
                std::string rel_path, cat_name;
                if (!(iss >> sp.id >> rel_path >> sp.min_scale >> sp.max_scale >> sp.weight))
                    continue;
                iss >> cat_name;
                sp.is_understory = (cat_name == "understory");
                if (sp.weight <= 0.0f)
                    continue;

                std::string full_obj = "../../" + rel_path;
                try
                {
                    ObjModel sp_model(full_obj.c_str());
                    ComputeNormals(&sp_model);
                    std::string prefix = "forest_" + sp.id + "::";
                    sp.mesh = PrepareObjMeshCPU(&sp_model, nullptr, true, prefix);
                    for (size_t s = 0; s < sp_model.shapes.size(); ++s)
                        sp.shape_names.push_back(prefix + sp_model.shapes[s].name);
                    if (!sp.shape_names.empty())
                    {
                        total_weight += sp.weight;
                        result.species.push_back(std::move(sp));
                    }
                }
                catch (const std::exception& e)
                {
                    printf("Aviso: falha ao carregar especie '%s': %s\n", sp.id.c_str(), e.what());
                }
            }
        }
    }

    // Carrega sempre o tree.obj leve (272 tris) como LOD distante (e fallback)
    {
        ObjModel treemodel(obj_filename);
        ComputeNormals(&treemodel);
        result.tree_obj_mesh = PrepareObjMeshCPU(&treemodel);

        for (size_t s = 0; s < treemodel.shapes.size(); ++s)
        {
            const std::string& sname = treemodel.shapes[s].name;
            if (sname.find("trunk") != std::string::npos || sname.find("bark") != std::string::npos || sname.find("cau") != std::string::npos)
                result.trunk_shapes.push_back(sname);
            else
                result.canopy_shapes.push_back(sname);
        }
    }

    std::string line;
    while (std::getline(inst_file, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream iss(line);
        float wx = 0.0f, wy = 0.0f, wz = 0.0f, scale = 1.0f, yaw = 0.0f;
        if (!(iss >> wx >> wy >> wz >> scale >> yaw))
            continue;

        // Ajusta a altura Y exatamente sobre a malha nivelada do terreno
        wy = GetTerrainHeight(wx, wz);

        int sp_idx = -1;
        float final_scale = scale;
        if (!result.species.empty() && total_weight > 0.0f)
        {
            uint32_t h = HashTreePos(wx, wz);
            float r = static_cast<float>(h & 0xFFFFu) / 65535.0f * total_weight;
            float acc = 0.0f;
            sp_idx = static_cast<int>(result.species.size()) - 1;
            for (size_t k = 0; k < result.species.size(); ++k)
            {
                acc += result.species[k].weight;
                if (r <= acc)
                {
                    sp_idx = static_cast<int>(k);
                    break;
                }
            }
            const auto& sp = result.species[sp_idx];
            final_scale = scale * ComputeSpeciesScaleFactor(wx, wz, sp.min_scale, sp.max_scale);
        }

        // Regra mandatória da disciplina: usar exclusivamente funções de matrices.h
        glm::mat4 M = Matrix_Translate(wx, wy, wz)
                    * Matrix_Rotate_Y(yaw)
                    * Matrix_Scale(final_scale, final_scale, final_scale);

        TreeInstanceData inst;
        inst.position      = glm::vec3(wx, wy, wz);
        inst.base_scale    = scale;
        inst.scale         = final_scale;
        inst.yaw           = yaw;
        inst.species_index = sp_idx;
        inst.model         = M;
        result.instances.push_back(inst);
    }

    if (result.instances.empty())
        return result;

    const std::vector<TreeInstanceData>& insts = result.instances;
    result.spatial_grid.Build(
        insts.size(),
        [&insts](size_t i) -> glm::vec2 {
            return glm::vec2(insts[i].position.x, insts[i].position.z);
        },
        64.0f
    );

    result.loaded = true;
    return result;
}

static void AttachInstanceMatrixAttribs(const std::set<GLuint>& vaos, GLuint vbo)
{
    for (std::set<GLuint>::const_iterator vao_it = vaos.begin(); vao_it != vaos.end(); ++vao_it)
    {
        glBindVertexArray(*vao_it);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        for (GLuint col = 0; col < 4; ++col)
        {
            const GLuint loc = 4 + col;
            glEnableVertexAttribArray(loc);
            glVertexAttribPointer(
                loc,
                4,
                GL_FLOAT,
                GL_FALSE,
                sizeof(glm::mat4),
                reinterpret_cast<const void*>(sizeof(glm::vec4) * col)
            );
            glVertexAttribDivisor(loc, 1);
        }
        glBindVertexArray(0);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void ReloadTreeImpostorShader()
{
    GLuint vs = LoadShader_Vertex("../../src/shaders/shader_tree_impostor_vertex.glsl");
    GLuint fs = LoadShader_Fragment("../../src/shaders/shader_tree_impostor_fragment.glsl");
    GLuint prog = CreateGpuProgram(vs, fs);
    if (prog == 0)
        return;
    if (g_TreeImpostorProgram != 0)
        glDeleteProgram(g_TreeImpostorProgram);
    g_TreeImpostorProgram = prog;

    g_ImpLocView        = glGetUniformLocation(prog, "view");
    g_ImpLocProj        = glGetUniformLocation(prog, "projection");
    g_ImpLocClipPlane   = glGetUniformLocation(prog, "clip_plane");
    g_ImpLocAtlas       = glGetUniformLocation(prog, "TreeImpostorAtlas");
    g_ImpLocMacroAlbedo = glGetUniformLocation(prog, "TerrainMacroAlbedo");
    g_ImpLocCamPos      = glGetUniformLocation(prog, "camera_position");
    g_ImpLocLodFade     = glGetUniformLocation(prog, "tree_lod_fade");
    g_ImpLocOuterFade   = glGetUniformLocation(prog, "tree_outer_fade");
    g_ImpLocFadeCenter  = glGetUniformLocation(prog, "tree_fade_center");
}

void DestroyTreeImpostors()
{
    if (g_TreeImpostorTexArray != 0) { glDeleteTextures(1, &g_TreeImpostorTexArray); g_TreeImpostorTexArray = 0; }
    if (g_TreeImpostorProgram != 0)  { glDeleteProgram(g_TreeImpostorProgram);   g_TreeImpostorProgram  = 0; }
    if (g_TreeImpostorVAO != 0)      { glDeleteVertexArrays(1, &g_TreeImpostorVAO); g_TreeImpostorVAO  = 0; }
    if (g_TreeImpostorQuadVBO != 0)  { glDeleteBuffers(1, &g_TreeImpostorQuadVBO); g_TreeImpostorQuadVBO = 0; }
    if (g_TreeImpostorInstVBO != 0)  { glDeleteBuffers(1, &g_TreeImpostorInstVBO); g_TreeImpostorInstVBO = 0; }
    g_TreeImpostorInstCap = 0;
}

static void BakeTreeImpostorAtlas()
{
    if (g_ForestSpecies.empty())
        return;

    DestroyTreeImpostors();

    // Calcula bounding box combinada real de cada espécie para preservar proporção e escala exatas
    for (size_t s = 0; s < g_ForestSpecies.size(); ++s)
    {
        ForestSpeciesData& sp = g_ForestSpecies[s];
        glm::vec3 bmin( 1e9f,  1e9f,  1e9f);
        glm::vec3 bmax(-1e9f, -1e9f, -1e9f);
        bool any_bbox = false;
        for (size_t k = 0; k < sp.shape_names.size(); ++k)
        {
            auto it = g_VirtualScene.find(sp.shape_names[k]);
            if (it == g_VirtualScene.end())
                continue;
            bmin = glm::min(bmin, it->second.bbox_min);
            bmax = glm::max(bmax, it->second.bbox_max);
            any_bbox = true;
        }
        if (any_bbox)
        {
            sp.bbox_min = bmin;
            sp.bbox_max = bmax;
        }
        const float max_xz = std::max(
            std::max(std::fabs(sp.bbox_min.x), std::fabs(sp.bbox_max.x)),
            std::max(std::fabs(sp.bbox_min.z), std::fabs(sp.bbox_max.z))
        );
        sp.impostor_half_w = std::max(0.5f, max_xz * 1.03f);
        sp.impostor_y_min  = sp.bbox_min.y;
        sp.impostor_y_max  = std::max(sp.bbox_min.y + 0.5f, sp.bbox_max.y * 1.03f);
    }

    const int kSize      = 256;
    const int kViews     = 2;
    const int total_layers = static_cast<int>(g_ForestSpecies.size()) * kViews;

    GLint prev_fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    GLint prev_viewport[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_VIEWPORT, prev_viewport);
    GLint prev_prog = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);

    glGenTextures(1, &g_TreeImpostorTexArray);
    glActiveTexture(GL_TEXTURE0 + kTreeImpostorTextureUnit);
    glBindSampler(kTreeImpostorTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_TreeImpostorTexArray);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_SRGB8_ALPHA8, kSize, kSize, total_layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    const char* vs_bake_src = R"glsl(
        #version 330 core
        layout (location = 0) in vec4 aPos;
        layout (location = 2) in vec2 aUv;
        uniform mat4 u_mvp;
        uniform float u_y_min;
        uniform float u_y_max;
        out vec2  v_uv;
        out float v_h_norm;
        void main()
        {
            gl_Position = u_mvp * aPos;
            v_uv        = aUv;
            v_h_norm    = clamp((aPos.y - u_y_min) / max(u_y_max - u_y_min, 0.1), 0.0, 1.0);
        }
    )glsl";

    const char* fs_bake_src = R"glsl(
        #version 330 core
        in vec2  v_uv;
        in float v_h_norm;
        uniform sampler2D MaterialDiffuseTex;
        uniform int       use_tex;
        uniform vec3      u_kd;
        out vec4 FragColor;
        void main()
        {
            vec3 albedo = u_kd;
            if (use_tex == 1)
            {
                vec4 tex = texture(MaterialDiffuseTex, v_uv);
                if (tex.a < 0.42)
                    discard;
                albedo *= tex.rgb;
            }
            float ao = mix(0.45, 1.08, smoothstep(0.0, 0.85, v_h_norm));
            FragColor = vec4(pow(max(albedo * ao, vec3(0.0)), vec3(1.0 / 2.2)), 1.0);
        }
    )glsl";

    auto compile_inline = [](GLenum t, const char* s) -> GLuint {
        GLuint sh = glCreateShader(t);
        glShaderSource(sh, 1, &s, nullptr);
        glCompileShader(sh);
        return sh;
    };
    GLuint vs_b = compile_inline(GL_VERTEX_SHADER, vs_bake_src);
    GLuint fs_b = compile_inline(GL_FRAGMENT_SHADER, fs_bake_src);
    GLuint bake_prog = glCreateProgram();
    glAttachShader(bake_prog, vs_b);
    glAttachShader(bake_prog, fs_b);
    glLinkProgram(bake_prog);
    glDeleteShader(vs_b);
    glDeleteShader(fs_b);

    const GLint loc_mvp   = glGetUniformLocation(bake_prog, "u_mvp");
    const GLint loc_ymin  = glGetUniformLocation(bake_prog, "u_y_min");
    const GLint loc_ymax  = glGetUniformLocation(bake_prog, "u_y_max");
    const GLint loc_tex   = glGetUniformLocation(bake_prog, "MaterialDiffuseTex");
    const GLint loc_usetx = glGetUniformLocation(bake_prog, "use_tex");
    const GLint loc_kd    = glGetUniformLocation(bake_prog, "u_kd");

    GLuint bake_fbo = 0, bake_depth = 0;
    glGenFramebuffers(1, &bake_fbo);
    glGenRenderbuffers(1, &bake_depth);
    glBindRenderbuffer(GL_RENDERBUFFER, bake_depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize, kSize);
    glBindFramebuffer(GL_FRAMEBUFFER, bake_fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, bake_depth);

    glViewport(0, 0, kSize, kSize);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    glUseProgram(bake_prog);
    glUniform1i(loc_tex, static_cast<GLint>(kMaterialTextureUnit));

    const float kHalfPi = 1.5707963267948966f;
    for (size_t s = 0; s < g_ForestSpecies.size(); ++s)
    {
        const ForestSpeciesData& sp = g_ForestSpecies[s];
        const float hw       = sp.impostor_half_w;
        const float y_min    = sp.impostor_y_min;
        const float y_max    = sp.impostor_y_max;
        const float y_mid    = 0.5f * (y_min + y_max);
        const float half_h   = 0.5f * (y_max - y_min);
        const float cam_dist = hw * 2.5f + 2.0f;

        const glm::mat4 V = Matrix_Camera_View(
            glm::vec4(0.0f, y_mid, cam_dist, 1.0f),
            glm::vec4(0.0f, 0.0f, -1.0f, 0.0f),
            glm::vec4(0.0f, 1.0f, 0.0f, 0.0f)
        );
        const glm::mat4 P = Matrix_Orthographic(-hw, hw, -half_h, half_h, -0.1f, -(cam_dist + hw * 2.5f + 2.0f));

        glUniform1f(loc_ymin, y_min);
        glUniform1f(loc_ymax, y_max);

        for (int v_idx = 0; v_idx < kViews; ++v_idx)
        {
            const int layer = static_cast<int>(s) * kViews + v_idx;
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, g_TreeImpostorTexArray, 0, layer);

            // Limpa com cor escura de folhagem e alfa 0 para evitar halo preto nos mipmaps
            glClearColor(0.14f, 0.21f, 0.09f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            const glm::mat4 M = (v_idx == 0) ? Matrix_Identity() : Matrix_Rotate_Y(kHalfPi);
            const glm::mat4 MVP = P * V * M;
            glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, glm::value_ptr(MVP));

            for (size_t k = 0; k < sp.shape_names.size(); ++k)
            {
                auto it = g_VirtualScene.find(sp.shape_names[k]);
                if (it == g_VirtualScene.end())
                    continue;
                const SceneObject& obj = it->second;
                glBindVertexArray(obj.vertex_array_object_id);

                if (obj.submeshes.empty())
                {
                    glUniform1i(loc_usetx, 0);
                    glUniform3f(loc_kd, 0.25f, 0.45f, 0.18f);
                    glDrawElements(
                        obj.rendering_mode,
                        static_cast<GLsizei>(obj.num_indices),
                        GL_UNSIGNED_INT,
                        reinterpret_cast<const void*>(obj.first_index * sizeof(GLuint))
                    );
                }
                else
                {
                    for (size_t sm_idx = 0; sm_idx < obj.submeshes.size(); ++sm_idx)
                    {
                        const SceneSubMesh& sm = obj.submeshes[sm_idx];
                        bool has_tex = false;
                        glm::vec3 kd(1.0f);
                        if (sm.material_index >= 0 && sm.material_index < static_cast<int>(g_SceneMaterials.size()))
                        {
                            const SceneMaterial& mat = g_SceneMaterials[sm.material_index];
                            kd = mat.Kd;
                            if (mat.diffuse_texture != 0)
                            {
                                BindSceneMaterialTexture(&mat);
                                has_tex = true;
                            }
                        }
                        glUniform1i(loc_usetx, has_tex ? 1 : 0);
                        glUniform3f(loc_kd, std::pow(kd.r, 2.2f), std::pow(kd.g, 2.2f), std::pow(kd.b, 2.2f));
                        glDrawElements(
                            obj.rendering_mode,
                            static_cast<GLsizei>(sm.num_indices),
                            GL_UNSIGNED_INT,
                            reinterpret_cast<const void*>(sm.first_index * sizeof(GLuint))
                        );
                    }
                }
                glBindVertexArray(0);
            }
        }
    }

    glActiveTexture(GL_TEXTURE0 + kTreeImpostorTextureUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_TreeImpostorTexArray);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    glDeleteFramebuffers(1, &bake_fbo);
    glDeleteRenderbuffers(1, &bake_depth);
    glDeleteProgram(bake_prog);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prev_fbo));
    glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
    glEnable(GL_CULL_FACE);
    glUseProgram(static_cast<GLuint>(prev_prog));
    glActiveTexture(GL_TEXTURE0);

    // Prepara shader e VAO instanciado dos impostors
    ReloadTreeImpostorShader();
    static const float kQuadVerts[12] = {
        -1.0f, 0.0f,
         1.0f, 0.0f,
         1.0f, 1.0f,
        -1.0f, 0.0f,
         1.0f, 1.0f,
        -1.0f, 1.0f
    };
    glGenVertexArrays(1, &g_TreeImpostorVAO);
    glGenBuffers(1, &g_TreeImpostorQuadVBO);
    glGenBuffers(1, &g_TreeImpostorInstVBO);

    glBindVertexArray(g_TreeImpostorVAO);
    glBindBuffer(GL_ARRAY_BUFFER, g_TreeImpostorQuadVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), reinterpret_cast<const void*>(0));

    glBindBuffer(GL_ARRAY_BUFFER, g_TreeImpostorInstVBO);
    glBufferData(GL_ARRAY_BUFFER, 256 * sizeof(TreeImpostorInstance), nullptr, GL_STREAM_DRAW);
    g_TreeImpostorInstCap = 256;

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(TreeImpostorInstance),
                          reinterpret_cast<const void*>(offsetof(TreeImpostorInstance, pos_scale)));
    glVertexAttribDivisor(1, 1);

    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(TreeImpostorInstance),
                          reinterpret_cast<const void*>(offsetof(TreeImpostorInstance, dim_layer)));
    glVertexAttribDivisor(2, 1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    printf("Tree impostor atlas baked: %zu especies (%d layers %dx%d SRGB8_ALPHA8).\n",
           g_ForestSpecies.size(), total_layers, kSize, kSize);
}

static void UploadTreeForestGPU(PreparedTreeForestData& data)
{
    if (!data.loaded || data.instances.empty())
        return;

    g_TreeInstances   = std::move(data.instances);
    g_TreeSpatialGrid = std::move(data.spatial_grid);

    for (size_t i = 0; i < g_ForestSpecies.size(); ++i)
    {
        if (g_ForestSpecies[i].instance_vbo != 0)
            glDeleteBuffers(1, &g_ForestSpecies[i].instance_vbo);
    }
    g_ForestSpecies.clear();

    if (g_TreeInstanceVBO != 0)
    {
        glDeleteBuffers(1, &g_TreeInstanceVBO);
        g_TreeInstanceVBO = 0;
    }

    if (!data.species.empty())
    {
        g_ForestSpecies.resize(data.species.size());

        for (size_t s = 0; s < data.species.size(); ++s)
        {
            UploadObjMeshGPU(data.species[s].mesh);
            ForestSpeciesData& sp = g_ForestSpecies[s];
            sp.id            = data.species[s].id;
            sp.min_scale     = data.species[s].min_scale;
            sp.max_scale     = data.species[s].max_scale;
            sp.weight        = data.species[s].weight;
            sp.is_understory = data.species[s].is_understory;
            sp.shape_names   = std::move(data.species[s].shape_names);
            sp.visible_matrices.reserve(256);

            glGenBuffers(1, &sp.instance_vbo);
            glBindBuffer(GL_ARRAY_BUFFER, sp.instance_vbo);
            glBufferData(GL_ARRAY_BUFFER, 64 * sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            std::set<GLuint> sp_vaos;
            for (size_t k = 0; k < sp.shape_names.size(); ++k)
            {
                auto it = g_VirtualScene.find(sp.shape_names[k]);
                if (it != g_VirtualScene.end())
                    sp_vaos.insert(it->second.vertex_array_object_id);
            }
            AttachInstanceMatrixAttribs(sp_vaos, sp.instance_vbo);
        }
    }

    UploadObjMeshGPU(data.tree_obj_mesh);

    g_TreeTrunkShapes  = std::move(data.trunk_shapes);
    g_TreeCanopyShapes = std::move(data.canopy_shapes);

    glGenBuffers(1, &g_TreeInstanceVBO);
    glBindBuffer(GL_ARRAY_BUFFER, g_TreeInstanceVBO);
    glBufferData(GL_ARRAY_BUFFER, g_TreeInstances.size() * sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);

    // Anexa o VBO de matrizes por instância (locations 4..7) a todos os VAOs distintos das shapes da árvore
    std::set<GLuint> tree_vaos;
    for (size_t i = 0; i < g_TreeTrunkShapes.size(); ++i)
    {
        auto it = g_VirtualScene.find(g_TreeTrunkShapes[i]);
        if (it != g_VirtualScene.end())
            tree_vaos.insert(it->second.vertex_array_object_id);
    }
    for (size_t i = 0; i < g_TreeCanopyShapes.size(); ++i)
    {
        auto it = g_VirtualScene.find(g_TreeCanopyShapes[i]);
        if (it != g_VirtualScene.end())
            tree_vaos.insert(it->second.vertex_array_object_id);
    }
    AttachInstanceMatrixAttribs(tree_vaos, g_TreeInstanceVBO);

    g_VisibleTreeMatrices.reserve(g_TreeInstances.size());
    g_VisibleImpostors.reserve(g_TreeInstances.size());
    g_TreeCullCacheValid = false;
    g_TreeLastRenderAll  = false;
    g_TreeLoaded = true;

    BakeTreeImpostorAtlas();

    printf("Floresta 3D carregada (%zu especies + Impostor 2D LOD, SpatialGrid %dx%d): %zu arvores, raio padrao %.0fm.\n",
           g_ForestSpecies.size(),
           g_TreeSpatialGrid.GetGridWidth(),
           g_TreeSpatialGrid.GetGridHeight(),
           g_TreeInstances.size(),
           g_TreeDrawRadius);
}

void BuildTreeForestAndAddToVirtualScene(
    const char* obj_filename,
    const char* instances_filename
)
{
    PreparedTreeForestData data = PrepareTreeForestCPU(obj_filename, instances_filename);
    UploadTreeForestGPU(data);
}

void DrawTreeForest(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cam_pos,
    const glm::vec3& center,
    float            radius,
    bool             reduced_detail,
    bool             water_reflection,
    const glm::vec4& clip_plane
)
{
    const bool multi_species = !g_ForestSpecies.empty();
    if (!g_TreeLoaded || g_TreeInstances.empty() || (!multi_species && g_TreeInstanceVBO == 0))
        return;

    const float effective_radius = (radius < 0.0f) ? g_TreeDrawRadius : radius;
    const bool  render_all       = (effective_radius <= 0.0f);

    // Extrai os 6 planos do frustum (Gribb & Hartmann) para descartar árvores fora da câmera
    const glm::mat4 vp = projection * view;
    const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);
    glm::vec4 planes[6] = {
        row3 + row0,
        row3 - row0,
        row3 + row1,
        row3 - row1,
        row3 + row2,
        row3 - row2
    };
    for (int p = 0; p < 6; ++p)
    {
        const float len = std::sqrt(planes[p].x * planes[p].x + planes[p].y * planes[p].y + planes[p].z * planes[p].z);
        if (len > 1e-6f)
            planes[p] /= len;
    }

    auto sphere_in_frustum = [&](const glm::vec3& c, float r) -> bool {
        for (int p = 0; p < 6; ++p)
        {
            if (planes[p].x * c.x + planes[p].y * c.y + planes[p].z * c.z + planes[p].w < -r)
                return false;
        }
        return true;
    };

    g_VisibleTreeMatrices.clear();
    g_VisibleImpostors.clear();
    for (size_t s = 0; s < g_ForestSpecies.size(); ++s)
        g_ForestSpecies[s].visible_matrices.clear();

    const bool  use_impostors = multi_species && (g_TreeImpostorTexArray != 0) && (g_TreeImpostorProgram != 0);
    const float lod_fade_start = (reduced_detail || water_reflection) ? 28.0f : 115.0f;
    const float lod_fade_end   = (reduced_detail || water_reflection) ? 44.0f : 155.0f;
    const float emit_3d_max    = lod_fade_end + 10.0f;
    const float emit_2d_min    = std::max(0.0f, lod_fade_start - 10.0f);
    const float emit_3d_max2   = emit_3d_max * emit_3d_max;
    const float emit_2d_min2   = emit_2d_min * emit_2d_min;
    const float understory_r   = (reduced_detail || water_reflection) ? 35.0f : 95.0f;
    const float understory_r2  = understory_r * understory_r;

    const float outer_fade_end   = render_all ? 1e6f : effective_radius;
    const float outer_fade_start = render_all ? 1e6f : std::max(0.0f, effective_radius - 35.0f);

    size_t visible_total = 0;
    auto push_tree = [&](size_t idx, float cam_dist_sq) {
        const TreeInstanceData& inst = g_TreeInstances[idx];
        const int sp_idx = inst.species_index;

        float half_w = 4.0f;
        float y_max  = 9.0f;
        bool  is_under = false;
        if (multi_species && sp_idx >= 0 && sp_idx < static_cast<int>(g_ForestSpecies.size()))
        {
            const ForestSpeciesData& sp = g_ForestSpecies[sp_idx];
            half_w   = sp.impostor_half_w;
            y_max    = sp.impostor_y_max;
            is_under = sp.is_understory;
        }

        const float sph_r = std::max(half_w, 0.5f * y_max) * inst.scale + 1.5f;
        const glm::vec3 sph_c(inst.position.x, inst.position.y + 0.5f * y_max * inst.scale, inst.position.z);
        if (!sphere_in_frustum(sph_c, sph_r))
            return;

        if (is_under && cam_dist_sq > understory_r2)
            return;

        if (multi_species && sp_idx >= 0 && sp_idx < static_cast<int>(g_ForestSpecies.size()))
        {
            ForestSpeciesData& sp = g_ForestSpecies[sp_idx];
            const bool want_3d = !use_impostors || (cam_dist_sq <= emit_3d_max2);
            const bool want_2d = use_impostors && (cam_dist_sq >= emit_2d_min2);

            if (want_3d)
                sp.visible_matrices.push_back(inst.model);

            if (want_2d)
            {
                const uint32_t h = HashTreePos(inst.position.x, inst.position.z);
                const int view_var = static_cast<int>(h & 1u);
                const int layer    = sp_idx * 2 + view_var;
                const float signed_layer = ((h & 2u) != 0u) ? -static_cast<float>(layer + 1) : static_cast<float>(layer + 1);

                TreeImpostorInstance imp;
                imp.pos_scale = glm::vec4(inst.position, inst.scale);
                imp.dim_layer = glm::vec4(sp.impostor_half_w, sp.impostor_y_min, sp.impostor_y_max, signed_layer);
                g_VisibleImpostors.push_back(imp);
            }

            if (want_3d || want_2d)
                ++visible_total;
            return;
        }

        g_VisibleTreeMatrices.push_back(inst.model);
        ++visible_total;
    };

    if (render_all)
    {
        for (size_t i = 0; i < g_TreeInstances.size(); ++i)
        {
            const float dx = g_TreeInstances[i].position.x - cam_pos.x;
            const float dz = g_TreeInstances[i].position.z - cam_pos.z;
            push_tree(i, dx * dx + dz * dz);
        }
    }
    else
    {
        g_TreeSpatialGrid.QueryRadius(
            center.x,
            center.z,
            effective_radius,
            [&](size_t idx, float /*grid_dist_sq*/)
            {
                const float dx = g_TreeInstances[idx].position.x - cam_pos.x;
                const float dz = g_TreeInstances[idx].position.z - cam_pos.z;
                push_tree(idx, dx * dx + dz * dz);
            }
        );
    }

    g_LastVisibleTreeCount = visible_total;

    if (multi_species)
    {
        for (size_t s = 0; s < g_ForestSpecies.size(); ++s)
        {
            ForestSpeciesData& sp = g_ForestSpecies[s];
            if (!sp.visible_matrices.empty())
            {
                glBindBuffer(GL_ARRAY_BUFFER, sp.instance_vbo);
                if (sp.visible_matrices.size() > sp.instance_vbo_capacity)
                {
                    sp.instance_vbo_capacity = sp.visible_matrices.size() + 64;
                    glBufferData(GL_ARRAY_BUFFER, sp.instance_vbo_capacity * sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);
                }
                glBufferSubData(GL_ARRAY_BUFFER, 0, sp.visible_matrices.size() * sizeof(glm::mat4), sp.visible_matrices.data());
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    if (!g_VisibleTreeMatrices.empty())
    {
        glBindBuffer(GL_ARRAY_BUFFER, g_TreeInstanceVBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, g_VisibleTreeMatrices.size() * sizeof(glm::mat4), g_VisibleTreeMatrices.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    if (multi_species)
    {
        glUniform1i(g_use_instancing_uniform, 1);
        glUniform1i(g_object_id_uniform, 22); // TREE_FOLIAGE
        if (g_tree_lod_fade_uniform >= 0)
            glUniform2f(g_tree_lod_fade_uniform, use_impostors ? lod_fade_start : 1e6f, use_impostors ? lod_fade_end : 1e6f);
        if (g_tree_outer_fade_uniform >= 0)
            glUniform2f(g_tree_outer_fade_uniform, outer_fade_start, outer_fade_end);
        if (g_tree_fade_center_uniform >= 0)
            glUniform3f(g_tree_fade_center_uniform, center.x, center.y, center.z);
        glDisable(GL_CULL_FACE);

        for (size_t s = 0; s < g_ForestSpecies.size(); ++s)
        {
            const ForestSpeciesData& sp = g_ForestSpecies[s];
            if (sp.visible_matrices.empty())
                continue;
            const GLsizei cnt = static_cast<GLsizei>(sp.visible_matrices.size());
            for (size_t k = 0; k < sp.shape_names.size(); ++k)
                DrawVirtualObjectInstancedWithMaterials(sp.shape_names[k].c_str(), cnt);
        }

        glUniform1i(g_use_instancing_uniform, 0);

        // Renderiza todas as árvores distantes em 1 único draw instanciado com impostor 2D por espécie
        if (!g_VisibleImpostors.empty() && g_TreeImpostorProgram != 0 && g_TreeImpostorTexArray != 0)
        {
            glBindBuffer(GL_ARRAY_BUFFER, g_TreeImpostorInstVBO);
            if (g_VisibleImpostors.size() > g_TreeImpostorInstCap)
            {
                g_TreeImpostorInstCap = g_VisibleImpostors.size() + 256;
                glBufferData(GL_ARRAY_BUFFER, g_TreeImpostorInstCap * sizeof(TreeImpostorInstance), nullptr, GL_STREAM_DRAW);
            }
            glBufferSubData(GL_ARRAY_BUFFER, 0, g_VisibleImpostors.size() * sizeof(TreeImpostorInstance), g_VisibleImpostors.data());
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            // Sol, luz ambiente e névoa vêm do LightingBlock já enviado no início da passada
            glUseProgram(g_TreeImpostorProgram);
            if (g_ImpLocView >= 0)       glUniformMatrix4fv(g_ImpLocView, 1, GL_FALSE, glm::value_ptr(view));
            if (g_ImpLocProj >= 0)       glUniformMatrix4fv(g_ImpLocProj, 1, GL_FALSE, glm::value_ptr(projection));
            if (g_ImpLocClipPlane >= 0)  glUniform4fv(g_ImpLocClipPlane, 1, glm::value_ptr(clip_plane));
            if (g_ImpLocCamPos >= 0)     glUniform4f(g_ImpLocCamPos, cam_pos.x, cam_pos.y, cam_pos.z, 1.0f);
            if (g_ImpLocLodFade >= 0)    glUniform2f(g_ImpLocLodFade, lod_fade_start, lod_fade_end);
            if (g_ImpLocOuterFade >= 0)  glUniform2f(g_ImpLocOuterFade, outer_fade_start, outer_fade_end);
            if (g_ImpLocFadeCenter >= 0) glUniform3f(g_ImpLocFadeCenter, center.x, center.y, center.z);

            glActiveTexture(GL_TEXTURE0 + kTreeImpostorTextureUnit);
            glBindSampler(kTreeImpostorTextureUnit, 0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, g_TreeImpostorTexArray);
            if (g_ImpLocAtlas >= 0)
                glUniform1i(g_ImpLocAtlas, static_cast<GLint>(kTreeImpostorTextureUnit));
            if (g_ImpLocMacroAlbedo >= 0)
                glUniform1i(g_ImpLocMacroAlbedo, 5); // TerrainMacroAlbedo já ligado na unidade 5

            glBindVertexArray(g_TreeImpostorVAO);
            glDrawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<GLsizei>(g_VisibleImpostors.size()));
            glBindVertexArray(0);
            glActiveTexture(GL_TEXTURE0);
            glUseProgram(g_GpuProgramID);
        }

        glEnable(GL_CULL_FACE);

        if (g_SelectedTreeIndex >= 0 && g_SelectedTreeIndex < static_cast<int>(g_TreeInstances.size()))
        {
            const TreeInstanceData& sel = g_TreeInstances[g_SelectedTreeIndex];
            if (sel.species_index >= 0 && sel.species_index < static_cast<int>(g_ForestSpecies.size()))
            {
                glm::mat4 sel_model = sel.model * Matrix_Scale(1.04f, 1.04f, 1.04f);
                glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(sel_model));
                if (g_prop_tint_uniform >= 0)
                    glUniform3f(g_prop_tint_uniform, 1.35f, 0.92f, 0.28f);
                glDisable(GL_CULL_FACE);
                const auto& sp = g_ForestSpecies[sel.species_index];
                for (size_t k = 0; k < sp.shape_names.size(); ++k)
                    DrawVirtualObject(sp.shape_names[k].c_str());
                glEnable(GL_CULL_FACE);
                if (g_prop_tint_uniform >= 0)
                    glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
            }
        }
        return;
    }

    if (g_VisibleTreeMatrices.empty())
        return;

    const GLsizei visible_count = static_cast<GLsizei>(g_VisibleTreeMatrices.size());
    glUniform1i(g_use_instancing_uniform, 1);

    glUniform1i(g_object_id_uniform, TREE_TRUNK);
    for (size_t i = 0; i < g_TreeTrunkShapes.size(); ++i)
        DrawVirtualObjectInstanced(g_TreeTrunkShapes[i].c_str(), visible_count);

    glUniform1i(g_object_id_uniform, TREE_CANOPY);
    for (size_t i = 0; i < g_TreeCanopyShapes.size(); ++i)
        DrawVirtualObjectInstanced(g_TreeCanopyShapes[i].c_str(), visible_count);

    glUniform1i(g_use_instancing_uniform, 0);

    if (g_SelectedTreeIndex >= 0 && g_SelectedTreeIndex < static_cast<int>(g_TreeInstances.size()))
    {
        const TreeInstanceData& sel = g_TreeInstances[g_SelectedTreeIndex];
        glm::mat4 sel_model = sel.model * Matrix_Scale(1.04f, 1.04f, 1.04f);
        glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(sel_model));
        if (g_prop_tint_uniform >= 0)
            glUniform3f(g_prop_tint_uniform, 1.35f, 0.92f, 0.28f);

        glUniform1i(g_object_id_uniform, TREE_TRUNK);
        for (size_t i = 0; i < g_TreeTrunkShapes.size(); ++i)
            DrawVirtualObject(g_TreeTrunkShapes[i].c_str());

        glUniform1i(g_object_id_uniform, TREE_CANOPY);
        for (size_t i = 0; i < g_TreeCanopyShapes.size(); ++i)
            DrawVirtualObject(g_TreeCanopyShapes[i].c_str());

        if (g_prop_tint_uniform >= 0)
            glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
    }
}

size_t GetVisibleTreeCount()
{
    return g_LastVisibleTreeCount;
}

size_t GetTotalTreeCount()
{
    return g_TreeInstances.size();
}

static void RebuildTreeSpatialGridAndInvalidate()
{
    g_TreeSpatialGrid.Build(
        g_TreeInstances.size(),
        [](size_t i) -> glm::vec2 {
            return glm::vec2(g_TreeInstances[i].position.x, g_TreeInstances[i].position.z);
        },
        64.0f
    );
    g_TreeCullCacheValid = false;
}

int PickTreeByRay(const glm::vec4& ray_origin, const glm::vec4& ray_dir, float max_dist, float& out_t)
{
    if (!g_TreeLoaded || g_TreeInstances.empty() || max_dist <= 0.0f)
        return -1;

    glm::vec4 dir(ray_dir.x, ray_dir.y, ray_dir.z, 0.0f);
    float dlen = norm(dir);
    if (dlen < 1e-6f)
        return -1;
    dir = dir / dlen;

    glm::vec4 mid = ray_origin + dir * (0.5f * max_dist);
    float search_radius = 0.5f * max_dist + 20.0f;

    int best_idx = -1;
    float best_t = max_dist + 1.0f;

    g_TreeSpatialGrid.QueryRadius(
        mid.x,
        mid.z,
        search_radius,
        [&](size_t idx, float)
        {
            const TreeInstanceData& tree = g_TreeInstances[idx];
            float rad = std::max(1.8f, 2.8f * tree.scale);
            glm::vec4 center(tree.position.x, tree.position.y + 3.8f * tree.scale, tree.position.z, 1.0f);
            float t = 0.0f;
            if (Collisions::RaySphereIntersect(ray_origin, dir, center, rad, t))
            {
                if (t >= 0.0f && t <= max_dist && t < best_t)
                {
                    best_t = t;
                    best_idx = static_cast<int>(idx);
                }
            }
        }
    );

    if (best_idx >= 0)
        out_t = best_t;
    return best_idx;
}

int FindNearestTree(float world_x, float world_z, float max_radius)
{
    if (!g_TreeLoaded || g_TreeInstances.empty() || max_radius <= 0.0f)
        return -1;

    int best_idx = -1;
    float best_d2 = max_radius * max_radius;
    g_TreeSpatialGrid.QueryRadius(
        world_x,
        world_z,
        max_radius,
        [&](size_t idx, float d2)
        {
            if (d2 < best_d2)
            {
                best_d2 = d2;
                best_idx = static_cast<int>(idx);
            }
        }
    );
    return best_idx;
}

bool GetTreeEditData(int index, TreeEditData& out_data)
{
    if (index < 0 || index >= static_cast<int>(g_TreeInstances.size()))
        return false;
    const TreeInstanceData& t = g_TreeInstances[index];
    out_data.position = t.position;
    out_data.scale    = t.base_scale;
    out_data.yaw_rad  = t.yaw;
    return true;
}

bool UpdateTreeInstance(int index, float world_x, float world_z, float scale, float yaw_rad)
{
    if (index < 0 || index >= static_cast<int>(g_TreeInstances.size()))
        return false;

    float wy = GetTerrainHeight(world_x, world_z);
    TreeInstanceData& t = g_TreeInstances[index];
    float final_scale = ComputeTreeRenderScale(scale, t.species_index, world_x, world_z);
    t.position   = glm::vec3(world_x, wy, world_z);
    t.base_scale = scale;
    t.scale      = final_scale;
    t.yaw        = yaw_rad;
    t.model      = Matrix_Translate(world_x, wy, world_z)
                 * Matrix_Rotate_Y(yaw_rad)
                 * Matrix_Scale(final_scale, final_scale, final_scale);

    RebuildTreeSpatialGridAndInvalidate();
    return true;
}

bool DeleteTreeInstance(int index)
{
    if (index < 0 || index >= static_cast<int>(g_TreeInstances.size()))
        return false;

    g_TreeInstances.erase(g_TreeInstances.begin() + index);
    if (g_SelectedTreeIndex == index)
        g_SelectedTreeIndex = -1;
    else if (g_SelectedTreeIndex > index)
        g_SelectedTreeIndex -= 1;

    RebuildTreeSpatialGridAndInvalidate();
    return true;
}

int EraseTreesInRadius(float world_x, float world_z, float radius, std::vector<TreeEditData>* out_erased)
{
    if (!g_TreeLoaded || g_TreeInstances.empty() || radius <= 0.0f)
        return 0;

    const float r2 = radius * radius;
    int removed = 0;
    std::vector<TreeInstanceData> kept;
    kept.reserve(g_TreeInstances.size());

    for (size_t i = 0; i < g_TreeInstances.size(); ++i)
    {
        const TreeInstanceData& t = g_TreeInstances[i];
        float dx = t.position.x - world_x;
        float dz = t.position.z - world_z;
        if (dx * dx + dz * dz <= r2)
        {
            if (out_erased)
            {
                TreeEditData ed;
                ed.position = t.position;
                ed.scale    = t.base_scale;
                ed.yaw_rad  = t.yaw;
                out_erased->push_back(ed);
            }
            ++removed;
        }
        else
        {
            kept.push_back(t);
        }
    }

    if (removed > 0)
    {
        g_TreeInstances.swap(kept);
        g_SelectedTreeIndex = -1;
        RebuildTreeSpatialGridAndInvalidate();
    }
    return removed;
}

static int PickForestSpeciesIndexForPos(float wx, float wz)
{
    if (g_ForestSpecies.empty())
        return -1;
    float total_weight = 0.0f;
    for (size_t k = 0; k < g_ForestSpecies.size(); ++k)
        total_weight += g_ForestSpecies[k].weight;
    if (total_weight <= 0.0f)
        return 0;
    uint32_t h = HashTreePos(wx, wz);
    float r = static_cast<float>(h & 0xFFFFu) / 65535.0f * total_weight;
    float acc = 0.0f;
    for (size_t k = 0; k < g_ForestSpecies.size(); ++k)
    {
        acc += g_ForestSpecies[k].weight;
        if (r <= acc)
            return static_cast<int>(k);
    }
    return static_cast<int>(g_ForestSpecies.size()) - 1;
}

int InsertTreeInstance(int index_hint, float world_x, float world_z, float scale, float yaw_rad)
{
    float wy = GetTerrainHeight(world_x, world_z);
    int sp_idx = PickForestSpeciesIndexForPos(world_x, world_z);
    float final_scale = ComputeTreeRenderScale(scale, sp_idx, world_x, world_z);
    TreeInstanceData inst;
    inst.position      = glm::vec3(world_x, wy, world_z);
    inst.base_scale    = scale;
    inst.scale         = final_scale;
    inst.yaw           = yaw_rad;
    inst.species_index = sp_idx;
    inst.model         = Matrix_Translate(world_x, wy, world_z)
                       * Matrix_Rotate_Y(yaw_rad)
                       * Matrix_Scale(final_scale, final_scale, final_scale);

    int pos = std::max(0, std::min(static_cast<int>(g_TreeInstances.size()), index_hint));
    g_TreeInstances.insert(g_TreeInstances.begin() + pos, inst);
    RebuildTreeSpatialGridAndInvalidate();
    return pos;
}

void SetSelectedTreeIndex(int index)
{
    if (index < 0 || index >= static_cast<int>(g_TreeInstances.size()))
        g_SelectedTreeIndex = -1;
    else
        g_SelectedTreeIndex = index;
}

int GetSelectedTreeIndex()
{
    return g_SelectedTreeIndex;
}

bool SaveTreesToFile(const char* filename)
{
    const char* target = (filename && filename[0] != '\0') ? filename : g_TreesFilePath.c_str();
    std::ofstream file(target, std::ios::trunc);
    if (!file.is_open())
        return false;

    file << "# " << g_TreeInstances.size() << " tree instances: world_x world_y world_z scale yaw\n";
    for (size_t i = 0; i < g_TreeInstances.size(); ++i)
    {
        const TreeInstanceData& t = g_TreeInstances[i];
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%.2f %.2f %.2f %.3f %.3f\n",
                      t.position.x, t.position.y, t.position.z, t.base_scale, t.yaw);
        file << buf;
    }
    return true;
}

bool ReloadTreesFromFile(const char* filename)
{
    const char* target = (filename && filename[0] != '\0') ? filename : g_TreesFilePath.c_str();
    std::ifstream inst_file(target);
    if (!inst_file.is_open())
        return false;

    g_TreesFilePath = target;
    std::vector<TreeInstanceData> loaded;
    std::string line;
    while (std::getline(inst_file, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream iss(line);
        float wx = 0.0f, wy = 0.0f, wz = 0.0f, scale = 1.0f, yaw = 0.0f;
        if (!(iss >> wx >> wy >> wz >> scale >> yaw))
            continue;
        wy = GetTerrainHeight(wx, wz);
        int sp_idx = PickForestSpeciesIndexForPos(wx, wz);
        float final_scale = ComputeTreeRenderScale(scale, sp_idx, wx, wz);
        TreeInstanceData inst;
        inst.position      = glm::vec3(wx, wy, wz);
        inst.base_scale    = scale;
        inst.scale         = final_scale;
        inst.yaw           = yaw;
        inst.species_index = sp_idx;
        inst.model         = Matrix_Translate(wx, wy, wz)
                           * Matrix_Rotate_Y(yaw)
                           * Matrix_Scale(final_scale, final_scale, final_scale);
        loaded.push_back(inst);
    }

    g_TreeInstances = std::move(loaded);
    g_SelectedTreeIndex = -1;
    g_VisibleTreeMatrices.reserve(g_TreeInstances.size());
    RebuildTreeSpatialGridAndInvalidate();
    printf("Recarregadas %zu arvores de %s.\n", g_TreeInstances.size(), target);
    return true;
}

static std::vector<unsigned char> ResampleRGBNearest(const unsigned char* src, int src_w, int src_h, int dst_w, int dst_h)
{
    std::vector<unsigned char> dst((size_t)dst_w * (size_t)dst_h * 3);
    for (int y = 0; y < dst_h; ++y)
    {
        int src_y = std::min(src_h - 1, (int)((size_t)y * (size_t)src_h / (size_t)dst_h));
        for (int x = 0; x < dst_w; ++x)
        {
            int src_x = std::min(src_w - 1, (int)((size_t)x * (size_t)src_w / (size_t)dst_w));
            size_t dst_idx = ((size_t)y * (size_t)dst_w + (size_t)x) * 3;
            size_t src_idx = ((size_t)src_y * (size_t)src_w + (size_t)src_x) * 3;
            dst[dst_idx + 0] = src[src_idx + 0];
            dst[dst_idx + 1] = src[src_idx + 1];
            dst[dst_idx + 2] = src[src_idx + 2];
        }
    }
    return dst;
}

static PreparedTexture2D PrepareTexture2DCPU(
    const char*  filename,
    bool         flip_vertically,
    GLint        wrap_mode,
    bool         optional,
    bool         is_rgba,
    int          max_tex_size,
    std::string* error_out = nullptr
)
{
    PreparedTexture2D tex;
    tex.wrap_mode = wrap_mode;
    tex.is_rgba   = is_rgba;

    if (is_rgba)
        printf("Carregando mapa RGBA \"%s\"... ", filename);
    else
        printf("Carregando imagem \"%s\"... ", filename);

    stbi_set_flip_vertically_on_load(flip_vertically);
    int width = 0, height = 0, channels = 0;
    const int desired_channels = is_rgba ? 4 : 3;
    unsigned char* data = stbi_load(filename, &width, &height, &channels, desired_channels);

    if (data == NULL)
    {
        if (optional)
        {
            printf(is_rgba ? "NAO ENCONTRADO (opcional).\n" : "NAO ENCONTRADA (opcional).\n");
            return tex;
        }
        if (error_out)
        {
            *error_out = std::string(is_rgba ? "Cannot open RGBA file \"" : "Cannot open image file \"") + filename + "\".";
            return tex;
        }
        fprintf(stderr, "ERROR: Cannot open %s \"%s\".\n", is_rgba ? "RGBA file" : "image file", filename);
        std::exit(EXIT_FAILURE);
    }

    if (is_rgba)
        printf("OK (%dx%d, 4 canais RGBA).\n", width, height);
    else
        printf("OK (%dx%d).\n", width, height);

    if (!is_rgba && max_tex_size > 0 && (width > max_tex_size || height > max_tex_size))
    {
        float scale = (float)max_tex_size / (float)std::max(width, height);
        int new_w   = std::max(1, (int)std::floor((float)width  * scale));
        int new_h   = std::max(1, (int)std::floor((float)height * scale));

        printf("  -> Redimensionando textura gigante (%dx%d) para caber no limite da GPU (%dx%d)...\n",
               width, height, new_w, new_h);

        tex.pixels = ResampleRGBNearest(data, width, height, new_w, new_h);
        tex.width  = new_w;
        tex.height = new_h;
    }
    else
    {
        const size_t byte_count = static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(desired_channels);
        tex.pixels.assign(data, data + byte_count);
        tex.width  = width;
        tex.height = height;
    }

    stbi_image_free(data);
    tex.valid = true;
    return tex;
}

static bool UploadTexture2DGPU(const PreparedTexture2D& tex)
{
    if (!tex.valid)
        return false;

    GLuint texture_id;
    GLuint sampler_id;
    glGenTextures(1, &texture_id);
    glGenSamplers(1, &sampler_id);

    glSamplerParameteri(sampler_id, GL_TEXTURE_WRAP_S, tex.wrap_mode);
    glSamplerParameteri(sampler_id, GL_TEXTURE_WRAP_T, tex.wrap_mode);
    glSamplerParameteri(sampler_id, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(sampler_id, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

    GLuint textureunit = g_NumLoadedTextures;
    glActiveTexture(GL_TEXTURE0 + textureunit);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    if (tex.is_rgba)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex.width, tex.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex.pixels.data());
    else
        glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8, tex.width, tex.height, 0, GL_RGB, GL_UNSIGNED_BYTE, tex.pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindSampler(textureunit, sampler_id);

    g_NumLoadedTextures += 1;
    return true;
}

// Maior anisotropia suportada (0 = sem suporte), via GL_EXT/ARB_texture_filter_anisotropic.
// As constantes não estão no glad gerado, por isso aparecem com o valor numérico.
static float GetMaxTextureAnisotropy()
{
    static float cached = -1.0f;
    if (cached >= 0.0f)
        return cached;

    cached = 0.0f;
    GLint num_ext = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    for (GLint i = 0; i < num_ext; ++i)
    {
        const char* ext = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (ext && (std::strcmp(ext, "GL_EXT_texture_filter_anisotropic") == 0 ||
                    std::strcmp(ext, "GL_ARB_texture_filter_anisotropic") == 0))
        {
            const GLenum GL_MAX_TEXTURE_MAX_ANISOTROPY_ = 0x84FF;
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_, &cached);
            break;
        }
    }
    return cached;
}

// ----------------------------------------------------------------------------
// UploadMaterialTextureGPU()
// Envia a textura difusa de um material do .obj como sRGB + alfa (GL_SRGB8_ALPHA8),
// com mipmaps e filtragem anisotrópica (deixa texto legível em ângulos rasantes).
// Não ocupa unidade fixa: BindSceneMaterialTexture() liga na kMaterialTextureUnit
// no momento do desenho. Retorna 0 se a textura não foi carregada.
// ----------------------------------------------------------------------------
static GLuint UploadMaterialTextureGPU(const PreparedTexture2D& tex)
{
    if (!tex.valid || !tex.is_rgba)
        return 0;

    GLuint texture_id = 0;
    glGenTextures(1, &texture_id);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

    glActiveTexture(GL_TEXTURE0 + kMaterialTextureUnit);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, tex.width, tex.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex.pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, tex.wrap_mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, tex.wrap_mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    const float max_aniso = GetMaxTextureAnisotropy();
    if (max_aniso > 1.0f)
    {
        const GLenum GL_TEXTURE_MAX_ANISOTROPY_ = 0x84FE;
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_, std::min(8.0f, max_aniso));
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    return texture_id;
}

bool LoadTextureImage(const char* filename, bool flip_vertically, GLint wrap_mode, bool optional)
{
    GLint max_tex_size = 8192;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex_size);
    PreparedTexture2D tex = PrepareTexture2DCPU(filename, flip_vertically, wrap_mode, optional, false, max_tex_size);
    return UploadTexture2DGPU(tex);
}

// ----------------------------------------------------------------------------
// LoadTextureImageRGBA()
// Carrega mapas de pesos RGBA lineares (como splatmap_0.png e splatmap_1.png)
// preservando os 4 canais (R, G, B, A) em formato GL_RGBA8 sem distorção sRGB.
// ----------------------------------------------------------------------------
bool LoadTextureImageRGBA(const char* filename, bool flip_vertically, GLint wrap_mode, bool optional)
{
    PreparedTexture2D tex = PrepareTexture2DCPU(filename, flip_vertically, wrap_mode, optional, true, 0);
    return UploadTexture2DGPU(tex);
}

static float GetTerrainAnisotropyLevel()
{
    static bool  checked    = false;
    static float aniso_val  = 1.0f;
    if (checked)
        return aniso_val;
    checked = true;

    GLint num_ext = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    bool has_aniso = false;
    for (GLint i = 0; i < num_ext; ++i)
    {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && (std::strcmp(ext, "GL_EXT_texture_filter_anisotropic") == 0 ||
                    std::strcmp(ext, "GL_ARB_texture_filter_anisotropic") == 0))
        {
            has_aniso = true;
            break;
        }
    }
    if (has_aniso)
    {
        GLfloat max_aniso = 1.0f;
        glGetFloatv(0x84FF, &max_aniso); // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
        aniso_val = std::max(1.0f, std::min(static_cast<float>(max_aniso), 2.0f));
    }
    return aniso_val;
}

void SetTerrainPbrEnabled(bool enabled)
{
    g_TerrainPbrEnabled = enabled;
    if (g_TerrainMaterialsSamplerID != 0)
    {
        const float max_aniso = GetTerrainAnisotropyLevel();
        if (max_aniso > 1.0f)
            glSamplerParameterf(g_TerrainMaterialsSamplerID, 0x84FE, enabled ? max_aniso : 1.0f);
    }
    if (g_GpuProgramID != 0 && g_has_terrain_pbr_maps_uniform >= 0)
    {
        GLint prev_prog = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
        glUseProgram(g_GpuProgramID);
        glUniform1i(g_has_terrain_pbr_maps_uniform, (g_HasTerrainPbrMaps && g_TerrainPbrEnabled) ? 1 : 0);
        glUseProgram(static_cast<GLuint>(prev_prog));
    }
}

static std::vector<std::string> GetTerrainMaterialLayerPaths(const char* suffix)
{
    const std::string sfx = suffix ? suffix : "";
    return {
        "../../data/terrain/mat_0_asphalt_main" + sfx + ".png",
        "../../data/terrain/mat_1_asphalt_sec" + sfx + ".png",
        "../../data/terrain/mat_2_sidewalk" + sfx + ".png",
        "../../data/terrain/mat_3_grass" + sfx + ".png",
        "../../data/terrain/mat_4_forest" + sfx + ".png",
        "../../data/terrain/mat_5_dirt" + sfx + ".png",
        "../../data/terrain/mat_6_water" + sfx + ".png",
        "../../data/terrain/mat_7_building" + sfx + ".png"
    };
}

struct PreparedTexture2DArray
{
    int                                     layer_w    = 0;
    int                                     layer_h    = 0;
    GLint                                   wrap_mode  = GL_REPEAT;
    bool                                    is_srgb    = true;
    GLint                                   fixed_unit = -1;
    bool                                    valid      = false;
    std::vector<std::vector<unsigned char>> layers;
};

static PreparedTexture2DArray PrepareTextureArrayCPU(
    const std::vector<std::string>& filenames,
    bool                            flip_vertically,
    GLint                           wrap_mode,
    bool                            optional,
    int                             max_tex_size,
    std::string*                    error_out = nullptr,
    bool                            is_srgb = true,
    GLint                           fixed_unit = -1
)
{
    PreparedTexture2DArray arr;
    arr.wrap_mode  = wrap_mode;
    arr.is_srgb    = is_srgb;
    arr.fixed_unit = fixed_unit;
    if (filenames.empty())
        return arr;

    stbi_set_flip_vertically_on_load(flip_vertically);

    int layer_w = 0;
    int layer_h = 0;
    struct LayerPixels
    {
        int w;
        int h;
        unsigned char* raw;
        LayerPixels(int w_, int h_, unsigned char* raw_) : w(w_), h(h_), raw(raw_) {}
    };
    std::vector<LayerPixels> loaded;
    loaded.reserve(filenames.size());

    auto free_loaded = [&]() {
        for (auto& lp : loaded)
        {
            if (lp.raw)
                stbi_image_free(lp.raw);
        }
    };

    for (size_t i = 0; i < filenames.size(); ++i)
    {
        printf("Carregando camada[%zu] de Texture2DArray \"%s\"... ", i, filenames[i].c_str());
        int w = 0, h = 0, channels = 0;
        unsigned char* data = stbi_load(filenames[i].c_str(), &w, &h, &channels, 3);
        if (data == NULL)
        {
            if (optional)
            {
                printf("NAO ENCONTRADA (opcional).\n");
                free_loaded();
                return arr;
            }
            if (error_out)
            {
                *error_out = std::string("Cannot open texture array layer \"") + filenames[i] + "\".";
                free_loaded();
                return arr;
            }
            fprintf(stderr, "ERROR: Cannot open texture array layer \"%s\".\n", filenames[i].c_str());
            free_loaded();
            std::exit(EXIT_FAILURE);
        }
        printf("OK (%dx%d).\n", w, h);

        if (i == 0)
        {
            layer_w = (max_tex_size > 0) ? std::min(w, max_tex_size) : w;
            layer_h = (max_tex_size > 0) ? std::min(h, max_tex_size) : h;
        }
        loaded.push_back({w, h, data});
    }

    arr.layer_w = layer_w;
    arr.layer_h = layer_h;
    arr.layers.resize(loaded.size());
    for (size_t i = 0; i < loaded.size(); ++i)
    {
        if (loaded[i].w != layer_w || loaded[i].h != layer_h)
        {
            arr.layers[i] = ResampleRGBNearest(loaded[i].raw, loaded[i].w, loaded[i].h, layer_w, layer_h);
        }
        else
        {
            const size_t byte_count = static_cast<size_t>(layer_w) * static_cast<size_t>(layer_h) * 3u;
            arr.layers[i].assign(loaded[i].raw, loaded[i].raw + byte_count);
        }
    }

    free_loaded();
    arr.valid = true;
    return arr;
}

static bool UploadTextureArrayGPU(const PreparedTexture2DArray& arr)
{
    if (!arr.valid || arr.layers.empty())
        return false;

    GLuint texture_id = 0;
    GLuint sampler_id = 0;
    glGenTextures(1, &texture_id);
    glGenSamplers(1, &sampler_id);

    glSamplerParameteri(sampler_id, GL_TEXTURE_WRAP_S, arr.wrap_mode);
    glSamplerParameteri(sampler_id, GL_TEXTURE_WRAP_T, arr.wrap_mode);
    glSamplerParameteri(sampler_id, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(sampler_id, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const float aniso = (arr.is_srgb && arr.fixed_unit < 0 && g_TerrainPbrEnabled) ? GetTerrainAnisotropyLevel() : 1.0f;
    if (aniso > 1.0f)
        glSamplerParameterf(sampler_id, 0x84FE, aniso); // GL_TEXTURE_MAX_ANISOTROPY_EXT
    if (arr.is_srgb && arr.fixed_unit < 0)
        g_TerrainMaterialsSamplerID = sampler_id;

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

    const GLuint textureunit = (arr.fixed_unit >= 0) ? static_cast<GLuint>(arr.fixed_unit) : g_NumLoadedTextures;
    const GLint internal_format = arr.is_srgb ? GL_SRGB8 : GL_RGB8;
    glActiveTexture(GL_TEXTURE0 + textureunit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texture_id);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, internal_format, arr.layer_w, arr.layer_h, (GLsizei)arr.layers.size(), 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);

    for (size_t i = 0; i < arr.layers.size(); ++i)
    {
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, (GLint)i, arr.layer_w, arr.layer_h, 1, GL_RGB, GL_UNSIGNED_BYTE, arr.layers[i].data());
    }

    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindSampler(textureunit, sampler_id);
    glActiveTexture(GL_TEXTURE0);

    if (arr.fixed_unit < 0)
        g_NumLoadedTextures += 1;
    return true;
}

// ----------------------------------------------------------------------------
// LoadTextureArray()
// Carrega N imagens RGB (sRGB ou linear) como camadas de um único GL_TEXTURE_2D_ARRAY,
// garantindo o mesmo tamanho de camada via reamostragem quando necessário.
// ----------------------------------------------------------------------------
static bool LoadTextureArray(
    const std::vector<std::string>& filenames,
    bool                            flip_vertically,
    GLint                           wrap_mode,
    bool                            optional,
    bool                            is_srgb = true,
    GLint                           fixed_unit = -1
)
{
    GLint max_tex_size = 8192;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex_size);
    PreparedTexture2DArray arr = PrepareTextureArrayCPU(filenames, flip_vertically, wrap_mode, optional, max_tex_size, nullptr, is_srgb, fixed_unit);
    return UploadTextureArrayGPU(arr);
}

// ----------------------------------------------------------------------------
// LoadTerrainTextures()
// Carrega os Splatmaps RGBA (3-4), Macro Albedo (5), o Texture2DArray dos
// 8 materiais placeholder do terreno (6) e texturas de árvore (7-8).
// ----------------------------------------------------------------------------
void LoadTerrainTextures()
{
    bool ok0 = LoadTextureImageRGBA("../../data/terrain/splatmap_0.png", false, GL_CLAMP_TO_EDGE, true); // Unit 3
    bool ok1 = LoadTextureImageRGBA("../../data/terrain/splatmap_1.png", false, GL_CLAMP_TO_EDGE, true); // Unit 4
    bool ok2 = LoadTextureImage("../../data/terrain/macro_albedo.png",   false, GL_CLAMP_TO_EDGE, true); // Unit 5

    std::vector<std::string> material_layers = GetTerrainMaterialLayerPaths("");
    bool ok3 = LoadTextureArray(material_layers, true, GL_REPEAT, true); // Unit 6

    bool ok4 = LoadTextureImage("../../data/terrain/tree_bark.png",    true, GL_REPEAT, true); // Unit 7
    bool ok5 = LoadTextureImage("../../data/terrain/tree_foliage.png", true, GL_REPEAT, true); // Unit 8

    bool ok_nor = LoadTextureArray(GetTerrainMaterialLayerPaths("_nor"), true, GL_REPEAT, true, false, static_cast<GLint>(kTerrainNormalsTextureUnit));
    bool ok_arm = LoadTextureArray(GetTerrainMaterialLayerPaths("_arm"), true, GL_REPEAT, true, false, static_cast<GLint>(kTerrainArmTextureUnit));

    g_HasTerrainSplatmaps = (ok0 && ok1 && ok2 && ok3 && ok4 && ok5);
    g_HasTerrainPbrMaps   = (ok_nor && ok_arm);

    glUseProgram(g_GpuProgramID);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_terrain_splatmaps"), g_HasTerrainSplatmaps ? 1 : 0);
    if (g_has_terrain_pbr_maps_uniform >= 0)
        glUniform1i(g_has_terrain_pbr_maps_uniform, (g_HasTerrainPbrMaps && g_TerrainPbrEnabled) ? 1 : 0);
    glUseProgram(0);
}

// Lê um arquivo de shader expandindo diretivas #include "caminho" (relativas ao
// diretório do arquivo que inclui). Diretivas #line mantêm os números de linha
// dos logs de compilação corretos dentro de cada arquivo. A sintaxe é a mesma
// aceita pelo glslc (GL_GOOGLE_include_directive), para o futuro porte a SPIR-V.
static bool ReadShaderSourceWithIncludes(const std::string& path, std::string& out, int depth)
{
    if (depth > 8)
    {
        fprintf(stderr, "ERROR: #include aninhado demais (ciclo?) em \"%s\".\n", path.c_str());
        return false;
    }

    std::ifstream file(path, std::ios::in | std::ios::binary);
    if (!file.is_open())
        return false;

    const size_t slash = path.find_last_of("/\\");
    const std::string dir = (slash == std::string::npos) ? std::string() : path.substr(0, slash + 1);

    std::string line;
    int line_number = 0;
    while (std::getline(file, line))
    {
        ++line_number;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        const size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line.compare(first, 8, "#include") == 0)
        {
            const size_t q0 = line.find('"', first + 8);
            const size_t q1 = (q0 == std::string::npos) ? std::string::npos : line.find('"', q0 + 1);
            if (q1 == std::string::npos)
            {
                fprintf(stderr, "ERROR: #include malformado em \"%s\":%d.\n", path.c_str(), line_number);
                return false;
            }
            const std::string inc_path = dir + line.substr(q0 + 1, q1 - q0 - 1);
            out += "#line 1\n";
            if (!ReadShaderSourceWithIncludes(inc_path, out, depth + 1))
            {
                fprintf(stderr, "ERROR: Cannot open included file \"%s\" (from \"%s\":%d).\n",
                        inc_path.c_str(), path.c_str(), line_number);
                return false;
            }
            out += "#line " + std::to_string(line_number + 1) + "\n";
            continue;
        }

        out += line;
        out += '\n';
    }
    return true;
}

void LoadShader(const char* filename, GLuint shader_id)
{
    std::string str;
    if (!ReadShaderSourceWithIncludes(filename, str, 0))
    {
        fprintf(stderr, "ERROR: Cannot open file \"%s\".\n", filename);
        std::exit(EXIT_FAILURE);
    }
    const GLchar* shader_string = str.c_str();
    const GLint   shader_string_length = static_cast<GLint>(str.length());

    glShaderSource(shader_id, 1, &shader_string, &shader_string_length);
    glCompileShader(shader_id);

    GLint compiled_ok;
    glGetShaderiv(shader_id, GL_COMPILE_STATUS, &compiled_ok);

    GLint log_length = 0;
    glGetShaderiv(shader_id, GL_INFO_LOG_LENGTH, &log_length);

    GLchar* log = new GLchar[log_length];
    glGetShaderInfoLog(shader_id, log_length, &log_length, log);

    if (log_length != 0)
    {
        std::string output;
        if (!compiled_ok)
        {
            output += "ERROR: OpenGL compilation of \"";
            output += filename;
            output += "\" failed.\n== Start of compilation log\n";
            output += log;
            output += "== End of compilation log\n";
        }
        else
        {
            output += "WARNING: OpenGL compilation of \"";
            output += filename;
            output += "\".\n== Start of compilation log\n";
            output += log;
            output += "== End of compilation log\n";
        }
        fprintf(stderr, "%s", output.c_str());
    }

    delete[] log;
}

GLuint LoadShader_Vertex(const char* filename)
{
    GLuint vertex_shader_id = glCreateShader(GL_VERTEX_SHADER);
    LoadShader(filename, vertex_shader_id);
    return vertex_shader_id;
}

GLuint LoadShader_Fragment(const char* filename)
{
    GLuint fragment_shader_id = glCreateShader(GL_FRAGMENT_SHADER);
    LoadShader(filename, fragment_shader_id);
    return fragment_shader_id;
}

GLuint CreateGpuProgram(GLuint vertex_shader_id, GLuint fragment_shader_id)
{
    GLuint program_id = glCreateProgram();

    glAttachShader(program_id, vertex_shader_id);
    glAttachShader(program_id, fragment_shader_id);

    glLinkProgram(program_id);

    GLint linked_ok = GL_FALSE;
    glGetProgramiv(program_id, GL_LINK_STATUS, &linked_ok);

    if (linked_ok == GL_FALSE)
    {
        GLint log_length = 0;
        glGetProgramiv(program_id, GL_INFO_LOG_LENGTH, &log_length);

        GLchar* log = new GLchar[log_length];
        glGetProgramInfoLog(program_id, log_length, &log_length, log);

        std::string output;
        output += "ERROR: OpenGL linking of program failed.\n== Start of link log\n";
        output += log;
        output += "\n== End of link log\n";

        delete[] log;
        fprintf(stderr, "%s", output.c_str());
    }

    // Liga os blocos de uniforms compartilhados (gfx/uniform_blocks.h) aos seus
    // binding points. Programas que não declaram o bloco simplesmente o ignoram.
    const GLuint lighting_block = glGetUniformBlockIndex(program_id, gfx::kLightingBlockName);
    if (lighting_block != GL_INVALID_INDEX)
        glUniformBlockBinding(program_id, lighting_block, gfx::kLightingBlockBinding);

    glDeleteShader(vertex_shader_id);
    glDeleteShader(fragment_shader_id);

    return program_id;
}

void LoadShadersFromFiles()
{
    GLuint vertex_shader_id = LoadShader_Vertex("../../src/shaders/shader_vertex.glsl");
    GLuint fragment_shader_id = LoadShader_Fragment("../../src/shaders/shader_fragment.glsl");

    if (g_GpuProgramID != 0)
        glDeleteProgram(g_GpuProgramID);

    g_GpuProgramID = CreateGpuProgram(vertex_shader_id, fragment_shader_id);

    g_model_uniform          = glGetUniformLocation(g_GpuProgramID, "model");
    g_view_uniform           = glGetUniformLocation(g_GpuProgramID, "view");
    g_projection_uniform     = glGetUniformLocation(g_GpuProgramID, "projection");
    g_object_id_uniform      = glGetUniformLocation(g_GpuProgramID, "object_id");
    g_bbox_min_uniform       = glGetUniformLocation(g_GpuProgramID, "bbox_min");
    g_bbox_max_uniform       = glGetUniformLocation(g_GpuProgramID, "bbox_max");
    g_use_instancing_uniform = glGetUniformLocation(g_GpuProgramID, "use_instancing");
    g_use_material_texture_uniform = glGetUniformLocation(g_GpuProgramID, "use_material_texture");
    g_material_kd_uniform          = glGetUniformLocation(g_GpuProgramID, "material_Kd");
    g_material_ks_uniform          = glGetUniformLocation(g_GpuProgramID, "material_Ks");
    g_material_q_uniform           = glGetUniformLocation(g_GpuProgramID, "material_q");
    g_material_clearcoat_uniform       = glGetUniformLocation(g_GpuProgramID, "material_clearcoat");
    g_material_metallic_uniform        = glGetUniformLocation(g_GpuProgramID, "material_metallic");
    g_material_roughness_uniform       = glGetUniformLocation(g_GpuProgramID, "material_roughness");
    g_material_clearcoat_gloss_uniform = glGetUniformLocation(g_GpuProgramID, "material_clearcoat_gloss");
    g_material_alpha_mode_uniform      = glGetUniformLocation(g_GpuProgramID, "material_alpha_mode");
    g_prop_tint_uniform            = glGetUniformLocation(g_GpuProgramID, "prop_tint");
    g_prop_alpha_uniform           = glGetUniformLocation(g_GpuProgramID, "prop_alpha");
    g_clip_plane_uniform           = glGetUniformLocation(g_GpuProgramID, "clip_plane");
    g_has_water_system_uniform     = glGetUniformLocation(g_GpuProgramID, "has_water_system");
    g_sidewalk_style_uniform       = glGetUniformLocation(g_GpuProgramID, "sidewalk_style");
    g_tree_lod_fade_uniform        = glGetUniformLocation(g_GpuProgramID, "tree_lod_fade");
    g_tree_outer_fade_uniform      = glGetUniformLocation(g_GpuProgramID, "tree_outer_fade");
    g_tree_fade_center_uniform     = glGetUniformLocation(g_GpuProgramID, "tree_fade_center");
    g_camera_pos_uniform           = glGetUniformLocation(g_GpuProgramID, "camera_position");
    g_has_satellite_texture_uniform = glGetUniformLocation(g_GpuProgramID, "has_satellite_texture");
    g_has_terrain_pbr_maps_uniform  = glGetUniformLocation(g_GpuProgramID, "has_terrain_pbr_maps");

    {
        std::ifstream cfg("../../data/terrain/sidewalk_config.txt");
        if (cfg.is_open())
        {
            std::string key_tok;
            int val = 0;
            while (cfg >> key_tok)
            {
                if (key_tok == "style" && (cfg >> val))
                    g_SidewalkStyle = (val == 1) ? 1 : 0;
                else
                {
                    std::string dummy;
                    std::getline(cfg, dummy);
                }
            }
        }
    }

    glUseProgram(g_GpuProgramID);
    glUniform1i(g_use_instancing_uniform, 0);
    glUniform1i(g_use_material_texture_uniform, 0);
    glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
    glUniform1f(g_prop_alpha_uniform, 1.0f);
    glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
    glUniform1i(g_has_water_system_uniform, 0);
    glUniform1i(g_sidewalk_style_uniform, g_SidewalkStyle);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "MaterialDiffuseTex"), kMaterialTextureUnit);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TextureImage0"),      0);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TextureImage1"),      1);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TextureImage2"),      2);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainSplat0"),      3);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainSplat1"),      4);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainMacroAlbedo"), 5);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainMaterials"),   6);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TreeBarkTex"),        7);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TreeFoliageTex"),     8);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainNormals"),       static_cast<GLint>(kTerrainNormalsTextureUnit));
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TerrainARM"),           static_cast<GLint>(kTerrainArmTextureUnit));
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "TreelineTex"),          static_cast<GLint>(kTreelineTextureUnit));
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_satellite_texture"), (g_HasSatelliteTexture && g_SatelliteTerrainMode) ? 1 : 0);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_terrain_splatmaps"), g_HasTerrainSplatmaps ? 1 : 0);
    glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_terrain_pbr_maps"),  (g_HasTerrainPbrMaps && g_TerrainPbrEnabled) ? 1 : 0);
    glUseProgram(0);
    LoadTreelines();
}

// ============================================================================
// Carregamento Assíncrono (Thread CPU + Upload Fatiado na GPU)
// ============================================================================

struct SceneAsyncLoader::Impl
{
    int max_tex_size = 8192;

    std::atomic<float> progress;
    std::atomic<bool>  cpu_done;
    std::atomic<bool>  cancel_requested;
    std::atomic<bool>  has_error;
    bool               all_done = false;
    int                gpu_step = 0;

    std::string error_message;
    std::thread worker;

    // Staging de texturas base e terreno
    PreparedTexture2D      tex_brick;
    PreparedTexture2D      tex_rocky;
    PreparedTexture2D      tex_satellite;
    PreparedTexture2D      tex_splat0;
    PreparedTexture2D      tex_splat1;
    PreparedTexture2D      tex_macro;
    PreparedTexture2DArray tex_materials;
    PreparedTexture2DArray tex_materials_nor;
    PreparedTexture2DArray tex_materials_arm;
    PreparedTexture2D      tex_bark;
    PreparedTexture2D      tex_foliage;

    bool ok_splat0        = false;
    bool ok_splat1        = false;
    bool ok_macro         = false;
    bool ok_materials     = false;
    bool ok_materials_nor = false;
    bool ok_materials_arm = false;
    bool ok_bark          = false;
    bool ok_foliage       = false;

    // Staging de malhas
    PreparedHeightmapData     terrain_data;
    PreparedTreeForestData    tree_data;
    std::unique_ptr<ObjModel> bus_model;
    PreparedObjMesh           bus_mesh;
    PreparedObjMesh           lightpole_mesh;

    Impl()
        : progress(0.0f)
        , cpu_done(false)
        , cancel_requested(false)
        , has_error(false)
    {}

    void RunWorker()
    {
        auto cancelled = [&]() -> bool { return cancel_requested.load(); };

        try
        {
            std::string err;

            // 1. Texturas base
            tex_brick = PrepareTexture2DCPU("../../data/textures/red_brick_diff_1k.jpg", true, GL_REPEAT, false, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.04f);
            if (cancelled()) { cpu_done.store(true); return; }

            tex_rocky = PrepareTexture2DCPU("../../data/textures/rocky_terrain_02_diff_1k.jpg", true, GL_REPEAT, false, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.08f);
            if (cancelled()) { cpu_done.store(true); return; }

            tex_satellite = PrepareTexture2DCPU("../../data/satelite_2012_low.png", false, GL_CLAMP_TO_EDGE, true, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.14f);
            if (cancelled()) { cpu_done.store(true); return; }

            // 2. Texturas do terreno multi-material
            tex_splat0 = PrepareTexture2DCPU("../../data/terrain/splatmap_0.png", false, GL_CLAMP_TO_EDGE, true, true, 0, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.18f);
            if (cancelled()) { cpu_done.store(true); return; }

            tex_splat1 = PrepareTexture2DCPU("../../data/terrain/splatmap_1.png", false, GL_CLAMP_TO_EDGE, true, true, 0, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.22f);
            if (cancelled()) { cpu_done.store(true); return; }

            tex_macro = PrepareTexture2DCPU("../../data/terrain/macro_albedo.png", false, GL_CLAMP_TO_EDGE, true, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.28f);
            if (cancelled()) { cpu_done.store(true); return; }

            std::vector<std::string> material_layers = GetTerrainMaterialLayerPaths("");
            tex_materials = PrepareTextureArrayCPU(material_layers, true, GL_REPEAT, true, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            tex_materials_nor = PrepareTextureArrayCPU(GetTerrainMaterialLayerPaths("_nor"), true, GL_REPEAT, true, max_tex_size, &err, false, static_cast<GLint>(kTerrainNormalsTextureUnit));
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            tex_materials_arm = PrepareTextureArrayCPU(GetTerrainMaterialLayerPaths("_arm"), true, GL_REPEAT, true, max_tex_size, &err, false, static_cast<GLint>(kTerrainArmTextureUnit));
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.34f);
            if (cancelled()) { cpu_done.store(true); return; }

            tex_bark = PrepareTexture2DCPU("../../data/terrain/tree_bark.png", true, GL_REPEAT, true, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            tex_foliage = PrepareTexture2DCPU("../../data/terrain/tree_foliage.png", true, GL_REPEAT, true, false, max_tex_size, &err);
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            progress.store(0.37f);
            if (cancelled()) { cpu_done.store(true); return; }

            // 3. Heightmap + suavização viária + meio-fio
            terrain_data = PrepareHeightmapCPU(
                "../../data/vale_processed.png",
                "terrain",
                1.0f,
                33.0f,
                104.043f,
                1.0f,
                "../../data/terrain/valid_mask.png",
                &progress,
                0.37f,
                0.62f,
                &err
            );
            if (!err.empty()) { error_message = err; has_error.store(true); cpu_done.store(true); return; }
            if (cancelled()) { cpu_done.store(true); return; }

            // 4. Floresta de árvores
            tree_data = PrepareTreeForestCPU("../../data/trees/models/tree.obj", "../../data/terrain/trees.txt");
            progress.store(0.70f);
            if (cancelled()) { cpu_done.store(true); return; }

            // 5. Modelo do ônibus Mascarello Gran Midi (Branquinho v2)
            bus_model.reset(new ObjModel("../../data/branquinho_v2/branquinho_v2.obj"));
            progress.store(0.76f);
            if (cancelled()) { cpu_done.store(true); return; }

            MoveBusOriginToRearAxle(bus_model.get());
            ComputeNormals(bus_model.get());
            progress.store(0.79f);
            if (cancelled()) { cpu_done.store(true); return; }

            // Textura de cada material: map_Kd do .mtl, salvo exceções da tabela (bus_materials.cpp)
            bus_mesh = PrepareObjMeshCPU(bus_model.get(), [](const tinyobj::material_t& m) -> std::string {
                return GetBusMaterialTexture(m.name, m.diffuse_texname);
            });
            progress.store(0.82f);
            if (cancelled()) { cpu_done.store(true); return; }

            // 6. Modelo do poste de iluminação
            ObjModel lightpole("../../data/lightpole/lightpole.obj");
            ComputeNormals(&lightpole);
            lightpole_mesh = PrepareObjMeshCPU(&lightpole);
            progress.store(0.85f);
        }
        catch (const std::exception& e)
        {
            error_message = e.what();
            has_error.store(true);
        }
        catch (...)
        {
            error_message = "Erro desconhecido durante o carregamento assincrono.";
            has_error.store(true);
        }

        cpu_done.store(true);
    }
};

SceneAsyncLoader::SceneAsyncLoader()
    : m_Impl(new Impl())
{}

SceneAsyncLoader::~SceneAsyncLoader()
{
    CancelAndJoin();
}

void SceneAsyncLoader::Start(int max_tex_size)
{
    CancelAndJoin();
    m_Impl.reset(new Impl());
    m_Impl->max_tex_size = max_tex_size;
    m_Impl->worker = std::thread(&Impl::RunWorker, m_Impl.get());
}

bool SceneAsyncLoader::PumpGpuUploadStep()
{
    if (m_Impl->all_done)
        return true;

    if (!m_Impl->cpu_done.load())
        return false;

    if (m_Impl->worker.joinable())
        m_Impl->worker.join();

    if (m_Impl->has_error.load())
    {
        m_Impl->all_done = true;
        return true;
    }

    switch (m_Impl->gpu_step++)
    {
        case 0:
            UploadTexture2DGPU(m_Impl->tex_brick);
            m_Impl->tex_brick = PreparedTexture2D();
            UploadTexture2DGPU(m_Impl->tex_rocky);
            m_Impl->tex_rocky = PreparedTexture2D();
            m_Impl->progress.store(0.87f);
            break;

        case 1:
            g_HasSatelliteTexture = UploadTexture2DGPU(m_Impl->tex_satellite);
            m_Impl->tex_satellite = PreparedTexture2D();
            m_Impl->progress.store(0.89f);
            break;

        case 2:
            m_Impl->ok_splat0 = UploadTexture2DGPU(m_Impl->tex_splat0);
            m_Impl->tex_splat0 = PreparedTexture2D();
            m_Impl->ok_splat1 = UploadTexture2DGPU(m_Impl->tex_splat1);
            m_Impl->tex_splat1 = PreparedTexture2D();
            m_Impl->progress.store(0.91f);
            break;

        case 3:
            m_Impl->ok_macro = UploadTexture2DGPU(m_Impl->tex_macro);
            m_Impl->tex_macro = PreparedTexture2D();
            m_Impl->progress.store(0.93f);
            break;

        case 4:
            m_Impl->ok_materials = UploadTextureArrayGPU(m_Impl->tex_materials);
            m_Impl->tex_materials = PreparedTexture2DArray();
            m_Impl->ok_materials_nor = UploadTextureArrayGPU(m_Impl->tex_materials_nor);
            m_Impl->tex_materials_nor = PreparedTexture2DArray();
            m_Impl->ok_materials_arm = UploadTextureArrayGPU(m_Impl->tex_materials_arm);
            m_Impl->tex_materials_arm = PreparedTexture2DArray();
            m_Impl->ok_bark = UploadTexture2DGPU(m_Impl->tex_bark);
            m_Impl->tex_bark = PreparedTexture2D();
            m_Impl->ok_foliage = UploadTexture2DGPU(m_Impl->tex_foliage);
            m_Impl->tex_foliage = PreparedTexture2D();

            g_HasTerrainSplatmaps = (m_Impl->ok_splat0 && m_Impl->ok_splat1 &&
                                     m_Impl->ok_macro && m_Impl->ok_materials &&
                                     m_Impl->ok_bark && m_Impl->ok_foliage);
            g_HasTerrainPbrMaps   = (m_Impl->ok_materials_nor && m_Impl->ok_materials_arm);
            glUseProgram(g_GpuProgramID);
            glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_terrain_splatmaps"),
                        g_HasTerrainSplatmaps ? 1 : 0);
            glUniform1i(glGetUniformLocation(g_GpuProgramID, "has_terrain_pbr_maps"),
                        (g_HasTerrainPbrMaps && g_TerrainPbrEnabled) ? 1 : 0);
            glUseProgram(0);
            m_Impl->progress.store(0.95f);
            break;

        case 5:
            UploadHeightmapGPU(m_Impl->terrain_data);
            m_Impl->terrain_data = PreparedHeightmapData();
            m_Impl->progress.store(0.97f);
            break;

        case 6:
            UploadTreeForestGPU(m_Impl->tree_data);
            m_Impl->tree_data = PreparedTreeForestData();
            LoadTreelines();
            m_Impl->progress.store(0.98f);
            break;

        case 7:
            UploadObjMeshGPU(m_Impl->bus_mesh);
            m_Impl->bus_mesh = PreparedObjMesh();
            m_Impl->progress.store(0.99f);
            break;

        case 8:
            UploadObjMeshGPU(m_Impl->lightpole_mesh);
            m_Impl->lightpole_mesh = PreparedObjMesh();
            m_Impl->progress.store(1.0f);
            m_Impl->all_done = true;
            break;

        default:
            m_Impl->progress.store(1.0f);
            m_Impl->all_done = true;
            break;
    }

    return m_Impl->all_done;
}

void SceneAsyncLoader::CancelAndJoin()
{
    if (!m_Impl)
        return;

    m_Impl->cancel_requested.store(true);
    if (m_Impl->worker.joinable())
        m_Impl->worker.join();
}

float SceneAsyncLoader::GetProgress() const
{
    return m_Impl ? m_Impl->progress.load() : 0.0f;
}

bool SceneAsyncLoader::IsDone() const
{
    return m_Impl ? m_Impl->all_done : true;
}

bool SceneAsyncLoader::HasError() const
{
    return m_Impl ? m_Impl->has_error.load() : false;
}

const std::string& SceneAsyncLoader::GetError() const
{
    return m_Impl->error_message;
}

std::unique_ptr<ObjModel> SceneAsyncLoader::TakeBusModel()
{
    return std::move(m_Impl->bus_model);
}
