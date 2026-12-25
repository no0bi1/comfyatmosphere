#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>

#include "config.h"

#include <algorithm>
#include <cwchar>

Settings g_cfg;

namespace
{
    // The value's text up to a comment, or empty.
    bool Get(const wchar_t* section, const wchar_t* key, const wchar_t* ini, wchar_t (&out)[64])
    {
        GetPrivateProfileStringW(section, key, L"", out, 64, ini);
        if (wchar_t* c = wcschr(out, L';'))
            *c = 0;
        return out[0] != 0;
    }

    float F(const wchar_t* section, const wchar_t* key, float def, float lo, float hi, const wchar_t* ini)
    {
        wchar_t v[64];
        return Get(section, key, ini, v) ? (std::min)((std::max)(static_cast<float>(wcstod(v, nullptr)), lo), hi) : def;
    }

    DWORD X(const wchar_t* section, const wchar_t* key, DWORD def, const wchar_t* ini)
    {
        wchar_t v[64];
        return Get(section, key, ini, v) ? wcstoul(v, nullptr, 0) : def;
    }
}

void LoadSettings(const wchar_t* ini)
{
    Settings s;
    s.enabled   = X(L"general", L"enabled", s.enabled, ini) != 0;
    s.log       = X(L"general", L"log", s.log, ini) != 0;
    s.reloadKey = static_cast<int>(X(L"general", L"reloadKey", s.reloadKey, ini));

    ClientSettings& c = s.client;
    c.camAddr      = X(L"client", L"camAddr", c.camAddr, ini);
    c.objMgrAddr   = X(L"client", L"objMgrAddr", c.objMgrAddr, ini);
    c.playerPosOff = X(L"client", L"playerPosOff", c.playerPosOff, ini);
    c.clockAddr    = X(L"client", L"clockAddr", c.clockAddr, ini);

    ShadowSettings& m = s.shadow;
    m.size    = static_cast<int>(F(L"shadow", L"size", static_cast<float>(m.size), 512.0f, 8192.0f, ini));
    m.range   = F(L"shadow", L"range", m.range, 8.0f, 200.0f, ini);
    m.depth   = F(L"shadow", L"depth", m.depth, 100.0f, 2000.0f, ini);
    m.sunStep = F(L"shadow", L"sunStep", m.sunStep, 0.0f, 5.0f, ini);

    SunShadowSettings& h = s.sunShadows;
    const wchar_t* k = L"sunshadows";
    h.strength     = F(k, L"strength", h.strength, 0.0f, 100.0f, ini);
    h.unitStrength = F(k, L"unitStrength", h.unitStrength, 0.0f, 100.0f, ini);
    h.unitGap      = F(k, L"unitGap", h.unitGap, 0.0f, 5.0f, ini);
    h.unitDrop     = F(k, L"unitDrop", h.unitDrop, 0.0f, 100.0f, ini);
    h.bodyShade    = F(k, L"bodyShade", h.bodyShade, 0.0f, 100.0f, ini);
    h.bias         = F(k, L"bias", h.bias, 0.0f, 20.0f, ini);
    h.sunOffset    = F(k, L"sunOffset", h.sunOffset, 0.0f, 2.0f, ini);
    h.softness     = F(k, L"softness", h.softness, 0.0f, 8.0f, ini);
    h.night        = F(k, L"night", h.night, 0.0f, 100.0f, ini);
    h.riseFrom     = F(k, L"riseFrom", h.riseFrom, 0.0f, 60.0f, ini);
    h.highest      = F(k, L"highest", h.highest, 10.0f, 89.0f, ini);
    h.shadeColor   = X(k, L"shadeColor", h.shadeColor, ini) & 0xFFFFFF;
    h.shadeTint    = F(k, L"shadeTint", h.shadeTint, 0.0f, 1.0f, ini);

    s.sun.glide  = F(L"sun", L"glide", s.sun.glide, 0.0f, 60.0f, ini);
    s.night.dusk = F(L"night", L"dusk", s.night.dusk, 0.0f, 24.0f, ini);
    s.night.dawn = F(L"night", L"dawn", s.night.dawn, 0.0f, 24.0f, ini);
    s.night.fade = F(L"night", L"fade", s.night.fade, 0.0f, 12.0f, ini);
    g_cfg = s;
}
