#ifndef _SCENE_H
#define _SCENE_H

#include <string>
#include <vector>
#include <map>
#include <stack>
#include <memory>
#include <cmath>
#include <algorithm>

#include <glad/glad.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <tiny_obj_loader.h>

// Identificadores de objetos passados ao Fragment Shader
#define SPHERE          0
#define BUNNY           1
#define PLANE           2
#define BUS             3  // Ônibus: parâmetros vêm da tabela de materiais (bus_materials.cpp)
#define LIGHTPOLE       4
#define LIGHTBULB       5
#define HEADLIGHT_LENS  6
#define TREE_TRUNK      7
#define TREE_CANOPY     8
#define CURB            11 // Meio-fio 3D geométrico
#define PROP            12 // Props genéricos do cenário (paradas, bancos, placas, etc.)
#define STOP_REQUEST_LIGHT 13 // Luz vermelha de parada solicitada no painel do ônibus
#define TAIL_LIGHT_DIM     14 // Lanterna traseira vermelha (acesa fraca com a luz ligada)
#define BRAKE_LIGHT_BRIGHT 15 // Luz de freio vermelha (forte ao frear + 3ª luz central)
#define BLINKER_LIGHT          16 // Pisca/seta âmbar (dianteiro, lateral e traseiro)
#define REVERSE_LIGHT          17 // Luz de ré branca
#define HEADLIGHT_LENS_WITH_REAR 18 // Farol dianteiro + luzes traseiras superiores (tecla L)
#define BUS_SIGN_LIGHT           19 // Emissividade fraca do letreiro quando o ônibus está ligado
#define MIRROR                   20 // Vidro dos retrovisores externos (textura da câmera traseira em FBO)
#define BRIDGE_ASPHALT           23 // Topo asfaltado de pontes (ponte, ponte_sem_guarda)
#define BRIDGE_CONCRETE          24 // Base, laterais e guarda-corpo em concreto de pontes
#define SPEED_BUMP               25 // Quebra-molas procedural com material de asfalto contínuo

// Estrutura que representa um modelo geométrico carregado a partir de um arquivo .obj
struct ObjModel
{
    tinyobj::attrib_t                 attrib;
    std::vector<tinyobj::shape_t>     shapes;
    std::vector<tinyobj::material_t>  materials;
    std::string                       basepath; // Diretório do .obj (resolve caminhos do .mtl e das texturas)

    ObjModel(const char* filename, const char* basepath = NULL, bool triangulate = true);
};

// Material de um .obj já enviado à GPU: o nome (usemtl) identifica o material;
// os parâmetros de iluminação ficam no código (ex.: tabela em bus_materials.cpp)
struct SceneMaterial
{
    std::string name;
    GLuint      diffuse_texture = 0; // 0 = material sem textura
    glm::vec3   Kd              = glm::vec3(0.85f);
    glm::vec3   Ks              = glm::vec3(0.10f);
    float       Ns              = 32.0f;
    float       alpha           = 1.0f;
};

// Trecho contíguo do index buffer de um objeto que usa um único material
struct SceneSubMesh
{
    int    material_index; // Índice em g_SceneMaterials (-1 = sem material)
    size_t first_index;
    size_t num_indices;
};

// Estrutura com dados necessários para renderizar cada parte/objeto da cena virtual
struct SceneObject
{
    std::string  name;
    size_t       first_index;
    size_t       num_indices;
    GLenum       rendering_mode;
    GLuint       vertex_array_object_id;
    glm::vec3    bbox_min;
    glm::vec3    bbox_max;
    std::vector<SceneSubMesh> submeshes; // Triângulos agrupados por material (cobrem todo o objeto)
};

// Dicionário com os objetos da cena virtual
extern std::map<std::string, SceneObject> g_VirtualScene;

// Materiais de todos os .obj carregados (indexados por SceneSubMesh::material_index)
extern std::vector<SceneMaterial> g_SceneMaterials;

// Deslocamento aplicado aos vértices do ônibus por MoveBusOriginToRearAxle (somar às
// coordenadas originais do .obj para obter as coordenadas do modelo carregado)
extern glm::vec3 g_BusOriginShift;

// Unidade de textura reservada para a textura difusa do material sendo desenhado.
// Fica abaixo de 16 (mínimo garantido de GL_MAX_TEXTURE_IMAGE_UNITS) e acima das unidades 0-8 do terreno.
const GLuint kMaterialTextureUnit       = 15;
const GLuint kTerrainNormalsTextureUnit = 16;
const GLuint kTerrainArmTextureUnit     = 17;
const GLuint kTreelineTextureUnit       = 18;

// Pilha de matrizes de modelagem
extern std::stack<glm::mat4> g_MatrixStack;

// Funções da pilha de modelagem
void PushMatrix(glm::mat4 M);
void PopMatrix(glm::mat4& M);

// Funções de manipulação de malha, terreno (heightmap 16-bit em escala real 1px = 1m) e cena
void BuildTrianglesAndAddToVirtualScene(ObjModel* model);
void ComputeNormals(ObjModel* model);
void BuildHeightmapAndAddToVirtualScene(
    const char* filename,
    const char* object_name  = "terrain",
    float       grid_spacing = 1.0f,
    float       min_altitude = 33.0f,
    float       delta_h      = 104.043f,
    float       uv_tile      = 1.0f,
    const char* mask_filename = "../../../data/terrain/valid_mask.png"
);
float GetTerrainHeight(float world_x, float world_z);
void DrawVirtualObject(const char* object_name);
void DrawTerrain(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cam_pos,
    bool             reduced_detail   = false,
    bool             water_reflection = false
);
void DrawVirtualObjectInstanced(const char* object_name, GLsizei instance_count);
void DrawVirtualSubMesh(const SceneObject& obj, const SceneSubMesh& sub);
const SceneMaterial* GetSceneMaterial(int material_index);
// Liga a textura difusa do material (ou desliga, se mat == nullptr / sem textura) para o próximo draw
void BindSceneMaterialTexture(const SceneMaterial* mat);
// Carrega um modelo .obj de prop com suas texturas do .mtl e prefixo único na g_VirtualScene
bool LoadPropModelToVirtualScene(
    const char*               filename,
    const std::string&        name_prefix,
    std::vector<std::string>& out_shape_names,
    glm::vec3&                out_bbox_min,
    glm::vec3&                out_bbox_max
);

// Grade espacial 2D (layout CSR em vetores planos) para consultas rápidas por raio no plano XZ
class SpatialGrid2D
{
public:
    void Clear()
    {
        m_CellOffsets.clear();
        m_ItemIndices.clear();
        m_ItemPositions.clear();
        m_MinX = 0.0f;
        m_MinZ = 0.0f;
        m_MaxX = 0.0f;
        m_MaxZ = 0.0f;
        m_CellSize = 64.0f;
        m_GridW = 0;
        m_GridH = 0;
    }

    bool Empty() const { return m_ItemIndices.empty(); }
    int GetGridWidth() const { return m_GridW; }
    int GetGridHeight() const { return m_GridH; }

    template <typename PositionFunc>
    void Build(size_t item_count, PositionFunc get_xz, float cell_size = 64.0f)
    {
        if (item_count == 0)
        {
            Clear();
            return;
        }

        glm::vec2 p0 = get_xz(0);
        m_MinX = m_MaxX = p0.x;
        m_MinZ = m_MaxZ = p0.y;
        for (size_t i = 1; i < item_count; ++i)
        {
            glm::vec2 p = get_xz(i);
            m_MinX = std::min(m_MinX, p.x);
            m_MaxX = std::max(m_MaxX, p.x);
            m_MinZ = std::min(m_MinZ, p.y);
            m_MaxZ = std::max(m_MaxZ, p.y);
        }

        m_CellSize = std::max(1.0f, cell_size);
        m_GridW = std::max(1, static_cast<int>(std::floor((m_MaxX - m_MinX) / m_CellSize)) + 1);
        m_GridH = std::max(1, static_cast<int>(std::floor((m_MaxZ - m_MinZ) / m_CellSize)) + 1);

        const size_t num_cells = static_cast<size_t>(m_GridW) * static_cast<size_t>(m_GridH);
        std::vector<size_t> counts(num_cells, 0);

        for (size_t i = 0; i < item_count; ++i)
        {
            glm::vec2 p = get_xz(i);
            int cx = std::max(0, std::min(m_GridW - 1, static_cast<int>(std::floor((p.x - m_MinX) / m_CellSize))));
            int cz = std::max(0, std::min(m_GridH - 1, static_cast<int>(std::floor((p.y - m_MinZ) / m_CellSize))));
            counts[static_cast<size_t>(cz) * static_cast<size_t>(m_GridW) + static_cast<size_t>(cx)] += 1;
        }

        m_CellOffsets.assign(num_cells + 1, 0);
        for (size_t c = 0; c < num_cells; ++c)
            m_CellOffsets[c + 1] = m_CellOffsets[c] + counts[c];

        m_ItemIndices.resize(item_count);
        m_ItemPositions.resize(item_count);
        std::vector<size_t> cursor = m_CellOffsets;

        for (size_t i = 0; i < item_count; ++i)
        {
            glm::vec2 p = get_xz(i);
            int cx = std::max(0, std::min(m_GridW - 1, static_cast<int>(std::floor((p.x - m_MinX) / m_CellSize))));
            int cz = std::max(0, std::min(m_GridH - 1, static_cast<int>(std::floor((p.y - m_MinZ) / m_CellSize))));
            size_t cell = static_cast<size_t>(cz) * static_cast<size_t>(m_GridW) + static_cast<size_t>(cx);
            size_t dst = cursor[cell]++;
            m_ItemIndices[dst] = i;
            m_ItemPositions[dst] = p;
        }
    }

    template <typename Callback>
    void QueryRadius(float cx, float cz, float radius, Callback callback) const
    {
        if (m_GridW <= 0 || m_GridH <= 0 || radius <= 0.0f)
            return;

        if (cx + radius < m_MinX || cx - radius > m_MaxX ||
            cz + radius < m_MinZ || cz - radius > m_MaxZ)
            return;

        int ix0 = std::max(0, std::min(m_GridW - 1, static_cast<int>(std::floor((cx - radius - m_MinX) / m_CellSize))));
        int ix1 = std::max(0, std::min(m_GridW - 1, static_cast<int>(std::floor((cx + radius - m_MinX) / m_CellSize))));
        int iz0 = std::max(0, std::min(m_GridH - 1, static_cast<int>(std::floor((cz - radius - m_MinZ) / m_CellSize))));
        int iz1 = std::max(0, std::min(m_GridH - 1, static_cast<int>(std::floor((cz + radius - m_MinZ) / m_CellSize))));

        const float radius_sq = radius * radius;
        for (int gz = iz0; gz <= iz1; ++gz)
        {
            const size_t row_base = static_cast<size_t>(gz) * static_cast<size_t>(m_GridW);
            for (int gx = ix0; gx <= ix1; ++gx)
            {
                const size_t cell = row_base + static_cast<size_t>(gx);
                const size_t begin_k = m_CellOffsets[cell];
                const size_t end_k   = m_CellOffsets[cell + 1];
                for (size_t k = begin_k; k < end_k; ++k)
                {
                    const float dx = m_ItemPositions[k].x - cx;
                    const float dz = m_ItemPositions[k].y - cz;
                    const float d2 = dx * dx + dz * dz;
                    if (d2 <= radius_sq)
                        callback(m_ItemIndices[k], d2);
                }
            }
        }
    }

private:
    float                    m_MinX = 0.0f;
    float                    m_MinZ = 0.0f;
    float                    m_MaxX = 0.0f;
    float                    m_MaxZ = 0.0f;
    float                    m_CellSize = 64.0f;
    int                      m_GridW = 0;
    int                      m_GridH = 0;
    std::vector<size_t>      m_CellOffsets;
    std::vector<size_t>      m_ItemIndices;
    std::vector<glm::vec2>   m_ItemPositions;
};

// Carregamento e renderização das árvores 3D instanciadas no terreno
// DrawTreeForest: radius < 0.0f usa g_TreeDrawRadius; radius == 0.0f (ou g_TreeDrawRadius <= 0.0f) renderiza 100% das árvores.
void BuildTreeForestAndAddToVirtualScene(
    const char* obj_filename       = "../../../data/tree.obj",
    const char* instances_filename = "../../../data/terrain/trees.txt"
);
void DrawTreeForest(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cam_pos,
    const glm::vec3& center,
    float            radius           = -1.0f,
    bool             reduced_detail   = false,
    bool             water_reflection = false,
    bool             fog_enabled      = true,
    const glm::vec4& clip_plane       = glm::vec4(0.0f)
);
void ReloadTreeImpostorShader();
void DestroyTreeImpostors();
size_t GetVisibleTreeCount();
size_t GetTotalTreeCount();
struct TreeEditData
{
    glm::vec3 position;
    float     scale;
    float     yaw_rad;
};
int  PickTreeByRay(const glm::vec4& ray_origin, const glm::vec4& ray_dir, float max_dist, float& out_t);
int  FindNearestTree(float world_x, float world_z, float max_radius);
bool GetTreeEditData(int index, TreeEditData& out_data);
bool UpdateTreeInstance(int index, float world_x, float world_z, float scale, float yaw_rad);
bool DeleteTreeInstance(int index);
int  EraseTreesInRadius(float world_x, float world_z, float radius, std::vector<TreeEditData>* out_erased = nullptr);
int  InsertTreeInstance(int index_hint, float world_x, float world_z, float scale, float yaw_rad);
void SetSelectedTreeIndex(int index);
int  GetSelectedTreeIndex();
bool SaveTreesToFile(const char* filename = "../../../data/terrain/trees.txt");
bool ReloadTreesFromFile(const char* filename = "../../../data/terrain/trees.txt");
void DrawRoadCurbs();

// Paredes de mata fechada (treelines) editáveis para cobertura de fundo
struct TreelineRibbon
{
    float                  height = 22.0f;
    std::vector<glm::vec2> points;
};
void LoadTreelines(const char* filepath = "../../../data/terrain/treelines.txt");
void RebuildTreelinesGPU();
void DrawTreelines();
std::vector<TreelineRibbon>& GetTreelines();
bool SaveTreelines(const char* filepath = "../../../data/terrain/treelines.txt");

// Atualização e reconstrução em tempo real do terreno / splatmaps (Editor de Terreno F5)
bool GetTerrainDimensions(int& out_w, int& out_h, float& out_grid_spacing, float& out_min_alt, float& out_delta_h);
bool IsPointOnSidewalk(float world_x, float world_z);
void SetSidewalkStyle(int style);
int  GetSidewalkStyle();
void UpdateTerrainSplatmapRegionGPU(
    int                  splat_index,
    int                  x0,
    int                  y0,
    int                  w,
    int                  h,
    const unsigned char* rgba_full,
    int                  full_w,
    int                  full_h
);
void UpdateTerrainHeightPatchGPU(int x0, int z0, int x1, int z1, const std::vector<float>& heights_orig);
void RebuildTerrainFromMemory(
    const std::vector<float>& heights_orig,
    int                       hm_w,
    int                       hm_h,
    const unsigned char*      splat0_rgba,
    int                       sp_w,
    int                       sp_h,
    const unsigned char*      splat1_rgba
);

// Funções de shaders e GPU
void LoadShadersFromFiles();
GLuint LoadShader_Vertex(const char* filename);
GLuint LoadShader_Fragment(const char* filename);
void LoadShader(const char* filename, GLuint shader_id);
GLuint CreateGpuProgram(GLuint vertex_shader_id, GLuint fragment_shader_id);

// Funções de texturas (RGB sRGB e RGBA Linear para Splatmaps)
bool LoadTextureImage(const char* filename, bool flip_vertically = true, GLint wrap_mode = GL_REPEAT, bool optional = false);
bool LoadTextureImageRGBA(const char* filename, bool flip_vertically = false, GLint wrap_mode = GL_CLAMP_TO_EDGE, bool optional = false);
void LoadTerrainTextures();

// Variáveis globais dos uniforms do shader
extern GLuint g_GpuProgramID;
extern GLint  g_model_uniform;
extern GLint  g_view_uniform;
extern GLint  g_projection_uniform;
extern GLint  g_object_id_uniform;
extern GLint  g_bbox_min_uniform;
extern GLint  g_bbox_max_uniform;
extern GLint  g_use_instancing_uniform;
extern GLint  g_use_material_texture_uniform;
extern GLint  g_material_kd_uniform;
extern GLint  g_material_ks_uniform;
extern GLint  g_material_q_uniform;
extern GLint  g_material_clearcoat_uniform;
extern GLint  g_material_metallic_uniform;
extern GLint  g_material_roughness_uniform;
extern GLint  g_material_clearcoat_gloss_uniform;
extern GLint  g_material_alpha_mode_uniform;
extern GLint  g_prop_tint_uniform;
extern GLint  g_prop_alpha_uniform;
extern GLint  g_clip_plane_uniform;
extern GLint  g_has_water_system_uniform;
extern GLint  g_camera_pos_uniform;
extern GLint  g_has_satellite_texture_uniform;
extern float  g_TreeDrawRadius;
const float   kTreeRadiusLow = 180.0f; // F6: círculo menor (maior performance)
const float   kTreeRadiusMed = 350.0f; // F7: círculo padrão
const float   kTreeRadiusAll = 0.0f;   // F8: 100% das árvores (sem culling de raio)
extern GLuint g_NumLoadedTextures;
extern bool   g_HasSatelliteTexture;
extern bool   g_SatelliteTerrainMode;
extern bool   g_HasTerrainSplatmaps;
extern bool   g_HasTerrainPbrMaps;
extern bool   g_TerrainPbrEnabled;
void SetTerrainPbrEnabled(bool enabled);

// Carregamento assíncrono em duas fases (CPU em thread secundária + upload fatiado na GPU)
class SceneAsyncLoader
{
public:
    SceneAsyncLoader();
    ~SceneAsyncLoader();

    void Start(int max_tex_size);
    bool PumpGpuUploadStep();
    void CancelAndJoin();

    float GetProgress() const;
    bool IsDone() const;
    bool HasError() const;
    const std::string& GetError() const;
    std::unique_ptr<ObjModel> TakeBusModel();

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

#endif // _SCENE_H
