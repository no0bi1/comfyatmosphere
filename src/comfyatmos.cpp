// comfyatmos: sun shadows of players and NPCs for the 1.12 client.
//
// Loaded by VanillaFixes from dlls.txt, attaches by patching DXVK's shared IDirect3DDevice9 vtable in place
// (found through a throwaway device of our own). This file holds the hooks and finds, in each frame, where the
// world ends and where the UI begins:
//   during the world   the client's model draws are recorded (shadow.cpp) and the units marked (bodymask.cpp)
//   at the world's end the units are replayed from the sun, and the depth and mask are made readable
//   before the UI      the shadows are laid on the frame (sunshadows.cpp)

#define CINTERFACE // C-style IDirect3DDevice9Vtbl, so slots are patched by name, not by index
#define WIN32_LEAN_AND_MEAN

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

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace
{
    wchar_t g_iniPath[MAX_PATH] = {};
    wchar_t g_logPath[MAX_PATH] = {};

    // The attach thread and the render thread both log; one lock keeps lines whole.
    CRITICAL_SECTION g_lock;
}

void Log(const char* fmt, ...)
{
    if (!g_cfg.log)
        return;
    EnterCriticalSection(&g_lock);
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath, L"a") == 0 && f)
    {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
    LeaveCriticalSection(&g_lock);
}

double Now()
{
    static double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * inv;
}

FARPROC CompilerProc(const char* name)
{
    static HMODULE comp = LoadLibraryA("d3dcompiler_47.dll");
    return comp ? GetProcAddress(comp, name) : nullptr;
}

namespace
{
    // Fewer draws than this, all of them sky, and a switch to 2D is the one the client makes at the top of a frame.
    constexpr unsigned kMinWorldDraws = 16;

    using PresentFn       = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
    using ResetFn         = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
    using BeginSceneFn    = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
    using SetDSFn         = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DSurface9*);
    using SetRSFn         = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DRENDERSTATETYPE, DWORD);
    using SetTransformFn  = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DTRANSFORMSTATETYPE, const D3DMATRIX*);
    using SetRTFn         = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
    using StretchRectFn   = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*,
                                                        IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
    using SetVSConstFFn   = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, const float*, UINT);
    using DrawPrimFn      = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
    using DrawIdxPrimFn   = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
    using DrawPrimUPFn    = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
    using DrawIdxPrimUPFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT,
                                                        const void*, D3DFORMAT, const void*, UINT);

    PresentFn       g_oPresent       = nullptr;
    ResetFn         g_oReset         = nullptr;
    BeginSceneFn    g_oBeginScene    = nullptr;
    SetDSFn         g_oSetDS         = nullptr;
    SetRSFn         g_oSetRS         = nullptr;
    SetTransformFn  g_oSetTransform  = nullptr;
    SetRTFn         g_oSetRT         = nullptr;
    StretchRectFn   g_oStretchRect   = nullptr;
    SetVSConstFFn   g_oSetVSConstF   = nullptr;
    DrawPrimFn      g_oDrawPrim      = nullptr;
    DrawIdxPrimFn   g_oDrawIdxPrim   = nullptr;
    DrawPrimUPFn    g_oDrawPrimUP    = nullptr;
    DrawIdxPrimUPFn g_oDrawIdxPrimUP = nullptr;

    IDirect3DDevice9*  g_seenDev = nullptr;   // compared only
    bool               g_inPass  = false;     // our own calls: the hooks pass them straight through

    // This frame.
    unsigned           g_frameDraws = 0;
    bool               g_skyPhase   = true;   // until the first depth-writing draw outside the portrait
    bool               g_worldEnded = false;
    bool               g_armed      = false;  // the shadows wait for the first UI draw
    bool               g_drawn      = false;  // and have had it
    IDirect3DSurface9* g_bbArmed    = nullptr;   // the back buffer when armed; compared only

    IDirect3DSurface9* g_worldRt   = nullptr;    // the world's render target; compared only
    bool               g_lastPersp = false;
    float              g_fogStart = 0.0f, g_fogEnd = 0.0f;           // as the client set them last
    float              g_worldFogStart = 0.0f, g_worldFogEnd = 0.0f; // the world's: the client parks them for the UI

    void Forget()
    {
        g_worldRt    = nullptr;
        g_worldEnded = g_armed = g_drawn = false;
        g_fogStart = g_fogEnd = g_worldFogStart = g_worldFogEnd = 0.0f;
    }

    // The client can let its device go and make a new one with no Reset (changing the resolution does it), and
    // everything made on the old one has to go.
    void CheckDevice(IDirect3DDevice9* dev)
    {
        if (dev == g_seenDev)
            return;
        if (g_seenDev)
        {
            Log("device changed from %p to %p", g_seenDev, dev);
            DepthReset(nullptr);
            ShadowReset();
            SunShadowsReset();
            BodyMaskReset();
            Forget();
        }
        g_seenDev = dev;
    }

    // Enough of the world drawn for a switch to 2D, a render target switch or a copy to be where it ends.
    bool WorldBegun()
    {
        return g_frameDraws >= kMinWorldDraws || !g_skyPhase;
    }

    void WorldEnded(IDirect3DDevice9* dev)
    {
        if (g_worldEnded)
            return;
        g_worldEnded = true;
        IDirect3DSurface9* rt = nullptr;
        dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
        g_worldRt = rt;
        if (rt) rt->lpVtbl->Release(rt);
        if (!g_cfg.enabled)
            return;
        g_inPass = true;
        BodyMarkWorldEnded(dev);   // the mask, from the stencil, before anything is rebound
        DepthWorldEnded(dev);
        ShadowWorldEnded(dev);
        g_inPass = false;
    }

    void DrawShadows(IDirect3DDevice9* dev)
    {
        g_armed = false;
        g_drawn = true;
        g_inPass = true;
        // The whole target: the first UI draw can be the portrait, with a viewport of the portrait's box.
        D3DVIEWPORT9 oldVp = {};
        dev->lpVtbl->GetViewport(dev, &oldVp);
        IDirect3DSurface9* rt = nullptr;
        dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
        if (rt)
        {
            D3DSURFACE_DESC rd = {};
            rt->lpVtbl->GetDesc(rt, &rd);
            const D3DVIEWPORT9 full = { 0, 0, rd.Width, rd.Height, 0.0f, 1.0f };
            dev->lpVtbl->SetViewport(dev, &full);
            rt->lpVtbl->Release(rt);
        }
        if (g_cfg.enabled)
            SunShadowsDraw(dev, g_worldFogStart, g_worldFogEnd);
        dev->lpVtbl->SetViewport(dev, &oldVp);
        g_inPass = false;
    }

    // The shadows go in before the first draw to the back buffer with no pixel shader: the first UI draw. With
    // Full Screen Glow on, the world is drawn off screen and composited onto the back buffer after the switch to
    // 2D, so drawing at the switch would be painted over.
    void BeforeDraw(IDirect3DDevice9* dev)
    {
        if (!g_armed)
            return;
        IDirect3DSurface9*     rt = nullptr;
        IDirect3DPixelShader9* ps = nullptr;
        dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
        dev->lpVtbl->GetPixelShader(dev, &ps);
        const bool firstUiDraw = rt && rt == g_bbArmed && !ps;
        if (rt) rt->lpVtbl->Release(rt);
        if (ps) ps->lpVtbl->Release(ps);
        if (firstUiDraw)
            DrawShadows(dev);
    }

    // A model change has the client draw the portrait again, first in the frame, in a small viewport.
    bool SmallViewport(IDirect3DDevice9* dev)
    {
        D3DVIEWPORT9 vp = {};
        IDirect3DSurface9* bb = nullptr;
        if (FAILED(dev->lpVtbl->GetViewport(dev, &vp)) ||
            FAILED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
            return false;
        D3DSURFACE_DESC b = {};
        bb->lpVtbl->GetDesc(bb, &b);
        bb->lpVtbl->Release(bb);
        return vp.Width * 2 < b.Width || vp.Height * 2 < b.Height;
    }

    void CountDraw(IDirect3DDevice9* dev)
    {
        if (g_inPass)
            return;
        if (g_skyPhase)
        {
            if (SmallViewport(dev))
                return;
            DWORD zwrite = 0;
            dev->lpVtbl->GetRenderState(dev, D3DRS_ZWRITEENABLE, &zwrite);
            if (zwrite)
                g_skyPhase = false;
        }
        ++g_frameDraws;
    }

    // Before a model or world draw is forwarded.
    void WorldDraw(IDirect3DDevice9* dev, bool indexed, D3DPRIMITIVETYPE prim, INT bvi, UINT mvi, UINT nv, UINT si,
                   UINT pc)
    {
        if (g_inPass)
            return;
        ShadowRecordDraw(dev, indexed, prim, bvi, mvi, nv, si, pc);
        BeforeDraw(dev);
        CountDraw(dev);
        if (g_cfg.enabled && !g_skyPhase && !g_worldEnded)
            BodyMarkDraw(dev);
    }

    HRESULT STDMETHODCALLTYPE hkDrawPrimitive(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, UINT sv, UINT pc)
    {
        WorldDraw(dev, false, prim, static_cast<INT>(sv), 0, 0, 0, pc);
        return g_oDrawPrim(dev, prim, sv, pc);
    }

    HRESULT STDMETHODCALLTYPE hkDrawIndexedPrimitive(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, INT bvi,
                                                     UINT mvi, UINT nv, UINT si, UINT pc)
    {
        WorldDraw(dev, true, prim, bvi, mvi, nv, si, pc);
        return g_oDrawIdxPrim(dev, prim, bvi, mvi, nv, si, pc);
    }

    HRESULT STDMETHODCALLTYPE hkDrawPrimitiveUP(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, UINT pc,
                                                const void* data, UINT stride)
    {
        if (!g_inPass)
        {
            BeforeDraw(dev);
            CountDraw(dev);
        }
        return g_oDrawPrimUP(dev, prim, pc, data, stride);
    }

    HRESULT STDMETHODCALLTYPE hkDrawIndexedPrimitiveUP(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, UINT mvi,
                                                       UINT nv, UINT pc, const void* idx, D3DFORMAT fmt,
                                                       const void* data, UINT stride)
    {
        if (!g_inPass)
        {
            BeforeDraw(dev);
            CountDraw(dev);
        }
        return g_oDrawIdxPrimUP(dev, prim, mvi, nv, pc, idx, fmt, data, stride);
    }

    HRESULT STDMETHODCALLTYPE hkSetVertexShaderConstantF(IDirect3DDevice9* dev, UINT reg, const float* data,
                                                         UINT count)
    {
        if (!g_inPass)
            ShadowRecordConstants(reg, data, count);
        return g_oSetVSConstF(dev, reg, data, count);
    }

    // The first call of a frame's rendering: the readable depth buffer goes in, and the recording opens.
    HRESULT STDMETHODCALLTYPE hkBeginScene(IDirect3DDevice9* dev)
    {
        CheckDevice(dev);
        if (!g_inPass)
        {
            DepthBeginScene(dev);
            if (!g_worldEnded)
                ShadowSetRecording(g_cfg.enabled);
        }
        return g_oBeginScene(dev);
    }

    // The client binding a depth buffer: hand the device our readable stand-in instead (depth.cpp).
    HRESULT STDMETHODCALLTYPE hkSetDepthStencilSurface(IDirect3DDevice9* dev, IDirect3DSurface9* s)
    {
        CheckDevice(dev);
        return g_oSetDS(dev, g_inPass ? s : DepthSubstitute(dev, s));
    }

    HRESULT STDMETHODCALLTYPE hkPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd,
                                        const RGNDATA* dirty)
    {
        CheckDevice(dev);
        if (g_armed)
            DrawShadows(dev);   // nothing was drawn after the world (UI hidden): the frame is the world
        g_inPass = true;
        BodyMarkFrameEnd(dev);
        g_inPass = false;
        ShadowFrameEnd();
        ClientFrameEnd();
        SunFrameStart();
        g_frameDraws = 0;
        g_skyPhase   = true;
        g_worldEnded = g_drawn = false;

        static bool down = false;
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        const bool reload = pid == GetCurrentProcessId() && (GetAsyncKeyState(g_cfg.reloadKey) & 0x8000) != 0;
        if (reload && !down)
        {
            LoadSettings(g_iniPath);
            Log("settings reloaded (effects %s)", g_cfg.enabled ? "on" : "off");
        }
        down = reload;
        return g_oPresent(dev, src, dst, wnd, dirty);
    }

    HRESULT STDMETHODCALLTYPE hkReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp)
    {
        CheckDevice(dev);
        DepthReset(dev);   // Reset fails while any D3DPOOL_DEFAULT object is alive
        ShadowReset();
        SunShadowsReset();
        BodyMaskReset();
        Forget();
        return g_oReset(dev, pp);
    }

    HRESULT STDMETHODCALLTYPE hkSetRenderState(IDirect3DDevice9* dev, D3DRENDERSTATETYPE st, DWORD value)
    {
        if (st == D3DRS_FOGSTART)
            memcpy(&g_fogStart, &value, 4);
        else if (st == D3DRS_FOGEND)
        {
            memcpy(&g_fogEnd, &value, 4);
            if (!g_worldEnded && g_fogEnd > 2.0f)
            {
                g_worldFogStart = g_fogStart;
                g_worldFogEnd   = g_fogEnd;
            }
        }
        return g_oSetRS(dev, st, value);
    }

    // The world is drawn under a perspective projection, and the first switch away from it, with some world
    // drawn, is the UI's.
    HRESULT STDMETHODCALLTYPE hkSetTransform(IDirect3DDevice9* dev, D3DTRANSFORMSTATETYPE st, const D3DMATRIX* m)
    {
        CheckDevice(dev);
        if (!g_inPass && st == D3DTS_PROJECTION && m)
        {
            const bool persp = fabsf(m->m[2][3] - 1.0f) < 1e-3f && fabsf(m->m[3][3]) < 1e-3f;
            if (!persp && g_lastPersp && WorldBegun())
            {
                WorldEnded(dev);
                IDirect3DSurface9* bb = nullptr;
                if (!g_armed && !g_drawn &&
                    SUCCEEDED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
                {
                    g_bbArmed = bb;
                    g_armed   = true;
                    bb->lpVtbl->Release(bb);
                }
            }
            g_lastPersp = persp;
        }
        return g_oSetTransform(dev, st, m);
    }

    bool ScreenSized(IDirect3DDevice9* dev, IDirect3DSurface9* s)
    {
        IDirect3DSurface9* bb = nullptr;
        if (!s || FAILED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
            return true;
        D3DSURFACE_DESC a = {}, b = {};
        s->lpVtbl->GetDesc(s, &a);
        bb->lpVtbl->GetDesc(bb, &b);
        bb->lpVtbl->Release(bb);
        return a.Width * 2 >= b.Width && a.Height * 2 >= b.Height;
    }

    // With Full Screen Glow the world is drawn into its own render target, and the first switch away from it,
    // still under the world's projection, is where the world ends.
    HRESULT STDMETHODCALLTYPE hkSetRenderTarget(IDirect3DDevice9* dev, DWORD idx, IDirect3DSurface9* s)
    {
        CheckDevice(dev);
        if (idx == 0 && !g_inPass && !g_worldEnded && g_lastPersp && WorldBegun())
        {
            IDirect3DSurface9* cur = nullptr;
            dev->lpVtbl->GetRenderTarget(dev, 0, &cur);
            if (cur && cur != s && s != g_worldRt && ScreenSized(dev, cur))
                WorldEnded(dev);
            if (cur) cur->lpVtbl->Release(cur);
        }
        return g_oSetRT(dev, idx, s);
    }

    // With anti-aliasing on, the glow copies the world out of the multisampled back buffer instead, and paints
    // over the whole of it later: that copy is where the world ends. The portrait's small copy is not.
    HRESULT STDMETHODCALLTYPE hkStretchRect(IDirect3DDevice9* dev, IDirect3DSurface9* src, const RECT* sr,
                                            IDirect3DSurface9* dst, const RECT* dr, D3DTEXTUREFILTERTYPE f)
    {
        CheckDevice(dev);
        if (!g_inPass && !g_worldEnded && g_lastPersp && src && WorldBegun())
        {
            IDirect3DSurface9* cur = nullptr;
            dev->lpVtbl->GetRenderTarget(dev, 0, &cur);
            bool most = true;
            if (sr)
            {
                D3DSURFACE_DESC sd = {};
                src->lpVtbl->GetDesc(src, &sd);
                most = (sr->right - sr->left) * 2 >= static_cast<LONG>(sd.Width) &&
                       (sr->bottom - sr->top) * 2 >= static_cast<LONG>(sd.Height);
            }
            if (cur == src && most && ScreenSized(dev, src))
                WorldEnded(dev);
            if (cur) cur->lpVtbl->Release(cur);
        }
        return g_oStretchRect(dev, src, sr, dst, dr, f);
    }

    // The write is a compare-exchange: other mods patch these slots too, and a plain read-then-write racing
    // another installer can drop one of the two hooks.
    template <class Fn> bool HookSlot(Fn& slotRef, Fn hook, Fn& orig)
    {
        void** slot = reinterpret_cast<void**>(&slotRef);
        void*  mine = reinterpret_cast<void*>(hook);
        DWORD prot = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot))
            return false;
        void* cur = *slot;
        while (cur != mine)
        {
            orig = reinterpret_cast<Fn>(cur);   // set before the swap, so the hook never runs with a null original
            void* prev = InterlockedCompareExchangePointer(slot, mine, cur);
            if (prev == cur)
                break;
            cur = prev;
        }
        VirtualProtect(slot, sizeof(void*), prot, &prot);
        return true;
    }

    bool PatchVtable(IDirect3DDevice9Vtbl* v)
    {
        return HookSlot(v->Present,                  &hkPresent,                  g_oPresent)       &&
               HookSlot(v->BeginScene,               &hkBeginScene,               g_oBeginScene)    &&
               HookSlot(v->SetDepthStencilSurface,   &hkSetDepthStencilSurface,   g_oSetDS)         &&
               HookSlot(v->Reset,                    &hkReset,                    g_oReset)         &&
               HookSlot(v->SetRenderState,           &hkSetRenderState,           g_oSetRS)         &&
               HookSlot(v->SetTransform,             &hkSetTransform,             g_oSetTransform)  &&
               HookSlot(v->SetRenderTarget,          &hkSetRenderTarget,          g_oSetRT)         &&
               HookSlot(v->StretchRect,              &hkStretchRect,              g_oStretchRect)   &&
               HookSlot(v->SetVertexShaderConstantF, &hkSetVertexShaderConstantF, g_oSetVSConstF)   &&
               HookSlot(v->DrawPrimitive,            &hkDrawPrimitive,            g_oDrawPrim)      &&
               HookSlot(v->DrawIndexedPrimitive,     &hkDrawIndexedPrimitive,     g_oDrawIdxPrim)   &&
               HookSlot(v->DrawPrimitiveUP,          &hkDrawPrimitiveUP,          g_oDrawPrimUP)    &&
               HookSlot(v->DrawIndexedPrimitiveUP,   &hkDrawIndexedPrimitiveUP,   g_oDrawIdxPrimUP);
    }

    bool AttachToDxvk()
    {
        HMODULE d3d9 = LoadLibraryA("d3d9.dll");
        // Our hooks live in DXVK's vtable, so it must never unload under us.
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"d3d9.dll", &pin);
        using Direct3DCreate9Fn = IDirect3D9*(WINAPI*)(UINT);
        auto create = d3d9 ? reinterpret_cast<Direct3DCreate9Fn>(GetProcAddress(d3d9, "Direct3DCreate9")) : nullptr;
        IDirect3D9* d3d = create ? create(D3D_SDK_VERSION) : nullptr;
        if (!d3d)
        {
            Log("FATAL: no Direct3D 9");
            return false;
        }

        WNDCLASSEXA wc = {};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = DefWindowProcA;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.lpszClassName = "comfyatmos_probe";
        RegisterClassExA(&wc);
        HWND wnd = CreateWindowExA(0, wc.lpszClassName, "", WS_OVERLAPPED, 0, 0, 1, 1,
                                   nullptr, nullptr, wc.hInstance, nullptr);

        D3DPRESENT_PARAMETERS pp = {};
        pp.Windowed         = TRUE;
        pp.SwapEffect       = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        pp.BackBufferWidth  = 1;
        pp.BackBufferHeight = 1;
        pp.hDeviceWindow    = wnd;

        IDirect3DDevice9* probe = nullptr;
        const HRESULT hr = d3d->lpVtbl->CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd,
                                                     D3DCREATE_SOFTWARE_VERTEXPROCESSING |
                                                     D3DCREATE_NOWINDOWCHANGES, &pp, &probe);
        bool ok = false;
        if (SUCCEEDED(hr) && probe)
        {
            // The vtable is static data inside the pinned d3d9.dll, so it outlives the device.
            ok = PatchVtable(const_cast<IDirect3DDevice9Vtbl*>(probe->lpVtbl));
            probe->lpVtbl->Release(probe);
        }
        else
            Log("FATAL: probe CreateDevice failed hr=0x%08X", hr);
        d3d->lpVtbl->Release(d3d);
        if (wnd)
            DestroyWindow(wnd);
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
        return ok;
    }

    DWORD WINAPI AttachThread(LPVOID)
    {
        const bool ok = AttachToDxvk();
        Log("attach %s", ok ? "succeeded" : "FAILED");
        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    InitializeCriticalSection(&g_lock);
    DisableThreadLibraryCalls(self);
    // Our hooks are function pointers in DXVK's vtable; unloading this image would leave them dangling.
    HMODULE pin = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&g_lock), &pin);

    // The ini is next to the DLL; the log goes in Logs\ there.
    GetModuleFileNameW(self, g_iniPath, MAX_PATH);
    wchar_t* name = wcsrchr(g_iniPath, L'\\') + 1;
    *name = 0;
    wcscpy_s(g_logPath, g_iniPath);
    wcscat_s(g_logPath, L"Logs");
    CreateDirectoryW(g_logPath, nullptr);
    wcscat_s(g_logPath, L"\\comfyatmos.log");
    DeleteFileW(g_logPath);
    wcscat_s(g_iniPath, L"comfyatmos.ini");

    LoadSettings(g_iniPath);
    Log("comfyatmos loaded (effects %s)", g_cfg.enabled ? "on" : "off");
    if (HANDLE t = CreateThread(nullptr, 0, AttachThread, nullptr, 0, nullptr))
        CloseHandle(t);
    return TRUE;
}
