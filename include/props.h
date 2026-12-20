#ifndef _PROPS_H
#define _PROPS_H

#include <cstdint>
#include <string>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "lighting.h"
#include "scene.h"

#include "gfx/mesh.h"

struct GLFWwindow;
namespace input { struct KeyEvent; }
class Camera;
class Bus;

enum PropFrontAxis
{
    PROP_AXIS_POS_Z = 0,
    PROP_AXIS_NEG_Z = 1,
    PROP_AXIS_POS_X = 2,
    PROP_AXIS_NEG_X = 3
};

enum PropSnapMode
{
    PROP_SNAP_CURB = 0,
    PROP_SNAP_ROAD = 1
};

enum EditorSelectionKind
{
    SEL_NONE = 0,
    SEL_PROP = 1,
    SEL_POLE = 2,
    SEL_TREE = 3,
    SEL_TREELINE = 4
};

struct PropCatalogEntry
{
    std::string              type;
    std::string              obj_path;
    float                    default_scale = 1.0f;
    float                    default_y_off = 0.0f;
    float                    curb_offset   = 1.2f;
    PropFrontAxis            front_axis    = PROP_AXIS_NEG_Z;
    PropSnapMode             snap_mode     = PROP_SNAP_CURB;
    float                    footprint_w   = 2.0f;
    float                    footprint_d   = 2.0f;
    std::vector<std::string> shape_names;
    glm::vec3                bbox_min      = glm::vec3(-1.0f, 0.0f, -1.0f);
    glm::vec3                bbox_max      = glm::vec3(1.0f, 2.0f, 1.0f);
    float                    pick_radius   = 2.0f;
    bool                     loaded        = false;
    bool                     editor_only   = false;
    bool                     random_yaw    = false;
    bool                     fence_mode    = false;
    bool                     is_treeline_strip = false;
    bool                     is_speed_bump     = false;
    gfx::BufferHandle        instance_vbo;
    size_t                   instance_vbo_capacity = 0;
    mutable std::vector<glm::mat4> visible_matrices;
    bool                     instancing_ready      = false;
};

struct PropInstance
{
    int         id             = 0;
    std::string type;
    int         catalog_index  = -1;
    glm::vec3   ground_pos     = glm::vec3(0.0f);
    float       y_offset       = 0.0f;
    float       rotation_y_deg = 0.0f;
    float       scale                = 1.0f;
    glm::mat4   model_matrix         = glm::mat4(1.0f);
    int         waiting_passengers   = 0;
    float       bump_width           = 8.0f;
};

struct EditorUndoEntry
{
    EditorSelectionKind kind = SEL_NONE;
    std::vector<PropInstance>      props_snapshot;
    std::vector<LightPoleInstance> poles_snapshot;

    enum TreeUndoOp { TREE_MODIFIED = 0, TREE_DELETED = 1 };
    TreeUndoOp   tree_op    = TREE_MODIFIED;
    int          tree_index = -1;
    TreeEditData prev_tree;
    std::vector<TreelineRibbon> treelines_snapshot;
};

class PropManager
{
public:
    PropManager();

    bool Init(const char* catalog_path, const char* instances_path);
    void Destroy();
    bool ReloadInstances();
    void ReloadAllEditable();
    void RefreshTerrainHeights();
    bool SaveInstances();
    void SaveSelectedOrAll(bool save_all = false);

    void ToggleEditor();
    bool IsEditorActive() const { return editor_active; }
    void SetShowStopZonesInGame(bool show) { show_stop_zones_in_game = show; }
    bool GetShowStopZonesInGame() const { return show_stop_zones_in_game; }
    int  AddFenceLine(const std::string& prop_type, const std::vector<glm::vec2>& pts, float scale = 1.0f);
    bool UndoLastAction();

    void Update(GLFWwindow* window, double deltaT, const Camera& camera, const Bus& bus);
    void Draw(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& focus_pos, float max_dist) const;
    void DrawGhostPreview() const;
    void SetStopPassengers(int prop_id, int count);
    int  GetStopPassengers(int prop_id) const;
    bool GetStopZoneGeometry(int zone_prop_id, glm::vec3& out_center, float& out_half_x, float& out_half_z, float* out_rot_y_deg = nullptr) const;
    const std::vector<PropInstance>& GetInstances() const { return instances; }

    void DrawStopPassengerBadges(
        GLFWwindow*      window,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& focus_pos,
        float            max_dist
    ) const;
    void DrawPropLabels(
        GLFWwindow*      window,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& focus_pos,
        float            max_dist
    ) const;
    void DrawEditorHUD(GLFWwindow* window) const;

    // Atalhos de teclado do editor (eventos do quadro, input::KeyEvents)
    void OnKeyEvent(const input::KeyEvent& e, const Camera& camera, const Bus& bus);
    void OnMouseButton(GLFWwindow* window, int button, int action, int mods, double xpos, double ypos, const Camera& camera, const Bus& bus);
    void OnCursorPos(double xpos, double ypos);
    void OnScroll(GLFWwindow* window, double yoffset);

private:
    std::string                   catalog_file_path;
    std::string                   instances_file_path;
    std::vector<PropCatalogEntry> catalog;
    std::vector<PropInstance>     instances;
    int                           next_id;

    bool                editor_active;
    bool                show_stop_zones_in_game;
    int                 active_catalog_idx;
    EditorSelectionKind sel_kind;
    int                 selected_index;
    bool                curb_snap_enabled;
    float               ghost_rot_offset_deg;
    float               ghost_scale;
    float               ghost_y_offset;
    float               ghost_bump_width;

    bool        ghost_valid;
    bool        ghost_snapped_to_curb;
    glm::vec3   ghost_pos;
    float       ghost_rot_deg;
    glm::mat4   ghost_matrix;

    bool        key_rot_left;
    bool        key_rot_right;
    bool        key_nudge_left;
    bool        key_nudge_right;
    bool        key_nudge_up;
    bool        key_nudge_down;
    bool        key_shift_held;
    bool        nudge_dirty;
    bool        rot_dirty;
    float       nudge_hold_time;

    double      cursor_x;
    double      cursor_y;
    bool        left_click_tracking;
    double      left_press_x;
    double      left_press_y;
    bool                   fence_dragging;
    std::vector<glm::vec2> fence_pts;
    bool        camera_is_free;
    glm::vec4   cached_cam_pos;
    glm::vec4   cached_cam_view;
    glm::vec4   cached_cam_up;
    float       cached_cam_fov;
    float       cached_cam_ratio;
    bool        cached_cam_persp;
    float       cached_cam_ortho_dist;

    std::vector<EditorUndoEntry> undo_stack;
    std::string status_message;
    double      status_timer;

    int  FindCatalogIndex(const std::string& type) const;
    void RebuildInstanceTransform(PropInstance& inst) const;
    void SyncBridgeColliders() const;
    void ClearSelection();
    void SelectObject(EditorSelectionKind kind, int idx);
    void PushUndoForSelection(bool tree_deleted = false);
    void PopUndoSnapshot();
    void SetStatus(const std::string& msg, double duration = 3.0);

    void UpdateGhostFromCursor(GLFWwindow* window, const Camera& camera, const Bus& bus);
    void PlaceAtGhost();
    void PlaceFenceFromPoints();
    void PlaceBesideBus(const Bus& bus);
    void DeleteSelected();
    void CycleSelectionNearby(const glm::vec3& focus_pos);
    void SelectNearestAny(const glm::vec3& focus_pos);
    void NudgeSelected(float forward_amount, float right_amount);
    void ApplyRotationDelta(float delta_deg);
    void ApplyScaleDelta(float delta_scale);
    void ApplyYOffsetDelta(float delta_y);
    void FlipSelectedOrGhost180();

    void DrawPropObject(const PropCatalogEntry& cat, const glm::mat4& model_mat, const glm::vec3& tint, float alpha) const;
    void InitCatalogInstancing(PropCatalogEntry& cat);
    void DrawCatalogInstanced(const PropCatalogEntry& cat, std::int32_t instance_count) const;

    struct SpeedBumpGpuMesh
    {
        int     prop_id     = -1;
        gfx::MeshHandle   mesh;
        gfx::BufferHandle vbo;
        gfx::BufferHandle ebo;
        std::int32_t           index_count = 0;
    };
    mutable std::vector<SpeedBumpGpuMesh> speed_bump_meshes;
    mutable SpeedBumpGpuMesh              ghost_bump_mesh;

    void BuildSpeedBumpMesh(SpeedBumpGpuMesh& mesh, const glm::vec3& center, float rot_y_deg, float width, float length, float height) const;
    void DestroySpeedBumpMesh(SpeedBumpGpuMesh& mesh) const;
    void DestroySpeedBumpMeshes() const;
    void DrawSpeedBumpMesh(const SpeedBumpGpuMesh& mesh, const glm::vec3& tint, float alpha) const;
};

extern PropManager g_Props;

#endif // _PROPS_H
