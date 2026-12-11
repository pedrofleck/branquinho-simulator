#ifndef _COLLISIONS_H
#define _COLLISIONS_H

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <vector>

struct AABB2D {
    float min_x, max_x;
    float min_z, max_z;
};

struct CurbSegment {
    glm::vec4 p0;      // (p_in[i].x,   0, p_in[i].y,   1)
    glm::vec4 p1;      // (p_in[i+1].x, 0, p_in[i+1].y, 1)
    glm::vec4 normal;  // n_in = (-seg_nout[i].x, 0, -seg_nout[i].y, 0) -> aponta p/ pista
    AABB2D    bbox;    // AABB do segmento para a BVH
};

struct WheelCollider {
    glm::vec4 center_local; // centro da roda no espaço local do .obj (com w = 1.0f)
    float     radius;       // raio de colisão horizontal da roda no mundo (m)
};

struct BridgeCollider {
    glm::vec4 center;         // (ground_pos.x, ground_pos.y, ground_pos.z, 1.0f)
    glm::vec4 axis_x;         // eixo +X local unitário no plano XZ do mundo (w = 0)
    glm::vec4 axis_z;         // eixo +Z local unitário no plano XZ do mundo (w = 0)
    float     scale;          // escala uniforme do prop
    float     deck_local_y;   // altura local da pista da ponte (1.000f)
    float     deck_half_x;    // meia-largura local da pista (2.875f)
    float     deck_half_z;    // meio-comprimento local da pista (5.000f)
    float     rail_center_x;  // deslocamento lateral dos guarda-peitos (±2.710f)
    float     rail_half_x;    // meia-espessura do guarda-peito (0.165f)
    float     rail_half_z;    // meio-comprimento do guarda-peito (5.000f)
    float     rail_y_min;     // altura local mínima do guarda-peito (1.062f)
    float     rail_y_max;     // altura local máxima do guarda-peito (1.700f)
    AABB2D    world_bbox;     // AABB XZ no mundo para broadphase
};

struct SpeedBumpCollider {
    glm::vec4 center;     // (world_x, 0, world_z, 1.0f)
    glm::vec4 axis_x;     // eixo +X local unitário no plano XZ (transversal à pista, w = 0)
    glm::vec4 axis_z;     // eixo +Z local unitário no plano XZ (longitudinal à pista, w = 0)
    float     half_x;     // meia-largura no mundo (m)
    float     half_z;     // meio-comprimento no mundo (m)
    float     height;     // altura máxima sobre o asfalto (m)
    AABB2D    world_bbox; // AABB XZ no mundo para broadphase
};

struct GuardrailOBB {
    glm::vec4 center;     // (world_x, 0, world_z, 1)
    glm::vec4 axis_x;     // eixo +X local unitário no plano XZ do mundo (w = 0)
    glm::vec4 axis_z;     // eixo +Z local unitário no plano XZ do mundo (w = 0)
    float     half_x;     // meia-largura no mundo (m)
    float     half_z;     // meio-comprimento no mundo (m)
    float     y_min;      // altura mínima no mundo (m)
    float     y_max;      // altura máxima no mundo (m)
    AABB2D    world_bbox; // AABB XZ no mundo para broadphase
};

struct BusBodyOBB {
    glm::vec3 min_local;
    glm::vec3 max_local;
};

struct BusStopZone {
    int       id;           // id da instância em props.txt
    glm::vec4 center;       // (world_x, world_y, world_z, 1.0f)
    glm::vec4 axis_x;       // eixo +X local unitário no plano XZ (w = 0)
    glm::vec4 axis_z;       // eixo +Z local unitário no plano XZ (w = 0)
    float     half_x;       // meia-largura no mundo (1.89f * scale)
    float     half_z;       // meio-comprimento no mundo (9.03f * scale)
    AABB2D    world_bbox;   // AABB XZ no mundo para broadphase
};

struct BusStopStatus {
    bool in_zone = false;   // todas as 4 rodas dentro da zona da parada
    bool aligned = false;   // ônibus aproximadamente paralelo ao eixo Z da zona
    bool stopped = false;   // |speed| < 0.15 m/s
    int  stop_id = -1;      // id do prop zona_parada (-1 se fora de todas)
};

namespace Collisions {
    void BuildCurbBVH(const std::vector<CurbSegment>& segments);

    void SetBridgeColliders(const std::vector<BridgeCollider>& bridges);

    void SetSpeedBumpColliders(const std::vector<SpeedBumpCollider>& bumps);

    float EvaluateSpeedBumpHeight(float lx, float lz, float half_x, float half_z, float height);

    void SetGuardrailColliders(const std::vector<GuardrailOBB>& guardrails);

    void SetBusStopZones(const std::vector<BusStopZone>& zones);

    BusStopStatus CheckBusAtStop(
        const glm::vec4&     pos,
        float                yaw,
        float                speed,
        const glm::vec3&     scale,
        const glm::vec4&     forward_local,
        const WheelCollider  wheels[4]
    );

    float GetDriveableSurfaceHeight(
        float world_x,
        float world_z,
        float reference_y = 1e9f
    );

    void ResolveBusBridgeGuardrailCollision(
        glm::vec4&        pos,
        float&            yaw,
        float&            speed,
        const glm::vec3&  scale,
        const glm::vec4&  forward_local,
        const BusBodyOBB& body_obb,
        float             dt
    );

    void ResolveBusCurbCollision(
        const glm::vec4&     prev_pos,
        float                prev_yaw,
        glm::vec4&           pos,
        float&               yaw,
        float&               speed,
        const glm::vec3&     scale,
        const glm::vec4&     forward_local,
        const WheelCollider  wheels[4],
        float                dt
    );

    bool FindNearestCurb(
        float      world_x,
        float      world_z,
        float      max_radius,
        glm::vec4& out_point,
        glm::vec4& out_normal_in,
        float&     out_dist
    );

    bool FindRoadCenter(
        float      world_x,
        float      world_z,
        float      max_radius,
        glm::vec4& out_center,
        glm::vec4& out_normal_cross,
        float&     out_road_width
    );

    bool ClampPointToSidewalk(
        float  world_x,
        float  world_z,
        float  search_radius,
        float& out_x,
        float& out_z
    );

    bool RaycastTerrain(
        const glm::vec4& ray_origin,
        const glm::vec4& ray_dir,
        float            max_dist,
        glm::vec4&       out_hit
    );

    bool RaySphereIntersect(
        const glm::vec4& ray_origin,
        const glm::vec4& ray_dir,
        const glm::vec4& center,
        float            radius,
        float&           out_t
    );

    void BuildCameraRay(
        double           mouse_x,
        double           mouse_y,
        int              win_w,
        int              win_h,
        const glm::vec4& cam_pos,
        const glm::vec4& view_dir,
        const glm::vec4& up_vec,
        float            fov,
        float            screen_ratio,
        bool             use_perspective,
        float            ortho_distance,
        glm::vec4&       out_origin,
        glm::vec4&       out_dir
    );
}

#endif // _COLLISIONS_H