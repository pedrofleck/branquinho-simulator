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
#include "lighting.h"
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
const float kMinSidewalkW  = 0.6f;
const float kMaxSidewalkW  = 4.0f;
const int   kMaxUndoSteps  = 15;

enum UIActionID
{
    UI_SET_TOOL = 1,
    UI_ROAD_W_STEP,
    UI_ROAD_W_PRESET,
    UI_TOGGLE_AUTO_LEVEL,
    UI_WIDEN_STEP,
    UI_WIDEN_MODE,
    UI_SW_W_STEP,
    UI_SW_W_PRESET,
    UI_SW_STYLE,
    UI_SW_MODE,
    UI_SW_APPLY_ALL,
    UI_SW_REMOVE_ALL,
    UI_SCULPT_MODE,
    UI_SCULPT_STR_STEP,
    UI_RADIUS_STEP,
    UI_PAINT_MAT,
    UI_ACTION_UNDO,
    UI_ACTION_REBUILD,
    UI_ACTION_SAVE,
    UI_ACTION_CLOSE
};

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
    zlib_stream.push_back(0x78);
    zlib_stream.push_back(0x01);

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
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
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
        scanlines[dst] = 0;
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
        scanlines[dst] = 0;
        const unsigned char* src = rgba.data() + static_cast<size_t>(y) * row_bytes;
        std::copy(src, src + row_bytes, scanlines.data() + dst + 1u);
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
        const float* row_ptr = g.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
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
    , saved_time_mode(0)
    , saved_time_hours(12.0)
    , saved_sun_angle(kPi * 0.5f)
    , auto_entered_free_cam(false)
    , hm_path("../../../data/vale_processed.png")
    , sp0_path("../../../data/terrain/splatmap_0.png")
    , sp1_path("../../../data/terrain/splatmap_1.png")
    , sw_cfg_path("../../../data/terrain/sidewalk_config.txt")
    , hm_w(0), hm_h(0), grid_spacing(1.0f), min_alt(33.0f), delta_h(104.043f)
    , sp_w(0), sp_h(0)
    , tool(TOOL_NEW_ROAD)
    , sculpt_mode(SCULPT_RAISE)
    , paint_channel(3)
    , road_width(10.0f)
    , widen_amount(1.5f)
    , widen_narrow_mode(false)
    , sidewalk_width(1.0f)
    , sidewalk_style(0)
    , sidewalk_remove_mode(false)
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
    , status_timer(0.0)
    , panel_x0(12.0f), panel_y0(46.0f), panel_x1(356.0f), panel_y1(330.0f)
    , overlay_prog(0), overlay_vao(0), overlay_vbo(0)
    , overlay_view_loc(-1), overlay_proj_loc(-1)
{
}

void TerrainEditor::SetStatus(const std::string& msg, double duration)
{
    status_msg = msg;
    status_timer = duration;
}

bool TerrainEditor::IsMouseOverUI(double xpos, double ypos) const
{
    if (!active)
        return false;
    return (xpos >= panel_x0 && xpos <= panel_x1 && ypos >= panel_y0 && ypos <= panel_y1);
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

    sidewalk_style = GetSidewalkStyle();
    std::ifstream cfg(sw_cfg_path.c_str());
    if (cfg.is_open())
    {
        std::string tok;
        while (cfg >> tok)
        {
            if (tok == "width")
            {
                float w_val = 1.0f;
                if (cfg >> w_val)
                    sidewalk_width = std::max(kMinSidewalkW, std::min(kMaxSidewalkW, w_val));
            }
            else if (tok == "style")
            {
                int st = 0;
                if (cfg >> st)
                {
                    sidewalk_style = (st == 1) ? 1 : 0;
                    SetSidewalkStyle(sidewalk_style);
                }
            }
            else
            {
                std::string dummy;
                std::getline(cfg, dummy);
            }
        }
    }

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

        // Salva hora do dia e trava ao meio-dia (12:00) durante a edição
        saved_time_mode  = static_cast<int>(g_Lighting.time_mode);
        saved_time_hours = g_Lighting.time_of_day_hours;
        saved_sun_angle  = g_Lighting.sun_angle;
        g_Lighting.time_mode         = Lighting::TIME_MODE_FREE;
        g_Lighting.time_of_day_hours = 12.0;
        g_Lighting.sun_angle         = kPi * 0.5f;

        // Ativa câmera livre se ainda não estiver, liberando o mouse imediatamente
        if (g_Camera.mode != Camera::Free)
        {
            g_Camera.ToggleFreeCamera(g_Bus.GetCenterGlobal());
            auto_entered_free_cam = true;
        }
        else
        {
            auto_entered_free_cam = false;
        }

        SetStatus("Editor de Terreno ATIVO (Meio-dia travado, mouse livre)", 3.5);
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

    // Restaura hora do dia e modo de câmera anteriores
    g_Lighting.time_mode         = static_cast<Lighting::TimeMode>(saved_time_mode);
    g_Lighting.time_of_day_hours = saved_time_hours;
    g_Lighting.sun_angle         = saved_sun_angle;

    if (auto_entered_free_cam && g_Camera.mode == Camera::Free)
    {
        g_Camera.ToggleFreeCamera(g_Bus.GetCenterGlobal());
    }
    auto_entered_free_cam = false;
}

bool TerrainEditor::UpdateCursorHit(const Camera& camera)
{
    if (!camera_is_free || IsMouseOverUI(cursor_x, cursor_y))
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

TerrainUndoROI TerrainEditor::CaptureUndoROI(
    int hx0, int hz0, int hx1, int hz1,
    int sx0, int sy0, int sx1, int sy1,
    bool affects_geom
) const
{
    TerrainUndoROI roi;
    roi.affects_geometry = affects_geom;

    if (hx0 <= hx1 && hz0 <= hz1 && hm_w > 0 && hm_h > 0)
    {
        hx0 = std::max(0, hx0); hz0 = std::max(0, hz0);
        hx1 = std::min(hm_w - 1, hx1); hz1 = std::min(hm_h - 1, hz1);
        if (hx0 <= hx1 && hz0 <= hz1)
        {
            roi.hm_x0 = hx0; roi.hm_z0 = hz0;
            roi.hm_w = hx1 - hx0 + 1;
            roi.hm_h = hz1 - hz0 + 1;
            roi.hm_prev.resize(static_cast<size_t>(roi.hm_w) * static_cast<size_t>(roi.hm_h));
            for (int z = 0; z < roi.hm_h; ++z)
            {
                const float* src = heights_orig.data() + static_cast<size_t>(hz0 + z) * static_cast<size_t>(hm_w) + static_cast<size_t>(hx0);
                float*       dst = roi.hm_prev.data() + static_cast<size_t>(z) * static_cast<size_t>(roi.hm_w);
                std::copy(src, src + roi.hm_w, dst);
            }
            roi.has_hm = true;
        }
    }

    if (sx0 <= sx1 && sy0 <= sy1 && sp_w > 0 && sp_h > 0)
    {
        sx0 = std::max(0, sx0); sy0 = std::max(0, sy0);
        sx1 = std::min(sp_w - 1, sx1); sy1 = std::min(sp_h - 1, sy1);
        if (sx0 <= sx1 && sy0 <= sy1)
        {
            roi.sp_x0 = sx0; roi.sp_y0 = sy0;
            roi.sp_w = sx1 - sx0 + 1;
            roi.sp_h = sy1 - sy0 + 1;
            const size_t row_bytes = static_cast<size_t>(roi.sp_w) * 4u;
            roi.sp0_prev.resize(static_cast<size_t>(roi.sp_h) * row_bytes);
            roi.sp1_prev.resize(static_cast<size_t>(roi.sp_h) * row_bytes);
            for (int y = 0; y < roi.sp_h; ++y)
            {
                size_t src_off = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0)) * 4u;
                size_t dst_off = static_cast<size_t>(y) * row_bytes;
                std::copy(splat0.data() + src_off, splat0.data() + src_off + row_bytes, roi.sp0_prev.data() + dst_off);
                std::copy(splat1.data() + src_off, splat1.data() + src_off + row_bytes, roi.sp1_prev.data() + dst_off);
            }
            roi.has_sp = true;
        }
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
            float*       dst = heights_orig.data() + static_cast<size_t>(roi.hm_z0 + z) * static_cast<size_t>(hm_w) + static_cast<size_t>(roi.hm_x0);
            const float* src = roi.hm_prev.data() + static_cast<size_t>(z) * static_cast<size_t>(roi.hm_w);
            std::copy(src, src + roi.hm_w, dst);
        }
    }
    if (roi.has_sp)
    {
        const size_t row_bytes = static_cast<size_t>(roi.sp_w) * 4u;
        for (int y = 0; y < roi.sp_h; ++y)
        {
            size_t dst_off = (static_cast<size_t>(roi.sp_y0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(roi.sp_x0)) * 4u;
            size_t src_off = static_cast<size_t>(y) * row_bytes;
            std::copy(roi.sp0_prev.data() + src_off, roi.sp0_prev.data() + src_off + row_bytes, splat0.data() + dst_off);
            std::copy(roi.sp1_prev.data() + src_off, roi.sp1_prev.data() + src_off + row_bytes, splat1.data() + dst_off);
        }
        UpdateTerrainSplatmapRegionGPU(0, roi.sp_x0, roi.sp_y0, roi.sp_w, roi.sp_h, splat0.data(), sp_w, sp_h);
        UpdateTerrainSplatmapRegionGPU(1, roi.sp_x0, roi.sp_y0, roi.sp_w, roi.sp_h, splat1.data(), sp_w, sp_h);
    }

    if (roi.has_hm || roi.affects_geometry)
    {
        RebuildAll();
        SetStatus("Desfeito! Meio-fio reconstruido.", 2.5);
    }
    else
    {
        SetStatus("Desfeito!", 2.0);
    }
    dirty = true;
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
        int cx = static_cast<int>(std::round((cursor_hit.x + 0.5f * hm_w * grid_spacing) / grid_spacing));
        int cz = static_cast<int>(std::round((cursor_hit.z + 0.5f * hm_h * grid_spacing) / grid_spacing));
        int r_undo = static_cast<int>(std::ceil(120.0f / grid_spacing));
        pending_undo = CaptureUndoROI(
            std::max(0, cx - r_undo), std::max(0, cz - r_undo),
            std::min(hm_w - 1, cx + r_undo), std::min(hm_h - 1, cz + r_undo),
            0, 0, -1, -1, true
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
        bool geom = (paint_channel == 0 || paint_channel == 1 || paint_channel == 6);
        pending_undo = CaptureUndoROI(
            0, 0, -1, -1,
            std::max(0, sx - r_undo), std::max(0, sy - r_undo),
            std::min(sp_w - 1, sx + r_undo), std::min(sp_h - 1, sy + r_undo),
            geom
        );
        ApplyPaintBrush(cursor_hit.x, cursor_hit.z, 0.033f);
    }
}

void TerrainEditor::ContinueStroke(double dt)
{
    if (!cursor_valid)
        return;

    if (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD || tool == TOOL_WIDEN_ROAD || tool == TOOL_SIDEWALK)
    {
        glm::vec2 p(cursor_hit.x, cursor_hit.z);
        glm::vec2 last = stroke_pts.back();
        if (std::hypot(p.x - last.x, p.y - last.y) >= 1.5f)
            stroke_pts.push_back(p);
    }
    else if (tool == TOOL_SCULPT)
    {
        bool invert = shift_held || (sculpt_mode == SCULPT_LOWER);
        ApplySculptBrush(cursor_hit.x, cursor_hit.z, static_cast<float>(dt), invert);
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
        if (!stroke_pts.empty())
            ApplyWidenRoadStroke(shift_held || widen_narrow_mode);
    }
    else if (tool == TOOL_SIDEWALK)
    {
        if (!stroke_pts.empty())
            ApplySidewalkStroke(shift_held || sidewalk_remove_mode);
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
        if (pending_undo.affects_geometry)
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

    PushUndo(CaptureUndoROI(hx0, hz0, hx1, hz1, sx0, sy0, sx1, sy1, true));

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

    if (!erase_mode && auto_level_road)
    {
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
                if (splat1[sp_idx + 2] >= 80)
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
    SetStatus(erase_mode ? "Rua removida e meio-fio reconstruido!" : "Rua criada e meio-fio reconstruido!", 2.5);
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

    PushUndo(CaptureUndoROI(0, 0, -1, -1, sx0, sy0, sx1, sy1, true));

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

void TerrainEditor::ApplySidewalkAllRoads(bool remove_mode)
{
    if (!data_loaded)
        return;

    PushUndo(CaptureUndoROI(0, 0, -1, -1, 0, 0, sp_w - 1, sp_h - 1, false));

    if (remove_mode)
    {
        const size_t N = static_cast<size_t>(sp_w) * static_cast<size_t>(sp_h);
        for (size_t i = 0; i < N; ++i)
        {
            size_t idx = i * 4u;
            if (splat0[idx + 2] > 0)
            {
                splat0[idx + 3] = static_cast<unsigned char>(std::min(255, static_cast<int>(splat0[idx + 3]) + static_cast<int>(splat0[idx + 2])));
                splat0[idx + 2] = 0;
            }
        }
        UpdateTerrainSplatmapRegionGPU(0, 0, 0, sp_w, sp_h, splat0.data(), sp_w, sp_h);
        dirty = true;
        SetStatus("Todas as calcadas removidas!", 2.5);
        return;
    }

    const float world_w = static_cast<float>(hm_w) * grid_spacing;
    const float world_h = static_cast<float>(hm_h) * grid_spacing;
    const float sp_sx = world_w / static_cast<float>(sp_w - 1);
    const float sp_sy = world_h / static_cast<float>(sp_h - 1);

    const size_t N = static_cast<size_t>(sp_w) * static_cast<size_t>(sp_h);
    std::vector<unsigned char> asph_in(N);
    for (size_t i = 0; i < N; ++i)
        asph_in[i] = (splat0[i * 4u] >= 115) ? 1 : 0;

    std::vector<float> dist_out;
    ComputeMetricEDT(asph_in, sp_w, sp_h, sp_sx, sp_sy, dist_out);

    for (size_t i = 0; i < N; ++i)
    {
        size_t idx = i * 4u;
        // Primeiro limpa calcada antiga para largura nova ser exata
        if (splat0[idx + 2] > 0)
        {
            splat0[idx + 3] = static_cast<unsigned char>(std::min(255, static_cast<int>(splat0[idx + 3]) + static_cast<int>(splat0[idx + 2])));
            splat0[idx + 2] = 0;
        }
        if (asph_in[i])
            continue;
        if (splat1[idx + 2] >= 80 || splat0[idx + 1] >= 80 || splat1[idx + 3] >= 80)
            continue;

        float d = dist_out[i];
        if (d > 0.0f && d <= sidewalk_width + 0.15f)
        {
            float w_sw = 1.0f - Smoothstep(std::max(0.0f, sidewalk_width - 0.15f), sidewalk_width + 0.15f, d);
            int max_avail = 255 - static_cast<int>(splat0[idx + 0]);
            int target_b  = static_cast<int>(std::round(w_sw * static_cast<float>(max_avail)));
            if (target_b > static_cast<int>(splat0[idx + 2]))
            {
                float rest_old = static_cast<float>(max_avail - static_cast<int>(splat0[idx + 2]));
                float rest_new = static_cast<float>(max_avail - target_b);
                float scale_rest = (rest_old > 1.0f) ? (rest_new / rest_old) : 0.0f;
                splat0[idx + 1] = static_cast<unsigned char>(std::round(splat0[idx + 1] * scale_rest));
                splat0[idx + 2] = static_cast<unsigned char>(target_b);
                splat0[idx + 3] = static_cast<unsigned char>(std::round(splat0[idx + 3] * scale_rest));
                for (int c = 0; c < 4; ++c)
                    splat1[idx + c] = static_cast<unsigned char>(std::round(splat1[idx + c] * scale_rest));
            }
        }
    }

    UpdateTerrainSplatmapRegionGPU(0, 0, 0, sp_w, sp_h, splat0.data(), sp_w, sp_h);
    UpdateTerrainSplatmapRegionGPU(1, 0, 0, sp_w, sp_h, splat1.data(), sp_w, sp_h);
    dirty = true;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "Calcada %.1fm (%s) gerada ao redor de todo o asfalto!", sidewalk_width, sidewalk_style == 1 ? "Basalto" : "Concreto");
    SetStatus(buf, 3.0);
}

void TerrainEditor::ApplySidewalkStroke(bool remove_mode)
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

    const float influence_r = std::max(brush_radius, sidewalk_width + 6.0f);
    const float margin = influence_r + sidewalk_width + 6.0f;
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

    PushUndo(CaptureUndoROI(0, 0, -1, -1, sx0, sy0, sx1, sy1, false));

    const int roi_w = sx1 - sx0 + 1;
    const int roi_h = sy1 - sy0 + 1;
    const float sp_sx = world_w / static_cast<float>(sp_w - 1);
    const float sp_sy = world_h / static_cast<float>(sp_h - 1);

    std::vector<unsigned char> asph_in(static_cast<size_t>(roi_w) * static_cast<size_t>(roi_h));
    for (int y = 0; y < roi_h; ++y)
    {
        for (int x = 0; x < roi_w; ++x)
        {
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;
            asph_in[static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x)] = (splat0[sp_idx] >= 115) ? 1 : 0;
        }
    }
    std::vector<float> dist_out;
    ComputeMetricEDT(asph_in, roi_w, roi_h, sp_sx, sp_sy, dist_out);

    for (int y = 0; y < roi_h; ++y)
    {
        float wz = static_cast<float>(sy0 + y) * sp_sy - half_wh;
        for (int x = 0; x < roi_w; ++x)
        {
            float wx = static_cast<float>(sx0 + x) * sp_sx - half_ww;
            float d_stroke = PointToPolylineDist(glm::vec2(wx, wz), smooth_pts);
            if (d_stroke >= influence_r + 3.0f)
                continue;
            float w_stroke = 1.0f - Smoothstep(influence_r - 2.0f, influence_r + 3.0f, d_stroke);
            if (w_stroke <= 1e-4f)
                continue;

            size_t r_idx  = static_cast<size_t>(y) * static_cast<size_t>(roi_w) + static_cast<size_t>(x);
            size_t sp_idx = (static_cast<size_t>(sy0 + y) * static_cast<size_t>(sp_w) + static_cast<size_t>(sx0 + x)) * 4u;

            if (remove_mode)
            {
                int rem = static_cast<int>(std::round(static_cast<float>(splat0[sp_idx + 2]) * w_stroke));
                if (rem > 0)
                {
                    splat0[sp_idx + 2] = static_cast<unsigned char>(splat0[sp_idx + 2] - rem);
                    splat0[sp_idx + 3] = static_cast<unsigned char>(std::min(255, static_cast<int>(splat0[sp_idx + 3]) + rem));
                }
                continue;
            }

            if (asph_in[r_idx])
                continue;
            if (splat1[sp_idx + 2] >= 80 || splat0[sp_idx + 1] >= 80 || splat1[sp_idx + 3] >= 80)
                continue;

            float d = dist_out[r_idx];
            if (d > 0.0f && d <= sidewalk_width + 0.15f)
            {
                float w_sw = (1.0f - Smoothstep(std::max(0.0f, sidewalk_width - 0.15f), sidewalk_width + 0.15f, d)) * w_stroke;
                int max_avail = 255 - static_cast<int>(splat0[sp_idx + 0]);
                int target_b  = static_cast<int>(std::round(w_sw * static_cast<float>(max_avail)));
                if (target_b > static_cast<int>(splat0[sp_idx + 2]))
                {
                    float rest_old = static_cast<float>(max_avail - static_cast<int>(splat0[sp_idx + 2]));
                    float rest_new = static_cast<float>(max_avail - target_b);
                    float scale_rest = (rest_old > 1.0f) ? (rest_new / rest_old) : 0.0f;
                    splat0[sp_idx + 1] = static_cast<unsigned char>(std::round(splat0[sp_idx + 1] * scale_rest));
                    splat0[sp_idx + 2] = static_cast<unsigned char>(target_b);
                    splat0[sp_idx + 3] = static_cast<unsigned char>(std::round(splat0[sp_idx + 3] * scale_rest));
                    for (int c = 0; c < 4; ++c)
                        splat1[sp_idx + c] = static_cast<unsigned char>(std::round(splat1[sp_idx + c] * scale_rest));
                }
            }
        }
    }

    UpdateTerrainSplatmapRegionGPU(0, sx0, sy0, roi_w, roi_h, splat0.data(), sp_w, sp_h);
    UpdateTerrainSplatmapRegionGPU(1, sx0, sy0, roi_w, roi_h, splat1.data(), sp_w, sp_h);
    dirty = true;
    SetStatus(remove_mode ? "Calcada removida no trecho!" : "Calcada aplicada no trecho!", 2.2);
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

            if (sculpt_mode == SCULPT_RAISE || sculpt_mode == SCULPT_LOWER)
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

            if (splat0[idx + 0] >= 115 && paint_channel != 0)
                pending_undo.affects_geometry = true;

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

    std::ofstream cfg(sw_cfg_path.c_str());
    if (cfg.is_open())
    {
        cfg << "style " << sidewalk_style << "\n";
        cfg << "width " << sidewalk_width << "\n";
    }

    if (ok_hm && ok_sp0 && ok_sp1)
    {
        dirty = false;
        SetStatus("Salvo: vale_processed.png + splatmaps + calcada!", 3.5);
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
        if (tool == TOOL_ERASE_ROAD)       { cr = 0.95f; cg = 0.25f; cb = 0.25f; }
        else if (tool == TOOL_WIDEN_ROAD)  { cr = 0.25f; cg = 0.75f; cb = 1.0f; }
        else if (tool == TOOL_SIDEWALK)    { cr = 0.0f;  cg = 0.85f; cb = 0.95f; }
        else if (tool == TOOL_SCULPT)      { cr = 1.0f;  cg = 0.8f;  cb = 0.2f; }
        else if (tool == TOOL_PAINT)       { cr = 0.9f;  cg = 0.45f; cb = 1.0f; }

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
        (tool == TOOL_NEW_ROAD || tool == TOOL_WIDEN_ROAD || tool == TOOL_ERASE_ROAD || tool == TOOL_SIDEWALK))
    {
        float half_w = (tool == TOOL_WIDEN_ROAD || tool == TOOL_SIDEWALK) ? brush_radius : (road_width * 0.5f);
        float sr = (tool == TOOL_ERASE_ROAD) ? 1.0f : (tool == TOOL_SIDEWALK ? 0.0f : (tool == TOOL_WIDEN_ROAD ? 0.3f : 0.2f));
        float sg = (tool == TOOL_ERASE_ROAD) ? 0.3f : (tool == TOOL_SIDEWALK ? 0.9f : (tool == TOOL_WIDEN_ROAD ? 0.85f : 1.0f));
        float sb = (tool == TOOL_ERASE_ROAD) ? 0.2f : 1.0f;

        for (size_t i = 0; i + 1 < stroke_pts.size(); ++i)
        {
            glm::vec2 d = stroke_pts[i + 1] - stroke_pts[i];
            float len = std::hypot(d.x, d.y);
            if (len < 1e-4f) continue;
            glm::vec2 n(-d.y / len, d.x / len);
            push_seg(stroke_pts[i].x, stroke_pts[i].y, stroke_pts[i + 1].x, stroke_pts[i + 1].y, 1.0f, 1.0f, 0.2f, 0.9f);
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

void TerrainEditor::RebuildMenuLayout(int win_w, int win_h)
{
    (void)win_w; (void)win_h;
    ui_buttons.clear();
    panel_x0 = 12.0f;
    panel_y0 = 44.0f;
    panel_x1 = 368.0f;

    float x = panel_x0 + 8.0f;
    float y = panel_y0 + 28.0f;
    float w_full = panel_x1 - panel_x0 - 16.0f;

    auto add_btn = [&](float bx0, float by0, float bx1, float by1, int act, int param, const std::string& lbl, bool sel) {
        ui_buttons.push_back({ bx0, by0, bx1, by1, act, param, lbl, sel });
    };

    // Row 1 & 2: 6 Tools (3 per row)
    const char* tnames[6] = { "1:Nova Rua", "2:Rem.Rua", "3:Alargar", "4:Calcada", "5:Relevo", "6:Pintar" };
    float bw3 = (w_full - 8.0f) / 3.0f;
    for (int i = 0; i < 6; ++i)
    {
        int col = i % 3;
        int row = i / 3;
        float bx0 = x + col * (bw3 + 4.0f);
        float by0 = y + row * 26.0f;
        add_btn(bx0, by0, bx0 + bw3, by0 + 22.0f, UI_SET_TOOL, i, tnames[i], static_cast<int>(tool) == i);
    }
    y += 58.0f;

    // Context-sensitive options for active tool
    if (tool == TOOL_NEW_ROAD || tool == TOOL_ERASE_ROAD)
    {
        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "Largura: %.1f m", road_width);
        add_btn(x, y, x + 30.0f, y + 22.0f, UI_ROAD_W_STEP, -1, "-", false);
        add_btn(x + 34.0f, y, x + 150.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + 154.0f, y, x + 184.0f, y + 22.0f, UI_ROAD_W_STEP, +1, "+", false);
        add_btn(x + 190.0f, y, x + w_full, y + 22.0f, UI_TOGGLE_AUTO_LEVEL, 0, auto_level_road ? "Nivelar:ON" : "Nivelar:OFF", auto_level_road);
        y += 26.0f;

        const float presets[4] = { 8.0f, 10.0f, 12.0f, 15.0f };
        const char* pnames[4] = { "8m", "10m", "12m", "15m" };
        float bw4 = (w_full - 12.0f) / 4.0f;
        for (int i = 0; i < 4; ++i)
            add_btn(x + i * (bw4 + 4.0f), y, x + i * (bw4 + 4.0f) + bw4, y + 22.0f, UI_ROAD_W_PRESET, static_cast<int>(presets[i] * 10), pnames[i], std::fabs(road_width - presets[i]) < 0.1f);
        y += 28.0f;
    }
    else if (tool == TOOL_WIDEN_ROAD)
    {
        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "Delta: %.1f m", widen_amount);
        add_btn(x, y, x + 30.0f, y + 22.0f, UI_WIDEN_STEP, -1, "-", false);
        add_btn(x + 34.0f, y, x + 150.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + 154.0f, y, x + 184.0f, y + 22.0f, UI_WIDEN_STEP, +1, "+", false);
        add_btn(x + 190.0f, y, x + w_full, y + 22.0f, UI_WIDEN_MODE, 0, widen_narrow_mode ? "Estreitar" : "Alargar", widen_narrow_mode);
        y += 26.0f;

        std::snprintf(lbl, sizeof(lbl), "Raio Pincel: %.0f m", brush_radius);
        add_btn(x, y, x + 30.0f, y + 22.0f, UI_RADIUS_STEP, -1, "-", false);
        add_btn(x + 34.0f, y, x + w_full - 34.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + w_full - 30.0f, y, x + w_full, y + 22.0f, UI_RADIUS_STEP, +1, "+", false);
        y += 28.0f;
    }
    else if (tool == TOOL_SIDEWALK)
    {
        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "Largura: %.1fm (0.6-4)", sidewalk_width);
        add_btn(x, y, x + 28.0f, y + 22.0f, UI_SW_W_STEP, -1, "-", false);
        add_btn(x + 32.0f, y, x + w_full - 32.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + w_full - 28.0f, y, x + w_full, y + 22.0f, UI_SW_W_STEP, +1, "+", false);
        y += 26.0f;

        const float presets[4] = { 1.0f, 1.5f, 2.0f, 3.0f };
        const char* pnames[4] = { "1.0m", "1.5m", "2.0m", "3.0m" };
        float bw4 = (w_full - 12.0f) / 4.0f;
        for (int i = 0; i < 4; ++i)
            add_btn(x + i * (bw4 + 4.0f), y, x + i * (bw4 + 4.0f) + bw4, y + 22.0f, UI_SW_W_PRESET, static_cast<int>(presets[i] * 10), pnames[i], std::fabs(sidewalk_width - presets[i]) < 0.05f);
        y += 26.0f;

        float bw2 = (w_full - 4.0f) / 2.0f;
        add_btn(x, y, x + bw2, y + 22.0f, UI_SW_STYLE, 0, "Concreto", sidewalk_style == 0);
        add_btn(x + bw2 + 4.0f, y, x + w_full, y + 22.0f, UI_SW_STYLE, 1, "Basalto", sidewalk_style == 1);
        y += 26.0f;

        add_btn(x, y, x + bw2, y + 22.0f, UI_SW_APPLY_ALL, 0, "Gerar Todo Asfalto", false);
        add_btn(x + bw2 + 4.0f, y, x + w_full, y + 22.0f, UI_SW_REMOVE_ALL, 0, "Remover Calcadas", false);
        y += 26.0f;

        std::snprintf(lbl, sizeof(lbl), "Raio: %.0fm", brush_radius);
        add_btn(x, y, x + 28.0f, y + 22.0f, UI_RADIUS_STEP, -1, "-", false);
        add_btn(x + 32.0f, y, x + 146.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + 150.0f, y, x + 178.0f, y + 22.0f, UI_RADIUS_STEP, +1, "+", false);
        add_btn(x + 184.0f, y, x + w_full, y + 22.0f, UI_SW_MODE, 0, sidewalk_remove_mode ? "Arraste:Rem" : "Arraste:Add", sidewalk_remove_mode);
        y += 28.0f;
    }
    else if (tool == TOOL_SCULPT)
    {
        const char* snames[4] = { "Subir", "Descer", "Aplanar", "Suaviz." };
        float bw4 = (w_full - 12.0f) / 4.0f;
        for (int i = 0; i < 4; ++i)
            add_btn(x + i * (bw4 + 4.0f), y, x + i * (bw4 + 4.0f) + bw4, y + 22.0f, UI_SCULPT_MODE, i, snames[i], static_cast<int>(sculpt_mode) == i);
        y += 26.0f;

        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "Raio: %.0fm", brush_radius);
        add_btn(x, y, x + 26.0f, y + 22.0f, UI_RADIUS_STEP, -1, "-", false);
        add_btn(x + 28.0f, y, x + 132.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + 134.0f, y, x + 160.0f, y + 22.0f, UI_RADIUS_STEP, +1, "+", false);

        std::snprintf(lbl, sizeof(lbl), "Forca: %.1f", sculpt_strength);
        add_btn(x + 168.0f, y, x + 194.0f, y + 22.0f, UI_SCULPT_STR_STEP, -1, "-", false);
        add_btn(x + 196.0f, y, x + w_full - 28.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + w_full - 26.0f, y, x + w_full, y + 22.0f, UI_SCULPT_STR_STEP, +1, "+", false);
        y += 28.0f;
    }
    else // TOOL_PAINT
    {
        const char* mnames[8] = { "Asf.Prin", "Asf.Sec", "Calcada", "Grama", "Mata", "Terra", "Agua", "Predio" };
        float bw4 = (w_full - 12.0f) / 4.0f;
        for (int i = 0; i < 8; ++i)
        {
            int col = i % 4;
            int row = i / 4;
            float bx0 = x + col * (bw4 + 4.0f);
            float by0 = y + row * 25.0f;
            add_btn(bx0, by0, bx0 + bw4, by0 + 21.0f, UI_PAINT_MAT, i, mnames[i], paint_channel == i);
        }
        y += 54.0f;

        char lbl[48];
        std::snprintf(lbl, sizeof(lbl), "Raio Pincel: %.0f m", brush_radius);
        add_btn(x, y, x + 30.0f, y + 22.0f, UI_RADIUS_STEP, -1, "-", false);
        add_btn(x + 34.0f, y, x + w_full - 34.0f, y + 22.0f, 0, 0, lbl, false);
        add_btn(x + w_full - 30.0f, y, x + w_full, y + 22.0f, UI_RADIUS_STEP, +1, "+", false);
        y += 28.0f;
    }

    // Bottom action bar: Desfazer | Meio-Fio | Salvar | Fechar
    float bw4 = (w_full - 12.0f) / 4.0f;
    add_btn(x + 0 * (bw4 + 4.0f), y, x + 0 * (bw4 + 4.0f) + bw4, y + 24.0f, UI_ACTION_UNDO, 0, "Desfazer", false);
    add_btn(x + 1 * (bw4 + 4.0f), y, x + 1 * (bw4 + 4.0f) + bw4, y + 24.0f, UI_ACTION_REBUILD, 0, "Meio-Fio", false);
    add_btn(x + 2 * (bw4 + 4.0f), y, x + 2 * (bw4 + 4.0f) + bw4, y + 24.0f, UI_ACTION_SAVE, 0, dirty ? "Salvar*" : "Salvar", false);
    add_btn(x + 3 * (bw4 + 4.0f), y, x + 3 * (bw4 + 4.0f) + bw4, y + 24.0f, UI_ACTION_CLOSE, 0, "Fechar", false);
    y += 32.0f;

    panel_y1 = y + 6.0f;
}

bool TerrainEditor::HandleMenuClick(double xpos, double ypos)
{
    if (!IsMouseOverUI(xpos, ypos))
        return false;

    for (size_t i = 0; i < ui_buttons.size(); ++i)
    {
        const UIButtonRect& b = ui_buttons[i];
        if (b.action_id == 0)
            continue;
        if (xpos >= b.x0 && xpos <= b.x1 && ypos >= b.y0 && ypos <= b.y1)
        {
            switch (b.action_id)
            {
                case UI_SET_TOOL:
                    tool = static_cast<TerrainTool>(b.param);
                    break;
                case UI_ROAD_W_STEP:
                    road_width = std::max(5.0f, std::min(26.0f, road_width + 0.5f * b.param));
                    break;
                case UI_ROAD_W_PRESET:
                    road_width = static_cast<float>(b.param) * 0.1f;
                    break;
                case UI_TOGGLE_AUTO_LEVEL:
                    auto_level_road = !auto_level_road;
                    break;
                case UI_WIDEN_STEP:
                    widen_amount = std::max(0.5f, std::min(8.0f, widen_amount + 0.5f * b.param));
                    break;
                case UI_WIDEN_MODE:
                    widen_narrow_mode = !widen_narrow_mode;
                    break;
                case UI_SW_W_STEP:
                    sidewalk_width = std::max(kMinSidewalkW, std::min(kMaxSidewalkW, sidewalk_width + 0.2f * b.param));
                    break;
                case UI_SW_W_PRESET:
                    sidewalk_width = std::max(kMinSidewalkW, std::min(kMaxSidewalkW, static_cast<float>(b.param) * 0.1f));
                    break;
                case UI_SW_STYLE:
                    sidewalk_style = (b.param == 1) ? 1 : 0;
                    SetSidewalkStyle(sidewalk_style);
                    dirty = true;
                    SetStatus(sidewalk_style == 1 ? "Estilo da calcada: Pedra de Basalto" : "Estilo da calcada: Concreto", 2.2);
                    break;
                case UI_SW_MODE:
                    sidewalk_remove_mode = !sidewalk_remove_mode;
                    break;
                case UI_SW_APPLY_ALL:
                    ApplySidewalkAllRoads(false);
                    break;
                case UI_SW_REMOVE_ALL:
                    ApplySidewalkAllRoads(true);
                    break;
                case UI_SCULPT_MODE:
                    sculpt_mode = static_cast<SculptSubMode>(b.param);
                    break;
                case UI_SCULPT_STR_STEP:
                    sculpt_strength = std::max(0.5f, std::min(15.0f, sculpt_strength + 0.5f * b.param));
                    break;
                case UI_RADIUS_STEP:
                    brush_radius = std::max(3.0f, std::min(60.0f, brush_radius + 2.0f * b.param));
                    break;
                case UI_PAINT_MAT:
                    paint_channel = b.param;
                    break;
                case UI_ACTION_UNDO:
                    PopUndo();
                    break;
                case UI_ACTION_REBUILD:
                    RebuildAll();
                    SetStatus("Terreno e meio-fio reconstruidos!", 2.5);
                    break;
                case UI_ACTION_SAVE:
                    SaveAll();
                    break;
                case UI_ACTION_CLOSE:
                    CloseEditor();
                    break;
            }
            return true;
        }
    }
    return true;
}

bool TerrainEditor::OnMouseButton(GLFWwindow* window, int button, int action, int, double xpos, double ypos, const Camera& camera)
{
    if (!active)
        return false;
    cursor_x = xpos;
    cursor_y = ypos;

    int win_w = 1280, win_h = 720;
    if (window)
        glfwGetWindowSize(window, &win_w, &win_h);
    RebuildMenuLayout(win_w, win_h);

    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS)
    {
        if (HandleMenuClick(xpos, ypos))
            return true; // Clique no menu: não gira a câmera
    }

    if (button == GLFW_MOUSE_BUTTON_RIGHT)
    {
        if (action == GLFW_PRESS)
        {
            if (IsMouseOverUI(xpos, ypos))
                return true;
            if (!camera_is_free)
            {
                SetStatus("Ative a camera livre (F11) para editar com o mouse!", 2.5);
                return false;
            }
            UpdateCursorHit(camera);
            BeginStroke();
        }
        else if (action == GLFW_RELEASE)
        {
            EndStroke();
        }
    }
    return false;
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
    else if (tool == TOOL_SIDEWALK)
        sidewalk_width = std::max(kMinSidewalkW, std::min(kMaxSidewalkW, sidewalk_width + (yoffset > 0.0 ? 0.2f : -0.2f)));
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

    if (key >= GLFW_KEY_1 && key <= GLFW_KEY_6)
    {
        tool = static_cast<TerrainTool>(key - GLFW_KEY_1);
        return;
    }
    if (key == GLFW_KEY_LEFT_BRACKET)
    {
        tool = static_cast<TerrainTool>((static_cast<int>(tool) + 5) % 6);
        return;
    }
    if (key == GLFW_KEY_RIGHT_BRACKET)
    {
        tool = static_cast<TerrainTool>((static_cast<int>(tool) + 1) % 6);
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
        else if (tool == TOOL_SIDEWALK)
        {
            sidewalk_style = (sidewalk_style == 0) ? 1 : 0;
            SetSidewalkStyle(sidewalk_style);
            dirty = true;
        }
        else if (tool == TOOL_SCULPT)
        {
            sculpt_mode = static_cast<SculptSubMode>((static_cast<int>(sculpt_mode) + 1) % 4);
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
    if (key == GLFW_KEY_Q) { sculpt_strength = std::max(0.5f, sculpt_strength - 0.5f); return; }
    if (key == GLFW_KEY_E) { sculpt_strength = std::min(15.0f, sculpt_strength + 0.5f); return; }
    if (key == GLFW_KEY_Z) { PopUndo(); return; }
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)
    {
        RebuildAll();
        SetStatus("Terreno e meio-fio reconstruidos!", 2.5);
        return;
    }
}

void TerrainEditor::DrawHUD(GLFWwindow* window)
{
    if (!active || !window)
        return;

    int win_w = 1280, win_h = 720;
    glfwGetWindowSize(window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0)
        return;

    RebuildMenuLayout(win_w, win_h);
    EnsureOverlayGL();

    std::vector<float> qv;
    auto to_ndc_x = [&](float px) -> float { return 2.0f * px / static_cast<float>(win_w) - 1.0f; };
    auto to_ndc_y = [&](float py) -> float { return 1.0f - 2.0f * py / static_cast<float>(win_h); };
    auto push_rect = [&](float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
        float nx0 = to_ndc_x(x0), ny0 = to_ndc_y(y0);
        float nx1 = to_ndc_x(x1), ny1 = to_ndc_y(y1);
        float pts[6][2] = { {nx0, ny0}, {nx0, ny1}, {nx1, ny1}, {nx0, ny0}, {nx1, ny1}, {nx1, ny0} };
        for (int k = 0; k < 6; ++k)
        {
            qv.push_back(pts[k][0]); qv.push_back(pts[k][1]); qv.push_back(0.0f);
            qv.push_back(r); qv.push_back(g); qv.push_back(b); qv.push_back(a);
        }
    };

    // Fundo do painel compacto
    push_rect(panel_x0, panel_y0, panel_x1, panel_y1, 0.06f, 0.07f, 0.09f, 0.84f);
    // Barra de título
    push_rect(panel_x0, panel_y0, panel_x1, panel_y0 + 22.0f, 0.14f, 0.22f, 0.34f, 0.92f);

    for (size_t i = 0; i < ui_buttons.size(); ++i)
    {
        const UIButtonRect& b = ui_buttons[i];
        bool hovered = (cursor_x >= b.x0 && cursor_x <= b.x1 && cursor_y >= b.y0 && cursor_y <= b.y1);
        float r = 0.16f, g = 0.18f, bl = 0.22f, a = 0.90f;
        if (b.action_id == 0)
        {
            r = 0.10f; g = 0.11f; bl = 0.14f; a = 0.90f;
        }
        else if (b.selected)
        {
            r = 0.18f; g = 0.52f; bl = 0.30f; a = 0.95f;
        }
        else if (b.action_id == UI_ACTION_SAVE && dirty)
        {
            r = 0.55f; g = 0.36f; bl = 0.12f; a = 0.95f;
        }
        else if (b.action_id == UI_ACTION_CLOSE || b.action_id == UI_SW_REMOVE_ALL)
        {
            r = 0.42f; g = 0.15f; bl = 0.15f; a = 0.92f;
        }
        if (hovered && b.action_id != 0)
        {
            r = std::min(1.0f, r + 0.12f);
            g = std::min(1.0f, g + 0.12f);
            bl = std::min(1.0f, bl + 0.12f);
        }
        push_rect(b.x0, b.y0, b.x1, b.y1, r, g, bl, a);
    }

    GLboolean depth_was = glIsEnabled(GL_DEPTH_TEST);
    GLboolean blend_was = glIsEnabled(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glm::mat4 id = Matrix_Identity();
    glUseProgram(overlay_prog);
    glUniformMatrix4fv(overlay_view_loc, 1, GL_FALSE, glm::value_ptr(id));
    glUniformMatrix4fv(overlay_proj_loc, 1, GL_FALSE, glm::value_ptr(id));
    glBindVertexArray(overlay_vao);
    glBindBuffer(GL_ARRAY_BUFFER, overlay_vbo);
    glBufferData(GL_ARRAY_BUFFER, qv.size() * sizeof(float), qv.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(qv.size() / 7));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (depth_was) glEnable(GL_DEPTH_TEST);
    if (!blend_was) glDisable(GL_BLEND);
    glUseProgram(g_GpuProgramID);

    // Textos do título e dos botões
    const float cw = TextRendering_CharWidth(window);
    const float lh = TextRendering_LineHeight(window);
    const float text_scale = 0.72f;

    std::string title = dirty ? "EDITOR DE TERRENO [F5] *" : "EDITOR DE TERRENO [F5]";
    TextRendering_PrintString(window, title, to_ndc_x(panel_x0 + 8.0f), to_ndc_y(panel_y0 + 16.0f), 0.78f);

    for (size_t i = 0; i < ui_buttons.size(); ++i)
    {
        const UIButtonRect& b = ui_buttons[i];
        float str_ndc_w = static_cast<float>(b.label.size()) * cw * text_scale;
        float bx_center = 0.5f * (to_ndc_x(b.x0) + to_ndc_x(b.x1));
        float by_center = 0.5f * (to_ndc_y(b.y0) + to_ndc_y(b.y1));
        float tx = std::max(to_ndc_x(b.x0 + 3.0f), bx_center - 0.5f * str_ndc_w);
        float ty = by_center - 0.35f * lh * text_scale;
        TextRendering_PrintString(window, b.label, tx, ty, text_scale);
    }

    // Dica rápida abaixo do painel
    TextRendering_PrintString(
        window,
        "Dir+Arraste: Aplicar | Esq(fora): Girar Cam | Scroll: Tam | Z: Desfazer",
        to_ndc_x(panel_x0), to_ndc_y(panel_y1 + 16.0f), 0.72f
    );

    if (status_timer > 0.0 && !status_msg.empty())
        TextRendering_PrintString(window, status_msg, to_ndc_x(panel_x0), to_ndc_y(panel_y1 + 36.0f), 0.85f);
}
