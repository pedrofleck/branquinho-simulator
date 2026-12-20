#ifndef _TERRAIN_EDITOR_H
#define _TERRAIN_EDITOR_H

#include <string>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "scene.h"
#include "gfx/program.h"

struct GLFWwindow;
namespace input { struct KeyEvent; }
class Camera;

enum TerrainTool
{
    TOOL_NEW_ROAD   = 0, // [1] Nova Rua (clique e arraste contínuo, largura padrão)
    TOOL_ERASE_ROAD = 1, // [2] Remover Rua (clique e arraste contínuo)
    TOOL_WIDEN_ROAD = 2, // [3] Alargar / Estreitar Rua existente (offset SDF)
    TOOL_SIDEWALK   = 3, // [4] Calçada no entorno do asfalto (0.6m .. 4.0m)
    TOOL_SCULPT     = 4, // [5] Relevo (Subir/Descer, Aplanar, Suavizar)
    TOOL_PAINT      = 5, // [6] Pintar Materiais (8 canais)
    TOOL_TREELINE   = 6, // [7] Mata Fundo (paredes de floresta fechada)
    TOOL_FENCE      = 7, // [8] Cerca de Pedra/Concreto (linha contínua)
    TOOL_ERASE_TREES = 8 // [9] Spray Removedor de Árvores
};

enum SculptSubMode
{
    SCULPT_RAISE    = 0,
    SCULPT_LOWER    = 1,
    SCULPT_FLATTEN  = 2,
    SCULPT_SMOOTH   = 3
};

struct SidewalkPedZone
{
    int                    density = 1; // 0=Pouco, 1=Medio, 2=Muito
    float                  width   = 1.0f;
    std::vector<glm::vec2> points;
};

struct TerrainUndoROI
{
    int hm_x0 = 0, hm_z0 = 0, hm_w = 0, hm_h = 0;
    std::vector<float> hm_prev;

    int sp_x0 = 0, sp_y0 = 0, sp_w = 0, sp_h = 0;
    std::vector<unsigned char> sp0_prev;
    std::vector<unsigned char> sp1_prev;

    bool has_hm = false;
    bool has_sp = false;
    bool affects_geometry = false;
    bool affects_props = false;
    bool has_treelines = false;
    std::vector<TreelineRibbon> treelines_prev;
    bool has_sidewalk_ped_zones = false;
    size_t sidewalk_ped_zones_prev_size = 0;
    std::vector<SidewalkPedZone> sidewalk_ped_zones_prev;
    std::vector<TreeEditData> erased_trees;
};

struct UIButtonRect
{
    float x0, y0, x1, y1; // pixel coordinates (top-left origin)
    int   action_id;
    int   param;
    std::string label;
    bool  selected;
};

class TerrainEditor
{
public:
    TerrainEditor();

    void ToggleEditor();
    void CloseEditor();
    bool IsActive() const { return active; }
    bool IsMouseOverUI(double xpos, double ypos) const;

    void Update(GLFWwindow* window, double deltaT, const Camera& camera);
    void DrawOverlay(const glm::mat4& view, const glm::mat4& projection);
    void DrawHUD(GLFWwindow* window);

    // Atalhos de teclado do editor (eventos do quadro, input::KeyEvents)
    void OnKeyEvent(const input::KeyEvent& e);
    // Retorna true se o clique foi consumido pelo menu UI (nao deve girar a camera)
    bool OnMouseButton(GLFWwindow* window, int button, int action, int mods, double xpos, double ypos, const Camera& camera);
    void OnCursorPos(double xpos, double ypos);
    void OnScroll(double yoffset);

private:
    bool active;
    bool data_loaded;
    bool dirty;
    bool backup_created;

    // Estado salvo de iluminação e câmera ao abrir F5
    int    saved_time_mode;
    double saved_time_hours;
    float  saved_sun_angle;
    bool   auto_entered_free_cam;

    std::string hm_path;
    std::string sp0_path;
    std::string sp1_path;
    std::string sw_cfg_path;

    int   hm_w, hm_h;
    float grid_spacing;
    float min_alt;
    float delta_h;
    std::vector<float> heights_orig;

    int sp_w, sp_h;
    std::vector<unsigned char> splat0;
    std::vector<unsigned char> splat1;

    TerrainTool   tool;
    SculptSubMode sculpt_mode;
    int           paint_channel;   // 0..7
    float         road_width;      // m [5.0 .. 26.0]
    float         widen_amount;    // m [0.5 .. 8.0]
    bool          widen_narrow_mode;
    float         sidewalk_width;  // m [0.6 .. 4.0], padrao 1.0
    int           sidewalk_style;  // 0 = Concreto, 1 = Basalto
    int           sidewalk_ped_density; // 0 = Pouco, 1 = Medio, 2 = Muito
    bool          sidewalk_remove_mode;
    std::vector<SidewalkPedZone> sidewalk_ped_zones;
    bool          trees_dirty;
    float         brush_radius;    // m [3.0 .. 60.0]
    float         sculpt_strength; // m/s [0.5 .. 15.0]
    bool          auto_level_road;
    bool          dual_avenue_mode;
    float         treeline_height; // m [10.0 .. 40.0]
    bool          treeline_remove_mode;

    bool       cursor_valid;
    glm::vec4  cursor_hit;
    double     cursor_x, cursor_y;
    GLFWwindow* window = nullptr;   // Janela do jogo (para o tamanho no raio do cursor)
    bool       right_dragging;
    bool       shift_held;
    bool       camera_is_free;

    glm::vec4  cached_cam_pos;
    glm::vec4  cached_cam_view;
    glm::vec4  cached_cam_up;
    float      cached_cam_fov;
    float      cached_cam_ratio;
    bool       cached_cam_persp;
    float      cached_cam_ortho_dist;

    std::vector<glm::vec2> stroke_pts;
    float                  flatten_target_y;
    bool                   sculpt_stroke_active;
    TerrainUndoROI         pending_undo;

    std::vector<TerrainUndoROI> undo_stack;
    std::string status_msg;
    double      status_timer;

    // Menu 2D clicável
    float                     panel_x0, panel_y0, panel_x1, panel_y1;
    std::vector<UIButtonRect> ui_buttons;
    void RebuildMenuLayout(int win_w, int win_h);
    bool HandleMenuClick(double xpos, double ypos);

    gfx::ProgramHandle overlay_prog;
    gfx::MeshHandle   overlay_lines_mesh; // Anel do pincel e faixa de rua (linhas)
    gfx::MeshHandle   overlay_tris_mesh;  // Painel do menu (triângulos)
    gfx::BufferHandle overlay_vbo;        // Compartilhado pelas duas malhas
    gfx::UniformLocation overlay_view_loc;
    gfx::UniformLocation overlay_proj_loc;

    bool EnsureLoaded();
    void EnsureOverlayGL();
    void SetStatus(const std::string& msg, double duration = 3.0);

    bool UpdateCursorHit(const Camera& camera);
    void BeginStroke();
    void ContinueStroke(double dt);
    void EndStroke();

    void ApplyNewOrEraseRoadStroke(bool erase_mode);
    void ApplyWidenRoadStroke(bool narrow_mode);
    void ApplySidewalkAllRoads(bool remove_mode);
    void ApplySidewalkStroke(bool remove_mode);
    void ApplySculptBrush(float cx, float cz, float dt, bool invert);
    void ApplyPaintBrush(float cx, float cz, float dt);

    TerrainUndoROI CaptureUndoROI(int hx0, int hz0, int hx1, int hz1, int sx0, int sy0, int sx1, int sy1, bool affects_geom) const;
    void PushUndo(const TerrainUndoROI& roi);
    void PopUndo();

    void RebuildAll();
    bool SaveAll();
};

extern TerrainEditor g_TerrainEditor;

#endif // _TERRAIN_EDITOR_H
