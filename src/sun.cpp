// sun: the game clock and a measured table of where the sky draws the sun and the two moons (sunpath.cpp) give
// the direction the shadows are cast from. By day the sun, at night the larger moon while it is up.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>

#include "client.h"
#include "common.h"
#include "config.h"
#include "sun.h"
#include "sunpath.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    unsigned g_sunFrame = 0;

    // The table's light, gliding: the sky moves its sun in steps once a game minute, and each step is followed
    // at a steady speed over the time since the last one, at least [sun] glide seconds. A jump of more than 1.5
    // degrees (the time set by hand) lands at once.
    bool SunDirection(float dir[3])
    {
        float hour = 0.0f, meas[3], second[3];
        bool haveSecond = false;
        if (!ClientHour(hour))
            return false;
        SunPathLight(hour, NightWeight(hour) >= 0.5f, meas, second, haveSecond);

        static float  stable[3], from[3], to[3];
        static bool   have = false;
        static double moveAt = 0.0, moveFor = 0.0, stepAt = 0.0;
        const double now = Now(), glide = g_cfg.sun.glide;
        const float dot = stable[0] * meas[0] + stable[1] * meas[1] + stable[2] * meas[2];
        if (!have || dot < 0.99966f || glide <= 0.0)
        {
            memcpy(stable, meas, sizeof(stable));
            memcpy(from, meas, sizeof(from));
            memcpy(to, meas, sizeof(to));
            moveFor = 0.0;
            stepAt = now;
            have = true;
        }
        else
        {
            if (to[0] * meas[0] + to[1] * meas[1] + to[2] * meas[2] < 0.9999985f)   // the sky stepped
            {
                memcpy(from, stable, sizeof(from));
                memcpy(to, meas, sizeof(to));
                const double since = now - stepAt;
                moveAt  = now;
                moveFor = since > glide ? (std::min)(since, 120.0) : glide;
                stepAt  = now;
            }
            const float t = moveFor > 0.0 ? static_cast<float>((now - moveAt) / moveFor) : 1.0f;
            const float k = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            float len = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                stable[i] = from[i] + (to[i] - from[i]) * k;
                len += stable[i] * stable[i];
            }
            len = sqrtf(len);
            if (len > 1e-6f)
                for (float& v : stable)
                    v /= len;
        }
        memcpy(dir, stable, sizeof(stable));
        return true;
    }

    // Below [sunshadows] riseFrom degrees the shadows' light climbs back toward [sunshadows] highest as the real
    // light sinks, over 12 degrees of its height, so shadows are short again at the horizon. It never stands
    // higher than highest: at noon a character's shadow would be a dot under its feet.
    bool ShadowTarget(float dir[3])
    {
        constexpr float kRiseSpan = 12.0f;
        if (!SunDirection(dir))
            return false;
        const SunShadowSettings& ss = g_cfg.sunShadows;
        const float h = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
        const float ax = h > 1e-4f ? dir[0] / h : 0.70710678f, ay = h > 1e-4f ? dir[1] / h : 0.70710678f;
        const float el = asinf(dir[2] < -1.0f ? -1.0f : dir[2] > 1.0f ? 1.0f : dir[2]) * 57.29578f;
        float up = el;
        if (ss.riseFrom > 0.0f && el < ss.riseFrom)
        {
            float t = (ss.riseFrom - el) / kRiseSpan;
            t = t > 1.0f ? 1.0f : t;
            t = t * t * (3.0f - 2.0f * t);
            const float lifted = el > 0.0f ? el : 0.0f;
            up = lifted + (ss.highest - lifted) * t;
        }
        up = (std::min)(up, ss.highest);
        if (up == el)
            return true;
        up *= 0.01745329f;
        dir[0] = cosf(up) * ax;
        dir[1] = cosf(up) * ay;
        dir[2] = sinf(up);
        return true;
    }
}

void SunFrameStart()
{
    ++g_sunFrame;
}

// Turned toward ShadowTarget at most kTurnRate degrees a second, so a moon that first shows high up sweeps over,
// and moved on only in steps of [shadow] sunStep degrees: the map's grid stands still between steps, or shadow
// edges crawl while you do.
bool ShadowSunDirection(float dir[3])
{
    static float    cur[3] = { 0.0f, 0.0f, 1.0f }, held[3] = { 0.0f, 0.0f, 1.0f };
    static bool     have = false;
    static unsigned frame = ~0u;
    static double   last = 0.0;
    if (have && frame == g_sunFrame)
    {
        memcpy(dir, held, sizeof(held));
        return true;
    }
    float target[3];
    if (!ShadowTarget(target))
        return false;
    frame = g_sunFrame;
    const double now = Now();
    if (!have)
    {
        memcpy(cur, target, sizeof(cur));
        memcpy(held, target, sizeof(held));
    }
    else
    {
        constexpr float kTurnRate = 30.0f;   // degrees a second
        const double dt   = now - last;
        const float  step = kTurnRate * 0.01745329f * static_cast<float>(dt > 0.0 && dt < 1.0 ? dt : 0.0);
        float d = cur[0] * target[0] + cur[1] * target[1] + cur[2] * target[2];
        d = d > 1.0f ? 1.0f : d < -1.0f ? -1.0f : d;
        const float angle = acosf(d);
        if (angle <= step || angle < 1e-4f || sinf(angle) < 1e-4f)
            memcpy(cur, target, sizeof(cur));
        else
        {
            // Along the great circle from cur to target, by step.
            const float a = sinf(angle - step) / sinf(angle), b = sinf(step) / sinf(angle);
            for (int i = 0; i < 3; ++i)
                cur[i] = cur[i] * a + target[i] * b;
        }
    }
    have = true;
    last = now;
    const float hold = g_cfg.shadow.sunStep * 0.01745329f;
    float hd = held[0] * cur[0] + held[1] * cur[1] + held[2] * cur[2];
    hd = hd > 1.0f ? 1.0f : hd < -1.0f ? -1.0f : hd;
    if (hold <= 0.0f || acosf(hd) >= hold)
        memcpy(held, cur, sizeof(held));
    memcpy(dir, held, sizeof(held));
    return true;
}

float NightWeight(float hour)
{
    const NightSettings& n = g_cfg.night;
    const auto since = [](float from, float to) { const float t = fmodf(to - from, 24.0f); return t < 0.0f ? t + 24.0f : t; };
    const float span = since(n.dusk, n.dawn);                    // hours from dusk to dawn
    float fade = n.fade;
    if (fade > span)         fade = span;
    if (fade > 24.0f - span) fade = 24.0f - span;
    const float t = since(n.dusk, hour);
    if (t < span)
        return fade > 0.0f && t < fade ? t / fade : 1.0f;
    const float u = t - span;                                    // hours since dawn
    return fade > 0.0f && u < fade ? 1.0f - u / fade : 0.0f;
}
