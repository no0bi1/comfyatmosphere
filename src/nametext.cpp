// nametext: the names over units' heads, drawn after the effects (2026-12-02, the owner: the names took the volumetric
// light applied to the world).
//
// The client draws the names in the world, after the models and just before it copies the world out: one or a few
// batches of glyph quads, fixed-function (no vertex or pixel shader, format 0x142, a position, a colour and one
// texture coordinate), alpha blended, from the 256 x 256 A4R4G4B4 texture of the client's font, with the depth test
// and the depth writes on. The glyphs then wrote depth, and every pass that rebuilds a pixel's place from the depth
// (the light and fog, the lamps' glow, the sun shadows) took each letter for a surface at the unit's head: fogged,
// lit, shaded, darkened by Night Darkness. The client's own glow blurred them with the world.
//
// So the draw is not forwarded there. Its state is captured in a state block (render states, texture, transforms,
// streams, indices), and the draw is made again by FireRays after every pass, before the first UI draw, on the
// finished image with the world's depth still bound: the names are still hidden by what stands in front of them, and
// nothing has touched them since. A frame the passes do not run in drops them (NameTextFrameEnd).

#define CINTERFACE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <d3d9.h>
#include <vector>

#include "common.h"
#include "config.h"
#include "nametext.h"

namespace
{
    constexpr int kMax = 16;                 // draws kept a frame: the client batches a frame's names in few
    constexpr DWORD kFvf = 0x142;            // D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1

    struct Held
    {
        IDirect3DStateBlock9* sb = nullptr;
        D3DPRIMITIVETYPE prim = D3DPT_TRIANGLELIST;
        INT  baseVertex = 0;
        UINT minIndex = 0, numVertices = 0, startIndex = 0, primCount = 0;
        // The geometry itself, copied when the draw is taken (2026-12-02, flicker): the state block holds the
        // client's vertex and index buffers, not what was in them, and the client reuses those dynamic buffers
        // for later draws before the passes run, so a replay read other data.
        std::vector<BYTE> verts, idx;
        UINT stride = 0;
        D3DFORMAT idxFmt = D3DFMT_INDEX16;
    };

    Held g_held[kMax];
    int  g_count = 0;
    IDirect3DStateBlock9* g_restore = nullptr;   // the state the pass found, put back after the names
    bool g_failed = false;

    template <typename T> void SafeRelease(T*& p)
    {
        if (p) { p->lpVtbl->Release(p); p = nullptr; }
    }

    // The client's font texture: 256 x 256, A4R4G4B4.
    bool FontTexture(IDirect3DDevice9* dev)
    {
        IDirect3DBaseTexture9* tex = nullptr;
        dev->lpVtbl->GetTexture(dev, 0, &tex);
        if (!tex)
            return false;
        bool font = false;
        if (tex->lpVtbl->GetType(tex) == D3DRTYPE_TEXTURE)
        {
            auto* t2 = reinterpret_cast<IDirect3DTexture9*>(tex);
            D3DSURFACE_DESC td = {};
            font = SUCCEEDED(t2->lpVtbl->GetLevelDesc(t2, 0, &td)) && td.Width == 256 && td.Height == 256 &&
                   td.Format == D3DFMT_A4R4G4B4;
        }
        tex->lpVtbl->Release(tex);
        return font;
    }

    // Copy the draw's vertices (rebased to start at 0) and indices out of the client's buffers.
    bool Snapshot(IDirect3DDevice9* dev, Held& h, INT baseVertex, UINT minIndex, UINT numVertices, UINT startIndex,
                  UINT primCount)
    {
        auto* d = dev->lpVtbl;
        IDirect3DVertexBuffer9* vb = nullptr;
        UINT off = 0, stride = 0;
        d->GetStreamSource(dev, 0, &vb, &off, &stride);
        IDirect3DIndexBuffer9* ib = nullptr;
        d->GetIndices(dev, &ib);
        bool ok = false;
        if (vb && ib && stride >= 24 && numVertices && primCount)
        {
            D3DINDEXBUFFER_DESC id = {};
            ib->lpVtbl->GetDesc(ib, &id);
            const UINT isz = id.Format == D3DFMT_INDEX32 ? 4 : 2;
            const UINT nIdx = primCount * 3;
            const INT first = baseVertex + static_cast<INT>(minIndex);
            if (first >= 0 && (id.Format == D3DFMT_INDEX32 || id.Format == D3DFMT_INDEX16) &&
                (startIndex + nIdx) * isz <= id.Size)
            {
                void* pv = nullptr;
                void* pi = nullptr;
                if (SUCCEEDED(vb->lpVtbl->Lock(vb, off + static_cast<UINT>(first) * stride, numVertices * stride, &pv,
                                               D3DLOCK_READONLY)) && pv)
                {
                    h.verts.assign(static_cast<BYTE*>(pv), static_cast<BYTE*>(pv) + numVertices * stride);
                    vb->lpVtbl->Unlock(vb);
                    if (SUCCEEDED(ib->lpVtbl->Lock(ib, startIndex * isz, nIdx * isz, &pi, D3DLOCK_READONLY)) && pi)
                    {
                        h.idx.assign(static_cast<BYTE*>(pi), static_cast<BYTE*>(pi) + nIdx * isz);
                        ib->lpVtbl->Unlock(ib);
                        // Indices were relative to baseVertex; the copy starts at minIndex, so rebase them.
                        ok = true;
                        for (UINT i = 0; i < nIdx && ok; ++i)
                        {
                            if (isz == 2)
                            {
                                WORD* w = reinterpret_cast<WORD*>(h.idx.data()) + i;
                                if (*w < minIndex || *w - minIndex >= numVertices) ok = false; else *w = static_cast<WORD>(*w - minIndex);
                            }
                            else
                            {
                                DWORD* w = reinterpret_cast<DWORD*>(h.idx.data()) + i;
                                if (*w < minIndex || *w - minIndex >= numVertices) ok = false; else *w -= minIndex;
                            }
                        }
                        h.stride = stride;
                        h.idxFmt = id.Format;
                    }
                }
            }
        }
        if (vb) vb->lpVtbl->Release(vb);
        if (ib) ib->lpVtbl->Release(ib);
        return ok;
    }

    bool IsNameText(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim)
    {
        if (prim != D3DPT_TRIANGLELIST)
            return false;
        auto* d = dev->lpVtbl;
        DWORD fvf = 0;
        d->GetFVF(dev, &fvf);
        if (fvf != kFvf)
            return false;
        DWORD blend = 0, src = 0, dst = 0, zen = 0, zw = 0;
        d->GetRenderState(dev, D3DRS_ALPHABLENDENABLE, &blend);
        d->GetRenderState(dev, D3DRS_SRCBLEND, &src);
        d->GetRenderState(dev, D3DRS_DESTBLEND, &dst);
        d->GetRenderState(dev, D3DRS_ZENABLE, &zen);
        d->GetRenderState(dev, D3DRS_ZWRITEENABLE, &zw);
        // Blended with its own alpha, tested against the depth, and writing it (the weather's draws, which share the
        // texture's size and the format, write none).
        if (!blend || src != D3DBLEND_SRCALPHA || dst != D3DBLEND_INVSRCALPHA || !zen || !zw)
            return false;
        IDirect3DPixelShader9* ps = nullptr;
        d->GetPixelShader(dev, &ps);
        if (ps)
        {
            ps->lpVtbl->Release(ps);
            return false;
        }
        return FontTexture(dev);
    }
}

bool NameTextTake(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, INT baseVertex, UINT minIndex, UINT numVertices,
                  UINT startIndex, UINT primCount)
{
    if (g_failed || !g_cfg.master || !g_cfg.nameText || g_count >= kMax || !IsNameText(dev, prim))
        return false;
    auto* d = dev->lpVtbl;
    Held& h = g_held[g_count];
    if (!h.sb && (FAILED(d->CreateStateBlock(dev, D3DSBT_ALL, &h.sb)) || !h.sb))
    {
        Log("nametext: could not make a state block; the names stay in the world");
        g_failed = true;
        return false;
    }
    if (FAILED(h.sb->lpVtbl->Capture(h.sb)))
        return false;
    if (!Snapshot(dev, h, baseVertex, minIndex, numVertices, startIndex, primCount))
        return false;   // could not copy the geometry: the names stay in the world, as before
    h.prim = prim;
    h.baseVertex = baseVertex;
    h.minIndex = minIndex;
    h.numVertices = numVertices;
    h.startIndex = startIndex;
    h.primCount = primCount;
    ++g_count;
    return true;
}

void NameTextDraw(IDirect3DDevice9* dev)
{
    if (g_count == 0)
        return;
    auto* d = dev->lpVtbl;
    const int n = g_count;
    g_count = 0;
    if (g_failed)
        return;
    if (!g_restore && (FAILED(d->CreateStateBlock(dev, D3DSBT_ALL, &g_restore)) || !g_restore))
    {
        Log("nametext: could not make a state block; no names");
        g_failed = true;
        return;
    }
    if (FAILED(g_restore->lpVtbl->Capture(g_restore)))
        return;
    for (int i = 0; i < n; ++i)
    {
        Held& h = g_held[i];
        if (FAILED(h.sb->lpVtbl->Apply(h.sb)))
            continue;
        // As the client drew them, tested against the world's depth, but writing none: the UI is next.
        d->SetRenderState(dev, D3DRS_ZWRITEENABLE, FALSE);
        d->DrawIndexedPrimitiveUP(dev, h.prim, 0, h.numVertices, h.primCount, h.idx.data(), h.idxFmt, h.verts.data(),
                                  h.stride);
    }
    g_restore->lpVtbl->Apply(g_restore);
}

void NameTextFrameEnd()
{
    g_count = 0;
}

void NameTextReset()
{
    for (Held& h : g_held)
        SafeRelease(h.sb);
    SafeRelease(g_restore);
    g_count = 0;
    g_failed = false;
}
