// ============================================================================
// config.cpp - Leitura e gravação de settings.cfg em %LOCALAPPDATA%\Branquinho
// ============================================================================

#include "config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

GameConfig g_Config;

const float kRenderScales[kRenderScaleCount] = { 1.0f, 0.85f, 0.75f, 0.67f, 0.5f };

float SnapRenderScale(float v)
{
    float best = kRenderScales[0];
    for (float s : kRenderScales)
        if (std::fabs(s - v) < std::fabs(best - v))
            best = s;
    return best;
}

namespace
{

std::string Trim(const std::string& s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

bool ParseBool(const std::string& val, bool fallback)
{
    if (val == "1" || val == "true" || val == "TRUE" || val == "on")
        return true;
    if (val == "0" || val == "false" || val == "FALSE" || val == "off")
        return false;
    return fallback;
}

// 0 = automática (escala do monitor); manual: 1.0, 1.5 ou 2.0
float SnapHudScale(float v)
{
    if (v <= 0.0f)  return 0.0f;
    if (v >= 1.75f) return 2.0f;
    if (v >= 1.25f) return 1.5f;
    return 1.0f;
}

#if defined(_WIN32)
std::wstring GetConfigDirW()
{
    wchar_t localAppData[MAX_PATH] = { 0 };
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, localAppData)))
        return std::wstring(localAppData) + L"\\Branquinho";

    wchar_t envLocal[MAX_PATH] = { 0 };
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", envLocal, MAX_PATH) > 0)
        return std::wstring(envLocal) + L"\\Branquinho";

    wchar_t userProfile[MAX_PATH] = { 0 };
    if (GetEnvironmentVariableW(L"USERPROFILE", userProfile, MAX_PATH) > 0)
        return std::wstring(userProfile) + L"\\AppData\\Local\\Branquinho";

    return L"Branquinho";
}

std::wstring GetConfigFileW()
{
    return GetConfigDirW() + L"\\settings.cfg";
}

std::string WideToUtf8(const std::wstring& ws)
{
    if (ws.empty())
        return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1)
        return std::string();
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, &out[0], len, nullptr, nullptr);
    return out;
}
#else
std::string GetConfigDirUnix()
{
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0')
        return std::string(home) + "/Documents/Branquinho";
    return "Branquinho";
}
#endif

} // namespace

std::string Config_GetFilePath()
{
#if defined(_WIN32)
    return WideToUtf8(GetConfigFileW());
#else
    return GetConfigDirUnix() + "/settings.cfg";
#endif
}

bool Config_Load(GameConfig& cfg)
{
    cfg = GameConfig{};

    FILE* f = nullptr;
#if defined(_WIN32)
    const std::wstring fileW = GetConfigFileW();
    f = _wfopen(fileW.c_str(), L"r");
#else
    const std::string fileUnix = Config_GetFilePath();
    f = std::fopen(fileUnix.c_str(), "r");
#endif

    if (!f)
    {
        // Primeira execução: cria o arquivo com os padrões detectados
        Config_Save(cfg);
        return false;
    }

    char line[512];
    while (std::fgets(line, sizeof(line), f))
    {
        std::string s = Trim(line);
        if (s.empty() || s[0] == '#' || s[0] == ';')
            continue;

        const size_t eq = s.find('=');
        if (eq == std::string::npos)
            continue;

        const std::string key = Trim(s.substr(0, eq));
        const std::string val = Trim(s.substr(eq + 1));

        // (resolution_width/resolution_height de versões antigas são ignoradas)
        if (key == "window_width")
        {
            int v = std::atoi(val.c_str());
            if (v >= 320 && v <= 16384)
                cfg.window_width = v;
        }
        else if (key == "window_height")
        {
            int v = std::atoi(val.c_str());
            if (v >= 200 && v <= 16384)
                cfg.window_height = v;
        }
        else if (key == "window_x")
        {
            cfg.window_x = std::atoi(val.c_str());
            cfg.window_has_position = true;
        }
        else if (key == "window_y")
        {
            cfg.window_y = std::atoi(val.c_str());
            cfg.window_has_position = true;
        }
        else if (key == "window_maximized")
        {
            cfg.window_maximized = ParseBool(val, cfg.window_maximized);
        }
        else if (key == "render_scale")
        {
            cfg.render_scale = SnapRenderScale(static_cast<float>(std::atof(val.c_str())));
        }
        else if (key == "fullscreen")
        {
            cfg.fullscreen = ParseBool(val, cfg.fullscreen);
        }
        else if (key == "fullscreen_exclusive")
        {
            cfg.fullscreen_exclusive = ParseBool(val, cfg.fullscreen_exclusive);
        }
        else if (key == "exclusive_width")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 16384)
                cfg.exclusive_width = v;
        }
        else if (key == "exclusive_height")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 16384)
                cfg.exclusive_height = v;
        }
        else if (key == "vsync")
        {
            cfg.vsync = ParseBool(val, cfg.vsync);
        }
        else if (key == "hud_scale")
        {
            float v = static_cast<float>(std::atof(val.c_str()));
            cfg.hud_scale = SnapHudScale(v);
        }
        else if (key == "aa_mode")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 4)
                cfg.aa_mode = v;
        }
        else if (key == "reflections")
        {
            if (val == "false" || val == "FALSE" || val == "off")
                cfg.reflections = 0;
            else if (val == "true" || val == "TRUE" || val == "on")
                cfg.reflections = 1;
            else
            {
                int v = std::atoi(val.c_str());
                if (v >= 0 && v <= 2)
                    cfg.reflections = v;
            }
        }
        else if (key == "water_quality")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 2)
                cfg.water_quality = v;
        }
        else if (key == "shadows")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 2)
                cfg.shadows = v;
        }
        else if (key == "view_distance")
        {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 2)
                cfg.view_distance = v;
        }
        else if (key == "terrain_pbr")
        {
            cfg.terrain_pbr = ParseBool(val, cfg.terrain_pbr);
        }
        else if (key == "audio_muted")
        {
            cfg.audio_muted = ParseBool(val, cfg.audio_muted);
        }
        else if (key == "audio_volume")
        {
            float v = static_cast<float>(std::atof(val.c_str()));
            if (v >= 0.0f && v <= 1.0f)
                cfg.audio_volume = v;
        }
        else if (key == "debug_mode")
        {
            cfg.debug_mode = ParseBool(val, cfg.debug_mode);
        }
    }

    std::fclose(f);
    return true;
}

bool Config_Save(const GameConfig& cfg)
{
    FILE* f = nullptr;
#if defined(_WIN32)
    const std::wstring dirW  = GetConfigDirW();
    const std::wstring fileW = GetConfigFileW();
    // Garante que a pasta Documentos\Branquinho exista
    SHCreateDirectoryExW(NULL, dirW.c_str(), NULL);
    f = _wfopen(fileW.c_str(), L"w");
#else
    const std::string dirUnix = GetConfigDirUnix();
    mkdir(dirUnix.c_str(), 0755);
    const std::string fileUnix = Config_GetFilePath();
    f = std::fopen(fileUnix.c_str(), "w");
#endif

    if (!f)
    {
        fprintf(stderr, "WARNING: Nao foi possivel salvar configuracoes em \"%s\".\n", Config_GetFilePath().c_str());
        return false;
    }

    std::fprintf(f, "# Branquinho Simulator - Configuracoes\n");
    if (cfg.window_width > 0 && cfg.window_height > 0)
    {
        std::fprintf(f, "window_width=%d\n", cfg.window_width);
        std::fprintf(f, "window_height=%d\n", cfg.window_height);
    }
    if (cfg.window_has_position)
    {
        std::fprintf(f, "window_x=%d\n", cfg.window_x);
        std::fprintf(f, "window_y=%d\n", cfg.window_y);
    }
    std::fprintf(f, "window_maximized=%d\n", cfg.window_maximized ? 1 : 0);
    std::fprintf(f, "fullscreen=%d\n", cfg.fullscreen ? 1 : 0);
    std::fprintf(f, "fullscreen_exclusive=%d\n", cfg.fullscreen_exclusive ? 1 : 0);
    std::fprintf(f, "exclusive_width=%d\n", cfg.exclusive_width);
    std::fprintf(f, "exclusive_height=%d\n", cfg.exclusive_height);
    std::fprintf(f, "render_scale=%.2f\n", SnapRenderScale(cfg.render_scale));
    std::fprintf(f, "vsync=%d\n", cfg.vsync ? 1 : 0);
    std::fprintf(f, "hud_scale=%.1f\n", SnapHudScale(cfg.hud_scale));
    std::fprintf(f, "aa_mode=%d\n", cfg.aa_mode);
    std::fprintf(f, "reflections=%d\n", cfg.reflections);
    std::fprintf(f, "water_quality=%d\n", cfg.water_quality);
    std::fprintf(f, "shadows=%d\n", cfg.shadows);
    std::fprintf(f, "view_distance=%d\n", cfg.view_distance);
    std::fprintf(f, "terrain_pbr=%d\n", cfg.terrain_pbr ? 1 : 0);
    std::fprintf(f, "audio_muted=%d\n", cfg.audio_muted ? 1 : 0);
    std::fprintf(f, "audio_volume=%.2f\n", cfg.audio_volume);
    std::fprintf(f, "debug_mode=%d\n", cfg.debug_mode ? 1 : 0);

    std::fclose(f);
    return true;
}
