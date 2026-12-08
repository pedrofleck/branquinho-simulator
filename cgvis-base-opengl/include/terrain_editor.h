#ifndef _TERRAIN_EDITOR_H
#define _TERRAIN_EDITOR_H

#include <string>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

struct GLFWwindow;
class Camera;

enum TerrainTool
{
    TOOL_NEW_ROAD   = 0, // [1] Nova Rua (clique e arraste contínuo, largura padrão)
    TOOL_WIDEN_ROAD = 1, // [2] Alargar / Estreitar Rua existente (offset SDF)
    TOOL_SCULPT     = 2, // [3] Relevo (Subir/Descer, Aplanar, Suavizar)
    TOOL_PAINT      = 3, // [4] Pintar Materiais (8 canais)
    TOOL_ERASE_ROAD = 4  // [5] Apagar Rua (clique e arraste contínuo)
};

enum SculptSubMode
{
    SCULPT_RAISE_LOWER = 0,
    SCULPT_FLATTEN     = 1,
    SCULPT_SMOOTH      = 2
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
};

class TerrainEditor
{
public:
    TerrainEditor();

    void ToggleEditor();
    void CloseEditor();
    bool IsActive() const { return active; }

    void Update(GLFWwindow* window, double deltaT, const Camera& camera);
    void DrawOverlay(const glm::mat4& view, const glm::mat4& projection);
    void DrawHUD(GLFWwindow* window) const;

    void OnKey(GLFWwindow* window, int key, int action, int mod);
    void OnMouseButton(GLFWwindow* window, int button, int action, int mods, double xpos, double ypos, const Camera& camera);
    void OnCursorPos(double xpos, double ypos);
    void OnScroll(double yoffset);

private:
    bool active;
    bool data_loaded;
    bool dirty;
    bool backup_created;

    std::string hm_path;
    std::string sp0_path;
    std::string sp1_path;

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
    int           paint_channel; // 0..7
    float         road_width;    // m (TOOL_NEW_ROAD / TOOL_ERASE_ROAD)
    float         widen_amount;  // m (TOOL_WIDEN_ROAD)
    float         brush_radius;  // m (TOOL_SCULPT / TOOL_PAINT / TOOL_WIDEN_ROAD influence)
    float         sculpt_strength; // m/s
    bool          auto_level_road;

    bool       cursor_valid;
    glm::vec4  cursor_hit;
    double     cursor_x, cursor_y;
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
    int                    stroke_hm_x0, stroke_hm_z0, stroke_hm_x1, stroke_hm_z1;
    int                    stroke_sp_x0, stroke_sp_y0, stroke_sp_x1, stroke_sp_y1;
    TerrainUndoROI         pending_undo;

    std::vector<TerrainUndoROI> undo_stack;
    std::string status_msg;
    double      status_timer;

    unsigned int overlay_prog;
    unsigned int overlay_vao;
    unsigned int overlay_vbo;
    int          overlay_view_loc;
    int          overlay_proj_loc;

    bool EnsureLoaded();
    void EnsureOverlayGL();
    void SetStatus(const std::string& msg, double duration = 3.0);

    bool UpdateCursorHit(const Camera& camera);
    void BeginStroke();
    void ContinueStroke(double dt);
    void EndStroke();

    void ApplyNewOrEraseRoadStroke(bool erase_mode);
    void ApplyWidenRoadStroke(bool narrow_mode);
    void ApplySculptBrush(float cx, float cz, float dt, bool invert);
    void ApplyPaintBrush(float cx, float cz, float dt);

    TerrainUndoROI CaptureUndoROI(int hx0, int hz0, int hx1, int hz1, int sx0, int sy0, int sx1, int sy1) const;
    void PushUndo(const TerrainUndoROI& roi);
    void PopUndo();

    void RebuildAll();
    bool SaveAll();
};

extern TerrainEditor g_TerrainEditor;

#endif // _TERRAIN_EDITOR_H
