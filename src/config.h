// The settings, from comfyatmos.ini. Reloaded in game with the reload key.
#pragma once

#include <windows.h>

struct ClientSettings
{
    DWORD camAddr      = 0x00C7CF20;
    DWORD objMgrAddr   = 0x00B41414;
    DWORD playerPosOff = 0x9B8;
    DWORD clockAddr    = 0x00CE9B64;  // float, the time of day as a fraction of the day
};

struct ShadowSettings
{
    int   size    = 4096;     // the map's texels a side
    float range   = 48.0f;    // yards covered either side of the player
    float depth   = 700.0f;   // yards toward and away from the sun
    float sunStep = 0.05f;    // degrees: the sun is held, and moved on in steps of this
};

struct SunShadowSettings
{
    float strength     = 20.0f;     // 0..100: the shade on what a unit shadows
    float unitStrength = 45.0f;     // 0..100: the same again on top, fading in over unitGap from the unit
    float unitGap      = 0.5f;      // yards
    float unitDrop     = 4.0f;      // yards under a unit past which its extra shade fades out
    float bodyShade    = 30.0f;     // 0..100: the shade on the players and NPCs themselves
    float bias         = 3.0f;      // texels of slack in the depth test on a body
    float sunOffset    = 0.06f;     // yards a body's point is moved toward the sun before the test
    float softness     = 1.0f;      // texels between the taps
    float night        = 100.0f;    // 0..100: the shade at night, as % of its day strength
    float riseFrom     = 3.0f;      // degrees: below this the shadows' light climbs back up (0 = never)
    float highest      = 65.0f;     // degrees: the highest the shadows' light stands
    DWORD shadeColor   = 0x7C94C8;  // RGB the shade is tinted
    float shadeTint    = 0.65f;     // 0..1: how much
};

struct SunSettings
{
    float glide = 3.0f;   // seconds, at least, to follow each step of the sky's sun
};

struct NightSettings
{
    float dusk = 20.0f, dawn = 5.0f, fade = 1.5f;   // hours
};

struct Settings
{
    bool enabled   = true;
    bool log       = true;
    int  reloadKey = VK_F11;
    ClientSettings    client;
    ShadowSettings    shadow;
    SunShadowSettings sunShadows;
    SunSettings       sun;
    NightSettings     night;
};

extern Settings g_cfg;

void LoadSettings(const wchar_t* ini);
