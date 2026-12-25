// sunshadows: the world shaded where a player or an NPC stands between it and the sun.
//
// shadow.cpp keeps a depth map of the players and NPCs as the sun sees them. This pass lays it on the world:
// rebuild the point each pixel shows from the scene's depth, look it up in the map with five soft taps, and
// darken it. The map holds no ground, so the ground cannot shade itself and takes almost no slack: a shadow
// reaches the feet. A body (bodymask.cpp) takes [sunshadows] bias and sunOffset against shading itself, and
// bodyShade of the shade. The extra unitStrength fades in over unitGap from the caster along the sun, so a
// unit adds little to its own back, and fades out more than unitDrop yards under it (the water below a
// bridge), and off surfaces that cannot be the unit's own (the underside of a deck it stands on).

#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d3d9.h>

#include "bodymask.h"
#include "client.h"
#include "common.h"
#include "config.h"
#include "depth.h"
#include "shadow.h"
#include "sun.h"
#include "sunshadows.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    const char* kVsHlsl = R"HLSL(
float4 gHalf : register(c0);   // D3D9 half-pixel offset, in clip units
struct O { float4 pos : POSITION; float2 uv : TEXCOORD0; };
O main(float3 pos : POSITION, float2 uv : TEXCOORD0)
{
    O o;
    o.pos = float4(pos.xy + gHalf.xy, 0.0, 1.0);
    o.uv  = uv;
    return o;
}
)HLSL";

    const char* kPsHlsl = R"HLSL(
sampler2D sDepth : register(s0);   // the scene's depth (INTZ)
sampler2D sUnit  : register(s1);   // the sun's depth of the units, border = far
sampler2D sBody  : register(s2);   // the screen: 1 where a player or an NPC shows
float4 gInv0 : register(c0);       // rows of inverse(camera view-projection): clip -> camera-relative world
float4 gInv1 : register(c1);
float4 gInv2 : register(c2);
float4 gInv3 : register(c3);
float4 gZ    : register(c4);       // the world viewport's MinZ, 1 / (MaxZ - MinZ), one pixel of the depth (uv)
float4 gSh0  : register(c5);       // rows of the map's view-projection: camera-relative world -> clip
float4 gSh1  : register(c6);
float4 gSh2  : register(c7);
float4 gSh3  : register(c8);
float4 gSun  : register(c9);       // direction to the sun, strength
float4 gV    : register(c10);      // the view matrix's third column: camera-relative world -> view depth
float4 gFog  : register(c11);      // the world's fog start, 1 / (end - start), 1 if there is fog, one texel (map units)
float4 gU    : register(c12);      // extra strength, depth bias on a body (map units), one texel (uv), softness
float4 gU2   : register(c13);      // 1 / unitGap (map units), yards down per map unit, unitDrop, unitDrop + 3
float4 gBody : register(c14);      // bodyShade (0..1), 1 if there is a mask, sunOffset (map units), sunOffset (yards)
float4 gShC  : register(c15);      // the shade's colour (brightness 1), how much

float R1(float2 uv) { return tex2Dlod(sUnit, float4(uv, 0, 0)).r; }
float Raw(float2 uv) { return saturate((tex2Dlod(sDepth, float4(uv, 0, 0)).r - gZ.x) * gZ.y); }
// The camera-relative point a pixel shows.
float3 PointAt(float2 uv, float raw)
{
    float  d   = min(raw, 0.99999);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 wp  = ndc.x * gInv0 + ndc.y * gInv1 + d * gInv2 + gInv3;
    return wp.xyz / max(wp.w, 1e-6);
}
// The step to the neighbour o away that is nearer in depth, from P.
float3 Near(float2 uv, float raw, float3 P, float2 o)
{
    float a = Raw(uv + o), b = Raw(uv - o);
    return abs(a - raw) < abs(raw - b) ? PointAt(uv + o, a) - P : P - PointAt(uv - o, b);
}
// One tap: the four texels around uv tested, the answers blended by where uv falls between them.
float Tap(float2 uv, float z)
{
    float2 t = uv / gU.z - 0.5;
    float2 f = frac(t);
    float2 b = (t - f + 0.5) * gU.z;
    float4 d = float4(R1(b), R1(b + float2(gU.z, 0.0)), R1(b + float2(0.0, gU.z)), R1(b + gU.zz));
    float4 l = step(z, d);
    return lerp(lerp(l.x, l.y, f.x), lerp(l.z, l.w, f.x), f.y);
}

float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float raw = Raw(uv);
    if (raw >= 0.99999)
        return 0.5;                                     // the sky: no change
    float3 P     = PointAt(uv, raw);
    float  body  = gBody.y > 0.5 ? tex2Dlod(sBody, float4(uv, 0, 0)).r : 0.0;
    float  bodyS = gBody.y > 0.5 ? body : 1.0;          // no mask: every pixel takes a body's slack

    float3 Q  = P + gSun.xyz * gBody.w;
    float4 sn = Q.x * gSh0 + Q.y * gSh1 + Q.z * gSh2 + gSh3;
    float2 en = abs(sn.xy);
    float  wn = saturate((0.9 - max(en.x, en.y)) * 10.0);   // faded out toward the map's edge
    if (wn <= 0.0)
        return 0.5;

    // The caster's depth from the four texels around the point, leaving out texels with no unit.
    float2 uu   = float2(sn.x * 0.5 + 0.5, 0.5 - sn.y * 0.5);
    float2 ut   = uu / gU.z - 0.5;
    float2 uf   = frac(ut);
    float2 ub   = (ut - uf + 0.5) * gU.z;
    float4 d4   = float4(R1(ub), R1(ub + float2(gU.z, 0.0)), R1(ub + float2(0.0, gU.z)), R1(ub + gU.zz));
    float4 w4   = float4((1.0 - uf.x) * (1.0 - uf.y), uf.x * (1.0 - uf.y), (1.0 - uf.x) * uf.y, uf.x * uf.y)
                * step(d4, 0.99999);
    float  wsum = dot(w4, 1.0);
    float  du   = wsum > 1e-4 ? dot(w4, d4) / wsum : 1.0;
    float  away = du >= 0.99999 ? 1.0 : lerp(1.0, smoothstep(0.0, 1.0, saturate((sn.z - du) * gU2.x)), bodyS);
    float  o    = gU.z * max(gU.w, 0.5);
    [branch] if (du >= 0.99999)
        du = min(min(R1(uu + float2(-o, -o)), R1(uu + float2(o, -o))),
                 min(R1(uu + float2(-o,  o)), R1(uu + float2(o,  o))));
    float below = du >= 0.99999 ? 0.0 : (sn.z - du) * gU2.y;

    // Five taps, the centre and the four corners. Off a body: a quarter of a texel of slack and no sunOffset.
    float z  = sn.z + gBody.z * (1.0 - bodyS) - lerp(gFog.w * 0.25, gU.y, bodyS);
    float us = 1.0 - (Tap(uu, z) + Tap(uu + float2(-o, -o), z) + Tap(uu + float2(o, -o), z) +
                      Tap(uu + float2(-o, o), z) + Tap(uu + float2(o, o), z)) / 5.0;
    float unitShade = us * wn;
    float unit = us * wn * away * (1.0 - smoothstep(gU2.z, gU2.w, below));
    // Not on a surface that cannot be the unit's own: one facing down half a yard or more under it (a deck's
    // underside), or one facing away from the sun 1.5 yards or more behind it and steeper than about 60 degrees.
    float along = below / max(gSun.z, 0.1);
    [branch] if (unit > 0.0 && (below > 0.3 || along > 1.5))
    {
        float3 N = cross(Near(uv, raw, P, float2(0.0, gZ.w)), Near(uv, raw, P, float2(gZ.z, 0.0)));
        N = N / max(length(N), 1e-8);
        N = dot(N, P) > 0.0 ? -N : N;
        float off = max(smoothstep(0.5, 0.8, -N.z) * smoothstep(0.3, 0.8, below),
                        (1.0 - smoothstep(-0.02, 0.03, dot(N, gSun.xyz))) * smoothstep(1.5, 2.5, along) *
                        (1.0 - smoothstep(0.4, 0.55, N.z)));
        unit *= 1.0 - off;
    }
    float k = lerp(1.0, gBody.x, body);
    unitShade *= k;
    unit *= k;

    // The game's fog at this depth: a fogged pixel shows the fog colour, not what the shade falls on.
    float vz    = dot(P, gV.xyz) + gV.w;
    float clear = 1.0 - (gFog.z > 0.5 ? saturate((vz - gFog.x) * gFog.y) : 0.0);
    float f     = (1.0 - gSun.w * unitShade * clear) * (1.0 - gU.x * unit * clear);
    // Shade takes the sky's cool colour.
    float3 c = f * lerp(1.0, gShC.rgb, gShC.w * max(unitShade, unit) * clear);
    // Drawn at half and blended 2 x modulate: the tint goes above 1, which a shader's output cannot.
    return float4(saturate(c * 0.5), 1.0);
}
)HLSL";

    // An RGB colour scaled to a brightness of 1, as a multiplier: it tints and does not darken.
    void UnitColour(DWORD rgb, float out[3])
    {
        const float r = ((rgb >> 16) & 0xFF) / 255.0f, g = ((rgb >> 8) & 0xFF) / 255.0f, b = (rgb & 0xFF) / 255.0f;
        const float l = 0.299f * r + 0.587f * g + 0.114f * b;
        const float k = l > 1e-3f ? 1.0f / l : 1.0f;
        out[0] = r * k; out[1] = g * k; out[2] = b * k;
    }

    IDirect3DVertexShader9* g_vs = nullptr;
    IDirect3DPixelShader9*  g_ps = nullptr;
    bool                    g_shadersTried = false;
    IDirect3DStateBlock9*   g_sb = nullptr;

    template <typename T> void SafeRelease(T*& p)
    {
        if (p) { p->lpVtbl->Release(p); p = nullptr; }
    }

    OgBlob* Compile(const char* src, const char* name, const char* profile, const char* const* defines = nullptr)
    {
        auto compile = reinterpret_cast<PFN_D3DCompile>(CompilerProc("D3DCompile"));
        if (!compile)
            return nullptr;
        OgBlob* code = nullptr;
        OgBlob* errs = nullptr;
        const HRESULT hr = compile(src, strlen(src), name, defines, nullptr, "main", profile, 0, 0, &code, &errs);
        if (FAILED(hr) || !code)
        {
            Log("sunshadows: %s failed to compile hr=0x%08X: %s", name, hr,
                errs ? static_cast<const char*>(errs->lpVtbl->GetBufferPointer(errs)) : "(no message)");
            if (code) code->lpVtbl->Release(code);
            code = nullptr;
        }
        if (errs) errs->lpVtbl->Release(errs);
        return code;
    }

    bool EnsureResources(IDirect3DDevice9* dev)
    {
        if (!g_shadersTried)
        {
            g_shadersTried = true;
            if (OgBlob* code = Compile(kVsHlsl, "sunshadows_vs", "vs_3_0"))
            {
                if (FAILED(dev->lpVtbl->CreateVertexShader(dev, static_cast<const DWORD*>(code->lpVtbl->GetBufferPointer(code)), &g_vs)))
                    g_vs = nullptr;
                code->lpVtbl->Release(code);
            }
            if (OgBlob* code = Compile(kPsHlsl, "sunshadows_ps", "ps_3_0"))
            {
                if (FAILED(dev->lpVtbl->CreatePixelShader(dev, static_cast<const DWORD*>(code->lpVtbl->GetBufferPointer(code)), &g_ps)))
                    g_ps = nullptr;
                code->lpVtbl->Release(code);
            }
            if (g_vs && g_ps)
                Log("sunshadows: shaders compiled");
        }
        if (!g_vs || !g_ps)
            return false;
        if (!g_sb && (FAILED(dev->lpVtbl->CreateStateBlock(dev, D3DSBT_ALL, &g_sb)) || !g_sb))
        {
            Log("sunshadows: could not create a state block");
            return false;
        }
        return true;
    }

    void Mul(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out)
    {
        D3DMATRIX r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
        out = r;
    }

    bool Invert(const D3DMATRIX& src, D3DMATRIX& out)
    {
        double a[4][8];
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 8; ++j)
                a[i][j] = j < 4 ? src.m[i][j] : (j - 4 == i ? 1.0 : 0.0);
        for (int c = 0; c < 4; ++c)
        {
            int p = c;
            for (int r = c + 1; r < 4; ++r)
                if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
            if (fabs(a[p][c]) < 1e-12)
                return false;
            if (p != c)
                for (int j = 0; j < 8; ++j) { const double t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
            const double inv = 1.0 / a[c][c];
            for (int j = 0; j < 8; ++j) a[c][j] *= inv;
            for (int r = 0; r < 4; ++r)
                if (r != c && a[r][c] != 0.0)
                {
                    const double f = a[r][c];
                    for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
                }
        }
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                out.m[i][j] = static_cast<float>(a[i][j + 4]);
        return true;
    }

    struct ClipVertex { float x, y, z, u, v; };

    const D3DRENDERSTATETYPE kTouched[] = {
        D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND,
        D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_CULLMODE, D3DRS_FOGENABLE, D3DRS_STENCILENABLE,
        D3DRS_SCISSORTESTENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRGBWRITEENABLE,
    };
    constexpr int kTouchedCount = sizeof(kTouched) / sizeof(kTouched[0]);
}

void SunShadowsDraw(IDirect3DDevice9* dev, float fogStart, float fogEnd)
{
    const SunShadowSettings& ss = g_cfg.sunShadows;
    IDirect3DTexture9* depth = DepthWorldTexture();
    IDirect3DTexture9* map = nullptr;
    D3DMATRIX mapVP = {}, view, proj, camVP, inv;
    int size = 0;
    float range = 0.0f, minZ = 0.0f, maxZ = 1.0f, sunDir[3], hour = 0.0f;
    if (!depth || !ShadowMap(map, size, mapVP, range) || !ShadowWorldCamera(view, proj, minZ, maxZ) ||
        !ShadowSunDirection(sunDir) || !ClientHour(hour) || !EnsureResources(dev))
        return;
    Mul(view, proj, camVP);
    if (!Invert(camVP, inv))
        return;
    const float night = 1.0f + (ss.night * 0.01f - 1.0f) * NightWeight(hour);

    auto* d = dev->lpVtbl;
    IDirect3DSurface9* target = nullptr;
    d->GetRenderTarget(dev, 0, &target);
    if (!target)
        return;
    D3DSURFACE_DESC td = {};
    target->lpVtbl->GetDesc(target, &td);

    // --- save ---------------------------------------------------------------------------------------
    IDirect3DSurface9* oldDS = nullptr;
    d->GetDepthStencilSurface(dev, &oldDS);
    g_sb->lpVtbl->Capture(g_sb);
    DWORD saved[kTouchedCount];
    for (int i = 0; i < kTouchedCount; ++i)
        d->GetRenderState(dev, kTouched[i], &saved[i]);
    IDirect3DBaseTexture9*       oldTex0 = nullptr;
    IDirect3DVertexShader9*      oldVS   = nullptr;
    IDirect3DVertexDeclaration9* oldDecl = nullptr;
    DWORD                        oldFVF  = 0;
    d->GetTexture(dev, 0, &oldTex0);
    d->GetVertexShader(dev, &oldVS);
    d->GetVertexDeclaration(dev, &oldDecl);
    d->GetFVF(dev, &oldFVF);

    // --- draw ---------------------------------------------------------------------------------------
    d->SetDepthStencilSurface(dev, nullptr);   // the scene's depth is read, so it cannot be bound
    d->SetRenderState(dev, D3DRS_ZENABLE,           D3DZB_FALSE);
    d->SetRenderState(dev, D3DRS_ZWRITEENABLE,      FALSE);
    d->SetRenderState(dev, D3DRS_ALPHATESTENABLE,   FALSE);
    d->SetRenderState(dev, D3DRS_CULLMODE,          D3DCULL_NONE);
    d->SetRenderState(dev, D3DRS_FOGENABLE,         FALSE);
    d->SetRenderState(dev, D3DRS_STENCILENABLE,     FALSE);
    d->SetRenderState(dev, D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(dev, D3DRS_SRGBWRITEENABLE,   FALSE);
    d->SetRenderState(dev, D3DRS_COLORWRITEENABLE,  D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                                                    D3DCOLORWRITEENABLE_BLUE);
    d->SetRenderState(dev, D3DRS_ALPHABLENDENABLE,  TRUE);   // 2 x modulate: scene x out + out x scene
    d->SetRenderState(dev, D3DRS_SRCBLEND,          D3DBLEND_DESTCOLOR);
    d->SetRenderState(dev, D3DRS_DESTBLEND,         D3DBLEND_SRCCOLOR);
    d->SetRenderState(dev, D3DRS_BLENDOP,           D3DBLENDOP_ADD);
    IDirect3DTexture9* bodyMask = BodyMaskTexture();
    d->SetTexture(dev, 0, reinterpret_cast<IDirect3DBaseTexture9*>(depth));
    d->SetTexture(dev, 1, reinterpret_cast<IDirect3DBaseTexture9*>(map));
    d->SetTexture(dev, 2, reinterpret_cast<IDirect3DBaseTexture9*>(bodyMask ? bodyMask : depth));
    for (DWORD st = 0; st < 3; ++st)
    {
        d->SetSamplerState(dev, st, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        d->SetSamplerState(dev, st, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        d->SetSamplerState(dev, st, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(dev, st, D3DSAMP_SRGBTEXTURE, 0);
        d->SetSamplerState(dev, st, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(dev, st, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    // Off the map reads as far: lit.
    d->SetSamplerState(dev, 1, D3DSAMP_ADDRESSU, D3DTADDRESS_BORDER);
    d->SetSamplerState(dev, 1, D3DSAMP_ADDRESSV, D3DTADDRESS_BORDER);
    d->SetSamplerState(dev, 1, D3DSAMP_BORDERCOLOR, 0xFFFFFFFF);
    d->SetVertexShader(dev, g_vs);
    d->SetPixelShader(dev, g_ps);

    const float span = 2.0f * g_cfg.shadow.depth - 1.0f;   // the map's z range, yards
    float pc[64] = {};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
        {
            pc[r * 4 + c]      = inv.m[r][c];
            pc[20 + r * 4 + c] = mapVP.m[r][c];
        }
    D3DSURFACE_DESC dd = {};
    depth->lpVtbl->GetLevelDesc(depth, 0, &dd);
    pc[16] = minZ; pc[17] = (maxZ - minZ) > 1e-6f ? 1.0f / (maxZ - minZ) : 1.0f;
    pc[18] = 1.0f / dd.Width; pc[19] = 1.0f / dd.Height;
    pc[36] = sunDir[0]; pc[37] = sunDir[1]; pc[38] = sunDir[2]; pc[39] = ss.strength * 0.01f * night;
    pc[40] = view.m[0][2]; pc[41] = view.m[1][2]; pc[42] = view.m[2][2]; pc[43] = view.m[3][2];
    if (fogEnd > fogStart + 1.0f)
    {
        pc[44] = fogStart; pc[45] = 1.0f / (fogEnd - fogStart); pc[46] = 1.0f;
    }
    pc[47] = range * 2.0f / size / span;
    // The bias follows the sun's height: flat against the sun a surface changes depth fast, and the taps reach
    // softness + 1.5 texels. Never under [sunshadows] bias, nor over 20.
    const float horiz   = sqrtf((std::max)(1.0f - sunDir[2] * sunDir[2], 0.0f));
    const float tanSun  = sunDir[2] / (std::max)(horiz, 1e-3f);
    const float biasTex = (std::min)((std::max)(ss.bias, (ss.softness + 1.5f) / (std::max)(tanSun, 0.1f) * 1.2f), 20.0f);
    pc[48] = ss.unitStrength * 0.01f * night;
    pc[49] = biasTex * pc[47];
    pc[50] = 1.0f / size;
    pc[51] = ss.softness;
    pc[52] = ss.unitGap > 0.0f ? span / ss.unitGap : 1e6f;
    pc[53] = span * sunDir[2];
    pc[54] = ss.unitDrop; pc[55] = ss.unitDrop + 3.0f;
    pc[56] = ss.bodyShade * 0.01f;
    pc[57] = bodyMask ? 1.0f : 0.0f;
    pc[58] = ss.sunOffset / span;
    pc[59] = ss.sunOffset;
    UnitColour(ss.shadeColor, &pc[60]); pc[63] = ss.shadeTint;
    d->SetPixelShaderConstantF(dev, 0, pc, 16);

    const float half[4] = { -1.0f / td.Width, 1.0f / td.Height, 0.0f, 0.0f };
    d->SetVertexShaderConstantF(dev, 0, half, 1);
    const ClipVertex q[4] = {
        { -1.0f,  1.0f, 0.0f, 0.0f, 0.0f }, {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f }, {  1.0f, -1.0f, 0.0f, 1.0f, 1.0f },
    };
    d->SetFVF(dev, D3DFVF_XYZ | D3DFVF_TEX1);
    d->DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(ClipVertex));
    for (DWORD st = 0; st < 3; ++st)
        d->SetTexture(dev, st, nullptr);

    // --- restore ------------------------------------------------------------------------------------
    for (int i = 0; i < kTouchedCount; ++i)
        d->SetRenderState(dev, kTouched[i], saved[i]);
    d->SetTexture(dev, 0, oldTex0);
    d->SetVertexShader(dev, oldVS);
    d->SetFVF(dev, oldFVF);
    if (oldDecl)
        d->SetVertexDeclaration(dev, oldDecl);
    d->SetDepthStencilSurface(dev, oldDS);
    g_sb->lpVtbl->Apply(g_sb);
    SafeRelease(oldTex0);
    SafeRelease(oldVS);
    SafeRelease(oldDecl);
    SafeRelease(oldDS);
    target->lpVtbl->Release(target);
}

void SunShadowsReset()
{
    SafeRelease(g_sb);
    SafeRelease(g_vs);
    SafeRelease(g_ps);
    g_shadersTried = false;
}
