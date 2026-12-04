#include "collisions.h"
#include "matrices.h"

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

static std::vector<CurbSegment> g_CurbSegments;
static std::vector<BVHNode>     g_BVHNodes;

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

} // namespace Collisions