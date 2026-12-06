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

namespace Collisions {
    void BuildCurbBVH(const std::vector<CurbSegment>& segments);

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