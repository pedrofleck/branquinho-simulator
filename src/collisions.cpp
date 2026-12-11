#include "collisions.h"
#include "matrices.h"
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

struct BVHNode {
    AABB2D bbox;
    int left  = -1;
    int right = -1;
    int first = 0;
    int count = 0;
};

static std::vector<CurbSegment>    g_CurbSegments;
static std::vector<BVHNode>        g_BVHNodes;
static std::vector<BridgeCollider>    g_BridgeColliders;
static std::vector<SpeedBumpCollider> g_SpeedBumpColliders;
static std::vector<GuardrailOBB>      g_GuardrailOBBs;
static std::vector<BusStopZone>    g_BusStopZones;

static bool OverlapAABB(const AABB2D& a, const AABB2D& b)
{
    return (a.min_x <= b.max_x && a.max_x >= b.min_x) &&
           (a.min_z <= b.max_z && a.max_z >= b.min_z);
}

static int BuildBVHNode(int first, int count)
{
    BVHNode node;
    node.bbox.min_x = std::numeric_limits<float>::max();
    node.bbox.min_z = std::numeric_limits<float>::max();
    node.bbox.max_x = std::numeric_limits<float>::lowest();
    node.bbox.max_z = std::numeric_limits<float>::lowest();

    for (int i = first; i < first + count; ++i)
    {
        const AABB2D& b = g_CurbSegments[i].bbox;
        node.bbox.min_x = std::min(node.bbox.min_x, b.min_x);
        node.bbox.max_x = std::max(node.bbox.max_x, b.max_x);
        node.bbox.min_z = std::min(node.bbox.min_z, b.min_z);
        node.bbox.max_z = std::max(node.bbox.max_z, b.max_z);
    }

    int node_idx = static_cast<int>(g_BVHNodes.size());
    g_BVHNodes.push_back(node);

    // Folha: se tiver poucos segmentos (<= 8), para a recursão
    if (count <= 8)
    {
        g_BVHNodes[node_idx].first = first;
        g_BVHNodes[node_idx].count = count;
        return node_idx;
    }

    // Divide pelo eixo de maior extensão usando a mediana dos centroides
    float dx = node.bbox.max_x - node.bbox.min_x;
    float dz = node.bbox.max_z - node.bbox.min_z;
    bool split_x = (dx >= dz);

    std::nth_element(
        g_CurbSegments.begin() + first,
        g_CurbSegments.begin() + first + count / 2,
        g_CurbSegments.begin() + first + count,
        [split_x](const CurbSegment& a, const CurbSegment& b) {
            float ca = split_x ? (a.p0.x + a.p1.x) : (a.p0.z + a.p1.z);
            float cb = split_x ? (b.p0.x + b.p1.x) : (b.p0.z + b.p1.z);
            return ca < cb;
        }
    );

    int mid = count / 2;
    int left_idx  = BuildBVHNode(first, mid);
    int right_idx = BuildBVHNode(first + mid, count - mid);
    g_BVHNodes[node_idx].left  = left_idx;
    g_BVHNodes[node_idx].right = right_idx;
    return node_idx;
}

static void QueryBVH(int node_idx, const AABB2D& query_box, std::vector<int>& out_indices)
{
    if (node_idx < 0 || node_idx >= static_cast<int>(g_BVHNodes.size()))
        return;

    const BVHNode& node = g_BVHNodes[node_idx];
    if (!OverlapAABB(node.bbox, query_box))
        return;

    if (node.count > 0)
    {
        for (int i = 0; i < node.count; ++i)
            out_indices.push_back(node.first + i);
        return;
    }

    QueryBVH(node.left, query_box, out_indices);
    QueryBVH(node.right, query_box, out_indices);
}

namespace Collisions {

void BuildCurbBVH(const std::vector<CurbSegment>& segments)
{
    g_CurbSegments = segments;
    g_BVHNodes.clear();
    if (!g_CurbSegments.empty())
        BuildBVHNode(0, static_cast<int>(g_CurbSegments.size()));
}

void SetBridgeColliders(const std::vector<BridgeCollider>& bridges)
{
    g_BridgeColliders = bridges;
}

void SetSpeedBumpColliders(const std::vector<SpeedBumpCollider>& bumps)
{
    g_SpeedBumpColliders = bumps;
}

float EvaluateSpeedBumpHeight(float lx, float lz, float half_x, float half_z, float height)
{
    if (half_x <= 1e-4f || half_z <= 1e-4f || height <= 0.0f)
        return 0.0f;
    const float ax = std::fabs(lx);
    const float az = std::fabs(lz);
    if (ax >= half_x || az >= half_z)
        return 0.0f;

    const float uz = az / half_z;
    const float fz = 0.5f * (1.0f + std::cos(3.14159265f * uz));

    const float edge_dist = half_x - ax;
    const float tx = std::min(1.0f, std::max(0.0f, edge_dist / 0.25f));
    const float fx = tx * tx * (3.0f - 2.0f * tx);

    return height * fz * fx;
}

void SetGuardrailColliders(const std::vector<GuardrailOBB>& guardrails)
{
    g_GuardrailOBBs = guardrails;
}

float GetDriveableSurfaceHeight(float world_x, float world_z, float reference_y)
{
    float terrain_y = GetTerrainHeight(world_x, world_z);
    float best_y    = terrain_y;

    for (size_t i = 0; i < g_BridgeColliders.size(); ++i)
    {
        const BridgeCollider& b = g_BridgeColliders[i];
        if (world_x < b.world_bbox.min_x || world_x > b.world_bbox.max_x ||
            world_z < b.world_bbox.min_z || world_z > b.world_bbox.max_z)
            continue;
        if (b.scale <= 1e-5f)
            continue;

        glm::vec4 rel(world_x - b.center.x, 0.0f, world_z - b.center.z, 0.0f);
        float lx = dotproduct(rel, b.axis_x) / b.scale;
        float lz = dotproduct(rel, b.axis_z) / b.scale;

        if (std::fabs(lx) <= b.deck_half_x && std::fabs(lz) <= b.deck_half_z)
        {
            float deck_y = b.center.y + b.deck_local_y * b.scale;
            if (deck_y > best_y && deck_y <= reference_y + 2.0f)
                best_y = deck_y;
        }
    }

    for (size_t i = 0; i < g_SpeedBumpColliders.size(); ++i)
    {
        const SpeedBumpCollider& sb = g_SpeedBumpColliders[i];
        if (world_x < sb.world_bbox.min_x || world_x > sb.world_bbox.max_x ||
            world_z < sb.world_bbox.min_z || world_z > sb.world_bbox.max_z)
            continue;

        glm::vec4 rel(world_x - sb.center.x, 0.0f, world_z - sb.center.z, 0.0f);
        float lx = dotproduct(rel, sb.axis_x);
        float lz = dotproduct(rel, sb.axis_z);

        float dy = EvaluateSpeedBumpHeight(lx, lz, sb.half_x, sb.half_z, sb.height);
        if (dy > 0.0f)
        {
            float bump_y = terrain_y + dy;
            if (bump_y > best_y && bump_y <= reference_y + 2.0f)
                best_y = bump_y;
        }
    }

    return best_y;
}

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
)
{
    if (g_BVHNodes.empty())
        return;

    glm::mat4 M_prev = Matrix_Translate(prev_pos.x, 0.0f, prev_pos.z)
                     * Matrix_Rotate_Y(prev_yaw)
                     * Matrix_Scale(scale.x, 1.0f, scale.z);

    // Posições anteriores das 4 rodas (não mudam entre iterações)
    glm::vec4 a[4];
    float max_r = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        a[i] = M_prev * wheels[i].center_local;
        a[i].y = 0.0f;
        a[i].w = 1.0f;
        max_r = std::max(max_r, wheels[i].radius);
    }

    bool collided_any = false;
    glm::vec4 last_normal(0.0f);

    // Até 3 iterações para resolver quinas ou múltiplas rodas simultâneas
    for (int iter = 0; iter < 3; ++iter)
    {
        glm::mat4 M_curr = Matrix_Translate(pos.x, 0.0f, pos.z)
                         * Matrix_Rotate_Y(yaw)
                         * Matrix_Scale(scale.x, 1.0f, scale.z);

        glm::vec4 b[4];
        AABB2D bus_box;
        bus_box.min_x = std::numeric_limits<float>::max();
        bus_box.min_z = std::numeric_limits<float>::max();
        bus_box.max_x = std::numeric_limits<float>::lowest();
        bus_box.max_z = std::numeric_limits<float>::lowest();

        for (int i = 0; i < 4; ++i)
        {
            b[i] = M_curr * wheels[i].center_local;
            b[i].y = 0.0f;
            b[i].w = 1.0f;

            bus_box.min_x = std::min(bus_box.min_x, std::min(a[i].x, b[i].x));
            bus_box.max_x = std::max(bus_box.max_x, std::max(a[i].x, b[i].x));
            bus_box.min_z = std::min(bus_box.min_z, std::min(a[i].z, b[i].z));
            bus_box.max_z = std::max(bus_box.max_z, std::max(a[i].z, b[i].z));
        }
        float pad = max_r + 0.15f;
        bus_box.min_x -= pad; bus_box.max_x += pad;
        bus_box.min_z -= pad; bus_box.max_z += pad;

        std::vector<int> candidates;
        QueryBVH(0, bus_box, candidates);
        if (candidates.empty())
            break;

        float best_pen = 0.0f;
        glm::vec4 best_n(0.0f);

        for (int i = 0; i < 4; ++i)
        {
            float r = wheels[i].radius;
            glm::vec4 d = b[i] - a[i];

            for (int seg_idx : candidates)
            {
                const CurbSegment& seg = g_CurbSegments[seg_idx];
                const glm::vec4& p0 = seg.p0;
                const glm::vec4& p1 = seg.p1;
                const glm::vec4& n  = seg.normal;

                glm::vec4 e = p1 - p0;
                float e_len2 = dotproduct(e, e);
                if (e_len2 < 1e-8f)
                    continue;

                // 1. Teste Contínuo Reta-Plano (Slide 32)
                float denom = dotproduct(d, n);
                if (denom < -1e-6f)
                {
                    glm::vec4 p_plane = p0 + n * r;
                    float t = dotproduct(p_plane - a[i], n) / denom;
                    if (t >= 0.0f && t <= 1.0f)
                    {
                        glm::vec4 p_hit = a[i] + d * t;
                        float s = dotproduct(p_hit - p0, e) / e_len2;
                        if (s >= -0.02f && s <= 1.02f)
                        {
                            float pen = r - dotproduct(b[i] - p0, n);
                            if (pen > best_pen)
                            {
                                best_pen = pen;
                                best_n   = n;
                            }
                        }
                    }
                }

                // 2. Teste Estático Esfera vs Segmento (Slide 28)
                // Só atua se no frame anterior a roda estava do lado da pista
                if (dotproduct(a[i] - p0, n) >= -0.05f)
                {
                    float s = dotproduct(b[i] - p0, e) / e_len2;
                    s = std::max(0.0f, std::min(1.0f, s));
                    glm::vec4 q = p0 + e * s;
                    glm::vec4 v = b[i] - q;
                    float dist = norm(v);

                    if (dist < r)
                    {
                        float pen = r - dist;
                        glm::vec4 n_push = (dist > 1e-5f) ? (v / dist) : n;
                        if (dotproduct(n_push, n) < 0.0f)
                            n_push = n;

                        if (pen > best_pen)
                        {
                            best_pen = pen;
                            best_n   = n_push;
                        }
                    }
                }
            }
        }

        if (best_pen <= 0.0f)
            break;

        pos += best_n * (best_pen + 0.002f);
        pos.w = 1.0f;
        last_normal = best_n;
        collided_any = true;
    }

    // Resposta à colisão: punição clara de velocidade sem parar seco nem alterar o yaw
    if (collided_any)
    {
        glm::vec4 fwd = Matrix_Rotate_Y(yaw) * forward_local;
        fwd.y = 0.0f;
        fwd.w = 0.0f;
        float flen = norm(fwd);
        if (flen > 1e-6f)
            fwd = fwd / flen;

        glm::vec4 move_dir = (speed >= 0.0f) ? fwd : -fwd;
        float impact_cos = std::max(0.0f, -dotproduct(move_dir, last_normal));
        float vn = dotproduct(fwd * speed, last_normal);

        if (vn < -0.5f && impact_cos <= 0.70f)
        {
            float bounce = std::min(0.025f, std::fabs(vn) * dt * 0.30f);
            pos += last_normal * bounce;
            pos.w = 1.0f;
        }

        if (impact_cos > 0.70f)
        {
            speed *= std::exp(-10.0f * dt);
            if (std::fabs(speed) < 0.25f)
                speed = 0.0f;
        }
        else
        {
            float curb_drag = 2.2f + 4.0f * impact_cos;
            speed *= std::exp(-curb_drag * dt);
        }
    }
}

void ResolveBusBridgeGuardrailCollision(
    glm::vec4&        pos,
    float&            yaw,
    float&            speed,
    const glm::vec3&  scale,
    const glm::vec4&  forward_local,
    const BusBodyOBB& body_obb,
    float             dt
)
{
    if (g_GuardrailOBBs.empty())
        return;

    glm::vec3 c_loc = (body_obb.min_local + body_obb.max_local) * 0.5f;
    glm::vec3 h_bus = (body_obb.max_local - body_obb.min_local) * 0.5f;
    c_loc.x *= scale.x; c_loc.y *= scale.y; c_loc.z *= scale.z;
    h_bus.x *= scale.x; h_bus.y *= scale.y; h_bus.z *= scale.z;

    const float bus_y_min = pos.y + body_obb.min_local.y * scale.y;
    const float bus_y_max = pos.y + body_obb.max_local.y * scale.y;
    const float bus_rad   = std::sqrt(h_bus.x * h_bus.x + h_bus.z * h_bus.z);

    bool collided_any = false;
    glm::vec4 last_normal(0.0f);

    for (int iter = 0; iter < 3; ++iter)
    {
        glm::mat4 R = Matrix_Rotate_Y(yaw);
        glm::vec4 u_x = R * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec4 u_z = R * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
        u_x.y = 0.0f; u_x.w = 0.0f;
        u_z.y = 0.0f; u_z.w = 0.0f;

        glm::vec4 C_bus = glm::vec4(pos.x, 0.0f, pos.z, 1.0f) + u_x * c_loc.x + u_z * c_loc.z;
        C_bus.w = 1.0f;

        AABB2D bus_box;
        bus_box.min_x = C_bus.x - bus_rad;
        bus_box.max_x = C_bus.x + bus_rad;
        bus_box.min_z = C_bus.z - bus_rad;
        bus_box.max_z = C_bus.z + bus_rad;

        float best_pen = 0.0f;
        glm::vec4 best_n(0.0f);

        for (size_t i = 0; i < g_GuardrailOBBs.size(); ++i)
        {
            const GuardrailOBB& r = g_GuardrailOBBs[i];
            if (!OverlapAABB(bus_box, r.world_bbox))
                continue;

            if (bus_y_max < r.y_min || bus_y_min > r.y_max)
                continue;

            const glm::vec4 axes[4] = { u_x, u_z, r.axis_x, r.axis_z };
            glm::vec4 diff = C_bus - r.center;
            diff.y = 0.0f;
            diff.w = 0.0f;

            float min_overlap = std::numeric_limits<float>::max();
            glm::vec4 min_axis(0.0f);
            bool separated = false;

            for (int a = 0; a < 4; ++a)
            {
                const glm::vec4& A = axes[a];
                float dist = dotproduct(diff, A);
                float r_b = h_bus.x * std::fabs(dotproduct(u_x, A))
                          + h_bus.z * std::fabs(dotproduct(u_z, A));
                float r_r = r.half_x * std::fabs(dotproduct(r.axis_x, A))
                          + r.half_z * std::fabs(dotproduct(r.axis_z, A));
                float overlap = (r_b + r_r) - std::fabs(dist);
                if (overlap <= 0.0f)
                {
                    separated = true;
                    break;
                }
                if (overlap < min_overlap)
                {
                    min_overlap = overlap;
                    min_axis = (dist < 0.0f) ? -A : A;
                }
            }

            if (!separated && min_overlap > best_pen)
            {
                best_pen = min_overlap;
                best_n   = min_axis;
            }
        }

        if (best_pen <= 0.0f)
            break;

        pos += best_n * (best_pen + 0.002f);
        pos.w = 1.0f;
        last_normal = best_n;
        collided_any = true;
    }

    if (collided_any)
    {
        glm::vec4 fwd = Matrix_Rotate_Y(yaw) * forward_local;
        fwd.y = 0.0f;
        fwd.w = 0.0f;
        float flen = norm(fwd);
        if (flen > 1e-6f)
            fwd = fwd / flen;

        glm::vec4 move_dir = (speed >= 0.0f) ? fwd : -fwd;
        float impact_cos = std::max(0.0f, -dotproduct(move_dir, last_normal));
        float vn = dotproduct(fwd * speed, last_normal);

        if (vn < -0.5f && impact_cos <= 0.70f)
        {
            float bounce = std::min(0.025f, std::fabs(vn) * dt * 0.30f);
            pos += last_normal * bounce;
            pos.w = 1.0f;
        }

        if (impact_cos > 0.70f)
        {
            speed *= std::exp(-10.0f * dt);
            if (std::fabs(speed) < 0.25f)
                speed = 0.0f;
        }
        else
        {
            float rail_drag = 2.2f + 4.0f * impact_cos;
            speed *= std::exp(-rail_drag * dt);
        }
    }
}

bool FindNearestCurb(
    float      world_x,
    float      world_z,
    float      max_radius,
    glm::vec4& out_point,
    glm::vec4& out_normal_in,
    float&     out_dist
)
{
    if (g_BVHNodes.empty() || max_radius <= 0.0f)
        return false;

    AABB2D query_box;
    query_box.min_x = world_x - max_radius;
    query_box.max_x = world_x + max_radius;
    query_box.min_z = world_z - max_radius;
    query_box.max_z = world_z + max_radius;

    std::vector<int> candidates;
    QueryBVH(0, query_box, candidates);
    if (candidates.empty())
        return false;

    float best_d2 = max_radius * max_radius;
    bool found = false;
    glm::vec4 p(world_x, 0.0f, world_z, 1.0f);

    for (size_t i = 0; i < candidates.size(); ++i)
    {
        const CurbSegment& seg = g_CurbSegments[candidates[i]];
        glm::vec4 e = seg.p1 - seg.p0;
        e.y = 0.0f;
        e.w = 0.0f;
        float e_len2 = dotproduct(e, e);
        if (e_len2 < 1e-8f)
            continue;

        glm::vec4 d = p - seg.p0;
        d.y = 0.0f;
        d.w = 0.0f;
        float s = dotproduct(d, e) / e_len2;
        s = std::max(0.0f, std::min(1.0f, s));

        glm::vec4 q = seg.p0 + e * s;
        q.y = 0.0f;
        q.w = 1.0f;

        glm::vec4 diff = p - q;
        diff.y = 0.0f;
        diff.w = 0.0f;
        float d2 = dotproduct(diff, diff);

        if (d2 < best_d2)
        {
            best_d2 = d2;
            out_point = q;
            out_normal_in = seg.normal;
            out_normal_in.y = 0.0f;
            out_normal_in.w = 0.0f;
            float nlen = norm(out_normal_in);
            if (nlen > 1e-6f)
                out_normal_in = out_normal_in / nlen;
            found = true;
        }
    }

    if (found)
        out_dist = std::sqrt(best_d2);
    return found;
}

bool FindRoadCenter(
    float      world_x,
    float      world_z,
    float      max_radius,
    glm::vec4& out_center,
    glm::vec4& out_normal_cross,
    float&     out_road_width
)
{
    glm::vec4 c1, n1_in;
    float dist1 = 0.0f;
    if (!FindNearestCurb(world_x, world_z, max_radius, c1, n1_in, dist1))
        return false;

    const float kMaxRoadSpan = 30.0f;
    glm::vec4 r0 = c1 + n1_in * 0.5f;
    r0.y = 0.0f;
    r0.w = 1.0f;

    glm::vec4 r1 = r0 + n1_in * kMaxRoadSpan;
    AABB2D ray_box;
    ray_box.min_x = std::min(r0.x, r1.x) - 1.0f;
    ray_box.max_x = std::max(r0.x, r1.x) + 1.0f;
    ray_box.min_z = std::min(r0.z, r1.z) - 1.0f;
    ray_box.max_z = std::max(r0.z, r1.z) + 1.0f;

    std::vector<int> candidates;
    QueryBVH(0, ray_box, candidates);

    float best_t = kMaxRoadSpan + 1.0f;
    glm::vec4 best_opp_normal(0.0f);
    bool found_opp = false;

    for (size_t i = 0; i < candidates.size(); ++i)
    {
        const CurbSegment& seg = g_CurbSegments[candidates[i]];
        if (dotproduct(seg.normal, n1_in) >= -0.3f)
            continue;

        glm::vec4 e = seg.p1 - seg.p0;
        e.y = 0.0f;
        e.w = 0.0f;

        float denom = n1_in.x * e.z - n1_in.z * e.x;
        if (std::fabs(denom) < 1e-6f)
            continue;

        float dx = seg.p0.x - r0.x;
        float dz = seg.p0.z - r0.z;
        float t = (dx * e.z - dz * e.x) / denom;
        float u = (dx * n1_in.z - dz * n1_in.x) / denom;

        if (t >= 0.0f && t <= kMaxRoadSpan && u >= -0.02f && u <= 1.02f)
        {
            if (t < best_t)
            {
                best_t = t;
                best_opp_normal = seg.normal;
                found_opp = true;
            }
        }
    }

    if (found_opp)
    {
        glm::vec4 c2 = r0 + n1_in * best_t;
        out_center = (c1 + c2) * 0.5f;
        out_center.y = 0.0f;
        out_center.w = 1.0f;
        out_road_width = best_t + 0.5f;

        glm::vec4 navg = n1_in - best_opp_normal;
        navg.y = 0.0f;
        navg.w = 0.0f;
        float nlen = norm(navg);
        out_normal_cross = (nlen > 1e-6f) ? (navg / nlen) : n1_in;
        out_normal_cross.y = 0.0f;
        out_normal_cross.w = 0.0f;
        return true;
    }

    out_center = c1 + n1_in * 4.0f;
    out_center.y = 0.0f;
    out_center.w = 1.0f;
    out_normal_cross = n1_in;
    out_road_width = 8.0f;
    return true;
}

bool ClampPointToSidewalk(
    float  world_x,
    float  world_z,
    float  search_radius,
    float& out_x,
    float& out_z
)
{
    if (IsPointOnSidewalk(world_x, world_z))
    {
        out_x = world_x;
        out_z = world_z;
        return true;
    }
    if (search_radius <= 0.0f)
        return false;

    const float kTwoPi = 6.28318530718f;
    for (float r = 0.25f; r <= search_radius + 1e-4f; r += 0.25f)
    {
        int steps = std::max(8, static_cast<int>(std::ceil(kTwoPi * r / 0.35f)));
        for (int i = 0; i < steps; ++i)
        {
            float ang = (kTwoPi * static_cast<float>(i)) / static_cast<float>(steps);
            float cx = world_x + r * std::cos(ang);
            float cz = world_z + r * std::sin(ang);
            if (IsPointOnSidewalk(cx, cz))
            {
                out_x = cx;
                out_z = cz;
                return true;
            }
        }
    }
    return false;
}

bool RaycastTerrain(
    const glm::vec4& ray_origin,
    const glm::vec4& ray_dir,
    float            max_dist,
    glm::vec4&       out_hit
)
{
    float dlen = norm(glm::vec4(ray_dir.x, ray_dir.y, ray_dir.z, 0.0f));
    if (dlen < 1e-6f || max_dist <= 0.5f)
        return false;
    glm::vec4 dir = glm::vec4(ray_dir.x / dlen, ray_dir.y / dlen, ray_dir.z / dlen, 0.0f);

    float t_prev = 0.5f;
    glm::vec4 p0 = ray_origin + dir * t_prev;
    float h0 = GetTerrainHeight(p0.x, p0.z);
    if (p0.y <= h0)
    {
        out_hit = glm::vec4(p0.x, h0, p0.z, 1.0f);
        return true;
    }

    float t = t_prev;
    while (t < max_dist)
    {
        float step = (t < 150.0f) ? 1.5f : 4.0f;
        float t_next = std::min(max_dist, t + step);
        glm::vec4 p = ray_origin + dir * t_next;
        float h = GetTerrainHeight(p.x, p.z);

        if (p.y <= h)
        {
            float lo = t;
            float hi = t_next;
            for (int iter = 0; iter < 10; ++iter)
            {
                float mid = 0.5f * (lo + hi);
                glm::vec4 pm = ray_origin + dir * mid;
                float hm = GetTerrainHeight(pm.x, pm.z);
                if (pm.y <= hm)
                    hi = mid;
                else
                    lo = mid;
            }
            glm::vec4 hit = ray_origin + dir * hi;
            out_hit = glm::vec4(hit.x, GetTerrainHeight(hit.x, hit.z), hit.z, 1.0f);
            return true;
        }

        t_prev = t;
        t = t_next;
    }

    return false;
}

bool RaySphereIntersect(
    const glm::vec4& ray_origin,
    const glm::vec4& ray_dir,
    const glm::vec4& center,
    float            radius,
    float&           out_t
)
{
    if (radius <= 0.0f)
        return false;

    glm::vec4 dir(ray_dir.x, ray_dir.y, ray_dir.z, 0.0f);
    float dlen = norm(dir);
    if (dlen < 1e-6f)
        return false;
    dir = dir / dlen;

    glm::vec4 oc = ray_origin - center;
    oc.w = 0.0f;

    float b = dotproduct(oc, dir);
    float c = dotproduct(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc < 0.0f)
        return false;

    float sqrt_d = std::sqrt(disc);
    float t0 = -b - sqrt_d;
    float t1 = -b + sqrt_d;
    if (t0 >= 0.0f)
    {
        out_t = t0;
        return true;
    }
    if (t1 >= 0.0f)
    {
        out_t = t1;
        return true;
    }
    return false;
}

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
)
{
    if (win_w <= 0 || win_h <= 0)
    {
        out_origin = cam_pos;
        out_origin.w = 1.0f;
        out_dir = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
        return;
    }

    glm::vec4 w = -view_dir;
    w.w = 0.0f;
    float wlen = norm(w);
    if (wlen > 1e-6f)
        w = w / wlen;

    glm::vec4 u = crossproduct(up_vec, w);
    u.w = 0.0f;
    float ulen = norm(u);
    if (ulen > 1e-6f)
        u = u / ulen;

    glm::vec4 v = crossproduct(w, u);
    v.w = 0.0f;

    float ndc_x = 2.0f * static_cast<float>(mouse_x) / static_cast<float>(win_w) - 1.0f;
    float ndc_y = 1.0f - 2.0f * static_cast<float>(mouse_y) / static_cast<float>(win_h);

    if (use_perspective)
    {
        float half_h = std::tan(fov * 0.5f);
        float half_w = half_h * screen_ratio;
        glm::vec4 dir = (-w) + u * (ndc_x * half_w) + v * (ndc_y * half_h);
        dir.w = 0.0f;
        float dlen = norm(dir);
        out_origin = cam_pos;
        out_origin.w = 1.0f;
        out_dir = (dlen > 1e-6f) ? (dir / dlen) : (-w);
        out_dir.w = 0.0f;
    }
    else
    {
        float t = 1.5f * ortho_distance / 2.5f;
        float r = t * screen_ratio;
        out_origin = cam_pos + u * (ndc_x * r) + v * (ndc_y * t);
        out_origin.w = 1.0f;
        out_dir = -w;
        out_dir.w = 0.0f;
    }
}

void SetBusStopZones(const std::vector<BusStopZone>& zones)
{
    g_BusStopZones = zones;
}

BusStopStatus CheckBusAtStop(
    const glm::vec4&     pos,
    float                yaw,
    float                speed,
    const glm::vec3&     scale,
    const glm::vec4&     forward_local,
    const WheelCollider  wheels[4]
)
{
    BusStopStatus status;
    if (g_BusStopZones.empty())
        return status;

    glm::mat4 M = Matrix_Translate(pos.x, 0.0f, pos.z)
                * Matrix_Rotate_Y(yaw)
                * Matrix_Scale(scale.x, 1.0f, scale.z);

    glm::vec4 w_world[4];
    AABB2D bus_box;
    bus_box.min_x = std::numeric_limits<float>::max();
    bus_box.min_z = std::numeric_limits<float>::max();
    bus_box.max_x = std::numeric_limits<float>::lowest();
    bus_box.max_z = std::numeric_limits<float>::lowest();

    for (int i = 0; i < 4; ++i)
    {
        w_world[i] = M * wheels[i].center_local;
        w_world[i].y = 0.0f;
        w_world[i].w = 1.0f;
        bus_box.min_x = std::min(bus_box.min_x, w_world[i].x);
        bus_box.max_x = std::max(bus_box.max_x, w_world[i].x);
        bus_box.min_z = std::min(bus_box.min_z, w_world[i].z);
        bus_box.max_z = std::max(bus_box.max_z, w_world[i].z);
    }

    glm::vec4 fwd = Matrix_Rotate_Y(yaw) * forward_local;
    fwd.y = 0.0f;
    fwd.w = 0.0f;
    float flen = norm(fwd);
    if (flen > 1e-6f)
        fwd = fwd / flen;

    for (size_t zi = 0; zi < g_BusStopZones.size(); ++zi)
    {
        const BusStopZone& zone = g_BusStopZones[zi];
        if (!OverlapAABB(zone.world_bbox, bus_box))
            continue;
        if (std::fabs(pos.y - zone.center.y) > 3.0f)
            continue;

        bool all_inside = true;
        for (int i = 0; i < 4; ++i)
        {
            glm::vec4 d = w_world[i] - zone.center;
            d.y = 0.0f;
            d.w = 0.0f;
            float lx = dotproduct(d, zone.axis_x);
            float lz = dotproduct(d, zone.axis_z);
            if (std::fabs(lx) > zone.half_x || std::fabs(lz) > zone.half_z)
            {
                all_inside = false;
                break;
            }
        }

        if (all_inside)
        {
            status.in_zone = true;
            status.stop_id = zone.id;
            status.aligned = (std::fabs(dotproduct(fwd, zone.axis_z)) >= 0.90f);
            status.stopped = (std::fabs(speed) < 0.15f);
            return status;
        }
    }

    return status;
}

} // namespace Collisions