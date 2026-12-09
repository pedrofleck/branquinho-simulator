#include "props.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

#include "bus.h"
#include "camera.h"
#include "collisions.h"
#include "lighting.h"
#include "matrices.h"
#include "scene.h"

void  TextRendering_PrintString(GLFWwindow* window, const std::string& str, float x, float y, float scale = 1.0f);
float TextRendering_LineHeight(GLFWwindow* window);
float TextRendering_CharWidth(GLFWwindow* window);
void  TextRendering_DrawPassengerBadge(
    GLFWwindow* window,
    float       ndc_x,
    float       ndc_y,
    float       radius_px,
    int         count,
    float       r,
    float       g,
    float       b,
    float       alpha
);

PropManager g_Props;

namespace
{
const float kPi                  = 3.14159265358979323846f;
const float kDegToRad            = kPi / 180.0f;
const float kRadToDeg            = 180.0f / kPi;
const float kSpeedBumpLength     = 3.70f;
const float kSpeedBumpHeight     = 0.10f;
const float kSpeedBumpCurbMargin = 0.16f;
const int   kSpeedBumpGridX      = 24;
const int   kSpeedBumpGridZ      = 24;

float WrapDeg360(float deg)
{
    deg = std::fmod(deg, 360.0f);
    if (deg < 0.0f)
        deg += 360.0f;
    return deg;
}

PropFrontAxis ParseFrontAxis(const std::string& s)
{
    if (s == "+Z" || s == "pos_z" || s == "Z+") return PROP_AXIS_POS_Z;
    if (s == "-Z" || s == "neg_z" || s == "Z-") return PROP_AXIS_NEG_Z;
    if (s == "+X" || s == "pos_x" || s == "X+") return PROP_AXIS_POS_X;
    if (s == "-X" || s == "neg_x" || s == "X-") return PROP_AXIS_NEG_X;
    return PROP_AXIS_NEG_Z;
}

PropSnapMode ParseSnapMode(const std::string& s)
{
    if (s == "road" || s == "center" || s == "asphalt" || s == "interior")
        return PROP_SNAP_ROAD;
    return PROP_SNAP_CURB;
}

float ComputeYawDegFromRoadNormal(float nx, float nz, PropFrontAxis axis)
{
    float rad = 0.0f;
    switch (axis)
    {
        case PROP_AXIS_POS_Z: rad = std::atan2(nx, nz);   break;
        case PROP_AXIS_NEG_Z: rad = std::atan2(-nx, -nz); break;
        case PROP_AXIS_POS_X: rad = std::atan2(-nz, nx);  break;
        case PROP_AXIS_NEG_X: rad = std::atan2(nz, -nx);  break;
    }
    return WrapDeg360(rad * kRadToDeg);
}

std::string ResolveRepoPath(const std::string& raw)
{
    if (raw.empty())
        return raw;
    if (raw[0] == '/' || raw[0] == '\\' ||
        (raw.size() >= 2 && raw[1] == ':') ||
        raw.compare(0, 3, "../") == 0 ||
        raw.compare(0, 3, "..\\") == 0)
    {
        return raw;
    }
    return std::string("../../../") + raw;
}
} // namespace

PropManager::PropManager()
    : next_id(1)
    , editor_active(false)
    , active_catalog_idx(0)
    , sel_kind(SEL_NONE)
    , selected_index(-1)
    , curb_snap_enabled(true)
    , ghost_rot_offset_deg(0.0f)
    , ghost_scale(1.0f)
    , ghost_y_offset(0.0f)
    , ghost_bump_width(8.0f)
    , ghost_valid(false)
    , ghost_snapped_to_curb(false)
    , ghost_pos(0.0f)
    , ghost_rot_deg(0.0f)
    , ghost_matrix(Matrix_Identity())
    , key_rot_left(false)
    , key_rot_right(false)
    , key_nudge_left(false)
    , key_nudge_right(false)
    , key_nudge_up(false)
    , key_nudge_down(false)
    , key_shift_held(false)
    , nudge_dirty(false)
    , rot_dirty(false)
    , nudge_hold_time(0.0f)
    , cursor_x(0.0)
    , cursor_y(0.0)
    , left_click_tracking(false)
    , left_press_x(0.0)
    , left_press_y(0.0)
    , fence_dragging(false)
    , camera_is_free(false)
    , cached_cam_pos(0.0f, 0.0f, 0.0f, 1.0f)
    , cached_cam_view(0.0f, 0.0f, -1.0f, 0.0f)
    , cached_cam_up(0.0f, 1.0f, 0.0f, 0.0f)
    , cached_cam_fov(kPi / 3.0f)
    , cached_cam_ratio(1.0f)
    , cached_cam_persp(true)
    , cached_cam_ortho_dist(12.0f)
    , status_timer(0.0)
    , show_stop_zones_in_game(false)
{
}

int PropManager::FindCatalogIndex(const std::string& type) const
{
    for (size_t i = 0; i < catalog.size(); ++i)
    {
        if (catalog[i].type == type)
            return static_cast<int>(i);
    }
    return -1;
}

void PropManager::RebuildInstanceTransform(PropInstance& inst) const
{
    float terrain_y = GetTerrainHeight(inst.ground_pos.x, inst.ground_pos.z);
    inst.ground_pos.y = terrain_y + inst.y_offset;
    inst.model_matrix =
        Matrix_Translate(inst.ground_pos.x, inst.ground_pos.y, inst.ground_pos.z) *
        Matrix_Rotate_Y(inst.rotation_y_deg * kDegToRad) *
        Matrix_Scale(inst.scale, inst.scale, inst.scale);

    if (inst.type == "quebra_molas")
    {
        glm::vec4 center, n_cross;
        float road_w = 0.0f;
        if (Collisions::FindRoadCenter(inst.ground_pos.x, inst.ground_pos.z, 22.0f, center, n_cross, road_w))
            inst.bump_width = std::max(2.0f, road_w - kSpeedBumpCurbMargin) * inst.scale;
        else
            inst.bump_width = 8.0f * inst.scale;
    }
}

void PropManager::SyncBridgeColliders() const
{
    std::vector<BridgeCollider> bridges;
    std::vector<GuardrailOBB> guardrails;
    std::vector<BusStopZone> stop_zones;
    std::vector<SpeedBumpCollider> speed_bumps;

    for (size_t i = 0; i < speed_bump_meshes.size(); ++i)
        DestroySpeedBumpMesh(speed_bump_meshes[i]);
    speed_bump_meshes.clear();

    auto make_rail_obb = [](const glm::vec4& center, const glm::vec4& ax, const glm::vec4& az,
                            float half_x, float half_z, float y_min, float y_max) -> GuardrailOBB {
        GuardrailOBB gr;
        gr.center = center;
        gr.axis_x = ax;
        gr.axis_z = az;
        gr.half_x = half_x;
        gr.half_z = half_z;
        gr.y_min  = y_min;
        gr.y_max  = y_max;
        float ext_x = std::fabs(ax.x) * half_x + std::fabs(az.x) * half_z;
        float ext_z = std::fabs(ax.z) * half_x + std::fabs(az.z) * half_z;
        gr.world_bbox.min_x = center.x - ext_x;
        gr.world_bbox.max_x = center.x + ext_x;
        gr.world_bbox.min_z = center.z - ext_z;
        gr.world_bbox.max_z = center.z + ext_z;
        return gr;
    };

    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        const bool is_ponte            = (inst.type == "ponte");
        const bool is_ponte_sem_guarda = (inst.type == "ponte_sem_guarda");
        const bool is_zona_parada      = (inst.type == "zona_parada");
        const bool is_speed_bump       = (inst.type == "quebra_molas");
        if (!is_ponte && !is_ponte_sem_guarda && inst.type != "guarda_peito" && !is_zona_parada && !is_speed_bump)
            continue;

        glm::mat4 R = Matrix_Rotate_Y(inst.rotation_y_deg * kDegToRad);
        glm::vec4 ax = R * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec4 az = R * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
        ax.y = 0.0f; ax.w = 0.0f;
        az.y = 0.0f; az.w = 0.0f;
        float lx = norm(ax);
        float lz = norm(az);
        if (lx > 1e-6f) ax = ax / lx;
        if (lz > 1e-6f) az = az / lz;

        if (is_ponte || is_ponte_sem_guarda)
        {
            BridgeCollider bc;
            bc.center        = glm::vec4(inst.ground_pos.x, inst.ground_pos.y, inst.ground_pos.z, 1.0f);
            bc.axis_x        = ax;
            bc.axis_z        = az;
            bc.scale         = inst.scale;
            bc.deck_local_y  = 1.000f;
            bc.deck_half_x   = 2.875f;
            bc.deck_half_z   = 5.000f;
            bc.rail_center_x = 2.710f;
            bc.rail_half_x   = 0.165f;
            bc.rail_half_z   = 5.000f;
            bc.rail_y_min    = 1.062f;
            bc.rail_y_max    = 1.700f;

            float hx = bc.deck_half_x * bc.scale;
            float hz = bc.deck_half_z * bc.scale;
            float ext_x = std::fabs(ax.x) * hx + std::fabs(az.x) * hz;
            float ext_z = std::fabs(ax.z) * hx + std::fabs(az.z) * hz;
            bc.world_bbox.min_x = bc.center.x - ext_x;
            bc.world_bbox.max_x = bc.center.x + ext_x;
            bc.world_bbox.min_z = bc.center.z - ext_z;
            bc.world_bbox.max_z = bc.center.z + ext_z;
            bridges.push_back(bc);

            if (is_ponte)
            {
                float r_hx = bc.rail_half_x * inst.scale;
                float r_hz = bc.rail_half_z * inst.scale;
                float r_y0 = inst.ground_pos.y + bc.rail_y_min * inst.scale;
                float r_y1 = inst.ground_pos.y + bc.rail_y_max * inst.scale;
                for (int side = -1; side <= 1; side += 2)
                {
                    glm::vec4 c_rail = glm::vec4(inst.ground_pos.x, 0.0f, inst.ground_pos.z, 1.0f)
                                     + ax * (static_cast<float>(side) * bc.rail_center_x * inst.scale);
                    c_rail.w = 1.0f;
                    guardrails.push_back(make_rail_obb(c_rail, ax, az, r_hx, r_hz, r_y0, r_y1));
                }
            }
        }
        else if (is_zona_parada)
        {
            float hx = 1.89f * inst.scale;
            float hz = 9.03f * inst.scale;
            if (inst.catalog_index >= 0 && inst.catalog_index < static_cast<int>(catalog.size()))
            {
                hx = 0.5f * catalog[inst.catalog_index].footprint_w * inst.scale;
                hz = 0.5f * catalog[inst.catalog_index].footprint_d * inst.scale;
            }
            BusStopZone zone;
            zone.id     = inst.id;
            zone.center = glm::vec4(inst.ground_pos.x, inst.ground_pos.y, inst.ground_pos.z, 1.0f);
            zone.axis_x = ax;
            zone.axis_z = az;
            zone.half_x = hx;
            zone.half_z = hz;
            float ext_x = std::fabs(ax.x) * hx + std::fabs(az.x) * hz;
            float ext_z = std::fabs(ax.z) * hx + std::fabs(az.z) * hz;
            zone.world_bbox.min_x = zone.center.x - ext_x;
            zone.world_bbox.max_x = zone.center.x + ext_x;
            zone.world_bbox.min_z = zone.center.z - ext_z;
            zone.world_bbox.max_z = zone.center.z + ext_z;
            stop_zones.push_back(zone);
        }
        else if (is_speed_bump)
        {
            const float half_x = 0.5f * inst.bump_width;
            const float half_z = 0.5f * kSpeedBumpLength * inst.scale;
            const float height = kSpeedBumpHeight * inst.scale;

            SpeedBumpCollider sb;
            sb.center = glm::vec4(inst.ground_pos.x, 0.0f, inst.ground_pos.z, 1.0f);
            sb.axis_x = ax;
            sb.axis_z = az;
            sb.half_x = half_x;
            sb.half_z = half_z;
            sb.height = height;
            float ext_x = std::fabs(ax.x) * half_x + std::fabs(az.x) * half_z;
            float ext_z = std::fabs(ax.z) * half_x + std::fabs(az.z) * half_z;
            sb.world_bbox.min_x = sb.center.x - ext_x;
            sb.world_bbox.max_x = sb.center.x + ext_x;
            sb.world_bbox.min_z = sb.center.z - ext_z;
            sb.world_bbox.max_z = sb.center.z + ext_z;
            speed_bumps.push_back(sb);

            SpeedBumpGpuMesh gpu_mesh;
            gpu_mesh.prop_id = inst.id;
            BuildSpeedBumpMesh(
                gpu_mesh,
                inst.ground_pos,
                inst.rotation_y_deg,
                inst.bump_width,
                kSpeedBumpLength * inst.scale,
                height
            );
            speed_bump_meshes.push_back(gpu_mesh);
        }
        else // guarda_peito
        {
            glm::vec4 c_rail(inst.ground_pos.x, 0.0f, inst.ground_pos.z, 1.0f);
            guardrails.push_back(make_rail_obb(
                c_rail, ax, az,
                0.0625f * inst.scale,
                5.000f * inst.scale,
                inst.ground_pos.y,
                inst.ground_pos.y + 0.638f * inst.scale
            ));
        }
    }
    Collisions::SetBridgeColliders(bridges);
    Collisions::SetGuardrailColliders(guardrails);
    Collisions::SetBusStopZones(stop_zones);
    Collisions::SetSpeedBumpColliders(speed_bumps);
}

void PropManager::ClearSelection()
{
    sel_kind = SEL_NONE;
    selected_index = -1;
    g_Lighting.SetSelectedPoleIndex(-1);
    SetSelectedTreeIndex(-1);
}

void PropManager::SelectObject(EditorSelectionKind kind, int idx)
{
    ClearSelection();
    if (kind == SEL_NONE || idx < 0)
        return;

    if (kind == SEL_PROP && idx < static_cast<int>(instances.size()))
    {
        sel_kind = SEL_PROP;
        selected_index = idx;
        const PropInstance& sel = instances[idx];
        SetStatus("Selecionado Prop #" + std::to_string(sel.id) + " (" + sel.type + ")", 2.0);
    }
    else if (kind == SEL_POLE && idx < static_cast<int>(g_Lighting.light_poles.size()))
    {
        sel_kind = SEL_POLE;
        selected_index = idx;
        g_Lighting.SetSelectedPoleIndex(idx);
        const LightPoleInstance& p = g_Lighting.light_poles[idx];
        SetStatus("Selecionado Poste #" + std::to_string(p.id), 2.0);
    }
    else if (kind == SEL_TREE && idx < static_cast<int>(GetTotalTreeCount()))
    {
        sel_kind = SEL_TREE;
        selected_index = idx;
        SetSelectedTreeIndex(idx);
        SetStatus("Selecionada Arvore #" + std::to_string(idx + 1), 2.0);
    }
}

bool PropManager::Init(const char* catalog_path, const char* instances_path)
{
    catalog_file_path   = catalog_path ? catalog_path : "";
    instances_file_path = instances_path ? instances_path : "";
    catalog.clear();

    std::ifstream file(catalog_file_path.c_str());
    if (!file.is_open())
    {
        fprintf(stderr, "WARNING: Could not open props catalog: %s\n", catalog_file_path.c_str());
        return false;
    }

    std::string line;
    while (std::getline(file, line))
    {
        std::string trimmed = line;
        size_t first = trimmed.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || trimmed[first] == '#')
            continue;

        std::istringstream iss(trimmed);
        PropCatalogEntry entry;
        std::string axis_str;
        std::string color_str;
        std::string snap_str;
        std::string flag_str;
        if (!(iss >> entry.type >> entry.obj_path >> entry.default_scale
                  >> entry.default_y_off >> entry.curb_offset >> axis_str
                  >> entry.footprint_w >> entry.footprint_d))
        {
            continue;
        }
        iss >> color_str;
        iss >> snap_str;
        entry.front_axis = ParseFrontAxis(axis_str);
        entry.snap_mode  = ParseSnapMode(snap_str);
        while (iss >> flag_str)
        {
            if (flag_str == "editor_only" || flag_str == "trigger" || flag_str == "invisible")
                entry.editor_only = true;
            else if (flag_str == "random_yaw")
                entry.random_yaw = true;
            else if (flag_str == "fence")
                entry.fence_mode = true;
            else if (flag_str == "treeline_strip")
                entry.is_treeline_strip = true;
            else if (flag_str == "speed_bump")
                entry.is_speed_bump = true;
        }

        if (entry.is_treeline_strip)
        {
            entry.loaded = true;
            entry.pick_radius = 4.0f;
            catalog.push_back(entry);
            continue;
        }

        if (entry.is_speed_bump)
        {
            entry.loaded = true;
            entry.pick_radius = 4.0f;
            entry.bbox_min = glm::vec3(-4.0f, 0.0f, -1.85f);
            entry.bbox_max = glm::vec3( 4.0f, 0.12f, 1.85f);
            catalog.push_back(entry);
            continue;
        }

        std::string resolved_obj = ResolveRepoPath(entry.obj_path);
        std::string prefix = "prop_" + entry.type + "::";
        entry.loaded = LoadPropModelToVirtualScene(
            resolved_obj.c_str(),
            prefix,
            entry.shape_names,
            entry.bbox_min,
            entry.bbox_max
        );

        if (entry.loaded)
        {
            glm::vec3 ext = entry.bbox_max - entry.bbox_min;
            float diag = std::sqrt(ext.x * ext.x + ext.y * ext.y + ext.z * ext.z);
            entry.pick_radius = std::max(1.5f, 0.55f * diag);
            InitCatalogInstancing(entry);
            printf("Loaded prop type '%s' (%zu shapes) from %s\n",
                   entry.type.c_str(), entry.shape_names.size(), resolved_obj.c_str());
        }
        else
        {
            fprintf(stderr, "WARNING: Prop type '%s' failed to load '%s'.\n",
                    entry.type.c_str(), resolved_obj.c_str());
        }

        catalog.push_back(entry);
    }

    if (!catalog.empty())
    {
        active_catalog_idx = 0;
        ghost_scale        = catalog[0].default_scale;
        ghost_y_offset     = catalog[0].default_y_off;
    }

    ReloadInstances();
    return !catalog.empty();
}

bool PropManager::ReloadInstances()
{
    instances.clear();
    if (sel_kind == SEL_PROP)
        ClearSelection();
    next_id = 1;

    std::ifstream file(instances_file_path.c_str());
    if (!file.is_open())
    {
        fprintf(stderr, "WARNING: Could not open props instances file: %s\n", instances_file_path.c_str());
        return false;
    }

    std::string line;
    int max_id = 0;
    while (std::getline(file, line))
    {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#')
            continue;

        std::istringstream iss(line);
        PropInstance inst;
        if (!(iss >> inst.id >> inst.type >> inst.ground_pos.x >> inst.ground_pos.z
                  >> inst.y_offset >> inst.rotation_y_deg >> inst.scale))
        {
            continue;
        }
        inst.catalog_index = FindCatalogIndex(inst.type);
        if (inst.catalog_index < 0)
        {
            fprintf(stderr, "WARNING: Unknown prop type '%s' for id=%d in %s\n",
                    inst.type.c_str(), inst.id, instances_file_path.c_str());
            continue;
        }
        RebuildInstanceTransform(inst);
        max_id = std::max(max_id, inst.id);
        instances.push_back(inst);
    }

    next_id = max_id + 1;
    SyncBridgeColliders();
    printf("Loaded %zu prop instances from %s.\n", instances.size(), instances_file_path.c_str());
    SetStatus("Recarregado: " + std::to_string(instances.size()) + " props (F3)", 2.5);
    return true;
}

void PropManager::ReloadAllEditable()
{
    ClearSelection();
    ReloadInstances();
    g_Lighting.ReloadStreetLampsFromFile();
    ReloadTreesFromFile();
    SetStatus("Recarregado props, postes e arvores (F3)", 2.5);
}

void PropManager::RefreshTerrainHeights()
{
    for (size_t i = 0; i < instances.size(); ++i)
        RebuildInstanceTransform(instances[i]);
    SyncBridgeColliders();
}

bool PropManager::SaveInstances()
{
    if (instances_file_path.empty())
        return false;

    std::ofstream file(instances_file_path.c_str(), std::ios::trunc);
    if (!file.is_open())
    {
        SetStatus("ERRO ao salvar props.txt!", 4.0);
        return false;
    }

    file << "# Instancias de Objetos 3D (Props) no mapa\n";
    file << "# Formato: id type world_x world_z y_offset rotation_y_deg scale\n";
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "%d %s %.2f %.2f %.2f %.2f %.2f\n",
            inst.id,
            inst.type.c_str(),
            inst.ground_pos.x,
            inst.ground_pos.z,
            inst.y_offset,
            WrapDeg360(inst.rotation_y_deg),
            inst.scale
        );
        file << buf;
    }

    SetStatus("Salvo: " + std::to_string(instances.size()) + " props em props.txt", 2.5);
    return true;
}

void PropManager::SaveSelectedOrAll(bool save_all)
{
    if (save_all)
    {
        SaveInstances();
        g_Lighting.SaveStreetLampsToFile();
        SaveTreesToFile();
        SetStatus("Salvos props.txt, lightpoles.txt e trees.txt!", 2.5);
        return;
    }

    if (sel_kind == SEL_POLE)
    {
        if (g_Lighting.SaveStreetLampsToFile())
            SetStatus("Salvo: " + std::to_string(g_Lighting.light_poles.size()) + " postes em lightpoles.txt", 2.5);
        else
            SetStatus("ERRO ao salvar lightpoles.txt!", 4.0);
    }
    else if (sel_kind == SEL_TREE)
    {
        if (SaveTreesToFile())
            SetStatus("Salvo: " + std::to_string(GetTotalTreeCount()) + " arvores em trees.txt", 2.5);
        else
            SetStatus("ERRO ao salvar trees.txt!", 4.0);
    }
    else
    {
        SaveInstances();
    }
}

void PropManager::SetStatus(const std::string& msg, double duration)
{
    status_message = msg;
    status_timer   = duration;
    printf("[PropEditor] %s\n", msg.c_str());
}

void PropManager::PushUndoForSelection(bool tree_deleted)
{
    if (undo_stack.size() >= 40)
        undo_stack.erase(undo_stack.begin());

    EditorUndoEntry entry;
    entry.kind = (sel_kind == SEL_NONE) ? SEL_PROP : sel_kind;

    if (entry.kind == SEL_PROP)
    {
        entry.props_snapshot = instances;
    }
    else if (entry.kind == SEL_POLE)
    {
        entry.poles_snapshot = g_Lighting.light_poles;
    }
    else if (entry.kind == SEL_TREE)
    {
        entry.tree_op    = tree_deleted ? EditorUndoEntry::TREE_DELETED : EditorUndoEntry::TREE_MODIFIED;
        entry.tree_index = selected_index;
        GetTreeEditData(selected_index, entry.prev_tree);
    }
    else if (entry.kind == SEL_TREELINE)
    {
        entry.treelines_snapshot = GetTreelines();
    }

    undo_stack.push_back(entry);
}

void PropManager::PopUndoSnapshot()
{
    if (undo_stack.empty())
    {
        SetStatus("Nada para desfazer.", 2.0);
        return;
    }

    EditorUndoEntry entry = undo_stack.back();
    undo_stack.pop_back();
    ClearSelection();

    if (entry.kind == SEL_PROP)
    {
        instances = entry.props_snapshot;
        for (size_t i = 0; i < instances.size(); ++i)
            RebuildInstanceTransform(instances[i]);
        SyncBridgeColliders();
        SaveInstances();
        SetStatus("Desfeito prop! (" + std::to_string(instances.size()) + " props)", 2.5);
    }
    else if (entry.kind == SEL_POLE)
    {
        g_Lighting.RestoreStreetLamps(entry.poles_snapshot);
        g_Lighting.SaveStreetLampsToFile();
        SetStatus("Desfeito poste! (" + std::to_string(g_Lighting.light_poles.size()) + " postes)", 2.5);
    }
    else if (entry.kind == SEL_TREELINE)
    {
        GetTreelines() = entry.treelines_snapshot;
        RebuildTreelinesGPU();
        SaveTreelines();
        SetStatus("Desfeita faixa de mata! (" + std::to_string(GetTreelines().size()) + " faixas)", 2.5);
    }
    else if (entry.kind == SEL_TREE)
    {
        if (entry.tree_op == EditorUndoEntry::TREE_DELETED)
        {
            int new_idx = InsertTreeInstance(
                entry.tree_index,
                entry.prev_tree.position.x,
                entry.prev_tree.position.z,
                entry.prev_tree.scale,
                entry.prev_tree.yaw_rad
            );
            SelectObject(SEL_TREE, new_idx);
        }
        else
        {
            UpdateTreeInstance(
                entry.tree_index,
                entry.prev_tree.position.x,
                entry.prev_tree.position.z,
                entry.prev_tree.scale,
                entry.prev_tree.yaw_rad
            );
            SelectObject(SEL_TREE, entry.tree_index);
        }
        SaveTreesToFile();
        SetStatus("Desfeita alteracao de arvore!", 2.5);
    }
}

void PropManager::ToggleEditor()
{
    editor_active = !editor_active;
    key_rot_left = key_rot_right = false;
    key_nudge_left = key_nudge_right = key_nudge_up = key_nudge_down = false;
    nudge_dirty = false;
    rot_dirty = false;
    nudge_hold_time = 0.0f;

    if (editor_active)
    {
        SetStatus("Editor 3D ATIVO (F4 para sair)", 3.0);
    }
    else
    {
        ClearSelection();
        SetStatus("Editor 3D DESATIVADO", 2.0);
    }
}

void PropManager::UpdateGhostFromCursor(GLFWwindow* window, const Camera& camera, const Bus& bus)
{
    ghost_valid = false;
    ghost_snapped_to_curb = false;

    if (!editor_active || catalog.empty() || active_catalog_idx < 0 || active_catalog_idx >= static_cast<int>(catalog.size()))
        return;

    const PropCatalogEntry& cat = catalog[active_catalog_idx];
    if (!cat.loaded)
        return;

    if (camera.mode != Camera::Free)
        return;

    int win_w = 1, win_h = 1;
    glfwGetWindowSize(window, &win_w, &win_h);

    glm::vec4 ray_origin, ray_dir;
    Collisions::BuildCameraRay(
        cursor_x, cursor_y, win_w, win_h,
        cached_cam_pos, cached_cam_view, cached_cam_up,
        cached_cam_fov, cached_cam_ratio, cached_cam_persp, cached_cam_ortho_dist,
        ray_origin, ray_dir
    );

    glm::vec4 hit;
    if (!Collisions::RaycastTerrain(ray_origin, ray_dir, 1200.0f, hit))
        return;

    float px = hit.x;
    float pz = hit.z;
    float rot_deg = ghost_rot_offset_deg;
    float bump_w  = cat.footprint_w * ghost_scale;

    if (curb_snap_enabled)
    {
        if (cat.snap_mode == PROP_SNAP_ROAD)
        {
            glm::vec4 center, n_cross;
            float road_w = 0.0f;
            if (Collisions::FindRoadCenter(px, pz, 22.0f, center, n_cross, road_w))
            {
                px = center.x + n_cross.x * cat.curb_offset;
                pz = center.z + n_cross.z * cat.curb_offset;
                float base_deg = ComputeYawDegFromRoadNormal(n_cross.x, n_cross.z, cat.front_axis);
                rot_deg = WrapDeg360(base_deg + ghost_rot_offset_deg);
                bump_w = std::max(2.0f, road_w - kSpeedBumpCurbMargin) * ghost_scale;
                ghost_snapped_to_curb = true;
            }
        }
        else
        {
            glm::vec4 curb_pt, curb_n_in;
            float dist = 0.0f;
            if (Collisions::FindNearestCurb(px, pz, 20.0f, curb_pt, curb_n_in, dist))
            {
                px = curb_pt.x - curb_n_in.x * cat.curb_offset;
                pz = curb_pt.z - curb_n_in.z * cat.curb_offset;
                float base_deg = ComputeYawDegFromRoadNormal(curb_n_in.x, curb_n_in.z, cat.front_axis);
                rot_deg = WrapDeg360(base_deg + ghost_rot_offset_deg);
                ghost_snapped_to_curb = true;
            }
        }
    }
    else
    {
        rot_deg = WrapDeg360(camera.theta * kRadToDeg + ghost_rot_offset_deg);
        if (cat.is_speed_bump)
        {
            glm::vec4 center, n_cross;
            float road_w = 0.0f;
            if (Collisions::FindRoadCenter(px, pz, 22.0f, center, n_cross, road_w))
                bump_w = std::max(2.0f, road_w - kSpeedBumpCurbMargin) * ghost_scale;
        }
    }

    if (cat.is_speed_bump)
        ghost_bump_width = bump_w;

    float py = GetTerrainHeight(px, pz) + ghost_y_offset;
    ghost_pos     = glm::vec3(px, py, pz);
    ghost_rot_deg = rot_deg;
    ghost_matrix  =
        Matrix_Translate(px, py, pz) *
        Matrix_Rotate_Y(rot_deg * kDegToRad) *
        Matrix_Scale(ghost_scale, ghost_scale, ghost_scale);
    ghost_valid = true;
}

static float RandomYawDeg()
{
    static std::mt19937 rng(std::random_device{}());
    static std::uniform_real_distribution<float> dist(0.0f, 360.0f);
    return dist(rng);
}

void PropManager::PlaceAtGhost()
{
    if (!ghost_valid || catalog.empty())
        return;

    const PropCatalogEntry& cat = catalog[active_catalog_idx];
    sel_kind = SEL_PROP;
    PushUndoForSelection(false);

    PropInstance inst;
    inst.id             = next_id++;
    inst.type           = cat.type;
    inst.catalog_index  = active_catalog_idx;
    inst.ground_pos     = ghost_pos;
    inst.y_offset       = ghost_y_offset;
    inst.rotation_y_deg = ghost_rot_deg;
    inst.scale          = ghost_scale;
    RebuildInstanceTransform(inst);

    instances.push_back(inst);
    SyncBridgeColliders();
    SelectObject(SEL_PROP, static_cast<int>(instances.size()) - 1);
    SaveInstances();
    if (cat.random_yaw)
        ghost_rot_offset_deg = RandomYawDeg();
}

void PropManager::PlaceFenceFromPoints()
{
    if (catalog.empty() || active_catalog_idx < 0 || fence_pts.size() < 2)
        return;

    const PropCatalogEntry& cat = catalog[active_catalog_idx];
    if (cat.is_treeline_strip)
    {
        if (undo_stack.size() >= 40)
            undo_stack.erase(undo_stack.begin());
        EditorUndoEntry entry;
        entry.kind = SEL_TREELINE;
        entry.treelines_snapshot = GetTreelines();
        undo_stack.push_back(entry);

        TreelineRibbon rib;
        rib.height = std::max(8.0f, 22.0f * ghost_scale);
        rib.points = fence_pts;
        GetTreelines().push_back(std::move(rib));
        RebuildTreelinesGPU();
        SaveTreelines();
        SetStatus("Faixa de mata fundo adicionada! (" + std::to_string(GetTreelines().size()) + " faixas)", 2.5);
        return;
    }

    // Cerca fisica (ex.: cerca_concreto): amostra segmentos ao longo da polilinha
    const float seg_len = std::max(0.5f, cat.footprint_w * ghost_scale);
    std::vector<float> cum_dist(fence_pts.size(), 0.0f);
    for (size_t i = 1; i < fence_pts.size(); ++i)
        cum_dist[i] = cum_dist[i - 1] + glm::length(fence_pts[i] - fence_pts[i - 1]);

    const float total_len = cum_dist.back();
    if (total_len < seg_len * 0.4f)
    {
        PlaceAtGhost();
        return;
    }

    sel_kind = SEL_PROP;
    PushUndoForSelection(false);
    ClearSelection();

    auto sample_at = [&](float s, glm::vec2& out_pt, glm::vec2& out_dir) {
        s = std::max(0.0f, std::min(total_len, s));
        size_t seg = 0;
        while (seg + 1 < cum_dist.size() && cum_dist[seg + 1] < s)
            ++seg;
        if (seg + 1 >= fence_pts.size())
            seg = fence_pts.size() - 2;
        float d_seg = std::max(1e-4f, cum_dist[seg + 1] - cum_dist[seg]);
        float t = (s - cum_dist[seg]) / d_seg;
        out_pt  = fence_pts[seg] + (fence_pts[seg + 1] - fence_pts[seg]) * t;
        out_dir = (fence_pts[seg + 1] - fence_pts[seg]) / d_seg;
    };

    const int n_segs = std::max(1, static_cast<int>(std::floor(total_len / seg_len + 0.35f)));
    for (int k = 0; k < n_segs; ++k)
    {
        float s_mid = (static_cast<float>(k) + 0.5f) * seg_len;
        if (s_mid > total_len)
            s_mid = total_len - 0.5f * seg_len;
        if (s_mid < 0.0f)
            s_mid = 0.0f;

        glm::vec2 pt, dir;
        sample_at(s_mid, pt, dir);
        float rot_deg = WrapDeg360(std::atan2(-dir.y, dir.x) * kRadToDeg);

        PropInstance inst;
        inst.id             = next_id++;
        inst.type           = cat.type;
        inst.catalog_index  = active_catalog_idx;
        inst.ground_pos     = glm::vec3(pt.x, 0.0f, pt.y);
        inst.y_offset       = ghost_y_offset;
        inst.rotation_y_deg = rot_deg;
        inst.scale          = ghost_scale;
        RebuildInstanceTransform(inst);
        instances.push_back(inst);
    }

    SyncBridgeColliders();
    SaveInstances();
    SetStatus("Cerca colocada (" + std::to_string(n_segs) + " segmentos, Ctrl+Z desfaz)", 2.5);
}

int PropManager::AddFenceLine(const std::string& prop_type, const std::vector<glm::vec2>& pts, float scale)
{
    int cat_idx = FindCatalogIndex(prop_type);
    if (cat_idx < 0 || !catalog[cat_idx].loaded || pts.size() < 2)
        return 0;

    const PropCatalogEntry& cat = catalog[cat_idx];
    const float seg_len = std::max(0.5f, cat.footprint_w * scale);
    std::vector<float> cum_dist(pts.size(), 0.0f);
    for (size_t i = 1; i < pts.size(); ++i)
        cum_dist[i] = cum_dist[i - 1] + glm::length(pts[i] - pts[i - 1]);

    const float total_len = cum_dist.back();
    if (total_len < 0.25f)
        return 0;

    sel_kind = SEL_PROP;
    PushUndoForSelection(false);
    ClearSelection();

    auto sample_at = [&](float s, glm::vec2& out_pt, glm::vec2& out_dir) {
        s = std::max(0.0f, std::min(total_len, s));
        size_t seg = 0;
        while (seg + 1 < cum_dist.size() && cum_dist[seg + 1] < s)
            ++seg;
        if (seg + 1 >= pts.size())
            seg = pts.size() - 2;
        float d_seg = std::max(1e-4f, cum_dist[seg + 1] - cum_dist[seg]);
        float t = (s - cum_dist[seg]) / d_seg;
        out_pt  = pts[seg] + (pts[seg + 1] - pts[seg]) * t;
        out_dir = (pts[seg + 1] - pts[seg]) / d_seg;
    };

    const int n_segs = std::max(1, static_cast<int>(std::floor(total_len / seg_len + 0.35f)));
    for (int k = 0; k < n_segs; ++k)
    {
        float s_mid = (static_cast<float>(k) + 0.5f) * seg_len;
        if (s_mid > total_len)
            s_mid = std::max(0.0f, total_len - 0.5f * seg_len);

        glm::vec2 pt, dir;
        sample_at(s_mid, pt, dir);
        float rot_deg = WrapDeg360(std::atan2(-dir.y, dir.x) * kRadToDeg);

        PropInstance inst;
        inst.id             = next_id++;
        inst.type           = cat.type;
        inst.catalog_index  = cat_idx;
        inst.ground_pos     = glm::vec3(pt.x, 0.0f, pt.y);
        inst.y_offset       = cat.default_y_off;
        inst.rotation_y_deg = rot_deg;
        inst.scale          = scale;
        RebuildInstanceTransform(inst);
        instances.push_back(inst);
    }

    SyncBridgeColliders();
    SaveInstances();
    return n_segs;
}

bool PropManager::UndoLastAction()
{
    if (undo_stack.empty())
        return false;
    PopUndoSnapshot();
    return true;
}

void PropManager::PlaceBesideBus(const Bus& bus)
{
    if (catalog.empty() || active_catalog_idx < 0)
        return;

    const PropCatalogEntry& cat = catalog[active_catalog_idx];
    if (!cat.loaded)
        return;

    glm::vec4 bus_right = Matrix_Rotate_Y(bus.yaw) * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    bus_right.y = 0.0f;
    bus_right.w = 0.0f;
    float rlen = norm(bus_right);
    if (rlen > 1e-6f)
        bus_right = bus_right / rlen;

    glm::vec4 bus_center = bus.GetCenterGlobal();
    float px = 0.0f, pz = 0.0f, rot_deg = 0.0f;

    if (cat.snap_mode == PROP_SNAP_ROAD)
    {
        px = bus_center.x;
        pz = bus_center.z;
        rot_deg = ComputeYawDegFromRoadNormal(bus_right.x, bus_right.z, cat.front_axis);
        if (curb_snap_enabled)
        {
            glm::vec4 center, n_cross;
            float road_w = 0.0f;
            if (Collisions::FindRoadCenter(px, pz, 12.0f, center, n_cross, road_w))
            {
                px = center.x + n_cross.x * cat.curb_offset;
                pz = center.z + n_cross.z * cat.curb_offset;
                rot_deg = ComputeYawDegFromRoadNormal(n_cross.x, n_cross.z, cat.front_axis);
            }
        }
    }
    else
    {
        px = bus_center.x + bus_right.x * (2.0f + cat.curb_offset);
        pz = bus_center.z + bus_right.z * (2.0f + cat.curb_offset);
        rot_deg = ComputeYawDegFromRoadNormal(-bus_right.x, -bus_right.z, cat.front_axis);

        if (curb_snap_enabled)
        {
            glm::vec4 curb_pt, curb_n_in;
            float dist = 0.0f;
            if (Collisions::FindNearestCurb(px, pz, 12.0f, curb_pt, curb_n_in, dist))
            {
                px = curb_pt.x - curb_n_in.x * cat.curb_offset;
                pz = curb_pt.z - curb_n_in.z * cat.curb_offset;
                rot_deg = ComputeYawDegFromRoadNormal(curb_n_in.x, curb_n_in.z, cat.front_axis);
            }
        }
    }
    rot_deg = cat.random_yaw ? RandomYawDeg() : WrapDeg360(rot_deg + ghost_rot_offset_deg);

    sel_kind = SEL_PROP;
    PushUndoForSelection(false);
    PropInstance inst;
    inst.id             = next_id++;
    inst.type           = cat.type;
    inst.catalog_index  = active_catalog_idx;
    inst.ground_pos     = glm::vec3(px, 0.0f, pz);
    inst.y_offset       = ghost_y_offset;
    inst.rotation_y_deg = rot_deg;
    inst.scale          = ghost_scale;
    RebuildInstanceTransform(inst);

    instances.push_back(inst);
    SyncBridgeColliders();
    SelectObject(SEL_PROP, static_cast<int>(instances.size()) - 1);
    SaveInstances();
    if (cat.random_yaw)
        ghost_rot_offset_deg = RandomYawDeg();
}

void PropManager::DeleteSelected()
{
    if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
    {
        PushUndoForSelection(false);
        int removed_id = instances[selected_index].id;
        instances.erase(instances.begin() + selected_index);
        SyncBridgeColliders();
        ClearSelection();
        SaveInstances();
        SetStatus("Removido prop #" + std::to_string(removed_id), 2.5);
    }
    else if (sel_kind == SEL_POLE && selected_index >= 0 && selected_index < static_cast<int>(g_Lighting.light_poles.size()))
    {
        PushUndoForSelection(false);
        int removed_id = g_Lighting.light_poles[selected_index].id;
        g_Lighting.DeleteStreetLamp(static_cast<size_t>(selected_index));
        ClearSelection();
        g_Lighting.SaveStreetLampsToFile();
        SetStatus("Removido poste #" + std::to_string(removed_id), 2.5);
    }
    else if (sel_kind == SEL_TREE && selected_index >= 0 && selected_index < static_cast<int>(GetTotalTreeCount()))
    {
        PushUndoForSelection(true);
        int removed_idx = selected_index;
        DeleteTreeInstance(selected_index);
        ClearSelection();
        SaveTreesToFile();
        SetStatus("Removida arvore #" + std::to_string(removed_idx + 1), 2.5);
    }
}

void PropManager::CycleSelectionNearby(const glm::vec3& focus_pos)
{
    struct Candidate
    {
        float               d2;
        EditorSelectionKind kind;
        int                 idx;
    };
    std::vector<Candidate> list;

    for (size_t i = 0; i < instances.size(); ++i)
    {
        float dx = instances[i].ground_pos.x - focus_pos.x;
        float dz = instances[i].ground_pos.z - focus_pos.z;
        float d2 = dx * dx + dz * dz;
        if (d2 <= 120.0f * 120.0f)
            list.push_back({ d2, SEL_PROP, static_cast<int>(i) });
    }

    for (size_t i = 0; i < g_Lighting.light_poles.size(); ++i)
    {
        float dx = g_Lighting.light_poles[i].ground_position.x - focus_pos.x;
        float dz = g_Lighting.light_poles[i].ground_position.z - focus_pos.z;
        float d2 = dx * dx + dz * dz;
        if (d2 <= 60.0f * 60.0f)
            list.push_back({ d2, SEL_POLE, static_cast<int>(i) });
    }

    int near_tree = FindNearestTree(focus_pos.x, focus_pos.z, 25.0f);
    if (near_tree >= 0)
    {
        TreeEditData td;
        if (GetTreeEditData(near_tree, td))
        {
            float dx = td.position.x - focus_pos.x;
            float dz = td.position.z - focus_pos.z;
            list.push_back({ dx * dx + dz * dz, SEL_TREE, near_tree });
        }
    }

    if (list.empty())
    {
        ClearSelection();
        SetStatus("Nenhum prop/poste/arvore proximo para selecionar.", 2.0);
        return;
    }

    std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) {
        return a.d2 < b.d2;
    });

    int next_pos = 0;
    if (sel_kind != SEL_NONE)
    {
        for (size_t k = 0; k < list.size(); ++k)
        {
            if (list[k].kind == sel_kind && list[k].idx == selected_index)
            {
                next_pos = (static_cast<int>(k) + 1) % static_cast<int>(list.size());
                break;
            }
        }
    }
    SelectObject(list[next_pos].kind, list[next_pos].idx);
}

void PropManager::SelectNearestAny(const glm::vec3& focus_pos)
{
    float best_d2 = 1e12f;
    EditorSelectionKind best_kind = SEL_NONE;
    int best_idx = -1;

    for (size_t i = 0; i < instances.size(); ++i)
    {
        float dx = instances[i].ground_pos.x - focus_pos.x;
        float dz = instances[i].ground_pos.z - focus_pos.z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2)
        {
            best_d2 = d2;
            best_kind = SEL_PROP;
            best_idx = static_cast<int>(i);
        }
    }

    for (size_t i = 0; i < g_Lighting.light_poles.size(); ++i)
    {
        float dx = g_Lighting.light_poles[i].ground_position.x - focus_pos.x;
        float dz = g_Lighting.light_poles[i].ground_position.z - focus_pos.z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2)
        {
            best_d2 = d2;
            best_kind = SEL_POLE;
            best_idx = static_cast<int>(i);
        }
    }

    int near_tree = FindNearestTree(focus_pos.x, focus_pos.z, 35.0f);
    if (near_tree >= 0)
    {
        TreeEditData td;
        if (GetTreeEditData(near_tree, td))
        {
            float dx = td.position.x - focus_pos.x;
            float dz = td.position.z - focus_pos.z;
            float d2 = dx * dx + dz * dz;
            if (d2 < best_d2)
            {
                best_d2 = d2;
                best_kind = SEL_TREE;
                best_idx = near_tree;
            }
        }
    }

    if (best_kind != SEL_NONE)
        SelectObject(best_kind, best_idx);
}

void PropManager::ApplyRotationDelta(float delta_deg)
{
    if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
    {
        PropInstance& inst = instances[selected_index];
        inst.rotation_y_deg = WrapDeg360(inst.rotation_y_deg + delta_deg);
        RebuildInstanceTransform(inst);
        SyncBridgeColliders();
        rot_dirty = true;
    }
    else if (sel_kind == SEL_POLE && selected_index >= 0 && selected_index < static_cast<int>(g_Lighting.light_poles.size()))
    {
        LightPoleInstance& pole = g_Lighting.light_poles[selected_index];
        pole.rotation_y_deg = WrapDeg360(pole.rotation_y_deg + delta_deg);
        g_Lighting.RebuildStreetLamp(static_cast<size_t>(selected_index));
        rot_dirty = true;
    }
    else if (sel_kind == SEL_TREE && selected_index >= 0 && selected_index < static_cast<int>(GetTotalTreeCount()))
    {
        TreeEditData td;
        if (GetTreeEditData(selected_index, td))
        {
            float new_yaw = td.yaw_rad + delta_deg * kDegToRad;
            UpdateTreeInstance(selected_index, td.position.x, td.position.z, td.scale, new_yaw);
            rot_dirty = true;
        }
    }
    else
    {
        ghost_rot_offset_deg = WrapDeg360(ghost_rot_offset_deg + delta_deg);
    }
}

void PropManager::ApplyScaleDelta(float delta_scale)
{
    if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
    {
        PushUndoForSelection(false);
        PropInstance& inst = instances[selected_index];
        inst.scale = std::max(0.10f, std::min(10.0f, inst.scale + delta_scale));
        RebuildInstanceTransform(inst);
        SyncBridgeColliders();
        SaveInstances();
    }
    else if (sel_kind == SEL_POLE && selected_index >= 0 && selected_index < static_cast<int>(g_Lighting.light_poles.size()))
    {
        PushUndoForSelection(false);
        LightPoleInstance& pole = g_Lighting.light_poles[selected_index];
        pole.scale = std::max(0.10f, std::min(5.0f, pole.scale + delta_scale));
        g_Lighting.RebuildStreetLamp(static_cast<size_t>(selected_index));
        SaveSelectedOrAll(false);
    }
    else if (sel_kind == SEL_TREE && selected_index >= 0 && selected_index < static_cast<int>(GetTotalTreeCount()))
    {
        TreeEditData td;
        if (GetTreeEditData(selected_index, td))
        {
            PushUndoForSelection(false);
            float new_scale = std::max(0.20f, std::min(5.0f, td.scale + delta_scale));
            UpdateTreeInstance(selected_index, td.position.x, td.position.z, new_scale, td.yaw_rad);
            SaveSelectedOrAll(false);
        }
    }
    else
    {
        ghost_scale = std::max(0.10f, std::min(10.0f, ghost_scale + delta_scale));
    }
}

void PropManager::ApplyYOffsetDelta(float delta_y)
{
    if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
    {
        PushUndoForSelection(false);
        PropInstance& inst = instances[selected_index];
        inst.y_offset += delta_y;
        RebuildInstanceTransform(inst);
        SyncBridgeColliders();
        SaveInstances();
    }
    else if (sel_kind == SEL_NONE)
    {
        ghost_y_offset += delta_y;
    }
}

void PropManager::FlipSelectedOrGhost180()
{
    if (sel_kind == SEL_NONE)
    {
        ghost_rot_offset_deg = WrapDeg360(ghost_rot_offset_deg + 180.0f);
        return;
    }
    PushUndoForSelection(false);
    ApplyRotationDelta(180.0f);
    rot_dirty = false;
    SaveSelectedOrAll(false);
}

void PropManager::NudgeSelected(float forward_amount, float right_amount)
{
    if (sel_kind == SEL_NONE || selected_index < 0)
        return;

    glm::vec4 fwd(cached_cam_view.x, 0.0f, cached_cam_view.z, 0.0f);
    float flen = norm(fwd);
    if (flen > 1e-6f) fwd = fwd / flen;
    else fwd = glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);

    glm::vec4 right = crossproduct(fwd, glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    float rlen = norm(right);
    if (rlen > 1e-6f) right = right / rlen;

    glm::vec4 delta = fwd * forward_amount + right * right_amount;

    if (sel_kind == SEL_PROP && selected_index < static_cast<int>(instances.size()))
    {
        PropInstance& inst = instances[selected_index];
        inst.ground_pos.x += delta.x;
        inst.ground_pos.z += delta.z;
        RebuildInstanceTransform(inst);
        SyncBridgeColliders();
    }
    else if (sel_kind == SEL_POLE && selected_index < static_cast<int>(g_Lighting.light_poles.size()))
    {
        LightPoleInstance& pole = g_Lighting.light_poles[selected_index];
        pole.ground_position.x += delta.x;
        pole.ground_position.z += delta.z;
        g_Lighting.RebuildStreetLamp(static_cast<size_t>(selected_index));
    }
    else if (sel_kind == SEL_TREE && selected_index < static_cast<int>(GetTotalTreeCount()))
    {
        TreeEditData td;
        if (GetTreeEditData(selected_index, td))
            UpdateTreeInstance(selected_index, td.position.x + delta.x, td.position.z + delta.z, td.scale, td.yaw_rad);
    }
}

void PropManager::Update(GLFWwindow* window, double deltaT, const Camera& camera, const Bus& bus)
{
    if (status_timer > 0.0)
        status_timer = std::max(0.0, status_timer - deltaT);

    camera_is_free = (camera.mode == Camera::Free);
    camera.GetCameraBasis(bus, cached_cam_pos, cached_cam_view, cached_cam_up);
    cached_cam_fov        = camera.fov;
    cached_cam_ratio      = camera.screen_ratio;
    cached_cam_persp      = camera.use_perspective;
    cached_cam_ortho_dist = camera.distance;

    if (!editor_active)
        return;

    const float dt = static_cast<float>(deltaT);
    const bool shift_down = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                             glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
    key_shift_held = shift_down;

    const float rot_speed = shift_down ? 12.0f : 45.0f;
    if (key_rot_left)
        ApplyRotationDelta(rot_speed * dt);
    if (key_rot_right)
        ApplyRotationDelta(-rot_speed * dt);

    if (!key_rot_left && !key_rot_right && rot_dirty)
    {
        rot_dirty = false;
        SaveSelectedOrAll(false);
    }

    const bool arrow_up    = key_nudge_up    || (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)    || (glfwGetKey(window, GLFW_KEY_KP_8) == GLFW_PRESS);
    const bool arrow_down  = key_nudge_down  || (glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS)  || (glfwGetKey(window, GLFW_KEY_KP_2) == GLFW_PRESS);
    const bool arrow_right = key_nudge_right || (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS) || (glfwGetKey(window, GLFW_KEY_KP_6) == GLFW_PRESS);
    const bool arrow_left  = key_nudge_left  || (glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)  || (glfwGetKey(window, GLFW_KEY_KP_4) == GLFW_PRESS);
    const bool any_arrow   = arrow_up || arrow_down || arrow_right || arrow_left;

    if (sel_kind != SEL_NONE && selected_index >= 0 && any_arrow)
    {
        nudge_hold_time += dt;
        if (nudge_hold_time >= 0.10f)
        {
            float f_dir = (arrow_up ? 1.0f : 0.0f) - (arrow_down ? 1.0f : 0.0f);
            float r_dir = (arrow_right ? 1.0f : 0.0f) - (arrow_left ? 1.0f : 0.0f);
            float len = std::sqrt(f_dir * f_dir + r_dir * r_dir);
            if (len > 1e-5f)
            {
                float move_speed = shift_down ? 1.5f : 6.0f;
                NudgeSelected((f_dir / len) * move_speed * dt, (r_dir / len) * move_speed * dt);
                nudge_dirty = true;
            }
        }
    }
    else
    {
        nudge_hold_time = 0.0f;
        if (nudge_dirty)
        {
            nudge_dirty = false;
            SaveSelectedOrAll(false);
        }
    }

    UpdateGhostFromCursor(window, camera, bus);
    if (fence_dragging && ghost_valid && !catalog.empty() && active_catalog_idx >= 0)
    {
        const PropCatalogEntry& cat = catalog[active_catalog_idx];
        float min_step = cat.is_treeline_strip ? 4.0f : 1.2f;
        glm::vec2 gp(ghost_pos.x, ghost_pos.z);
        if (fence_pts.empty() || glm::length(gp - fence_pts.back()) >= min_step)
            fence_pts.push_back(gp);
    }
}

void PropManager::OnCursorPos(double xpos, double ypos)
{
    cursor_x = xpos;
    cursor_y = ypos;
}

void PropManager::OnScroll(GLFWwindow* window, double yoffset)
{
    if (!editor_active)
        return;
    bool shift = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                  glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
    float step = shift ? 1.0f : 5.0f;
    if (sel_kind != SEL_NONE)
        PushUndoForSelection(false);
    ApplyRotationDelta(static_cast<float>(yoffset) * step);
    if (sel_kind != SEL_NONE)
    {
        rot_dirty = false;
        SaveSelectedOrAll(false);
    }
}

void PropManager::OnMouseButton(
    GLFWwindow*   window,
    int           button,
    int           action,
    int           mods,
    double        xpos,
    double        ypos,
    const Camera& camera,
    const Bus&    bus
)
{
    if (!editor_active || camera.mode != Camera::Free)
        return;

    if (button == GLFW_MOUSE_BUTTON_LEFT)
    {
        if (action == GLFW_PRESS)
        {
            left_click_tracking = true;
            left_press_x = xpos;
            left_press_y = ypos;
        }
        else if (action == GLFW_RELEASE && left_click_tracking)
        {
            left_click_tracking = false;
            double dx = xpos - left_press_x;
            double dy = ypos - left_press_y;
            if (dx * dx + dy * dy <= 25.0)
            {
                int win_w = 1, win_h = 1;
                glfwGetWindowSize(window, &win_w, &win_h);

                glm::vec4 ray_origin, ray_dir;
                Collisions::BuildCameraRay(
                    xpos, ypos, win_w, win_h,
                    cached_cam_pos, cached_cam_view, cached_cam_up,
                    cached_cam_fov, cached_cam_ratio, cached_cam_persp, cached_cam_ortho_dist,
                    ray_origin, ray_dir
                );

                float best_t = 1e9f;
                EditorSelectionKind best_kind = SEL_NONE;
                int best_idx = -1;

                // 1. Props
                for (size_t i = 0; i < instances.size(); ++i)
                {
                    const PropInstance& inst = instances[i];
                    if (inst.catalog_index < 0 || inst.catalog_index >= static_cast<int>(catalog.size()))
                        continue;
                    const PropCatalogEntry& cat = catalog[inst.catalog_index];
                    float rad = std::max(1.2f, cat.pick_radius * inst.scale);
                    glm::vec3 local_mid = 0.5f * (cat.bbox_min + cat.bbox_max) * inst.scale;
                    glm::vec4 center(inst.ground_pos.x, inst.ground_pos.y + local_mid.y, inst.ground_pos.z, 1.0f);

                    float t = 0.0f;
                    if (Collisions::RaySphereIntersect(ray_origin, ray_dir, center, rad, t) && t < best_t)
                    {
                        best_t = t;
                        best_kind = SEL_PROP;
                        best_idx = static_cast<int>(i);
                    }
                }

                // 2. Postes de iluminacao
                for (size_t i = 0; i < g_Lighting.light_poles.size(); ++i)
                {
                    const LightPoleInstance& pole = g_Lighting.light_poles[i];
                    float rad = std::max(1.2f, 1.6f * pole.scale * 2.0f);
                    glm::vec4 c_low(pole.ground_position.x, pole.ground_position.y + 3.0f * pole.scale, pole.ground_position.z, 1.0f);
                    glm::vec4 c_high(pole.ground_position.x, pole.ground_position.y + 6.0f * pole.scale, pole.ground_position.z, 1.0f);

                    float t = 0.0f;
                    if (Collisions::RaySphereIntersect(ray_origin, ray_dir, c_low, rad, t) && t < best_t)
                    {
                        best_t = t;
                        best_kind = SEL_POLE;
                        best_idx = static_cast<int>(i);
                    }
                    if (Collisions::RaySphereIntersect(ray_origin, ray_dir, c_high, rad, t) && t < best_t)
                    {
                        best_t = t;
                        best_kind = SEL_POLE;
                        best_idx = static_cast<int>(i);
                    }
                }

                // 3. Arvores 3D
                float t_tree = 0.0f;
                int tree_idx = PickTreeByRay(ray_origin, ray_dir, 260.0f, t_tree);
                if (tree_idx >= 0 && t_tree < best_t)
                {
                    best_t = t_tree;
                    best_kind = SEL_TREE;
                    best_idx = tree_idx;
                }

                if (best_kind != SEL_NONE)
                {
                    SelectObject(best_kind, best_idx);
                }
                else
                {
                    ClearSelection();
                    SetStatus("Selecao limpa (clique direito coloca novo prop)", 1.5);
                }
            }
        }
    }
    else if (button == GLFW_MOUSE_BUTTON_RIGHT)
    {
        const bool is_fence = (!catalog.empty() && active_catalog_idx >= 0 && catalog[active_catalog_idx].fence_mode);
        if (is_fence)
        {
            if (action == GLFW_PRESS)
            {
                UpdateGhostFromCursor(window, camera, bus);
                fence_dragging = true;
                fence_pts.clear();
                if (ghost_valid)
                    fence_pts.push_back(glm::vec2(ghost_pos.x, ghost_pos.z));
            }
            else if (action == GLFW_RELEASE && fence_dragging)
            {
                fence_dragging = false;
                PlaceFenceFromPoints();
                fence_pts.clear();
            }
        }
        else if (action == GLFW_PRESS)
        {
            UpdateGhostFromCursor(window, camera, bus);
            PlaceAtGhost();
        }
    }
}

void PropManager::OnKey(GLFWwindow* window, int key, int action, int mod, const Camera& camera, const Bus& bus)
{
    if (!editor_active)
        return;

    key_shift_held = ((mod & GLFW_MOD_SHIFT) != 0) ||
                     (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) ||
                     (glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);

    bool is_down = (action == GLFW_PRESS || action == GLFW_REPEAT);

    if (key == GLFW_KEY_Q)
    {
        if (action == GLFW_PRESS && sel_kind != SEL_NONE) PushUndoForSelection(false);
        key_rot_left = is_down;
        return;
    }
    if (key == GLFW_KEY_E)
    {
        if (action == GLFW_PRESS && sel_kind != SEL_NONE) PushUndoForSelection(false);
        key_rot_right = is_down;
        return;
    }

    if (key == GLFW_KEY_LEFT  || key == GLFW_KEY_RIGHT ||
        key == GLFW_KEY_UP    || key == GLFW_KEY_DOWN  ||
        key == GLFW_KEY_KP_4  || key == GLFW_KEY_KP_6 ||
        key == GLFW_KEY_KP_8  || key == GLFW_KEY_KP_2)
    {
        if (key == GLFW_KEY_LEFT  || key == GLFW_KEY_KP_4) key_nudge_left  = is_down;
        if (key == GLFW_KEY_RIGHT || key == GLFW_KEY_KP_6) key_nudge_right = is_down;
        if (key == GLFW_KEY_UP    || key == GLFW_KEY_KP_8) key_nudge_up    = is_down;
        if (key == GLFW_KEY_DOWN  || key == GLFW_KEY_KP_2) key_nudge_down  = is_down;

        if (action == GLFW_PRESS)
        {
            if (sel_kind == SEL_NONE)
            {
                glm::vec3 focus = (camera.mode == Camera::Free)
                    ? glm::vec3(camera.free_position.x, camera.free_position.y, camera.free_position.z)
                    : glm::vec3(bus.position.x, bus.position.y, bus.position.z);
                SelectNearestAny(focus);
            }
            if (sel_kind != SEL_NONE && selected_index >= 0)
            {
                if (!nudge_dirty)
                    PushUndoForSelection(false);
                float step = key_shift_held ? 0.05f : 0.25f;
                float f_amt = 0.0f, r_amt = 0.0f;
                if (key == GLFW_KEY_UP    || key == GLFW_KEY_KP_8) f_amt =  step;
                if (key == GLFW_KEY_DOWN  || key == GLFW_KEY_KP_2) f_amt = -step;
                if (key == GLFW_KEY_RIGHT || key == GLFW_KEY_KP_6) r_amt =  step;
                if (key == GLFW_KEY_LEFT  || key == GLFW_KEY_KP_4) r_amt = -step;
                NudgeSelected(f_amt, r_amt);
                nudge_dirty = true;
                nudge_hold_time = 0.0f;
            }
            else
            {
                SetStatus("Nenhum prop/poste/arvore proximo para mover.", 2.0);
            }
        }
        return;
    }

    if (action != GLFW_PRESS && action != GLFW_REPEAT)
        return;

    if (key == GLFW_KEY_S && (mod & GLFW_MOD_CONTROL))
    {
        SaveSelectedOrAll(true);
        return;
    }

    if (key == GLFW_KEY_F2 && action == GLFW_PRESS)
    {
        SaveSelectedOrAll(true);
        return;
    }

    if (key == GLFW_KEY_G && action == GLFW_PRESS)
    {
        curb_snap_enabled = !curb_snap_enabled;
        SetStatus(curb_snap_enabled ? "Snap: ATIVADO" : "Snap: DESLIGADO", 2.0);
        return;
    }

    if (key == GLFW_KEY_F && action == GLFW_PRESS)
    {
        FlipSelectedOrGhost180();
        return;
    }

    if (key == GLFW_KEY_B && action == GLFW_PRESS)
    {
        PlaceBesideBus(bus);
        return;
    }

    if ((key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) && action == GLFW_PRESS && !(mod & GLFW_MOD_ALT))
    {
        if (camera.mode == Camera::Free)
            PlaceAtGhost();
        else
            PlaceBesideBus(bus);
        return;
    }

    if ((key == GLFW_KEY_DELETE || key == GLFW_KEY_BACKSPACE) && action == GLFW_PRESS)
    {
        DeleteSelected();
        return;
    }

    if (key == GLFW_KEY_TAB && action == GLFW_PRESS)
    {
        glm::vec3 focus = (camera.mode == Camera::Free)
            ? glm::vec3(camera.free_position.x, camera.free_position.y, camera.free_position.z)
            : glm::vec3(bus.position.x, bus.position.y, bus.position.z);
        CycleSelectionNearby(focus);
        return;
    }

    if (key == GLFW_KEY_Z && action == GLFW_PRESS)
    {
        PopUndoSnapshot();
        return;
    }

    if (key == GLFW_KEY_HOME && action == GLFW_PRESS)
    {
        if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
        {
            PushUndoForSelection(false);
            PropInstance& inst = instances[selected_index];
            const PropCatalogEntry& cat = catalog[inst.catalog_index];
            inst.y_offset = cat.default_y_off;
            inst.scale    = cat.default_scale;
            RebuildInstanceTransform(inst);
            SyncBridgeColliders();
            SaveInstances();
        }
        else if (sel_kind == SEL_NONE && !catalog.empty())
        {
            ghost_rot_offset_deg = 0.0f;
            ghost_scale          = catalog[active_catalog_idx].default_scale;
            ghost_y_offset       = catalog[active_catalog_idx].default_y_off;
        }
        return;
    }

    if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD)
    {
        ApplyScaleDelta(0.05f);
        return;
    }
    if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT)
    {
        ApplyScaleDelta(-0.05f);
        return;
    }
    if (key == GLFW_KEY_PAGE_UP)
    {
        ApplyYOffsetDelta(0.05f);
        return;
    }
    if (key == GLFW_KEY_PAGE_DOWN)
    {
        ApplyYOffsetDelta(-0.05f);
        return;
    }

    if ((key == GLFW_KEY_LEFT_BRACKET || key == GLFW_KEY_RIGHT_BRACKET) && action == GLFW_PRESS && !catalog.empty())
    {
        int n = static_cast<int>(catalog.size());
        active_catalog_idx = (key == GLFW_KEY_RIGHT_BRACKET)
            ? (active_catalog_idx + 1) % n
            : (active_catalog_idx - 1 + n) % n;
        ghost_scale          = catalog[active_catalog_idx].default_scale;
        ghost_y_offset       = catalog[active_catalog_idx].default_y_off;
        ghost_rot_offset_deg = catalog[active_catalog_idx].random_yaw ? RandomYawDeg() : 0.0f;
        SetStatus("Tipo ativo: " + catalog[active_catalog_idx].type, 2.0);
        return;
    }

    if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9 && action == GLFW_PRESS)
    {
        int idx = key - GLFW_KEY_1;
        if (idx < static_cast<int>(catalog.size()))
        {
            active_catalog_idx = idx;
            ghost_scale          = catalog[active_catalog_idx].default_scale;
            ghost_y_offset       = catalog[active_catalog_idx].default_y_off;
            ghost_rot_offset_deg = catalog[active_catalog_idx].random_yaw ? RandomYawDeg() : 0.0f;
            SetStatus("Tipo ativo: " + catalog[active_catalog_idx].type, 2.0);
        }
    }
}

void PropManager::DrawPropObject(
    const PropCatalogEntry& cat,
    const glm::mat4&        model_mat,
    const glm::vec3&        tint,
    float                   alpha
) const
{
    const bool is_bridge_prop = (cat.type == "ponte" || cat.type == "ponte_sem_guarda" || cat.type == "guarda_peito");
    glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(model_mat));
    glUniform1i(g_object_id_uniform, PROP);
    glUniform3f(g_prop_tint_uniform, tint.x, tint.y, tint.z);
    glUniform1f(g_prop_alpha_uniform, alpha);

    // Passa 1: submeshes opacos
    for (size_t s = 0; s < cat.shape_names.size(); ++s)
    {
        auto it = g_VirtualScene.find(cat.shape_names[s]);
        if (it == g_VirtualScene.end())
            continue;
        const SceneObject& obj = it->second;

        for (size_t k = 0; k < obj.submeshes.size(); ++k)
        {
            const SceneSubMesh& sub = obj.submeshes[k];
            const SceneMaterial* mat = GetSceneMaterial(sub.material_index);
            float mat_alpha = mat ? mat->alpha : 1.0f;
            if (mat_alpha < 0.99f && alpha >= 0.99f)
                continue;

            glm::vec3 kd = mat ? mat->Kd : glm::vec3(0.85f);
            glm::vec3 ks = mat ? mat->Ks : glm::vec3(0.10f);
            float     q  = mat ? mat->Ns : 32.0f;
            float rough  = std::max(0.12f, std::min(0.96f, std::sqrt(2.0f / (std::max(1.0f, q) + 2.0f))));
            float max_ks = std::max(ks.x, std::max(ks.y, ks.z));
            float t_m    = std::max(0.0f, std::min(1.0f, (max_ks - 0.25f) / 0.45f));
            float metal  = t_m * t_m * (3.0f - 2.0f * t_m);
            glUniform3f(g_material_kd_uniform, kd.x, kd.y, kd.z);
            if (g_material_metallic_uniform >= 0)        glUniform1f(g_material_metallic_uniform, metal);
            if (g_material_roughness_uniform >= 0)       glUniform1f(g_material_roughness_uniform, rough);
            if (g_material_clearcoat_uniform >= 0)       glUniform1f(g_material_clearcoat_uniform, 0.0f);
            if (g_material_clearcoat_gloss_uniform >= 0) glUniform1f(g_material_clearcoat_gloss_uniform, 0.5f);
            if (is_bridge_prop)
            {
                const bool is_asph = (mat && mat->name == "asfalto");
                glUniform1i(g_object_id_uniform, is_asph ? BRIDGE_ASPHALT : BRIDGE_CONCRETE);
            }
            BindSceneMaterialTexture(mat);
            DrawVirtualSubMesh(obj, sub);
        }
    }

    // Passa 2: submeshes translucidos (quando nao estamos ja em modo fantasma)
    if (alpha >= 0.99f)
    {
        bool has_translucent = false;
        for (size_t s = 0; s < cat.shape_names.size() && !has_translucent; ++s)
        {
            auto it = g_VirtualScene.find(cat.shape_names[s]);
            if (it == g_VirtualScene.end()) continue;
            for (size_t k = 0; k < it->second.submeshes.size(); ++k)
            {
                const SceneMaterial* mat = GetSceneMaterial(it->second.submeshes[k].material_index);
                if (mat && mat->alpha < 0.99f)
                {
                    has_translucent = true;
                    break;
                }
            }
        }

        if (has_translucent)
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);

            for (size_t s = 0; s < cat.shape_names.size(); ++s)
            {
                auto it = g_VirtualScene.find(cat.shape_names[s]);
                if (it == g_VirtualScene.end())
                    continue;
                const SceneObject& obj = it->second;

                for (size_t k = 0; k < obj.submeshes.size(); ++k)
                {
                    const SceneSubMesh& sub = obj.submeshes[k];
                    const SceneMaterial* mat = GetSceneMaterial(sub.material_index);
                    if (!mat || mat->alpha >= 0.99f)
                        continue;

                    glUniform1f(g_prop_alpha_uniform, mat->alpha);
                    glUniform3f(g_material_kd_uniform, mat->Kd.x, mat->Kd.y, mat->Kd.z);
                    float rough  = std::max(0.12f, std::min(0.96f, std::sqrt(2.0f / (std::max(1.0f, mat->Ns) + 2.0f))));
                    float max_ks = std::max(mat->Ks.x, std::max(mat->Ks.y, mat->Ks.z));
                    float t_m    = std::max(0.0f, std::min(1.0f, (max_ks - 0.25f) / 0.45f));
                    float metal  = t_m * t_m * (3.0f - 2.0f * t_m);
                    if (g_material_metallic_uniform >= 0)        glUniform1f(g_material_metallic_uniform, metal);
                    if (g_material_roughness_uniform >= 0)       glUniform1f(g_material_roughness_uniform, rough);
                    if (g_material_clearcoat_uniform >= 0)       glUniform1f(g_material_clearcoat_uniform, 0.0f);
                    if (g_material_clearcoat_gloss_uniform >= 0) glUniform1f(g_material_clearcoat_gloss_uniform, 0.5f);
                    BindSceneMaterialTexture(mat);
                    DrawVirtualSubMesh(obj, sub);
                }
            }

            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
    }
}

void PropManager::InitCatalogInstancing(PropCatalogEntry& cat)
{
    if (!cat.loaded || cat.shape_names.empty() || cat.is_treeline_strip)
        return;

    std::set<GLuint> vaos;
    for (size_t s = 0; s < cat.shape_names.size(); ++s)
    {
        auto it = g_VirtualScene.find(cat.shape_names[s]);
        if (it != g_VirtualScene.end() && it->second.vertex_array_object_id != 0)
            vaos.insert(it->second.vertex_array_object_id);
    }
    if (vaos.empty())
        return;

    glGenBuffers(1, &cat.instance_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, cat.instance_vbo);
    cat.instance_vbo_capacity = 32;
    glBufferData(GL_ARRAY_BUFFER, cat.instance_vbo_capacity * sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);

    for (std::set<GLuint>::const_iterator vit = vaos.begin(); vit != vaos.end(); ++vit)
    {
        glBindVertexArray(*vit);
        glBindBuffer(GL_ARRAY_BUFFER, cat.instance_vbo);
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
    cat.instancing_ready = true;
}

void PropManager::DestroySpeedBumpMesh(SpeedBumpGpuMesh& mesh) const
{
    if (mesh.ebo != 0) { glDeleteBuffers(1, &mesh.ebo); mesh.ebo = 0; }
    if (mesh.vbo != 0) { glDeleteBuffers(1, &mesh.vbo); mesh.vbo = 0; }
    if (mesh.vao != 0) { glDeleteVertexArrays(1, &mesh.vao); mesh.vao = 0; }
    mesh.index_count = 0;
    mesh.prop_id = -1;
}

void PropManager::DestroySpeedBumpMeshes() const
{
    for (size_t i = 0; i < speed_bump_meshes.size(); ++i)
        DestroySpeedBumpMesh(speed_bump_meshes[i]);
    speed_bump_meshes.clear();
    DestroySpeedBumpMesh(ghost_bump_mesh);
}

void PropManager::BuildSpeedBumpMesh(
    SpeedBumpGpuMesh& mesh,
    const glm::vec3&  center,
    float             rot_y_deg,
    float             width,
    float             length,
    float             height
) const
{
    struct SpeedBumpVertex
    {
        float px, py, pz, pw;
        float nx, ny, nz, nw;
        float u, v;
    };

    const float half_x = 0.5f * std::max(0.5f, width);
    const float half_z = 0.5f * std::max(0.5f, length);
    const float h_safe = std::max(1e-4f, height);

    glm::mat4 R = Matrix_Rotate_Y(rot_y_deg * kDegToRad);
    glm::vec4 ax = R * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec4 az = R * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
    ax.y = 0.0f; ax.w = 0.0f;
    az.y = 0.0f; az.w = 0.0f;
    float lx_len = norm(ax);
    float lz_len = norm(az);
    if (lx_len > 1e-6f) ax = ax / lx_len;
    if (lz_len > 1e-6f) az = az / lz_len;

    auto eval_surface = [&](float wx, float wz) -> float {
        glm::vec4 rel(wx - center.x, 0.0f, wz - center.z, 0.0f);
        float lx = dotproduct(rel, ax);
        float lz = dotproduct(rel, az);
        return GetTerrainHeight(wx, wz) + Collisions::EvaluateSpeedBumpHeight(lx, lz, half_x, half_z, height);
    };

    const int nx_verts = kSpeedBumpGridX + 1;
    const int nz_verts = kSpeedBumpGridZ + 1;
    std::vector<SpeedBumpVertex> verts(static_cast<size_t>(nx_verts * nz_verts));
    const float eps = 0.08f;

    for (int iz = 0; iz <= kSpeedBumpGridZ; ++iz)
    {
        const float vz = static_cast<float>(iz) / static_cast<float>(kSpeedBumpGridZ);
        const float lz = -half_z + 2.0f * half_z * vz;
        for (int ix = 0; ix <= kSpeedBumpGridX; ++ix)
        {
            const float ux = static_cast<float>(ix) / static_cast<float>(kSpeedBumpGridX);
            const float lx = -half_x + 2.0f * half_x * ux;

            const float wx = center.x + ax.x * lx + az.x * lz;
            const float wz = center.z + ax.z * lx + az.z * lz;

            const float base_y = GetTerrainHeight(wx, wz);
            const float bump_h = Collisions::EvaluateSpeedBumpHeight(lx, lz, half_x, half_z, height);
            const float frac   = bump_h / h_safe;
            const float y_off  = -0.004f + 0.006f * std::min(1.0f, frac / 0.08f);
            const float wy     = base_y + bump_h + y_off;

            const float dh_dx = (eval_surface(wx + eps, wz) - eval_surface(wx - eps, wz)) / (2.0f * eps);
            const float dh_dz = (eval_surface(wx, wz + eps) - eval_surface(wx, wz - eps)) / (2.0f * eps);
            glm::vec3 nrm = glm::normalize(glm::vec3(-dh_dx, 1.0f, -dh_dz));

            SpeedBumpVertex& v = verts[static_cast<size_t>(iz * nx_verts + ix)];
            v.px = wx;    v.py = wy;    v.pz = wz;    v.pw = 1.0f;
            v.nx = nrm.x; v.ny = nrm.y; v.nz = nrm.z; v.nw = 0.0f;
            v.u  = ux;    v.v  = vz;
        }
    }

    std::vector<unsigned int> indices;
    indices.reserve(static_cast<size_t>(kSpeedBumpGridX * kSpeedBumpGridZ * 6));
    for (int iz = 0; iz < kSpeedBumpGridZ; ++iz)
    {
        for (int ix = 0; ix < kSpeedBumpGridX; ++ix)
        {
            unsigned int i00 = static_cast<unsigned int>(iz * nx_verts + ix);
            unsigned int i10 = i00 + 1;
            unsigned int i01 = i00 + static_cast<unsigned int>(nx_verts);
            unsigned int i11 = i01 + 1;

            indices.push_back(i00);
            indices.push_back(i01);
            indices.push_back(i10);

            indices.push_back(i10);
            indices.push_back(i01);
            indices.push_back(i11);
        }
    }

    if (mesh.vao == 0)
    {
        glGenVertexArrays(1, &mesh.vao);
        glGenBuffers(1, &mesh.vbo);
        glGenBuffers(1, &mesh.ebo);
    }

    glBindVertexArray(mesh.vao);

    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(SpeedBumpVertex), verts.data(), GL_DYNAMIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_DYNAMIC_DRAW);

    const GLsizei stride = static_cast<GLsizei>(sizeof(SpeedBumpVertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(4 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(8 * sizeof(float)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    mesh.index_count = static_cast<GLsizei>(indices.size());
}

void PropManager::DrawSpeedBumpMesh(const SpeedBumpGpuMesh& mesh, const glm::vec3& tint, float alpha) const
{
    if (mesh.vao == 0 || mesh.index_count <= 0)
        return;

    glUniform1i(g_use_instancing_uniform, 0);
    glm::mat4 identity = Matrix_Identity();
    glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(identity));
    glUniform1i(g_object_id_uniform, SPEED_BUMP);
    glUniform3f(g_prop_tint_uniform, tint.x, tint.y, tint.z);
    glUniform1f(g_prop_alpha_uniform, alpha);

    glBindVertexArray(mesh.vao);
    glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, 0);
    glBindVertexArray(0);
}

void PropManager::Destroy()
{
    DestroySpeedBumpMeshes();
    for (size_t i = 0; i < catalog.size(); ++i)
    {
        if (catalog[i].instance_vbo != 0)
        {
            glDeleteBuffers(1, &catalog[i].instance_vbo);
            catalog[i].instance_vbo = 0;
        }
        catalog[i].instance_vbo_capacity = 0;
        catalog[i].visible_matrices.clear();
        catalog[i].instancing_ready = false;
    }
}

void PropManager::DrawCatalogInstanced(const PropCatalogEntry& cat, GLsizei instance_count) const
{
    if (instance_count <= 0)
        return;

    const bool is_bridge_prop = (cat.type == "ponte" || cat.type == "ponte_sem_guarda" || cat.type == "guarda_peito");
    glUniform1i(g_object_id_uniform, PROP);
    glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
    glUniform1f(g_prop_alpha_uniform, 1.0f);

    // Passa 1: submeshes opacos instanciados
    for (size_t s = 0; s < cat.shape_names.size(); ++s)
    {
        auto it = g_VirtualScene.find(cat.shape_names[s]);
        if (it == g_VirtualScene.end())
            continue;
        const SceneObject& obj = it->second;
        glBindVertexArray(obj.vertex_array_object_id);
        glUniform4f(g_bbox_min_uniform, obj.bbox_min.x, obj.bbox_min.y, obj.bbox_min.z, 1.0f);
        glUniform4f(g_bbox_max_uniform, obj.bbox_max.x, obj.bbox_max.y, obj.bbox_max.z, 1.0f);

        for (size_t k = 0; k < obj.submeshes.size(); ++k)
        {
            const SceneSubMesh& sub = obj.submeshes[k];
            const SceneMaterial* mat = GetSceneMaterial(sub.material_index);
            float mat_alpha = mat ? mat->alpha : 1.0f;
            if (mat_alpha < 0.99f)
                continue;

            glm::vec3 kd = mat ? mat->Kd : glm::vec3(0.85f);
            glm::vec3 ks = mat ? mat->Ks : glm::vec3(0.10f);
            float     q  = mat ? mat->Ns : 32.0f;
            float rough  = std::max(0.12f, std::min(0.96f, std::sqrt(2.0f / (std::max(1.0f, q) + 2.0f))));
            float max_ks = std::max(ks.x, std::max(ks.y, ks.z));
            float t_m    = std::max(0.0f, std::min(1.0f, (max_ks - 0.25f) / 0.45f));
            float metal  = t_m * t_m * (3.0f - 2.0f * t_m);
            glUniform3f(g_material_kd_uniform, kd.x, kd.y, kd.z);
            if (g_material_metallic_uniform >= 0)        glUniform1f(g_material_metallic_uniform, metal);
            if (g_material_roughness_uniform >= 0)       glUniform1f(g_material_roughness_uniform, rough);
            if (g_material_clearcoat_uniform >= 0)       glUniform1f(g_material_clearcoat_uniform, 0.0f);
            if (g_material_clearcoat_gloss_uniform >= 0) glUniform1f(g_material_clearcoat_gloss_uniform, 0.5f);
            if (is_bridge_prop)
            {
                const bool is_asph = (mat && mat->name == "asfalto");
                glUniform1i(g_object_id_uniform, is_asph ? BRIDGE_ASPHALT : BRIDGE_CONCRETE);
            }
            BindSceneMaterialTexture(mat);
            glDrawElementsInstanced(
                obj.rendering_mode,
                static_cast<GLsizei>(sub.num_indices),
                GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(sub.first_index * sizeof(GLuint)),
                instance_count
            );
        }
        glBindVertexArray(0);
    }

    // Passa 2: submeshes translucidos instanciados
    bool has_translucent = false;
    for (size_t s = 0; s < cat.shape_names.size() && !has_translucent; ++s)
    {
        auto it = g_VirtualScene.find(cat.shape_names[s]);
        if (it == g_VirtualScene.end()) continue;
        for (size_t k = 0; k < it->second.submeshes.size(); ++k)
        {
            const SceneMaterial* mat = GetSceneMaterial(it->second.submeshes[k].material_index);
            if (mat && mat->alpha < 0.99f)
            {
                has_translucent = true;
                break;
            }
        }
    }

    if (has_translucent)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);

        for (size_t s = 0; s < cat.shape_names.size(); ++s)
        {
            auto it = g_VirtualScene.find(cat.shape_names[s]);
            if (it == g_VirtualScene.end())
                continue;
            const SceneObject& obj = it->second;
            glBindVertexArray(obj.vertex_array_object_id);
            glUniform4f(g_bbox_min_uniform, obj.bbox_min.x, obj.bbox_min.y, obj.bbox_min.z, 1.0f);
            glUniform4f(g_bbox_max_uniform, obj.bbox_max.x, obj.bbox_max.y, obj.bbox_max.z, 1.0f);

            for (size_t k = 0; k < obj.submeshes.size(); ++k)
            {
                const SceneSubMesh& sub = obj.submeshes[k];
                const SceneMaterial* mat = GetSceneMaterial(sub.material_index);
                if (!mat || mat->alpha >= 0.99f)
                    continue;

                glUniform1f(g_prop_alpha_uniform, mat->alpha);
                glUniform3f(g_material_kd_uniform, mat->Kd.x, mat->Kd.y, mat->Kd.z);
                float rough  = std::max(0.12f, std::min(0.96f, std::sqrt(2.0f / (std::max(1.0f, mat->Ns) + 2.0f))));
                float max_ks = std::max(mat->Ks.x, std::max(mat->Ks.y, mat->Ks.z));
                float t_m    = std::max(0.0f, std::min(1.0f, (max_ks - 0.25f) / 0.45f));
                float metal  = t_m * t_m * (3.0f - 2.0f * t_m);
                if (g_material_metallic_uniform >= 0)        glUniform1f(g_material_metallic_uniform, metal);
                if (g_material_roughness_uniform >= 0)       glUniform1f(g_material_roughness_uniform, rough);
                if (g_material_clearcoat_uniform >= 0)       glUniform1f(g_material_clearcoat_uniform, 0.0f);
                if (g_material_clearcoat_gloss_uniform >= 0) glUniform1f(g_material_clearcoat_gloss_uniform, 0.5f);
                BindSceneMaterialTexture(mat);
                glDrawElementsInstanced(
                    obj.rendering_mode,
                    static_cast<GLsizei>(sub.num_indices),
                    GL_UNSIGNED_INT,
                    reinterpret_cast<const void*>(sub.first_index * sizeof(GLuint)),
                    instance_count
                );
            }
            glBindVertexArray(0);
        }

        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
}

void PropManager::Draw(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& focus_pos, float max_dist) const
{
    if (instances.empty())
        return;

    // Extrai os 6 planos do frustum (Gribb & Hartmann)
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

    const float max_dist2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 0.0f;
    glDisable(GL_CULL_FACE);

    for (size_t c = 0; c < catalog.size(); ++c)
        catalog[c].visible_matrices.clear();

    static std::vector<size_t> s_individual_indices;
    s_individual_indices.clear();

    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        if (inst.catalog_index < 0 || inst.catalog_index >= static_cast<int>(catalog.size()))
            continue;
        const PropCatalogEntry& cat = catalog[inst.catalog_index];
        if (!cat.loaded)
            continue;
        if (cat.editor_only && !editor_active && !show_stop_zones_in_game)
            continue;

        if (max_dist > 0.0f)
        {
            float dx = inst.ground_pos.x - focus_pos.x;
            float dz = inst.ground_pos.z - focus_pos.z;
            if (dx * dx + dz * dz > max_dist2)
                continue;
        }

        // Frustum culling por esfera envolvente conservadora
        {
            const float y_mid = cat.is_speed_bump
                ? (0.05f * inst.scale)
                : (0.5f * (cat.bbox_min.y + cat.bbox_max.y) * inst.scale);
            const glm::vec3 ext = cat.is_speed_bump
                ? glm::vec3(inst.bump_width, 0.25f * inst.scale, kSpeedBumpLength * inst.scale)
                : (cat.bbox_max - cat.bbox_min) * inst.scale;
            const float sph_r   = 0.5f * std::sqrt(ext.x * ext.x + ext.y * ext.y + ext.z * ext.z) + 2.0f;
            const glm::vec3 sph_c(
                inst.ground_pos.x,
                inst.ground_pos.y + y_mid + inst.y_offset,
                inst.ground_pos.z
            );
            bool visible = true;
            for (int p = 0; p < 6; ++p)
            {
                if (planes[p].x * sph_c.x + planes[p].y * sph_c.y + planes[p].z * sph_c.z + planes[p].w < -sph_r)
                {
                    visible = false;
                    break;
                }
            }
            if (!visible)
                continue;
        }

        bool is_selected = editor_active && (sel_kind == SEL_PROP) && (static_cast<int>(i) == selected_index);
        if (cat.instancing_ready && !cat.editor_only && !is_selected)
            cat.visible_matrices.push_back(inst.model_matrix);
        else
            s_individual_indices.push_back(i);
    }

    // Desenha todas as instâncias repetidas por tipo em chamadas instanciadas
    bool any_instanced = false;
    for (size_t c = 0; c < catalog.size(); ++c)
    {
        PropCatalogEntry& cat = const_cast<PropCatalogEntry&>(catalog[c]);
        if (cat.visible_matrices.empty())
            continue;

        if (!any_instanced)
        {
            glUniform1i(g_use_instancing_uniform, 1);
            any_instanced = true;
        }

        glBindBuffer(GL_ARRAY_BUFFER, cat.instance_vbo);
        if (cat.visible_matrices.size() > cat.instance_vbo_capacity)
        {
            cat.instance_vbo_capacity = cat.visible_matrices.size() + 32;
            glBufferData(GL_ARRAY_BUFFER, cat.instance_vbo_capacity * sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, cat.visible_matrices.size() * sizeof(glm::mat4), cat.visible_matrices.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        DrawCatalogInstanced(cat, static_cast<GLsizei>(cat.visible_matrices.size()));
    }
    if (any_instanced)
        glUniform1i(g_use_instancing_uniform, 0);

    // Desenha props selecionados ou editor_only individualmente
    for (size_t k = 0; k < s_individual_indices.size(); ++k)
    {
        const size_t i = s_individual_indices[k];
        const PropInstance& inst = instances[i];
        const PropCatalogEntry& cat = catalog[inst.catalog_index];

        bool is_selected = editor_active && (sel_kind == SEL_PROP) && (static_cast<int>(i) == selected_index);
        glm::vec3 tint = is_selected ? glm::vec3(1.25f, 0.95f, 0.35f) : glm::vec3(1.0f);
        if (cat.is_speed_bump)
        {
            for (size_t m = 0; m < speed_bump_meshes.size(); ++m)
            {
                if (speed_bump_meshes[m].prop_id == inst.id)
                {
                    DrawSpeedBumpMesh(speed_bump_meshes[m], tint, 1.0f);
                    break;
                }
            }
        }
        else if (cat.editor_only)
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            DrawPropObject(cat, inst.model_matrix, tint, 0.42f);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
        else
        {
            DrawPropObject(cat, inst.model_matrix, tint, 1.0f);
        }
    }

    BindSceneMaterialTexture(nullptr);
    glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
    glUniform1f(g_prop_alpha_uniform, 1.0f);
    glEnable(GL_CULL_FACE);
}

void PropManager::DrawGhostPreview() const
{
    if (!editor_active || !camera_is_free || !ghost_valid || sel_kind != SEL_NONE)
        return;
    if (active_catalog_idx < 0 || active_catalog_idx >= static_cast<int>(catalog.size()))
        return;

    const PropCatalogEntry& cat = catalog[active_catalog_idx];
    if (!cat.loaded || (cat.shape_names.empty() && !cat.is_speed_bump))
        return;

    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);

    if (cat.is_speed_bump)
    {
        BuildSpeedBumpMesh(
            ghost_bump_mesh,
            ghost_pos,
            ghost_rot_deg,
            ghost_bump_width,
            kSpeedBumpLength * ghost_scale,
            kSpeedBumpHeight * ghost_scale
        );
        DrawSpeedBumpMesh(ghost_bump_mesh, glm::vec3(0.35f, 1.15f, 0.55f), 0.60f);
    }
    else if (fence_dragging && fence_pts.size() >= 2 && !cat.is_treeline_strip)
    {
        const float seg_len = std::max(0.5f, cat.footprint_w * ghost_scale);
        std::vector<float> cum_dist(fence_pts.size(), 0.0f);
        for (size_t i = 1; i < fence_pts.size(); ++i)
            cum_dist[i] = cum_dist[i - 1] + glm::length(fence_pts[i] - fence_pts[i - 1]);
        const float total_len = cum_dist.back();
        const int n_segs = std::max(1, static_cast<int>(std::floor(total_len / seg_len + 0.35f)));
        for (int k = 0; k < n_segs; ++k)
        {
            float s_mid = std::min(total_len, (static_cast<float>(k) + 0.5f) * seg_len);
            size_t seg = 0;
            while (seg + 1 < cum_dist.size() && cum_dist[seg + 1] < s_mid)
                ++seg;
            if (seg + 1 >= fence_pts.size())
                seg = fence_pts.size() - 2;
            float d_seg = std::max(1e-4f, cum_dist[seg + 1] - cum_dist[seg]);
            float t = (s_mid - cum_dist[seg]) / d_seg;
            glm::vec2 pt  = fence_pts[seg] + (fence_pts[seg + 1] - fence_pts[seg]) * t;
            glm::vec2 dir = (fence_pts[seg + 1] - fence_pts[seg]) / d_seg;
            float rot_deg = WrapDeg360(std::atan2(-dir.y, dir.x) * kRadToDeg);
            float py = GetTerrainHeight(pt.x, pt.y) + ghost_y_offset;
            glm::mat4 m = Matrix_Translate(pt.x, py, pt.y) * Matrix_Rotate_Y(rot_deg * kDegToRad) * Matrix_Scale(ghost_scale, ghost_scale, ghost_scale);
            DrawPropObject(cat, m, glm::vec3(0.35f, 1.15f, 0.55f), 0.55f);
        }
    }
    else
    {
        DrawPropObject(cat, ghost_matrix, glm::vec3(0.35f, 1.15f, 0.55f), 0.55f);
    }

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    BindSceneMaterialTexture(nullptr);
    glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
    glUniform1f(g_prop_alpha_uniform, 1.0f);
    glEnable(GL_CULL_FACE);
}

void PropManager::SetStopPassengers(int prop_id, int count)
{
    int clamped = std::max(0, count);
    for (size_t i = 0; i < instances.size(); ++i)
    {
        if (instances[i].id == prop_id)
        {
            instances[i].waiting_passengers = clamped;
            return;
        }
    }
}

int PropManager::GetStopPassengers(int prop_id) const
{
    for (size_t i = 0; i < instances.size(); ++i)
    {
        if (instances[i].id == prop_id)
            return instances[i].waiting_passengers;
    }
    return 0;
}

bool PropManager::GetStopZoneGeometry(int zone_prop_id, glm::vec3& out_center, float& out_half_x, float& out_half_z, float* out_rot_y_deg) const
{
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        if (inst.id == zone_prop_id && inst.type == "zona_parada")
        {
            out_center = inst.ground_pos;
            out_half_x = 1.89f * inst.scale;
            out_half_z = 9.03f * inst.scale;
            if (inst.catalog_index >= 0 && inst.catalog_index < static_cast<int>(catalog.size()))
            {
                out_half_x = 0.5f * catalog[inst.catalog_index].footprint_w * inst.scale;
                out_half_z = 0.5f * catalog[inst.catalog_index].footprint_d * inst.scale;
            }
            if (out_rot_y_deg)
                *out_rot_y_deg = inst.rotation_y_deg;
            return true;
        }
    }
    return false;
}

void PropManager::DrawStopPassengerBadges(
    GLFWwindow*      window,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& focus_pos,
    float            max_dist
) const
{
    const float max_dist2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 0.0f;

    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        if (inst.type != "parada")
            continue;

        if (max_dist > 0.0f)
        {
            float dx = inst.ground_pos.x - focus_pos.x;
            float dz = inst.ground_pos.z - focus_pos.z;
            if (dx * dx + dz * dz > max_dist2)
                continue;
        }

        float top_y = 3.8f;
        if (inst.catalog_index >= 0 && inst.catalog_index < static_cast<int>(catalog.size()))
            top_y = std::max(3.6f, catalog[inst.catalog_index].bbox_max.y * inst.scale + 1.4f);

        glm::vec4 world_p(inst.ground_pos.x, inst.ground_pos.y + top_y, inst.ground_pos.z, 1.0f);
        glm::vec4 clip = projection * view * world_p;
        if (clip.w <= 0.5f)
            continue;

        float ndc_x = clip.x / clip.w;
        float ndc_y = clip.y / clip.w;
        if (std::fabs(ndc_x) > 0.96f || std::fabs(ndc_y) > 0.96f)
            continue;

        float radius_px = std::max(13.0f, std::min(22.0f, 260.0f / clip.w));
        TextRendering_DrawPassengerBadge(
            window, ndc_x, ndc_y, radius_px,
            inst.waiting_passengers,
            0.90f, 0.50f, 0.08f, 0.60f
        );
    }
}

void PropManager::DrawPropLabels(
    GLFWwindow*      window,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& focus_pos,
    float            max_dist
) const
{
    const float max_dist2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 0.0f;
    const float char_w    = TextRendering_CharWidth(window);

    for (size_t i = 0; i < instances.size(); ++i)
    {
        const PropInstance& inst = instances[i];
        if (!editor_active && inst.catalog_index >= 0 && inst.catalog_index < static_cast<int>(catalog.size()))
        {
            if (catalog[inst.catalog_index].editor_only && !show_stop_zones_in_game)
                continue;
        }
        if (max_dist > 0.0f)
        {
            float dx = inst.ground_pos.x - focus_pos.x;
            float dz = inst.ground_pos.z - focus_pos.z;
            if (dx * dx + dz * dz > max_dist2)
                continue;
        }

        float top_y = 3.5f;
        if (inst.catalog_index >= 0 && inst.catalog_index < static_cast<int>(catalog.size()))
            top_y = std::max(2.0f, catalog[inst.catalog_index].bbox_max.y * inst.scale + 0.6f);

        glm::vec4 world_p(inst.ground_pos.x, inst.ground_pos.y + top_y, inst.ground_pos.z, 1.0f);
        glm::vec4 clip = projection * view * world_p;
        if (clip.w <= 0.5f)
            continue;

        float ndc_x = clip.x / clip.w;
        float ndc_y = clip.y / clip.w;
        if (std::fabs(ndc_x) > 0.96f || std::fabs(ndc_y) > 0.96f)
            continue;

        std::string label = "#" + std::to_string(inst.id) + " " + inst.type;
        if (editor_active && sel_kind == SEL_PROP && static_cast<int>(i) == selected_index)
            label = "[*" + label + "*]";

        float scale = 1.05f;
        float x = ndc_x - 0.5f * static_cast<float>(label.size()) * char_w * scale;
        TextRendering_PrintString(window, label, x, ndc_y, scale);
    }

    if (editor_active && sel_kind == SEL_TREE && selected_index >= 0)
    {
        TreeEditData td;
        if (GetTreeEditData(selected_index, td))
        {
            glm::vec4 world_p(td.position.x, td.position.y + 6.5f * td.scale, td.position.z, 1.0f);
            glm::vec4 clip = projection * view * world_p;
            if (clip.w > 0.5f)
            {
                float ndc_x = clip.x / clip.w;
                float ndc_y = clip.y / clip.w;
                if (std::fabs(ndc_x) <= 0.96f && std::fabs(ndc_y) <= 0.96f)
                {
                    std::string label = "[*#" + std::to_string(selected_index + 1) + " arvore*]";
                    float scale = 1.05f;
                    float x = ndc_x - 0.5f * static_cast<float>(label.size()) * char_w * scale;
                    TextRendering_PrintString(window, label, x, ndc_y, scale);
                }
            }
        }
    }
}

void PropManager::DrawEditorHUD(GLFWwindow* window) const
{
    const float lh = TextRendering_LineHeight(window);
    const float x  = -0.98f;
    float y        =  0.96f - lh;

    if (!editor_active)
    {
        if (status_timer > 0.0 && !status_message.empty())
            TextRendering_PrintString(window, status_message, x, y, 1.05f);
        return;
    }

    const std::string active_type = (!catalog.empty() && active_catalog_idx >= 0)
        ? catalog[active_catalog_idx].type : "nenhum";
    const bool active_is_road = (!catalog.empty() && active_catalog_idx >= 0 &&
                                 catalog[active_catalog_idx].snap_mode == PROP_SNAP_ROAD);

    char header[180];
    std::snprintf(
        header, sizeof(header),
        "[EDITOR 3D F4] Tipo: %s | %s (G): %s | Props: %zu",
        active_type.c_str(),
        active_is_road ? "Snap Centro Pista" : "Snap Meio-Fio",
        curb_snap_enabled ? "ON" : "OFF",
        instances.size()
    );
    TextRendering_PrintString(window, header, x, y, 1.0f);
    y -= lh;

    if (sel_kind == SEL_PROP && selected_index >= 0 && selected_index < static_cast<int>(instances.size()))
    {
        const PropInstance& sel = instances[selected_index];
        char sel_buf[180];
        std::snprintf(
            sel_buf, sizeof(sel_buf),
            "Selecionado Prop #%d (%s) X=%.2f Z=%.2f Yoff=%.2f Rot=%.1f Esc=%.2f",
            sel.id, sel.type.c_str(),
            sel.ground_pos.x, sel.ground_pos.z,
            sel.y_offset, sel.rotation_y_deg, sel.scale
        );
        TextRendering_PrintString(window, sel_buf, x, y, 0.95f);
        y -= lh;
    }
    else if (sel_kind == SEL_POLE && selected_index >= 0 && selected_index < static_cast<int>(g_Lighting.light_poles.size()))
    {
        const LightPoleInstance& sel = g_Lighting.light_poles[selected_index];
        char sel_buf[180];
        std::snprintf(
            sel_buf, sizeof(sel_buf),
            "Selecionado Poste #%d X=%.2f Z=%.2f Rot=%.1f Esc=%.2f",
            sel.id, sel.ground_position.x, sel.ground_position.z,
            sel.rotation_y_deg, sel.scale
        );
        TextRendering_PrintString(window, sel_buf, x, y, 0.95f);
        y -= lh;
    }
    else if (sel_kind == SEL_TREE && selected_index >= 0)
    {
        TreeEditData td;
        if (GetTreeEditData(selected_index, td))
        {
            char sel_buf[180];
            std::snprintf(
                sel_buf, sizeof(sel_buf),
                "Selecionada Arvore #%d X=%.2f Z=%.2f Rot=%.1f Esc=%.2f",
                selected_index + 1, td.position.x, td.position.z,
                WrapDeg360(td.yaw_rad * kRadToDeg), td.scale
            );
            TextRendering_PrintString(window, sel_buf, x, y, 0.95f);
            y -= lh;
        }
    }
    else if (camera_is_free && ghost_valid)
    {
        char g_buf[180];
        std::snprintf(
            g_buf, sizeof(g_buf),
            "Preview X=%.2f Z=%.2f Rot=%.1f Esc=%.2f (%s)",
            ghost_pos.x, ghost_pos.z, ghost_rot_deg, ghost_scale,
            ghost_snapped_to_curb ? (active_is_road ? "Snap Centro Pista" : "Snap Meio-Fio") : "Livre"
        );
        TextRendering_PrintString(window, g_buf, x, y, 0.95f);
        y -= lh;
    }

    TextRendering_PrintString(
        window,
        "MouseDir/Enter: Colocar | CliqueEsq: Sel Prop/Poste/Arvore | B: Onibus | Tab: Prox",
        x, y, 0.85f
    );
    y -= lh * 0.9f;
    TextRendering_PrintString(
        window,
        "Q/E/Scroll: Girar | F: 180 | Setas: Mover | -/=: Escala | PgUp/Dn: Alt | Del | Z: Undo | F3: Reload",
        x, y, 0.85f
    );
    y -= lh;

    if (status_timer > 0.0 && !status_message.empty())
        TextRendering_PrintString(window, ">> " + status_message, x, y, 1.0f);
}
