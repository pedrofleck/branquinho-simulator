#include "terrain_editor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

#include "bus.h"
#include "camera.h"
#include "collisions.h"
#include "matrices.h"
#include "props.h"
#include "scene.h"
#include "stb_image.h"

void  TextRendering_PrintString(GLFWwindow* window, const std::string& str, float x, float y, float scale = 1.0f);
float TextRendering_LineHeight(GLFWwindow* window);
float TextRendering_CharWidth(GLFWwindow* window);

TerrainEditor g_TerrainEditor;

namespace
{
const float kPi            = 3.14159265358979323846f;
const float kAsphaltIso    = 0.45f;
const float kSdfRampWidth  = 3.4f;
const int   kMaxUndoSteps  = 15;

float Smoothstep(float edge0, float edge1, float x)
{
    float t = std::max(0.0f, std::min(1.0f, (x - edge0) / (edge1 - edge0)));
    return t * t * (3.0f - 2.0f * t);
}

float SminPoly(float a, float b, float k)
{
    if (k <= 1e-5f)
        return std::min(a, b);
    float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}

// ============================================================================
// Portable C++11 PNG Encoder (16-bit Grayscale & 8-bit RGBA, RFC 1951 Stored)
// ============================================================================
uint32_t Crc32(const unsigned char* data, size_t len)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init)
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
        c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

uint32_t Adler32(const unsigned char* data, size_t len)
{
    uint32_t s1 = 1u, s2 = 0u;
    for (size_t i = 0; i < len; ++i)
    {
        s1 = (s1 + data[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

void AppendBE32(std::vector<unsigned char>& out, uint32_t v)
{
    out.push_back(static_cast<unsigned char>((v >> 24) & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((v >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(v & 0xFF));
}

void AppendPngChunk(std::vector<unsigned char>& out, const char tag[4], const unsigned char* payload, size_t len)
{
    AppendBE32(out, static_cast<uint32_t>(len));
    size_t tag_pos = out.size();
    out.push_back(static_cast<unsigned char>(tag[0]));
    out.push_back(static_cast<unsigned char>(tag[1]));
    out.push_back(static_cast<unsigned char>(tag[2]));
    out.push_back(static_cast<unsigned char>(tag[3]));
    if (len > 0 && payload != NULL)
        out.insert(out.end(), payload, payload + len);
    uint32_t crc = Crc32(&out[tag_pos], 4 + len);
    AppendBE32(out, crc);
}

bool WritePngEncoded(const std::string& path, int w, int h, int bit_depth, int color_type, const std::vector<unsigned char>& raw_scanlines)
{
    std::vector<unsigned char> zlib_stream;
    zlib_stream.reserve(raw_scanlines.size() + 64 + (raw_scanlines.size() / 65535 + 1) * 5);
    zlib_stream.push_back(0x78); // CMF: deflate, 32K window
    zlib_stream.push_back(0x01); // FLG: no dict, check bits

    size_t offset = 0;
    const size_t total = raw_scanlines.size();
    while (offset < total)
    {
        size_t chunk = std::min<size_t>(65535u, total - offset);
        bool is_last = (offset + chunk >= total);
        zlib_stream.push_back(is_last ? 0x01 : 0x00);
        uint16_t len16 = static_cast<uint16_t>(chunk);
        uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zlib_stream.push_back(static_cast<unsigned char>(len16 & 0xFF));
        zlib_stream.push_back(static_cast<unsigned char>((len16 >> 8) & 0xFF));
        zlib_stream.push_back(static_cast<unsigned char>(nlen16 & 0xFF));
        zlib_stream.push_back(static_cast<unsigned char>((nlen16 >> 8) & 0xFF));
        zlib_stream.insert(zlib_stream.end(), raw_scanlines.begin() + offset, raw_scanlines.begin() + offset + chunk);
        offset += chunk;
    }
    if (total == 0)
    {
        zlib_stream.push_back(0x01);
        zlib_stream.push_back(0x00); zlib_stream.push_back(0x00);
        zlib_stream.push_back(0xFF); zlib_stream.push_back(0xFF);
    }
    AppendBE32(zlib_stream, Adler32(raw_scanlines.data(), raw_scanlines.size()));

    std::vector<unsigned char> png;
    static const unsigned char kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    png.insert(png.end(), kSig, kSig + 8);

    unsigned char ihdr[13];
    ihdr[0]  = static_cast<unsigned char>((w >> 24) & 0xFF);
    ihdr[1]  = static_cast<unsigned char>((w >> 16) & 0xFF);
    ihdr[2]  = static_cast<unsigned char>((w >> 8) & 0xFF);
    ihdr[3]  = static_cast<unsigned char>(w & 0xFF);
    ihdr[4]  = static_cast<unsigned char>((h >> 24) & 0xFF);
    ihdr[5]  = static_cast<unsigned char>((h >> 16) & 0xFF);
    ihdr[6]  = static_cast<unsigned char>((h >> 8) & 0xFF);
    ihdr[7]  = static_cast<unsigned char>(h & 0xFF);
    ihdr[8]  = static_cast<unsigned char>(bit_depth);
    ihdr[9]  = static_cast<unsigned char>(color_type);
    ihdr[10] = 0; // compression
    ihdr[11] = 0; // filter
    ihdr[12] = 0; // interlace
    AppendPngChunk(png, "IHDR", ihdr, 13);
    AppendPngChunk(png, "IDAT", zlib_stream.data(), zlib_stream.size());
    AppendPngChunk(png, "IEND", NULL, 0);

    std::ofstream out(path.c_str(), std::ios::binary);
    if (!out.is_open())
        return false;
    out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return out.good();
}

bool WritePng16Gray(const std::string& path, int w, int h, const std::vector<uint16_t>& pixels)
{
    if (pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(h))
        return false;
    const size_t row_bytes = static_cast<size_t>(w) * 2u;
    std::vector<unsigned char> scanlines(static_cast<size_t>(h) * (1u + row_bytes));
    for (int y = 0; y < h; ++y)
    {
        size_t dst = static_cast<size_t>(y) * (1u + row_bytes);
        scanlines[dst] = 0; // filter None
        for (int x = 0; x < w; ++x)
        {
            uint16_t v = pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            scanlines[dst + 1u + static_cast<size_t>(x) * 2u]      = static_cast<unsigned char>((v >> 8) & 0xFF);
            scanlines[dst + 1u + static_cast<size_t>(x) * 2u + 1u] = static_cast<unsigned char>(v & 0xFF);
        }
    }
    return WritePngEncoded(path, w, h, 16, 0, scanlines);
}

bool WritePng8RGBA(const std::string& path, int w, int h, const std::vector<unsigned char>& rgba)
{
    if (rgba.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4u)
        return false;
    const size_t row_bytes = static_cast<size_t>(w) * 4u;
    std::vector<unsigned char> scanlines(static_cast<size_t>(h) * (1u + row_bytes));
    for (int y = 0; y < h; ++y)
    {
        size_t dst = static_cast<size_t>(y) * (1u + row_bytes);
        scanlines[dst] = 0; // filter None
        const unsigned char* src = &rgba[static_cast<size_t>(y) * row_bytes];
        std::copy(src, src + row_bytes, &scanlines[dst + 1u]);
    }
    return WritePngEncoded(path, w, h, 8, 6, scanlines);
}

bool CopyFileIfNotExists(const std::string& src_path, const std::string& dst_path)
{
    std::ifstream test(dst_path.c_str(), std::ios::binary);
    if (test.good())
        return true;
    std::ifstream in(src_path.c_str(), std::ios::binary);
    if (!in.is_open())
        return false;
    std::ofstream out(dst_path.c_str(), std::ios::binary);
    if (!out.is_open())
        return false;
    out << in.rdbuf();
    return out.good();
}

// ============================================================================
// Polyline Simplification (RDP), Chaikin Smoothing, & Metric EDT
// ============================================================================
float PointToSegmentDist(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b)
{
    float dx = b.x - a.x;
    float dz = b.y - a.y;
    float len2 = dx * dx + dz * dz;
    if (len2 < 1e-8f)
        return std::hypot(p.x - a.x, p.y - a.y);
    float t = std::max(0.0f, std::min(1.0f, ((p.x - a.x) * dx + (p.y - a.y) * dz) / len2));
    float px = a.x + t * dx;
    float pz = a.y + t * dz;
    return std::hypot(p.x - px, p.y - pz);
}

float PointToPolylineDist(const glm::vec2& p, const std::vector<glm::vec2>& pts)
{
    if (pts.empty())
        return 1e9f;
    if (pts.size() == 1)
        return std::hypot(p.x - pts[0].x, p.y - pts[0].y);
    float best = 1e9f;
    for (size_t i = 0; i + 1 < pts.size(); ++i)
        best = std::min(best, PointToSegmentDist(p, pts[i], pts[i + 1]));
    return best;
}

void RdpRecurse(const std::vector<glm::vec2>& pts, size_t i0, size_t i1, float eps, std::vector<unsigned char>& keep)
{
    if (i1 <= i0 + 1)
        return;
    float max_d = -1.0f;
    size_t idx = i0;
    for (size_t i = i0 + 1; i < i1; ++i)
    {
        float d = PointToSegmentDist(pts[i], pts[i0], pts[i1]);
        if (d > max_d)
        {
            max_d = d;
            idx = i;
        }
    }
    if (max_d > eps)
    {
        keep[idx] = 1;
        RdpRecurse(pts, i0, idx, eps, keep);
        RdpRecurse(pts, idx, i1, eps, keep);
    }
}

std::vector<glm::vec2> SmoothStrokePolyline(const std::vector<glm::vec2>& raw)
{
    if (raw.size() < 2)
        return raw;
    std::vector<unsigned char> keep(raw.size(), 0);
    keep[0] = 1;
    keep[raw.size() - 1] = 1;
    RdpRecurse(raw, 0, raw.size() - 1, 0.75f, keep);

    std::vector<glm::vec2> pts;
    for (size_t i = 0; i < raw.size(); ++i)
        if (keep[i])
            pts.push_back(raw[i]);

    for (int pass = 0; pass < 2 && pts.size() >= 3; ++pass)
    {
        std::vector<glm::vec2> next;
        next.reserve(pts.size() * 2);
        next.push_back(pts.front());
        for (size_t i = 0; i + 1 < pts.size(); ++i)
        {
            glm::vec2 q = pts[i] * 0.75f + pts[i + 1] * 0.25f;
            glm::vec2 r = pts[i] * 0.25f + pts[i + 1] * 0.75f;
            if (i > 0) next.push_back(q);
            if (i + 2 < pts.size()) next.push_back(r);
        }
        next.push_back(pts.back());
        pts.swap(next);
    }
    return pts;
}

void Edt1DParabolic(const float* f, int n, float scale_step, float* d_out, int* v_buf, float* z_buf)
{
    const float s2 = scale_step * scale_step;
    int k = 0;
    v_buf[0] = 0;
    z_buf[0] = -1e18f;
    z_buf[1] = 1e18f;
    for (int q = 1; q < n; ++q)
    {
        float s = 0.0f;
        while (true)
        {
            int r = v_buf[k];
            s = ((f[q] + static_cast<float>(q * q) * s2) - (f[r] + static_cast<float>(r * r) * s2)) /
                (2.0f * static_cast<float>(q - r) * s2);
            if (s <= z_buf[k])
                k--;
            else
                break;
        }
        k++;
        v_buf[k] = q;
        z_buf[k] = s;
        z_buf[k + 1] = 1e18f;
    }
    k = 0;
    for (int q = 0; q < n; ++q)
    {
        while (z_buf[k + 1] < static_cast<float>(q))
            k++;
        int r = v_buf[k];
        float diff = static_cast<float>(q - r) * scale_step;
        d_out[q] = diff * diff + f[r];
    }
}

void ComputeMetricEDT(const std::vector<unsigned char>& mask, int w, int h, float sx, float sy, std::vector<float>& out_dist)
{
    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> f_col(static_cast<size_t>(h));
    std::vector<float> g(N);
    std::vector<float> out_col(static_cast<size_t>(h));
    std::vector<float> f_row(static_cast<size_t>(w));
    std::vector<float> out_row(static_cast<size_t>(w));
    int max_dim = std::max(w, h);
    std::vector<int>   v_buf(static_cast<size_t>(max_dim));
    std::vector<float> z_buf(static_cast<size_t>(max_dim + 1));

    for (int x = 0; x < w; ++x)
    {
        for (int y = 0; y < h; ++y)
            f_col[y] = mask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] ? 0.0f : 1e12f;
        Edt1DParabolic(f_col.data(), h, sy, out_col.data(), v_buf.data(), z_buf.data());
        for (int y = 0; y < h; ++y)
            g[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = out_col[y];
    }

    out_dist.resize(N);
    for (int y = 0; y < h; ++y)
    {
        const float* row_ptr = &g[static_cast<size_t>(y) * static_cast<size_t>(w)];
        Edt1DParabolic(row_ptr, w, sx, out_row.data(), v_buf.data(), z_buf.data());
        for (int x = 0; x < w; ++x)
            out_dist[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = std::sqrt(std::max(0.0f, out_row[x]));
    }
}

const char* kOverlayVS = R"(
#version 330 core
layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec4 a_col;
uniform mat4 u_view;
uniform mat4 u_proj;
out vec4 v_col;
void main() {
    v_col = a_col;
    gl_Position = u_proj * u_view * vec4(a_pos, 1.0);
}
)";

const char* kOverlayFS = R"(
#version 330 core
in vec4 v_col;
out vec4 FragColor;
void main() {
    FragColor = v_col;
}
)";
} // namespace

TerrainEditor::TerrainEditor()
    : active(false)
    , data_loaded(false)
    , dirty(false)
    , backup_created(false)
    , hm_path("../../../data/vale_processed.png")
    , sp0_path("../../../data/terrain/splatmap_0.png")
    , sp1_path("../../../data/terrain/splatmap_1.png")
    , hm_w(0), hm_h(0), grid_spacing(1.0f), min_alt(33.0f), delta_h(104.043f)
    , sp_w(0), sp_h(0)
    , tool(TOOL_NEW_ROAD)
    , sculpt_mode(SCULPT_RAISE_LOWER)
    , paint_channel(3) // Grama
    , road_width(10.0f)
    , widen_amount(1.5f)
    , brush_radius(12.0f)
    , sculpt_strength(3.0f)
    , auto_level_road(true)
    , cursor_valid(false)
    , cursor_hit(0.0f, 0.0f, 0.0f, 1.0f)
    , cursor_x(0.0), cursor_y(0.0)
    , right_dragging(false)
    , shift_held(false)
    , camera_is_free(false)
    , cached_cam_pos(0.0f, 0.0f, 0.0f, 1.0f)
    , cached_cam_view(0.0f, 0.0f, -1.0f, 0.0f)
    , cached_cam_up(0.0f, 1.0f, 0.0f, 0.0f)
    , cached_cam_fov(kPi / 3.0f)
    , cached_cam_ratio(1.0f)
    , cached_cam_persp(true)
    , cached_cam_ortho_dist(12.0f)
    , flatten_target_y(45.0f)
    , sculpt_stroke_active(false)
    , stroke_hm_x0(0), stroke_hm_z0(0), stroke_hm_x1(0), stroke_hm_z1(0)
    , stroke_sp_x0(0), stroke_sp_y0(0), stroke_sp_x1(0), stroke_sp_y1(0)
    , status_timer(0.0)
    , overlay_prog(0), overlay_vao(0), overlay_vbo(0)
    , overlay_view_loc(-1), overlay_proj_loc(-1)
{
}

void TerrainEditor::SetStatus(const std::string& msg, double duration)
{
    status_msg = msg;
    status_timer = duration;
}

bool TerrainEditor::EnsureLoaded()
{
    if (data_loaded)
        return true;

    if (!GetTerrainDimensions(hm_w, hm_h, grid_spacing, min_alt, delta_h))
    {
        SetStatus("Terreno ainda nao carregado!", 3.0);
        return false;
    }

    stbi_set_flip_vertically_on_load(false);
    int w = 0, h = 0, c = 0;
    unsigned short* hm_raw = stbi_load_16(hm_path.c_str(), &w, &h, &c, 1);
    if (hm_raw == NULL)
    {
        hm_raw = stbi_load_16("../../../data/vale.png", &w, &h, &c, 1);
        if (hm_raw == NULL)
        {
            SetStatus("ERRO ao carregar vale_processed.png", 4.0);
            return false;
        }
    }
    if (w != hm_w || h != hm_h)
    {
        stbi_image_free(hm_raw);
        SetStatus("ERRO: dimensoes do heightmap divergentes!", 4.0);
        return false;
    }
    heights_orig.resize(static_cast<size_t>(hm_w) * static_cast<size_t>(hm_h));
    for (size_t i = 0; i < heights_orig.size(); ++i)
        heights_orig[i] = min_alt + (static_cast<float>(hm_raw[i]) / 65535.0f) * delta_h;
    stbi_image_free(hm_raw);

    int w0 = 0, h0 = 0, c0 = 0;
    unsigned char* s0 = stbi_load(sp0_path.c_str(), &w0, &h0, &c0, 4);
    int w1 = 0, h1 = 0, c1 = 0;
    unsigned char* s1 = stbi_load(sp1_path.c_str(), &w1, &h1, &c1, 4);
    if (s0 == NULL || s1 == NULL || w0 != w1 || h0 != h1)
    {
        if (s0) stbi_image_free(s0);
        if (s1) stbi_image_free(s1);
        SetStatus("ERRO ao carregar splatmap_0/1.png", 4.0);
        return false;
    }
    sp_w = w0;
    sp_h = h0;
    size_t sp_bytes = static_cast<size_t>(sp_w) * static_cast<size_t>(sp_h) * 4u;
    splat0.assign(s0, s0 + sp_bytes);
    splat1.assign(s1, s1 + sp_bytes);
    stbi_image_free(s0);
    stbi_image_free(s1);

    data_loaded = true;
    return true;
}

void TerrainEditor::EnsureOverlayGL()
{
    if (overlay_prog != 0)
        return;

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, NULL);
        glCompileShader(s);
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, kOverlayVS);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kOverlayFS);
    overlay_prog = glCreateProgram();
    glAttachShader(overlay_prog, vs);
    glAttachShader(overlay_prog, fs);
    glLinkProgram(overlay_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    overlay_view_loc = glGetUniformLocation(overlay_prog, "u_view");
    overlay_proj_loc = glGetUniformLocation(overlay_prog, "u_proj");

    glGenVertexArrays(1, &overlay_vao);
    glBindVertexArray(overlay_vao);
    glGenBuffers(1, &overlay_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, overlay_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void TerrainEditor::ToggleEditor()
{
    if (!active)
    {
        if (!EnsureLoaded())
            return;
        active = true;
        SetStatus("Editor de Terreno ATIVO (use F11 para camera livre)", 3.5);
    }
    else
    {
        CloseEditor();
    }
}

void TerrainEditor::CloseEditor()
{
    if (!active)
        return;
    right_dragging = false;
    sculpt_stroke_active = false;
    stroke_pts.clear();
    active = false;
}

bool TerrainEditor::UpdateCursorHit(const Camera& camera)
{
    if (!camera_is_free)
    {
        cursor_valid = false;
        return false;
    }
    int win_w = 1280, win_h = 720;
    GLFWwindow* win = glfwGetCurrentContext();
    if (win)
        glfwGetWindowSize(win, &win_w, &win_h);

    glm::vec4 ray_orig(0.0f), ray_dir(0.0f);
    Collisions::BuildCameraRay(
        cursor_x, cursor_y, win_w, win_h,
        cached_cam_pos, cached_cam_view, cached_cam_up,
        cached_cam_fov, cached_cam_ratio, cached_cam_persp, cached_cam_ortho_dist,
        ray_orig, ray_dir
    );
    cursor_valid = Collisions::RaycastTerrain(ray_orig, ray_dir, 2500.0f, cursor_hit);
    return cursor_valid;
}

void TerrainEditor::Update(GLFWwindow* window, double deltaT, const Camera& camera)
{
    if (status_timer > 0.0)
        status_timer = std::max(0.0, status_timer - deltaT);

    if (!active)
        return;

    camera_is_free        = (camera.mode == Camera::Free);
    camera.GetCameraBasis(g_Bus, cached_cam_pos, cached_cam_view, cached_cam_up);
    cached_cam_fov        = camera.fov;
    cached_cam_ratio      = camera.screen_ratio;
    cached_cam_persp      = camera.use_perspective;
    cached_cam_ortho_dist = camera.distance;

    if (window)
    {
        shift_held = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                      glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
    }

    UpdateCursorHit(camera);
    if (right_dragging && cursor_valid)
        ContinueStroke(deltaT);
}

TerrainUndoROI TerrainEditor::CaptureUndoROI(int hx0, int hz0, int hx1, int hz1, int sx0, int sy0, int sx1, int sy1) const
{
    TerrainUndoROI roi;
    if (hx0 <= hx1 && hz0 <= hz1)
    {
        hx0 = std::max(0, hx0); hz0 = std::max(0, hz0);
        hx1 = std::min(hm_w - 1, hx1); hz1 = std::min(hm_h - 1, hz1);
        roi.hm_x0 = hx0; roi.hm_z0 = hz0;
        roi.hm_w = hx1 - hx0 + 1;
        roi.hm_h = hz1 - hz0 + 1;
        roi.hm_prev.resize(static_cast<size_t>(roi.hm_w) * static_cast<size_t>(roi.hm_h));
        for (int z = 0; z < roi.hm_h; ++z)
        {
            const float* src = &heights_orig[static_cast<size_t>(hz0 + z) * static_cast<size_t>(hm_w) + static_cast<size_t>(hx0)];
            std::copy(src, src + roi.hm_w, &roi.hm_prev[static_cast<size_t>(z) * static_cast<size_t>(roi.hm_w)]);
        }
        roi.has_hm = true;
    }
    if (sx0 <= sx1 && sy0 <= sy1)
    {
        sx0 = std::max(0, sx0); sy0 = std::max(0, sy0);
        sx1 = std::min(sp_w - 1, sx1); sy1 = std::min(sp_h - 1, sy1);
        roi.sp_x0 = sx0; roi.sp_y0 = sy0;
        roi.sp_w = sx1 - sx0 + 1;
        roi.sp_h = sy1 - sy0 + 1;
        size_t row_bytes = static_cast<size_t>(roi.sp_w) * 4u;
        roi.sp0_prev.resize(static_cast<size_t>(roi.sp_h) * row_bytes);
        roi.sp1_prev.resize(static_cast<size_t>(roi.sp_h) * row_bytes);
        for (int y = 0; y < roi.sp_h; ++y)
        {
            size_t src_off = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0)) * 4u;
            size_t dst_off = static_cast<size_t>(y) * row_bytes;
            std::copy(&splat0[src_off], &splat0[src_off + row_bytes], &roi.sp0_prev[dst_off]);
            std::copy(&splat1[src_off], &splat1[src_off + row_bytes], &roi.sp1_prev[dst_off]);
        }
        roi.has_sp = true;
    }
    return roi;
}

void TerrainEditor::PushUndo(const TerrainUndoROI& roi)
{
    if (!roi.has_hm && !roi.has_sp)
        return;
    undo_stack.push_back(roi);
    if (static_cast<int>(undo_stack.size()) > kMaxUndoSteps)
        undo_stack.erase(undo_stack.begin());
}

void TerrainEditor::PopUndo()
{
    if (undo_stack.empty())
    {
        SetStatus("Nada para desfazer.", 2.0);
        return;
    }
    TerrainUndoROI roi = undo_stack.back();
    undo_stack.pop_back();

    if (roi.has_hm)
    {
        for (int z = 0; z < roi.hm_h; ++z)
        {
            float* dst = &heights_orig[static_cast<size_t>(roi.hm_z0 + z) * static_cast<size_t>(hm_w) + static_cast<size_t>(roi.hm_x0)];
            const float* src = &roi.hm_prev[static_cast<size_t>(z) * static_cast<size_t>(roi.hm_w)];
            std::copy(src, src + roi.hm_w, dst);
        }
    }
    if (roi.has_sp)
    {
        size_t row_bytes = static_cast<size_t>(roi.sp_w) * 4u;
        for (int y = 0; y < roi.sp_h; ++y)
        {
            size_t dst_off = (static_cast<size_t>(roi.sp_y0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(roi.sp_x0)) * 4u;
            size_t src_off = static_cast<size_t>(y) * row_bytes;
            std::copy(&roi.sp0_prev[src_off], &roi.sp0_prev[src_off + row_bytes], &splat0[dst_off]);
            std::copy(&roi.sp1_prev[src_off], &roi.sp1_prev[src_off + row_bytes], &splat1[dst_off]);
        }
        UpdateTerrainSplatmapRegionGPU(0, roi.sp_x0, roi.sp_y0, roi.sp_w, roi.sp_h, splat0.data(), sp_w, sp_h);
        UpdateTerrainSplatmapRegionGPU(1, roi.sp_x0, roi.sp_y0, roi.sp_w, roi.sp_h, splat1.data(), sp_w, sp_h);
    }

    RebuildAll();
    dirty = true;
    SetStatus("Desfeito! Meio-fio reconstruido.", 2.5);
}

void TerrainEditor::BeginStroke()
{
    if (!cursor_valid || !data_loaded)
        return;

    right_dragging = true;
    stroke_pts.clear();
    stroke_pts.push_back(glm::vec2(cursor_hit.x, cursor_hit.z));

    if (tool == TOOL_SCULPT)
    {
        flatten_target_y = cursor_hit.y;
        sculpt_stroke_active = true;
        int pad = static_cast<int>(std::ceil(brush_radius / grid_spacing)) + 3;
        int cx = static_cast<int>(std::round((cursor_hit.x + 0.5f * hm_w * grid_spacing) / grid_spacing));
        int cz = static_cast<int>(std::round((cursor_hit.z + 0.5f * hm_h * grid_spacing) / grid_spacing));
        stroke_hm_x0 = std::max(0, cx - pad);
        stroke_hm_x1 = std::min(hm_w - 1, cx + pad);
        stroke_hm_z0 = std::max(0, cz - pad);
        stroke_hm_z1 = std::min(hm_h - 1, cz + pad);
        pending_undo = CaptureUndoROI(0, 0, hm_w - 1, hm_h - 1, 0, 0, -1, -1); // captured full hm? no, capture ROI lazily? Let's capture full heightmap? 1930*1703*4 = 13MB; better: capture stroke bbox on EndStroke? If we modify during stroke, we need pre-stroke! Storing 13MB or capturing a generous 200m ROI around cursor is 160KB! Let's capture a 240m ROI around start.
        int r_undo = static_cast<int>(std::ceil(120.0f / grid_spacing));
        pending_undo = CaptureUndoROI(
            std::max(0, cx - r_undo), std::max(0, cz - r_undo),
            std::min(hm_w - 1, cx + r_undo), std::min(hm_h - 1, cz + r_undo),
            0, 0, -1, -1
        );
    }
    else if (tool == TOOL_PAINT)
    {
        sculpt_stroke_active = true;
        float world_w = static_cast<float>(hm_w) * grid_spacing;
        float world_h = static_cast<float>(hm_h) * grid_spacing;
        int sx = static_cast<int>(std::round((cursor_hit.x + 0.5f * world_w) / world_w * (sp_w - 1)));
        int sy = static_cast<int>(std::round((cursor_hit.z + 0.5f * world_h) / world_h * (sp_h - 1)));
        int r_undo = static_cast<int>(std::ceil(120.0f / world_w * sp_w));
        pending_undo = CaptureUndoROI(
            0, 0, -1, -1,
            std::max(0, sx - r_undo), std::max(0, sy - r_undo),
            std::min(sp_w - 1, sx + r_undo), std::min(sp_h - 1, sy + r_undo)
        );
        ApplyPaintBrush(cursor_hit.x, cursor_hit.z, 0.033f);
    }
}

void TerrainEditor::ContinueStroke(double dt)
{
    if (!cursor_valid)
        return;

    if (tool == TOOL_NEW_ROAD || tool == TOOL_WIDEN_ROAD || tool == TOOL_ERASE_ROAD)
    {
        glm::vec2 p(cursor_hit.x, cursor_hit.z);
        glm::vec2 last = stroke_pts.back();
        if (std::hypot(p.x - last.x, p.y - last.y) >= 1.5f)
            stroke_pts.push_back(p);
    }
    else if (tool == TOOL_SCULPT)
    {
        ApplySculptBrush(cursor_hit.x, cursor_hit.z, static_cast<float>(dt), shift_held);
    }
    else if (tool == TOOL_PAINT)
    {
        ApplyPaintBrush(cursor_hit.x, cursor_hit.z, static_cast<float>(dt));
    }
}

void TerrainEditor::EndStroke()
{
    if (!right_dragging)
        return;
    right_dragging = false;

    if (tool == TOOL_NEW_ROAD)
    {
        if (stroke_pts.size() >= 2)
            ApplyNewOrEraseRoadStroke(false);
    }
    else if (tool == TOOL_ERASE_ROAD)
    {
        if (stroke_pts.size() >= 2)
            ApplyNewOrEraseRoadStroke(true);
    }
    else if (tool == TOOL_WIDEN_ROAD)
    {
        if (stroke_pts.size() >= 1)
            ApplyWidenRoadStroke(shift_held);
    }
    else if (tool == TOOL_SCULPT && sculpt_stroke_active)
    {
        PushUndo(pending_undo);
        RebuildAll();
        dirty = true;
        SetStatus("Relevo atualizado!", 2.0);
    }
    else if (tool == TOOL_PAINT && sculpt_stroke_active)
    {
        PushUndo(pending_undo);
        dirty = true;
        if (paint_channel == 0 || paint_channel == 1 || paint_channel == 6)
        {
            RebuildAll();
            SetStatus("Pintura aplicada e meio-fio reconstruido!", 2.5);
        }
        else
        {
            SetStatus("Pintura aplicada!", 1.8);
        }
    }

    sculpt_stroke_active = false;
    stroke_pts.clear();
}

void TerrainEditor::ApplyNewOrEraseRoadStroke(bool erase_mode)
{
    std::vector<glm::vec2> smooth_pts = SmoothStrokePolyline(stroke_pts);
    if (smooth_pts.size() < 2)
        return;

    float min_x = smooth_pts[0].x, max_x = smooth_pts[0].x;
    float min_z = smooth_pts[0].y, max_z = smooth_pts[0].y;
    for (size_t i = 1; i < smooth_pts.size(); ++i)
    {
        min_x = std::min(min_x, smooth_pts[i].x);
        max_x = std::max(max_x, smooth_pts[i].x);
        min_z = std::min(min_z, smooth_pts[i].y);
        max_z = std::max(max_z, smooth_pts[i].y);
    }

    const float half_w = road_width * 0.5f;
    const float margin = half_w + 14.0f;
    min_x -= margin; max_x += margin;
    min_z -= margin; max_z += margin;

    const float world_w = static_cast<float>(hm_w) * grid_spacing;
    const float world_h = static_cast<float>(hm_h) * grid_spacing;
    const float half_ww = 0.5f * world_w;
    const float half_wh = 0.5f * world_h;

    int sx0 = std::max(0, static_cast<int>(std::floor((min_x + half_ww) / world_w * (sp_w - 1))));
    int sx1 = std::min(sp_w - 1, static_cast<int>(std::ceil((max_x + half_ww) / world_w * (sp_w - 1))));
    int sy0 = std::max(0, static_cast<int>(std::floor((min_z + half_wh) / world_h * (sp_h - 1))));
    int sy1 = std::min(sp_h - 1, static_cast<int>(std::ceil((max_z + half_wh) / world_h * (sp_h - 1))));

    int hx0 = std::max(0, static_cast<int>(std::floor((min_x + half_ww) / grid_spacing)));
    int hx1 = std::min(hm_w - 1, static_cast<int>(std::ceil((max_x + half_ww) / grid_spacing)));
    int hz0 = std::max(0, static_cast<int>(std::floor((min_z + half_wh) / grid_spacing)));
    int hz1 = std::min(hm_h - 1, static_cast<int>(std::ceil((max_z + half_wh) / grid_spacing)));

    PushUndo(CaptureUndoROI(hx0, hz0, hx1, hz1, sx0, sy0, sx1, sy1));

    const int roi_w = sx1 - sx0 + 1;
    const int roi_h = sy1 - sy0 + 1;
    const float sp_sx = world_w / static_cast<float>(sp_w - 1);
    const float sp_sy = world_h / static_cast<float>(sp_h - 1);

    // Compute exact metric SDF of existing asphalt in the ROI for smooth intersections
    std::vector<unsigned char> asph_in(static_cast<size_t>(roi_w) * static_cast<size_t>(roi_h));
    std::vector<unsigned char> asph_out(static_cast<size_t>(roi_w) * static_cast<size_t>(roi_h));
    for (int y = 0; y < roi_h; ++y)
    {
        for (int x = 0; x < roi_w; ++x)
        {
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;
            bool inside = (splat0[sp_idx] >= 115);
            size_t r_idx = static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x);
            asph_in[r_idx]  = inside ? 1 : 0;
            asph_out[r_idx] = inside ? 0 : 1;
        }
    }
    std::vector<float> edt_out, edt_in;
    ComputeMetricEDT(asph_in, roi_w, roi_h, sp_sx, sp_sy, edt_out);
    ComputeMetricEDT(asph_out, roi_w, roi_h, sp_sx, sp_sy, edt_in);

    for (int y = 0; y < roi_h; ++y)
    {
        float wz = static_cast<float>(sy0 + y) * sp_sy - half_wh;
        for (int x = 0; x < roi_w; ++x)
        {
            float wx = static_cast<float>(sx0 + x) * sp_sx - half_ww;
            size_t r_idx = static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x);
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;

            float sdf_old = edt_out[r_idx] - edt_in[r_idx];
            if (splat0[sp_idx] > 0 && splat0[sp_idx] < 255)
                sdf_old = (kAsphaltIso - static_cast<float>(splat0[sp_idx]) / 255.0f) * kSdfRampWidth;

            float d_poly = PointToPolylineDist(glm::vec2(wx, wz), smooth_pts);
            float sdf_strip = d_poly - half_w;

            float sdf_merged = erase_mode
                ? std::max(sdf_old, -sdf_strip)
                : SminPoly(sdf_old, sdf_strip, 3.0f);

            float new_r_f = std::max(0.0f, std::min(1.0f, kAsphaltIso - sdf_merged / kSdfRampWidth));
            unsigned char old_r = splat0[sp_idx];
            unsigned char new_r = static_cast<unsigned char>(std::round(new_r_f * 255.0f));

            if (!erase_mode && sdf_strip <= kSdfRampWidth)
            {
                if (new_r >= 115)
                {
                    splat0[sp_idx + 0] = new_r;
                    splat0[sp_idx + 1] = 0;
                    splat0[sp_idx + 2] = 0;
                    splat0[sp_idx + 3] = static_cast<unsigned char>(255 - new_r);
                    splat1[sp_idx + 0] = 0;
                    splat1[sp_idx + 1] = 0;
                    splat1[sp_idx + 2] = 0;
                    splat1[sp_idx + 3] = 0;
                }
                else if (new_r > old_r)
                {
                    splat0[sp_idx + 0] = new_r;
                    float scale_rest = (255.0f - static_cast<float>(new_r)) / std::max(1.0f, 255.0f - static_cast<float>(old_r));
                    splat0[sp_idx + 1] = static_cast<unsigned char>(std::round(splat0[sp_idx + 1] * scale_rest));
                    splat0[sp_idx + 2] = static_cast<unsigned char>(std::round(splat0[sp_idx + 2] * scale_rest));
                    splat0[sp_idx + 3] = static_cast<unsigned char>(std::round(splat0[sp_idx + 3] * scale_rest));
                    for (int c = 0; c < 4; ++c)
                        splat1[sp_idx + c] = static_cast<unsigned char>(std::round(splat1[sp_idx + c] * scale_rest));
                }
            }
            else if (erase_mode && sdf_strip <= kSdfRampWidth)
            {
                if (new_r < old_r)
                {
                    int freed = static_cast<int>(old_r) - static_cast<int>(new_r);
                    splat0[sp_idx + 0] = new_r;
                    splat0[sp_idx + 3] = static_cast<unsigned char>(std::min(255, static_cast<int>(splat0[sp_idx + 3]) + freed));
                }
            }
        }
    }

    // Optional transverse road leveling on new road
    if (!erase_mode && auto_level_road)
    {
        // Sample centerline heights along smooth_pts and smooth longitudinally
        std::vector<float> road_y(smooth_pts.size());
        for (size_t i = 0; i < smooth_pts.size(); ++i)
        {
            int gx = std::max(0, std::min(hm_w - 1, static_cast<int>(std::round((smooth_pts[i].x + half_ww) / grid_spacing))));
            int gz = std::max(0, std::min(hm_h - 1, static_cast<int>(std::round((smooth_pts[i].y + half_wh) / grid_spacing))));
            road_y[i] = heights_orig[static_cast<size_t>(gz) * static_cast<size_t>(hm_w) + static_cast<size_t>(gx)];
        }
        std::vector<float> tmp_y = road_y;
        for (int p = 0; p < 5 && road_y.size() >= 3; ++p)
        {
            for (size_t i = 1; i + 1 < road_y.size(); ++i)
                tmp_y[i] = 0.25f * road_y[i - 1] + 0.50f * road_y[i] + 0.25f * road_y[i + 1];
            road_y.swap(tmp_y);
        }

        for (int z = hz0; z <= hz1; ++z)
        {
            float wz = static_cast<float>(z) * grid_spacing - half_wh;
            int sy = std::max(0, std::min(sp_h - 1, static_cast<int>(std::round(static_cast<float>(z) / static_cast<float>(hm_h - 1) * static_cast<float>(sp_h - 1)))));
            for (int x = hx0; x <= hx1; ++x)
            {
                int sx = std::max(0, std::min(sp_w - 1, static_cast<int>(std::round(static_cast<float>(x) / static_cast<float>(hm_w - 1) * static_cast<float>(sp_w - 1)))));
                size_t sp_idx = (static_cast<size_t>(sy) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx)) * 4u;
                if (splat1[sp_idx + 2] >= 80) // never touch water
                    continue;

                float wx = static_cast<float>(x) * grid_spacing - half_ww;
                float best_d = 1e9f;
                float target_h = heights_orig[static_cast<size_t>(z) * static_cast<size_t>(hm_w) + static_cast<size_t>(x)];
                for (size_t i = 0; i + 1 < smooth_pts.size(); ++i)
                {
                    float dx = smooth_pts[i + 1].x - smooth_pts[i].x;
                    float dz = smooth_pts[i + 1].y - smooth_pts[i].y;
                    float len2 = dx * dx + dz * dz;
                    float t = (len2 > 1e-8f) ? std::max(0.0f, std::min(1.0f, ((wx - smooth_pts[i].x) * dx + (wz - smooth_pts[i].y) * dz) / len2)) : 0.0f;
                    float px = smooth_pts[i].x + t * dx;
                    float pz = smooth_pts[i].y + t * dz;
                    float d = std::hypot(wx - px, wz - pz);
                    if (d < best_d)
                    {
                        best_d = d;
                        target_h = road_y[i] * (1.0f - t) + road_y[i + 1] * t;
                    }
                }
                if (best_d <= half_w + 6.0f)
                {
                    float w_lvl = 1.0f - Smoothstep(half_w + 1.0f, half_w + 6.0f, best_d);
                    size_t h_idx = static_cast<size_t>(z) * static_cast<size_t>(hm_w) + static_cast<size_t>(x);
                    heights_orig[h_idx] = heights_orig[h_idx] * (1.0f - w_lvl) + target_h * w_lvl;
                }
            }
        }
    }

    UpdateTerrainSplatmapRegionGPU(0, sx0, sy0, roi_w, roi_h, splat0.data(), sp_w, sp_h);
    UpdateTerrainSplatmapRegionGPU(1, sx0, sy0, roi_w, roi_h, splat1.data(), sp_w, sp_h);
    RebuildAll();
    dirty = true;
    SetStatus(erase_mode ? "Rua apagada e meio-fio reconstruido!" : "Rua criada e meio-fio reconstruido!", 2.5);
}

void TerrainEditor::ApplyWidenRoadStroke(bool narrow_mode)
{
    std::vector<glm::vec2> smooth_pts = SmoothStrokePolyline(stroke_pts);
    if (smooth_pts.empty())
        return;

    float min_x = smooth_pts[0].x, max_x = smooth_pts[0].x;
    float min_z = smooth_pts[0].y, max_z = smooth_pts[0].y;
    for (size_t i = 1; i < smooth_pts.size(); ++i)
    {
        min_x = std::min(min_x, smooth_pts[i].x);
        max_x = std::max(max_x, smooth_pts[i].x);
        min_z = std::min(min_z, smooth_pts[i].y);
        max_z = std::max(max_z, smooth_pts[i].y);
    }

    const float influence_r = std::max(brush_radius, widen_amount + 8.0f);
    const float margin = influence_r + 12.0f;
    min_x -= margin; max_x += margin;
    min_z -= margin; max_z += margin;

    const float world_w = static_cast<float>(hm_w) * grid_spacing;
    const float world_h = static_cast<float>(hm_h) * grid_spacing;
    const float half_ww = 0.5f * world_w;
    const float half_wh = 0.5f * world_h;

    int sx0 = std::max(0, static_cast<int>(std::floor((min_x + half_ww) / world_w * (sp_w - 1))));
    int sx1 = std::min(sp_w - 1, static_cast<int>(std::ceil((max_x + half_ww) / world_w * (sp_w - 1))));
    int sy0 = std::max(0, static_cast<int>(std::floor((min_z + half_wh) / world_h * (sp_h - 1))));
    int sy1 = std::min(sp_h - 1, static_cast<int>(std::ceil((max_z + half_wh) / world_h * (sp_h - 1))));

    PushUndo(CaptureUndoROI(0, 0, -1, -1, sx0, sy0, sx1, sy1));

    const int roi_w = sx1 - sx0 + 1;
    const int roi_h = sy1 - sy0 + 1;
    const float sp_sx = world_w / static_cast<float>(sp_w - 1);
    const float sp_sy = world_h / static_cast<float>(sp_h - 1);

    std::vector<unsigned char> asph_in(static_cast<size_t>(roi_w) * static_cast<size_t>(roi_h));
    std::vector<unsigned char> asph_out(static_cast<size_t>(roi_w) * static_cast<size_t>(roi_h));
    for (int y = 0; y < roi_h; ++y)
    {
        for (int x = 0; x < roi_w; ++x)
        {
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;
            bool inside = (splat0[sp_idx] >= 115);
            size_t r_idx = static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x);
            asph_in[r_idx]  = inside ? 1 : 0;
            asph_out[r_idx] = inside ? 0 : 1;
        }
    }
    std::vector<float> edt_out, edt_in;
    ComputeMetricEDT(asph_in, roi_w, roi_h, sp_sx, sp_sy, edt_out);
    ComputeMetricEDT(asph_out, roi_w, roi_h, sp_sx, sp_sy, edt_in);

    const float signed_delta = narrow_mode ? -widen_amount : widen_amount;

    for (int y = 0; y < roi_h; ++y)
    {
        float wz = static_cast<float>(sy0 + y) * sp_sy - half_wh;
        for (int x = 0; x < roi_w; ++x)
        {
            float wx = static_cast<float>(sx0 + x) * sp_sx - half_ww;
            float d_stroke = PointToPolylineDist(glm::vec2(wx, wz), smooth_pts);
            if (d_stroke >= influence_r + 6.0f)
                continue;

            float w_stroke = 1.0f - Smoothstep(influence_r - 2.0f, influence_r + 6.0f, d_stroke);
            if (w_stroke <= 1e-4f)
                continue;

            size_t r_idx = static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x);
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;

            float sdf_old = edt_out[r_idx] - edt_in[r_idx];
            if (splat0[sp_idx] > 0 && splat0[sp_idx] < 255)
                sdf_old = (kAsphaltIso - static_cast<float>(splat0[sp_idx]) / 255.0f) * kSdfRampWidth;

            float sdf_new = sdf_old - signed_delta * w_stroke;
            float new_r_f = std::max(0.0f, std::min(1.0f, kAsphaltIso - sdf_new / kSdfRampWidth));
            unsigned char old_r = splat0[sp_idx];
            unsigned char new_r = static_cast<unsigned char>(std::round(new_r_f * 255.0f));

            if (new_r > old_r)
            {
                if (new_r >= 115)
                {
                    splat0[sp_idx + 0] = new_r;
                    splat0[sp_idx + 1] = 0;
                    splat0[sp_idx + 2] = 0;
                    splat0[sp_idx + 3] = static_cast<unsigned char>(255 - new_r);
                    for (int c = 0; c < 4; ++c) splat1[sp_idx + c] = 0;
                }
                else
                {
                    splat0[sp_idx + 0] = new_r;
                    float scale_rest = (255.0f - static_cast<float>(new_r)) / std::max(1.0f, 255.0f - static_cast<float>(old_r));
                    for (int c = 1; c < 4; ++c) splat0[sp_idx + c] = static_cast<unsigned char>(std::round(splat0[sp_idx + c] * scale_rest));
                    for (int c = 0; c < 4; ++c) splat1[sp_idx + c] = static_cast<unsigned char>(std::round(splat1[sp_idx + c] * scale_rest));
                }
            }
            else if (new_r < old_r)
            {
                int freed = static_cast<int>(old_r) - static_cast<int>(new_r);
                splat0[sp_idx + 0] = new_r;
                splat0[sp_idx + 3] = static_cast<unsigned char>(std::min(255, static_cast<int>(splat0[sp_idx + 3]) + freed));
            }
        }
    }

    UpdateTerrainSplatmapRegionGPU(0, sx0, sy0, roi_w, roi_h, splat0.data(), sp_w, sp_h);
    UpdateTerrainSplatmapRegionGPU(1, sx0, sy0, roi_w, roi_h, splat1.data(), sp_w, sp_h);
    RebuildAll();
    dirty = true;
    SetStatus(narrow_mode ? "Rua estreitada e meio-fio reconstruido!" : "Rua alargada e meio-fio reconstruido!", 2.5);
}

void TerrainEditor::ApplySculptBrush(float cx, float cz, float dt, bool invert)
{
    if (dt <= 0.0f)
        return;
    const float half_ww = 0.5f * static_cast<float>(hm_w) * grid_spacing;
    const float half_wh = 0.5f * static_cast<float>(hm_h) * grid_spacing;

    int x0 = std::max(0, static_cast<int>(std::floor((cx - brush_radius + half_ww) / grid_spacing)));
    int x1 = std::min(hm_w - 1, static_cast<int>(std::ceil((cx + brush_radius + half_ww) / grid_spacing)));
    int z0 = std::max(0, static_cast<int>(std::floor((cz - brush_radius + half_wh) / grid_spacing)));
    int z1 = std::min(hm_h - 1, static_cast<int>(std::ceil((cz + brush_radius + half_wh) / grid_spacing)));
    if (x0 > x1 || z0 > z1)
        return;

    std::vector<float> smooth_copy;
    if (sculpt_mode == SCULPT_SMOOTH)
        smooth_copy = heights_orig;

    for (int z = z0; z <= z1; ++z)
    {
        float wz = static_cast<float>(z) * grid_spacing - half_wh;
        for (int x = x0; x <= x1; ++x)
        {
            float wx = static_cast<float>(x) * grid_spacing - half_ww;
            float d = std::hypot(wx - cx, wz - cz);
            if (d >= brush_radius)
                continue;
            float w = 1.0f - Smoothstep(0.0f, brush_radius, d);
            size_t idx = static_cast<size_t>(z) * static_cast<size_t>(hm_w) + static_cast<size_t>(x);

            if (sculpt_mode == SCULPT_RAISE_LOWER)
            {
                float dir = invert ? -1.0f : 1.0f;
                heights_orig[idx] = std::max(min_alt, std::min(min_alt + delta_h, heights_orig[idx] + dir * sculpt_strength * w * dt));
            }
            else if (sculpt_mode == SCULPT_FLATTEN)
            {
                float alpha = std::min(1.0f, w * sculpt_strength * dt * 1.5f);
                heights_orig[idx] = heights_orig[idx] * (1.0f - alpha) + flatten_target_y * alpha;
            }
            else if (sculpt_mode == SCULPT_SMOOTH)
            {
                double sum = 0.0;
                int cnt = 0;
                for (int dz = -1; dz <= 1; ++dz)
                {
                    int nz = std::max(0, std::min(hm_h - 1, z + dz));
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        int nx = std::max(0, std::min(hm_w - 1, x + dx));
                        sum += smooth_copy[static_cast<size_t>(nz) * static_cast<size_t>(hm_w) + static_cast<size_t>(nx)];
                        cnt++;
                    }
                }
                float avg = static_cast<float>(sum / static_cast<double>(cnt));
                float alpha = std::min(1.0f, w * dt * 6.0f);
                heights_orig[idx] = heights_orig[idx] * (1.0f - alpha) + avg * alpha;
            }
        }
    }

    UpdateTerrainHeightPatchGPU(x0, z0, x1, z1, heights_orig);
}

void TerrainEditor::ApplyPaintBrush(float cx, float cz, float dt)
{
    const float world_w = static_cast<float>(hm_w) * grid_spacing;
    const float world_h = static_cast<float>(hm_h) * grid_spacing;
    const float half_ww = 0.5f * world_w;
    const float half_wh = 0.5f * world_h;
    const float sp_sx = world_w / static_cast<float>(sp_w - 1);
    const float sp_sy = world_h / static_cast<float>(sp_h - 1);

    int sx0 = std::max(0, static_cast<int>(std::floor((cx - brush_radius + half_ww) / sp_sx)));
    int sx1 = std::min(sp_w - 1, static_cast<int>(std::ceil((cx + brush_radius + half_ww) / sp_sx)));
    int sy0 = std::max(0, static_cast<int>(std::floor((cz - brush_radius + half_wh) / sp_sy)));
    int sy1 = std::min(sp_h - 1, static_cast<int>(std::ceil((cz + brush_radius + half_wh) / sp_sy)));
    if (sx0 > sx1 || sy0 > sy1)
        return;

    float rate = std::min(1.0f, std::max(0.15f, dt * 8.0f));
    for (int y = sy0; y <= sy1; ++y)
    {
        float wz = static_cast<float>(y) * sp_sy - half_wh;
        for (int x = sx0; x <= sx1; ++x)
        {
            float wx = static_cast<float>(x) * sp_sx - half_ww;
            float d = std::hypot(wx - cx, wz - cz);
            if (d >= brush_radius)
                continue;
            float w = (1.0f - Smoothstep(0.3f * brush_radius, brush_radius, d)) * rate;
            size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(sp_w) + static_cast<size_t>(x)) * 4u;

            float vals[8];
            for (int c = 0; c < 4; ++c) vals[c]     = static_cast<float>(splat0[idx + c]);
            for (int c = 0; c < 4; ++c) vals[c + 4] = static_cast<float>(splat1[idx + c]);

            for (int c = 0; c < 8; ++c)
                vals[c] = (c == paint_channel) ? (vals[c] * (1.0f - w) + 255.0f * w) : (vals[c] * (1.0f - w));

            float sum = 0.0f;
            for (int c = 0; c < 8; ++c) sum += vals[c];
            if (sum > 1e-4f)
            {
                float inv = 255.0f / sum;
                for (int c = 0; c < 4; ++c) splat0[idx + c] = static_cast<unsigned char>(std::max(0.0f, std::min(255.0f, std::round(vals[c] * inv))));
                for (int c = 0; c < 4; ++c) splat1[idx + c] = static_cast<unsigned char>(std::max(0.0f, std::min(255.0f, std::round(vals[c + 4] * inv))));
            }
        }
    }

    UpdateTerrainSplatmapRegionGPU(0, sx0, sy0, sx1 - sx0 + 1, sy1 - sy0 + 1, splat0.data(), sp_w, sp_h);
    UpdateTerrainSplatmapRegionGPU(1, sx0, sy0, sx1 - sx0 + 1, sy1 - sy0 + 1, splat1.data(), sp_w, sp_h);
}

void TerrainEditor::RebuildAll()
{
    if (!data_loaded)
        return;
    RebuildTerrainFromMemory(heights_orig, hm_w, hm_h, splat0.data(), sp_w, sp_h, splat1.data());
    g_Props.RefreshTerrainHeights();
}

bool TerrainEditor::SaveAll()
{
    if (!data_loaded)
        return false;

    if (!backup_created)
    {
        CopyFileIfNotExists(hm_path, "../../../data/vale_processed.pre_editor.png");
        CopyFileIfNotExists(sp0_path, "../../../data/terrain/splatmap_0.pre_editor.png");
        CopyFileIfNotExists(sp1_path, "../../../data/terrain/splatmap_1.pre_editor.png");
        backup_created = true;
    }

    std::vector<uint16_t> hm_u16(heights_orig.size());
    for (size_t i = 0; i < heights_orig.size(); ++i)
    {
        float t = (heights_orig[i] - min_alt) / delta_h;
        hm_u16[i] = static_cast<uint16_t>(std::max(0.0f, std::min(65535.0f, std::round(t * 65535.0f))));
    }

    bool ok_hm  = WritePng16Gray(hm_path, hm_w, hm_h, hm_u16);
    bool ok_sp0 = WritePng8RGBA(sp0_path, sp_w, sp_h, splat0);
    bool ok_sp1 = WritePng8RGBA(sp1_path, sp_w, sp_h, splat1);
    if (ok_hm && ok_sp0 && ok_sp1)
    {
        dirty = false;
        SetStatus("Salvo: vale_processed.png + splatmap_0/1.png!", 3.5);
        return true;
    }
    SetStatus("ERRO ao salvar arquivos do terreno!", 4.0);
    return false;
}

void TerrainEditor::DrawOverlay(const glm::mat4& view, const glm::mat4& projection)
{
    if (!active || !camera_is_free)
        return;
    EnsureOverlayGL();

    std::vector<float> verts;
    auto push_v = [&](float x, float y, float z, float r, float g, float b, float a) {
        verts.push_back(x); verts.push_back(y); verts.push_back(z);
        verts.push_back(r); verts.push_back(g); verts.push_back(b); verts.push_back(a);
    };
    auto push_seg = [&](float x0, float z0, float x1, float z1, float r, float g, float b, float a) {
        float y0 = GetTerrainHeight(x0, z0) + 0.18f;
        float y1 = GetTerrainHeight(x1, z1) + 0.18f;
        push_v(x0, y0, z0, r, g, b, a);
        push_v(x1, y1, z1, r, g, b, a);
    };

    if (cursor_valid)
    {
        float rad = (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD) ? (road_width * 0.5f) : brush_radius;
        float cr = 0.2f, cg = 0.95f, cb = 0.35f;
        if (tool == TOOL_ERASE_ROAD) { cr = 0.95f; cg = 0.25f; cb = 0.25f; }
        else if (tool == TOOL_WIDEN_ROAD) { cr = 0.25f; cg = 0.75f; cb = 1.0f; }
        else if (tool == TOOL_SCULPT) { cr = 1.0f; cg = 0.8f; cb = 0.2f; }
        else if (tool == TOOL_PAINT) { cr = 0.9f; cg = 0.45f; cb = 1.0f; }

        const int segs = 36;
        for (int i = 0; i < segs; ++i)
        {
            float a0 = (2.0f * kPi * i) / segs;
            float a1 = (2.0f * kPi * (i + 1)) / segs;
            push_seg(
                cursor_hit.x + rad * std::cos(a0), cursor_hit.z + rad * std::sin(a0),
                cursor_hit.x + rad * std::cos(a1), cursor_hit.z + rad * std::sin(a1),
                cr, cg, cb, 0.95f
            );
        }
    }

    if (right_dragging && stroke_pts.size() >= 2 &&
        (tool == TOOL_NEW_ROAD || tool == TOOL_WIDEN_ROAD || tool == TOOL_ERASE_ROAD))
    {
        float half_w = (tool == TOOL_WIDEN_ROAD) ? brush_radius : (road_width * 0.5f);
        float sr = (tool == TOOL_ERASE_ROAD) ? 1.0f : (tool == TOOL_WIDEN_ROAD ? 0.3f : 0.2f);
        float sg = (tool == TOOL_ERASE_ROAD) ? 0.3f : (tool == TOOL_WIDEN_ROAD ? 0.85f : 1.0f);
        float sb = (tool == TOOL_ERASE_ROAD) ? 0.2f : (tool == TOOL_WIDEN_ROAD ? 1.0f : 0.4f);

        for (size_t i = 0; i + 1 < stroke_pts.size(); ++i)
        {
            glm::vec2 d = stroke_pts[i + 1] - stroke_pts[i];
            float len = std::hypot(d.x, d.y);
            if (len < 1e-4f) continue;
            glm::vec2 n(-d.y / len, d.x / len);
            // Centerline
            push_seg(stroke_pts[i].x, stroke_pts[i].y, stroke_pts[i + 1].x, stroke_pts[i + 1].y, 1.0f, 1.0f, 0.2f, 0.9f);
            // Left and right edges
            push_seg(stroke_pts[i].x + n.x * half_w, stroke_pts[i].y + n.y * half_w,
                     stroke_pts[i + 1].x + n.x * half_w, stroke_pts[i + 1].y + n.y * half_w, sr, sg, sb, 1.0f);
            push_seg(stroke_pts[i].x - n.x * half_w, stroke_pts[i].y - n.y * half_w,
                     stroke_pts[i + 1].x - n.x * half_w, stroke_pts[i + 1].y - n.y * half_w, sr, sg, sb, 1.0f);
        }
    }

    if (verts.empty())
        return;

    glUseProgram(overlay_prog);
    glUniformMatrix4fv(overlay_view_loc, 1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(overlay_proj_loc, 1, GL_FALSE, glm::value_ptr(projection));

    glBindVertexArray(overlay_vao);
    glBindBuffer(GL_ARRAY_BUFFER, overlay_vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_DYNAMIC_DRAW);
    glLineWidth(2.5f);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(verts.size() / 7));
    glLineWidth(1.0f);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(g_GpuProgramID);
}

void TerrainEditor::OnMouseButton(GLFWwindow*, int button, int action, int, double xpos, double ypos, const Camera& camera)
{
    if (!active)
        return;
    cursor_x = xpos;
    cursor_y = ypos;

    if (button == GLFW_MOUSE_BUTTON_RIGHT)
    {
        if (action == GLFW_PRESS)
        {
            if (!camera_is_free)
            {
                SetStatus("Ative a camera livre (F11) para editar com o mouse!", 2.5);
                return;
            }
            UpdateCursorHit(camera);
            BeginStroke();
        }
        else if (action == GLFW_RELEASE)
        {
            EndStroke();
        }
    }
}

void TerrainEditor::OnCursorPos(double xpos, double ypos)
{
    cursor_x = xpos;
    cursor_y = ypos;
}

void TerrainEditor::OnScroll(double yoffset)
{
    if (!active)
        return;
    float step = (yoffset > 0.0) ? 0.5f : -0.5f;
    if (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD)
        road_width = std::max(5.0f, std::min(26.0f, road_width + step));
    else if (tool == TOOL_WIDEN_ROAD)
        widen_amount = std::max(0.5f, std::min(8.0f, widen_amount + step * 0.5f));
    else
        brush_radius = std::max(3.0f, std::min(60.0f, brush_radius + step * 2.0f));
}

void TerrainEditor::OnKey(GLFWwindow*, int key, int action, int mod)
{
    if (!active)
        return;
    if (action != GLFW_PRESS && action != GLFW_REPEAT)
        return;

    if ((key == GLFW_KEY_S && (mod & GLFW_MOD_CONTROL)) || key == GLFW_KEY_F2)
    {
        SaveAll();
        return;
    }

    if (action != GLFW_PRESS)
    {
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) OnScroll(-1.0);
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD)      OnScroll(1.0);
        return;
    }

    if (key >= GLFW_KEY_1 && key <= GLFW_KEY_5)
    {
        tool = static_cast<TerrainTool>(key - GLFW_KEY_1);
        return;
    }
    if (key == GLFW_KEY_LEFT_BRACKET)
    {
        tool = static_cast<TerrainTool>((static_cast<int>(tool) + 4) % 5);
        return;
    }
    if (key == GLFW_KEY_RIGHT_BRACKET)
    {
        tool = static_cast<TerrainTool>((static_cast<int>(tool) + 1) % 5);
        return;
    }
    if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) { OnScroll(-1.0); return; }
    if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD)      { OnScroll(1.0); return; }

    if (key == GLFW_KEY_T)
    {
        if (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD)
        {
            if      (road_width < 9.0f)  road_width = 10.0f;
            else if (road_width < 11.0f) road_width = 12.0f;
            else if (road_width < 14.0f) road_width = 15.0f;
            else                         road_width = 8.0f;
        }
        else if (tool == TOOL_SCULPT)
        {
            sculpt_mode = static_cast<SculptSubMode>((static_cast<int>(sculpt_mode) + 1) % 3);
        }
        else if (tool == TOOL_PAINT)
        {
            paint_channel = (paint_channel + 1) % 8;
        }
        return;
    }

    if (key == GLFW_KEY_N)
    {
        auto_level_road = !auto_level_road;
        SetStatus(auto_level_road ? "Auto-nivelamento da pista: ON" : "Auto-nivelamento da pista: OFF", 2.0);
        return;
    }
    if (key == GLFW_KEY_Q)
    {
        sculpt_strength = std::max(0.5f, sculpt_strength - 0.5f);
        return;
    }
    if (key == GLFW_KEY_E)
    {
        sculpt_strength = std::min(15.0f, sculpt_strength + 0.5f);
        return;
    }
    if (key == GLFW_KEY_Z)
    {
        PopUndo();
        return;
    }
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)
    {
        RebuildAll();
        SetStatus("Terreno e meio-fio reconstruidos!", 2.5);
        return;
    }
}

void TerrainEditor::DrawHUD(GLFWwindow* window) const
{
    if (!active || !window)
        return;

    const float lh = TextRendering_LineHeight(window);
    const char* tool_names[] = {
        "[1] NOVA RUA (Arraste)",
        "[2] ALARGAR/ESTREITAR RUA",
        "[3] ESCULPIR RELEVO",
        "[4] PINTAR MATERIAIS",
        "[5] APAGAR RUA (Arraste)"
    };
    const char* sculpt_names[] = { "SUBIR/DESCER", "APLANAR", "SUAVIZAR" };
    const char* mat_names[] = {
        "0:Asfalto Prin", "1:Asfalto Sec", "2:Calcada", "3:Grama",
        "4:Mata", "5:Terra", "6:Agua", "7:Predio"
    };

    char line1[256];
    if (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD)
    {
        std::snprintf(line1, sizeof(line1),
            "EDITOR TERRENO [F5]%s | %s | Largura: %.1fm | Auto-Nivelar(N): %s",
            dirty ? "*" : "", tool_names[tool], road_width, auto_level_road ? "ON" : "OFF");
    }
    else if (tool == TOOL_WIDEN_ROAD)
    {
        std::snprintf(line1, sizeof(line1),
            "EDITOR TERRENO [F5]%s | %s | Delta: %.1fm | Raio: %.0fm",
            dirty ? "*" : "", tool_names[tool], widen_amount, brush_radius);
    }
    else if (tool == TOOL_SCULPT)
    {
        std::snprintf(line1, sizeof(line1),
            "EDITOR TERRENO [F5]%s | %s (%s) | Raio: %.0fm | Forca(Q/E): %.1fm/s",
            dirty ? "*" : "", tool_names[tool], sculpt_names[sculpt_mode], brush_radius, sculpt_strength);
    }
    else
    {
        std::snprintf(line1, sizeof(line1),
            "EDITOR TERRENO [F5]%s | %s (%s) | Raio: %.0fm",
            dirty ? "*" : "", tool_names[tool], mat_names[paint_channel], brush_radius);
    }

    float y = 1.0f - 2.6f * lh;
    TextRendering_PrintString(window, line1, -0.98f, y, 0.9f);
    y -= 1.2f * lh;
    TextRendering_PrintString(window,
        "1-5/[/]: Ferramenta | BotaoDir+Arraste: Aplicar (+Shift inverte) | Scroll/-/+: Tam | T: Modo/Preset | Z: Desfazer | Ctrl+S: Salvar | F11: Cam Livre",
        -0.98f, y, 0.78f);

    if (status_timer > 0.0 && !status_msg.empty())
    {
        y -= 1.4f * lh;
        TextRendering_PrintString(window, status_msg, -0.98f, y, 0.95f);
    }
}
