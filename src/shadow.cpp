// shadow: a depth map of the players and NPCs as the sun sees them.
//
// Their model draws are recorded as the client makes them and replayed from the sun into a depth texture over a
// square around the player. A draw is a unit's by what it draws (the model its unit wears, models.cpp) and
// where it stands; what a unit holds or wears as a model of its own stands at its feet.
//
// The client only draws what is in the camera's view, so each caster is kept across frames in absolute world
// coordinates: a unit just out of view still casts. One that moved, left, stealthed, or is in view and was not
// drawn, is dropped.

#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d3d9.h>

#include "client.h"
#include "common.h"
#include "config.h"
#include "models.h"
#include "shadow.h"
#include "sun.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace
{
    const D3DFORMAT kINTZ = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    const D3DFORMAT kNULL = static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L'));

    template <typename T> void SafeRelease(T*& p)
    {
        if (p) { p->lpVtbl->Release(p); p = nullptr; }
    }

    // ---------------------------------------------------------------------------------------------
    // matrices (D3D9: row vectors, v' = v * M)

    void Mul(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out)
    {
        D3DMATRIX r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
        out = r;
    }

    // General 4x4 inverse, in double: the camera's view-projection has a near plane of 0.1 yards.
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

    void Translation(float x, float y, float z, D3DMATRIX& out)
    {
        out = {};
        out.m[0][0] = out.m[1][1] = out.m[2][2] = out.m[3][3] = 1.0f;
        out.m[3][0] = x; out.m[3][1] = y; out.m[3][2] = z;
    }

    // Left-handed look-at and orthographic projection, D3DX's conventions.
    void LookAtLH(const float eye[3], const float at[3], const float up[3], D3DMATRIX& out)
    {
        float z[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
        float zl = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
        for (float& v : z) v /= zl;
        float x[3] = { up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0] };
        float xl = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        for (float& v : x) v /= xl;
        const float y[3] = { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] };
        out = {};
        out.m[0][0] = x[0]; out.m[0][1] = y[0]; out.m[0][2] = z[0];
        out.m[1][0] = x[1]; out.m[1][1] = y[1]; out.m[1][2] = z[1];
        out.m[2][0] = x[2]; out.m[2][1] = y[2]; out.m[2][2] = z[2];
        out.m[3][0] = -(x[0] * eye[0] + x[1] * eye[1] + x[2] * eye[2]);
        out.m[3][1] = -(y[0] * eye[0] + y[1] * eye[1] + y[2] * eye[2]);
        out.m[3][2] = -(z[0] * eye[0] + z[1] * eye[1] + z[2] * eye[2]);
        out.m[3][3] = 1.0f;
    }

    void OrthoLH(float w, float h, float zn, float zf, D3DMATRIX& out)
    {
        out = {};
        out.m[0][0] = 2.0f / w;
        out.m[1][1] = 2.0f / h;
        out.m[2][2] = 1.0f / (zf - zn);
        out.m[3][2] = zn / (zn - zf);
        out.m[3][3] = 1.0f;
    }

    // c2..c5 as the shader reads them (each register one column) <-> the matrix.
    void FromRegisters(const float* c, D3DMATRIX& m)
    {
        for (int col = 0; col < 4; ++col)
            for (int row = 0; row < 4; ++row)
                m.m[row][col] = c[col * 4 + row];
    }
    void ToRegisters(const D3DMATRIX& m, float* c)
    {
        for (int col = 0; col < 4; ++col)
            for (int row = 0; row < 4; ++row)
                c[col * 4 + row] = m.m[row][col];
    }

    // ---------------------------------------------------------------------------------------------
    // one model draw

    struct Rec
    {
        bool                         indexed;
        D3DPRIMITIVETYPE             prim;
        INT                          baseVertex;
        UINT                         minIndex, numVertices, startIndex, primCount;
        IDirect3DVertexShader9*      vs;
        IDirect3DVertexDeclaration9* decl;
        IDirect3DVertexBuffer9*      vb;
        UINT                         vbOffset, vbStride;
        IDirect3DIndexBuffer9*       ib;
        IDirect3DBaseTexture9*       tex0;
        DWORD                        alphaTest, alphaRef, alphaFunc;
        size_t                       consts;      // offset of the constants snapshot in g_constPool
        UINT                         nregs;       // ...and how many registers it holds
        float                        minZ, maxZ;  // the viewport's depth slice
    };

    std::vector<Rec>   g_frame;
    std::vector<float> g_constPool;
    float              g_mirror[256 * 4];   // the vertex-shader constants as the client last set them
    bool               g_mirrorValid = false;
    bool               g_recording   = false;
    UINT               g_maxSinceDraw = 0;  // the highest register uploaded since the last recorded model draw
    UINT               g_lastOwn = 34;      // what the last model draw's own uploads reached
    constexpr size_t   kMaxFrame = 6000;

    void ReleaseRec(Rec& r)
    {
        SafeRelease(r.vs);
        SafeRelease(r.decl);
        SafeRelease(r.vb);
        SafeRelease(r.ib);
        SafeRelease(r.tex0);
    }

    void ReleaseFrame()
    {
        for (Rec& r : g_frame)
            ReleaseRec(r);
        g_frame.clear();
        g_constPool.clear();
    }

    UINT RecVertices(const Rec& r)
    {
        D3DVERTEXBUFFER_DESC d = {};
        return r.vbStride && SUCCEEDED(r.vb->lpVtbl->GetDesc(r.vb, &d)) ? d.Size / r.vbStride : 0;
    }

    unsigned long long ModelKey(const void* vb, const void* vs)
    {
        return (static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vb)) << 32) |
               static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vs));
    }

    // ---------------------------------------------------------------------------------------------
    // the world's depth slice and camera, by vote

    struct Slice   { float minZ, maxZ; UINT votes; };
    struct CamVote { D3DMATRIX view, proj; UINT votes; float minZ, maxZ; };
    Slice     g_slices[8];
    int       g_sliceCount = 0;
    CamVote   g_cams[8];
    int       g_camCount = 0;
    float     g_worldMinZ = 0.0f, g_worldMaxZ = 1.0f;
    D3DMATRIX g_worldView = {}, g_worldProj = {};
    bool      g_haveWorldCam = false;

    void VoteSlice(float minZ, float maxZ)
    {
        for (int i = 0; i < g_sliceCount; ++i)
            if (g_slices[i].minZ == minZ && g_slices[i].maxZ == maxZ) { ++g_slices[i].votes; return; }
        if (g_sliceCount < 8)
            g_slices[g_sliceCount++] = { minZ, maxZ, 1 };
    }

    void VoteCamera(const D3DMATRIX& view, const D3DMATRIX& proj, float minZ, float maxZ)
    {
        for (int i = 0; i < g_camCount; ++i)
            if (g_cams[i].proj.m[2][2] == proj.m[2][2] && g_cams[i].proj.m[3][2] == proj.m[3][2] &&
                g_cams[i].proj.m[0][0] == proj.m[0][0])
            {
                ++g_cams[i].votes;
                g_cams[i].view = view;
                return;
            }
        if (g_camCount < 8)
            g_cams[g_camCount++] = { view, proj, 1, minZ, maxZ };
    }

    bool SameCamera(const D3DMATRIX& a, const D3DMATRIX& b)
    {
        return a.m[0][0] == b.m[0][0] && a.m[2][2] == b.m[2][2] && a.m[3][2] == b.m[3][2];
    }

    void SettleVotes()
    {
        if (g_sliceCount)
        {
            // The world's slice starts at 0; the sky and the far scenery come after it (0.94..1 here).
            // By votes alone, looking level toward the sun, the far terrain drawn in the sky's slice
            // outnumbered the world's draws: every world pixel was then rebuilt at the near plane, and the
            // sun shadows turned the whole view to shade (2026-09-29). So the slice from 0 is the world's
            // when it has a few draws; the most votes only when none starts there.
            // Even one draw will do: tilting the camera up to the sky left fewer than 8 world draws at
            // times, the sky's slice won again, and the view went dark. With no slice from 0 at all this
            // frame, the world's slice stays what it was; the most votes decide only before any is known.
            // The slice in use stays while it has a draw this frame, and else the one from 0 with the most draws
            // (2026-10-14, the owner: a flash of all the light at each druid form change). A model change has the
            // client draw the portrait again, before the world, into a slice of its own from 0 (0..1). The first
            // slice from 0 won then: every pixel was rebuilt with the wrong depth range for that frame, and the sun
            // shadows and the light turned all shade or all sun.
            static bool known = false;
            const Slice* best = nullptr;
            for (int i = 0; i < g_sliceCount; ++i)
                if (g_slices[i].minZ == 0.0f && g_slices[i].votes >= 1)
                {
                    if (known && g_slices[i].minZ == g_worldMinZ && g_slices[i].maxZ == g_worldMaxZ)
                    {
                        best = &g_slices[i];
                        break;
                    }
                    if (!best || g_slices[i].votes > best->votes)
                        best = &g_slices[i];
                }
            if (!best && !known)
            {
                best = &g_slices[0];
                for (int i = 1; i < g_sliceCount; ++i)
                    if (g_slices[i].votes > best->votes) best = &g_slices[i];
            }
            if (best)
            {
                g_worldMinZ = best->minZ;
                g_worldMaxZ = best->maxZ;
                known = known || best->minZ == 0.0f;
            }
        }
        if (g_camCount)
        {
            // Only cameras used inside the world's own depth slice can be the world's: the far horizon
            // draws with a camera of its own (near 467, far 2112 here) and its own slice. Letting it win
            // a frame's vote re-expressed every cached caster through the wrong camera, which filled the
            // shadow map with misplaced casters.
            const CamVote* best = nullptr;
            for (int i = 0; i < g_camCount; ++i)
            {
                if (g_cams[i].minZ != g_worldMinZ || g_cams[i].maxZ != g_worldMaxZ)
                    continue;
                if (!best || g_cams[i].votes > best->votes)
                    best = &g_cams[i];
            }
            // And a frame where the world draws thin out must not flip it either: the camera in use stays
            // unless another takes twice its votes.
            if (best && g_haveWorldCam)
                for (int i = 0; i < g_camCount; ++i)
                    if (SameCamera(g_cams[i].proj, g_worldProj) && g_cams[i].votes * 2 >= best->votes)
                    {
                        best = &g_cams[i];
                        break;
                    }
            if (best)
            {
            g_worldView = best->view;
            g_worldProj = best->proj;
            g_haveWorldCam = true;
            }
        }
        g_sliceCount = 0;
        g_camCount   = 0;
    }

    // ---------------------------------------------------------------------------------------------
    // the units

    constexpr float kUnitModelReach = 8.0f;   // yards from the unit: a Charger's parts place 2 to 2.7 yards off
    ClientUnit g_units[512];
    int        g_unitCount = 0;

    bool Wears(const ClientUnit& u, UINT verts)
    {
        for (const unsigned display : { u.display, u.mount })
        {
            const std::vector<uint32_t>* views = display ? CreatureModelViews(display) : nullptr;
            if (views && std::find(views->begin(), views->end(), verts) != views->end())
                return true;
        }
        return false;
    }

    // Whether a model at pos is a unit's that casts a shadow: the nearest unit wearing it, or, for a model no
    // unit wears (a weapon, a helmet), a unit standing under it. Not a stealthed unit's, a corpse's or a ghost's
    // own player.
    bool CastingUnit(const float pos[3], UINT verts)
    {
        float best = kUnitModelReach * kUnitModelReach;
        const ClientUnit* wearer = nullptr;
        const ClientUnit* under  = nullptr;
        for (int i = 0; i < g_unitCount; ++i)
        {
            const ClientUnit& u = g_units[i];
            const float dx = pos[0] - u.pos[0], dy = pos[1] - u.pos[1], dz = pos[2] - u.pos[2];
            const float d2 = dx * dx + dy * dy;
            if (d2 >= kUnitModelReach * kUnitModelReach || dz < -kUnitModelReach || dz > kUnitModelReach)
                continue;
            if (d2 < best && Wears(u, verts))
            {
                best = d2;
                wearer = &u;
            }
            else if (d2 < 0.25f && dz > -4.0f && dz < 4.0f)
                under = &u;
        }
        const ClientUnit* u = wearer ? wearer : under;
        return u && !u->stealthed && !(u->self && u->dead);
    }

    // ---------------------------------------------------------------------------------------------
    // the casters

    struct Caster
    {
        Rec                rec;        // references owned by the caster
        D3DMATRIX          absolute;   // bones -> absolute world
        std::vector<float> consts;
        float              pos[3];     // its first bone, absolute
        bool               seen;       // drawn this frame
        bool               moved;      // has moved since it was first drawn
    };

    std::vector<Caster> g_casters;
    // The casters' models, by vertex buffer and shader: the body mark asks about each draw as the client makes
    // it, so a unit that has just come into view is marked a frame late.
    std::unordered_set<unsigned long long> g_unitModels;
    constexpr float kMatchRadius = 3.0f;   // yards a draw may be from a caster and still be it

    bool SameDraw(const Rec& a, const Rec& b)
    {
        return a.vb == b.vb && a.ib == b.ib && a.vs == b.vs && a.baseVertex == b.baseVertex && a.minIndex == b.minIndex &&
               a.numVertices == b.numVertices && a.startIndex == b.startIndex && a.primCount == b.primCount;
    }

    void Merge(const D3DMATRIX& camVP, const D3DMATRIX& camVPInv, const float cam[3])
    {
        D3DMATRIX toAbs, camOut;
        Translation(cam[0], cam[1], cam[2], toAbs);
        Mul(camVPInv, toAbs, camOut);   // camera clip -> absolute world
        g_unitCount = ClientUnitList(g_units, 512);
        for (Caster& c : g_casters)
            c.seen = false;

        for (Rec& r : g_frame)
        {
            // The sky and the far horizon have cameras and depth slices of their own.
            if (r.minZ != g_worldMinZ || r.maxZ != g_worldMaxZ)
            {
                ReleaseRec(r);
                continue;
            }
            const float* consts = &g_constPool[r.consts];
            D3DMATRIX m, absolute;
            FromRegisters(consts + 2 * 4, m);
            Mul(m, camOut, absolute);
            float pos[3];
            for (int j = 0; j < 3; ++j)
                pos[j] = consts[31 * 4 + 3] * absolute.m[0][j] + consts[32 * 4 + 3] * absolute.m[1][j] +
                         consts[33 * 4 + 3] * absolute.m[2][j] + absolute.m[3][j];
            if (!CastingUnit(pos, RecVertices(r)))
            {
                ReleaseRec(r);
                continue;
            }
            Caster* best = nullptr;
            float bestD2 = kMatchRadius * kMatchRadius;
            for (Caster& c : g_casters)
            {
                if (c.seen || !SameDraw(c.rec, r))
                    continue;
                const float dx = c.pos[0] - pos[0], dy = c.pos[1] - pos[1], dz = c.pos[2] - pos[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 <= bestD2)
                {
                    bestD2 = d2;
                    best = &c;
                }
            }
            if (!best)
            {
                g_casters.push_back({});
                best = &g_casters.back();
                best->moved = false;
            }
            else
            {
                best->moved = best->moved || bestD2 > 0.3f * 0.3f;
                ReleaseRec(best->rec);
            }
            best->rec = r;                    // the caster takes over the references
            best->absolute = absolute;
            best->consts.assign(consts, consts + r.nregs * 4);
            memcpy(best->pos, pos, sizeof(pos));
            best->seen = true;
        }
        g_frame.clear();
        g_constPool.clear();

        // Drop what was not drawn and cannot be kept.
        const float reach = g_cfg.shadow.range + 20.0f;
        float player[3] = {};
        const bool havePlayer = ClientPlayer(player);
        g_unitModels.clear();
        for (size_t i = 0; i < g_casters.size();)
        {
            Caster& c = g_casters[i];
            bool keep = c.seen;
            if (!keep && !c.moved)
            {
                const float rel[3] = { c.pos[0] - cam[0], c.pos[1] - cam[1], c.pos[2] - cam[2] };
                float clip[4];
                for (int j = 0; j < 4; ++j)
                    clip[j] = rel[0] * camVP.m[0][j] + rel[1] * camVP.m[1][j] + rel[2] * camVP.m[2][j] + camVP.m[3][j];
                const bool inView = clip[3] > 0.0f && fabsf(clip[0]) < 0.9f * clip[3] && fabsf(clip[1]) < 0.9f * clip[3];
                const float dx = c.pos[0] - player[0], dy = c.pos[1] - player[1];
                keep = !inView && havePlayer && dx * dx + dy * dy < reach * reach &&
                       CastingUnit(c.pos, RecVertices(c.rec));
            }
            if (keep)
            {
                g_unitModels.insert(ModelKey(c.rec.vb, c.rec.vs));
                ++i;
                continue;
            }
            ReleaseRec(c.rec);
            if (i + 1 < g_casters.size())
                c = std::move(g_casters.back());
            g_casters.pop_back();
        }
    }

    // ---------------------------------------------------------------------------------------------
    // the map

    IDirect3DTexture9*    g_tex    = nullptr;
    IDirect3DSurface9*    g_surf   = nullptr;
    IDirect3DSurface9*    g_colour = nullptr;
    IDirect3DStateBlock9* g_sb     = nullptr;
    int                   g_size   = 0;
    float                 g_range  = 0.0f;
    D3DMATRIX             g_shadowVP = {};
    bool                  g_valid  = false;
    bool                  g_failed = false;

    void ReleaseResources()
    {
        SafeRelease(g_surf);
        SafeRelease(g_tex);
        SafeRelease(g_colour);
        SafeRelease(g_sb);
        g_size = 0;
        g_valid = false;
    }

    bool EnsureResources(IDirect3DDevice9* dev, int size)
    {
        if (g_tex && g_size == size)
            return true;
        ReleaseResources();
        auto* d = dev->lpVtbl;
        HRESULT hr = d->CreateTexture(dev, size, size, 1, D3DUSAGE_DEPTHSTENCIL, kINTZ, D3DPOOL_DEFAULT, &g_tex, nullptr);
        if (SUCCEEDED(hr))
            hr = g_tex->lpVtbl->GetSurfaceLevel(g_tex, 0, &g_surf);
        // The NULL format is a render target that takes no memory.
        if (SUCCEEDED(hr))
            hr = d->CreateRenderTarget(dev, size, size, kNULL, D3DMULTISAMPLE_NONE, 0, FALSE, &g_colour, nullptr);
        if (SUCCEEDED(hr))
            hr = d->CreateStateBlock(dev, D3DSBT_ALL, &g_sb);
        if (FAILED(hr))
        {
            Log("shadow: could not create the %dx%d depth map (hr=0x%08X)", size, size, hr);
            ReleaseResources();
            return false;
        }
        g_size = size;
        Log("shadow: %dx%d map ready", size, size);
        return true;
    }

    const D3DRENDERSTATETYPE kTouched[] = {
        D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHABLENDENABLE, D3DRS_CULLMODE, D3DRS_FOGENABLE,
        D3DRS_LIGHTING, D3DRS_STENCILENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRGBWRITEENABLE,
        D3DRS_ALPHATESTENABLE, D3DRS_ALPHAREF, D3DRS_ALPHAFUNC, D3DRS_CLIPPLANEENABLE, D3DRS_DEPTHBIAS,
        D3DRS_SLOPESCALEDEPTHBIAS, D3DRS_FILLMODE, D3DRS_CLIPPING,
    };
    constexpr int kTouchedCount = sizeof(kTouched) / sizeof(kTouched[0]);

    void Replay(IDirect3DDevice9* dev, const float cam[3])
    {
        const ShadowSettings& s = g_cfg.shadow;
        g_valid = false;
        float sunDir[3], player[3];
        if (g_casters.empty() || !ShadowSunDirection(sunDir) || !ClientPlayer(player) || !EnsureResources(dev, s.size))
            return;

        // The sun's camera, camera-relative, centred on the player.
        const float centre[3] = { player[0] - cam[0], player[1] - cam[1], player[2] - cam[2] };
        const float eye[3] = { centre[0] + sunDir[0] * s.depth, centre[1] + sunDir[1] * s.depth,
                               centre[2] + sunDir[2] * s.depth };
        const float up[3]  = { 0.0f, 0.0f, 1.0f };
        const float upX[3] = { 1.0f, 0.0f, 0.0f };
        D3DMATRIX sunView, sunProj;
        LookAtLH(eye, centre, fabsf(sunDir[2]) > 0.99f ? upX : up, sunView);
        OrthoLH(s.range * 2.0f, s.range * 2.0f, 1.0f, s.depth * 2.0f, sunProj);
        // Held on whole texels of a grid fixed in the world, so shadow edges do not hop as you walk. Where the
        // world's origin lands in clip space is kept on a whole texel, worked out in doubles (cam is thousands
        // of yards out).
        const double texelClip = 2.0 / s.size;
        for (int a = 0; a < 2; ++a)
        {
            const double viewAt = -(static_cast<double>(cam[0]) * sunView.m[0][a] +
                                    static_cast<double>(cam[1]) * sunView.m[1][a] +
                                    static_cast<double>(cam[2]) * sunView.m[2][a]) + sunView.m[3][a];
            const double clipAt = viewAt * sunProj.m[a][a] + sunProj.m[3][a];
            sunProj.m[3][a] += static_cast<float>(floor(clipAt / texelClip + 0.5) * texelClip - clipAt);
        }
        Mul(sunView, sunProj, g_shadowVP);
        g_range = s.range;
        D3DMATRIX fromAbs, absToSun;
        Translation(-cam[0], -cam[1], -cam[2], fromAbs);
        Mul(fromAbs, g_shadowVP, absToSun);

        auto* d = dev->lpVtbl;
        IDirect3DSurface9 *oldRT = nullptr, *oldDS = nullptr;
        d->GetRenderTarget(dev, 0, &oldRT);
        d->GetDepthStencilSurface(dev, &oldDS);
        g_sb->lpVtbl->Capture(g_sb);
        DWORD saved[kTouchedCount];
        for (int i = 0; i < kTouchedCount; ++i)
            d->GetRenderState(dev, kTouched[i], &saved[i]);
        IDirect3DBaseTexture9*       oldTex0 = nullptr;
        IDirect3DVertexShader9*      oldVS   = nullptr;
        IDirect3DVertexDeclaration9* oldDecl = nullptr;
        DWORD                        oldFVF  = 0;
        IDirect3DVertexBuffer9*      oldVB   = nullptr;
        UINT                         oldOff = 0, oldStride = 0;
        d->GetTexture(dev, 0, &oldTex0);
        d->GetVertexShader(dev, &oldVS);
        d->GetVertexDeclaration(dev, &oldDecl);
        d->GetFVF(dev, &oldFVF);
        d->GetStreamSource(dev, 0, &oldVB, &oldOff, &oldStride);

        d->SetRenderTarget(dev, 0, g_colour);
        d->SetDepthStencilSurface(dev, g_surf);
        d->Clear(dev, 0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
        d->SetRenderState(dev, D3DRS_ZENABLE,             D3DZB_TRUE);
        d->SetRenderState(dev, D3DRS_ZWRITEENABLE,        TRUE);
        d->SetRenderState(dev, D3DRS_ZFUNC,               D3DCMP_LESSEQUAL);
        d->SetRenderState(dev, D3DRS_ALPHABLENDENABLE,    FALSE);
        d->SetRenderState(dev, D3DRS_CULLMODE,            D3DCULL_NONE);
        d->SetRenderState(dev, D3DRS_FOGENABLE,           FALSE);
        d->SetRenderState(dev, D3DRS_LIGHTING,            FALSE);
        d->SetRenderState(dev, D3DRS_STENCILENABLE,       FALSE);
        d->SetRenderState(dev, D3DRS_SCISSORTESTENABLE,   FALSE);
        d->SetRenderState(dev, D3DRS_COLORWRITEENABLE,    0);
        d->SetRenderState(dev, D3DRS_SRGBWRITEENABLE,     FALSE);
        d->SetRenderState(dev, D3DRS_CLIPPLANEENABLE,     0);
        d->SetRenderState(dev, D3DRS_DEPTHBIAS,           0);
        d->SetRenderState(dev, D3DRS_SLOPESCALEDEPTHBIAS, 0);
        d->SetRenderState(dev, D3DRS_FILLMODE,            D3DFILL_SOLID);
        d->SetRenderState(dev, D3DRS_CLIPPING,            TRUE);
        d->SetPixelShader(dev, nullptr);
        // Alpha for the test comes straight from the texture: hair and cloaks keep their shapes.
        d->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1);
        d->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(dev, 0, D3DTSS_COLOROP,   D3DTOP_SELECTARG1);
        d->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(dev, 0, D3DTSS_TEXCOORDINDEX, 0);
        d->SetTextureStageState(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        d->SetTextureStageState(dev, 1, D3DTSS_COLOROP,   D3DTOP_DISABLE);
        d->SetTextureStageState(dev, 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE);
        d->SetStreamSourceFreq(dev, 0, 1);

        for (Caster& c : g_casters)
        {
            const Rec& r = c.rec;
            D3DMATRIX m;
            Mul(c.absolute, absToSun, m);
            ToRegisters(m, &c.consts[2 * 4]);
            d->SetVertexShader(dev, r.vs);
            d->SetVertexDeclaration(dev, r.decl);
            d->SetStreamSource(dev, 0, r.vb, r.vbOffset, r.vbStride);
            d->SetIndices(dev, r.ib);
            d->SetTexture(dev, 0, r.tex0);
            d->SetRenderState(dev, D3DRS_ALPHATESTENABLE, r.alphaTest);
            d->SetRenderState(dev, D3DRS_ALPHAREF, r.alphaRef);
            d->SetRenderState(dev, D3DRS_ALPHAFUNC, r.alphaFunc);
            d->SetVertexShaderConstantF(dev, 0, c.consts.data(), r.nregs);
            if (r.indexed)
                d->DrawIndexedPrimitive(dev, r.prim, r.baseVertex, r.minIndex, r.numVertices, r.startIndex, r.primCount);
            else
                d->DrawPrimitive(dev, r.prim, r.baseVertex, r.primCount);
        }

        for (int i = 0; i < kTouchedCount; ++i)
            d->SetRenderState(dev, kTouched[i], saved[i]);
        d->SetTexture(dev, 0, oldTex0);
        d->SetVertexShader(dev, oldVS);
        d->SetFVF(dev, oldFVF);
        if (oldDecl)
            d->SetVertexDeclaration(dev, oldDecl);
        d->SetStreamSource(dev, 0, oldVB, oldOff, oldStride);
        d->SetRenderTarget(dev, 0, oldRT);
        d->SetDepthStencilSurface(dev, oldDS);
        g_sb->lpVtbl->Apply(g_sb);
        SafeRelease(oldRT);
        SafeRelease(oldDS);
        SafeRelease(oldTex0);
        SafeRelease(oldVS);
        SafeRelease(oldDecl);
        SafeRelease(oldVB);
        g_valid = true;
    }
}

void ShadowRecordConstants(UINT reg, const float* data, UINT count)
{
    // The mirror follows every client upload, recording or not, so a snapshot is right whenever taken.
    if (!g_mirrorValid || !data || reg >= 256)
        return;
    if (reg + count > 256)
        count = 256 - reg;
    memcpy(&g_mirror[reg * 4], data, count * 4 * sizeof(float));
    g_maxSinceDraw = (std::max)(g_maxSinceDraw, reg + count);
}

void ShadowRecordDraw(IDirect3DDevice9* dev, bool indexed, D3DPRIMITIVETYPE prim, INT baseVertex, UINT minIndex,
                      UINT numVertices, UINT startIndex, UINT primCount)
{
    if (!g_recording)
        return;
    auto* d = dev->lpVtbl;
    if (!g_mirrorValid)
    {
        d->GetVertexShaderConstantF(dev, 0, g_mirror, 256);
        g_mirrorValid = true;
    }

    // Opaque, depth-writing world geometry only.
    DWORD zen = 0, zw = 0, blend = 1;
    d->GetRenderState(dev, D3DRS_ZENABLE, &zen);
    d->GetRenderState(dev, D3DRS_ZWRITEENABLE, &zw);
    d->GetRenderState(dev, D3DRS_ALPHABLENDENABLE, &blend);
    if (!zen || !zw || blend)
        return;
    // Not into a viewport smaller than half the back buffer each way: the portrait in the player frame is drawn
    // again at a model change, before the world, and its draws would win the depth slice's vote.
    D3DVIEWPORT9 vp = {};
    d->GetViewport(dev, &vp);
    {
        IDirect3DSurface9* bb = nullptr;
        D3DSURFACE_DESC bd = {};
        if (SUCCEEDED(d->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
        {
            bb->lpVtbl->GetDesc(bb, &bd);
            bb->lpVtbl->Release(bb);
        }
        if (vp.Width * 2 < bd.Width || vp.Height * 2 < bd.Height)
            return;
    }
    VoteSlice(vp.MinZ, vp.MaxZ);

    Rec r = {};
    d->GetVertexShader(dev, &r.vs);
    if (!r.vs)
    {
        // Terrain and buildings: they give the world's camera.
        D3DMATRIX view, proj;
        d->GetTransform(dev, D3DTS_VIEW, &view);
        d->GetTransform(dev, D3DTS_PROJECTION, &proj);
        VoteCamera(view, proj, vp.MinZ, vp.MaxZ);
        return;
    }
    d->GetStreamSource(dev, 0, &r.vb, &r.vbOffset, &r.vbStride);
    D3DVERTEXBUFFER_DESC vd = {};
    if (r.vb)
        r.vb->lpVtbl->GetDesc(r.vb, &vd);
    // Dynamic buffers are skipped: the client re-fills them mid-frame.
    if (!r.vb || (vd.Usage & D3DUSAGE_DYNAMIC) || g_frame.size() >= kMaxFrame)
    {
        ReleaseRec(r);
        return;
    }
    r.indexed = indexed; r.prim = prim; r.baseVertex = baseVertex; r.minIndex = minIndex;
    r.numVertices = numVertices; r.startIndex = startIndex; r.primCount = primCount;
    r.minZ = vp.MinZ; r.maxZ = vp.MaxZ;
    d->GetVertexDeclaration(dev, &r.decl);
    if (indexed)
        d->GetIndices(dev, &r.ib);
    d->GetTexture(dev, 0, &r.tex0);
    d->GetRenderState(dev, D3DRS_ALPHATESTENABLE, &r.alphaTest);
    d->GetRenderState(dev, D3DRS_ALPHAREF, &r.alphaRef);
    d->GetRenderState(dev, D3DRS_ALPHAFUNC, &r.alphaFunc);
    // A model's bones are uploaded just before it is drawn, so the uploads since the last model draw reach as
    // far as this one uses. With none (the same model drawn again), the last one's reach.
    r.nregs = g_maxSinceDraw >= 34 ? g_maxSinceDraw : g_lastOwn;
    g_lastOwn = r.nregs;
    g_maxSinceDraw = 0;
    r.consts = g_constPool.size();
    g_constPool.insert(g_constPool.end(), g_mirror, g_mirror + r.nregs * 4);
    g_frame.push_back(r);
}

void ShadowSetRecording(bool recording)
{
    g_recording = recording && !g_failed;
}

void ShadowWorldEnded(IDirect3DDevice9* dev)
{
    g_recording = false;
    SettleVotes();
    D3DMATRIX camVP, inv;
    float cam[3];
    Mul(g_worldView, g_worldProj, camVP);
    if (!g_haveWorldCam || !ClientCamera(cam) || !Invert(camVP, inv))
    {
        ReleaseFrame();
        g_valid = false;
        return;
    }
    Merge(camVP, inv, cam);
    Replay(dev, cam);
}

void ShadowFrameEnd()
{
    ReleaseFrame();
}

bool ShadowMap(IDirect3DTexture9*& tex, int& size, D3DMATRIX& camRelToShadowClip, float& range)
{
    if (!g_valid)
        return false;
    tex = g_tex;
    size = g_size;
    camRelToShadowClip = g_shadowVP;
    range = g_range;
    return true;
}

bool ShadowWorldCamera(D3DMATRIX& view, D3DMATRIX& proj, float& minZ, float& maxZ)
{
    if (!g_haveWorldCam)
        return false;
    view = g_worldView;
    proj = g_worldProj;
    minZ = g_worldMinZ;
    maxZ = g_worldMaxZ;
    return true;
}

bool ShadowIsUnitDraw(IDirect3DDevice9* dev)
{
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT offset = 0, stride = 0;
    dev->lpVtbl->GetVertexShader(dev, &vs);
    if (vs)
        dev->lpVtbl->GetStreamSource(dev, 0, &vb, &offset, &stride);
    const bool unit = vb && g_unitModels.count(ModelKey(vb, vs)) != 0;
    SafeRelease(vb);
    SafeRelease(vs);
    return unit;
}

void ShadowReset()
{
    ReleaseFrame();
    for (Caster& c : g_casters)
        ReleaseRec(c.rec);
    g_casters.clear();
    g_unitModels.clear();
    ReleaseResources();
    g_mirrorValid = false;
    g_haveWorldCam = false;
}
