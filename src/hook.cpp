#include "core.h"
#include "stealth.h"
#include "hook.h"
#include "esp.h"
#include "menu.h"
#include "game.h"
#include "aimbot.h"
#include "log.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <dwmapi.h>
#include <dcomp.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dcomp.lib")

// ── Globals ──

static ID2D1Factory*       g_d2dFactory  = nullptr;
static IDWriteFactory*     g_dwFactory   = nullptr;
static ID2D1RenderTarget*  g_rt          = nullptr;
static float               g_screenW     = 0;
static float               g_screenH     = 0;
static bool                g_ready       = false;

static GameReader          g_game;
static ESPRenderer*        g_esp         = nullptr;
static MenuRenderer        g_menu;
static Aimbot              g_aimbot;

// ── Hook state ──

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
static PresentFn           g_oPresent     = nullptr;
static bool                g_hooked       = false;

static uintptr_t           g_presentAddr  = 0;
static uint8_t             g_savedBytes[16] = {};
static void*               g_trampoline   = nullptr;

static bool                g_isD3D12      = false;

// Overlay window (for D3D12 games — render on separate D3D11 surface)
static HWND                  g_gameHwnd    = nullptr;
static HWND                  g_overlayHwnd = nullptr;
static ID3D11Device*         g_overlayDev  = nullptr;
static IDXGISwapChain*       g_overlaySC   = nullptr;
static ID2D1RenderTarget*    g_overlayRT   = nullptr;

// DirectComposition (required for per-pixel alpha on Win11)
static IDCompositionDevice*  g_compDev     = nullptr;
static IDCompositionTarget*  g_compTarget  = nullptr;
static IDCompositionVisual*  g_compVisual  = nullptr;

// VMT swap state
static IDXGISwapChain*     g_swapChain    = nullptr;
static void**              g_origVtable   = nullptr;
static void**              g_fakeVtable   = nullptr;
static bool                g_vmtActive    = false;

// ── Accessors ──

ID2D1RenderTarget* GetRenderTarget()  { return g_rt; }
IDWriteFactory*    GetDWriteFactory() { return g_dwFactory; }
float GetScreenW() { return g_screenW; }
float GetScreenH() { return g_screenH; }
bool  HookReady()  { return g_ready; }
Aimbot* GetAimbot() { return &g_aimbot; }

// ── Overlay window init (for D3D12 games) ──

static bool InitOverlay(IDXGISwapChain* pGameSwapChain) {
    DXGI_SWAP_CHAIN_DESC scDesc;
    pGameSwapChain->GetDesc(&scDesc);
    g_gameHwnd = scDesc.OutputWindow;
    if (!g_gameHwnd) {
        Log("InitOverlay: no OutputWindow, trying FindWindow");
        g_gameHwnd = FindWindowW(L"UnrealWindow", nullptr);
    }
    if (!g_gameHwnd) {
        Log("InitOverlay: no game window found");
        return false;
    }

    RECT rc;
    GetWindowRect(g_gameHwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    Log("InitOverlay: game=%p %dx%d", g_gameHwnd, w, h);

    auto OverlayProc = [](HWND hw, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        return DefWindowProcW(hw, msg, wp, lp);
    };
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"MSCTFIME";
    RegisterClassExW(&wc);

    g_overlayHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
        L"MSCTFIME", L"",
        WS_POPUP,
        rc.left, rc.top, w, h,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (!g_overlayHwnd) {
        Log("InitOverlay: CreateWindow failed %u", GetLastError());
        return false;
    }

    ShowWindow(g_overlayHwnd, SW_SHOWNOACTIVATE);

    ID3D11DeviceContext* tmpCtx = nullptr;
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION,
        &g_overlayDev, &fl, &tmpCtx);
    if (tmpCtx) tmpCtx->Release();

    if (FAILED(hr) || !g_overlayDev) {
        Log("InitOverlay: D3D11CreateDevice failed hr=0x%08X", hr);
        DestroyWindow(g_overlayHwnd);
        g_overlayHwnd = nullptr;
        return false;
    }

    IDXGIDevice* dxgiDev = nullptr;
    g_overlayDev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);

    // DirectComposition for per-pixel alpha on Win11
    hr = DCompositionCreateDevice(dxgiDev, __uuidof(IDCompositionDevice), (void**)&g_compDev);
    if (FAILED(hr) || !g_compDev) {
        Log("InitOverlay: DCompositionCreateDevice failed hr=0x%08X", hr);
        dxgiDev->Release();
        g_overlayDev->Release(); g_overlayDev = nullptr;
        DestroyWindow(g_overlayHwnd); g_overlayHwnd = nullptr;
        return false;
    }

    hr = g_compDev->CreateTargetForHwnd(g_overlayHwnd, TRUE, &g_compTarget);
    Log("InitOverlay: CreateTargetForHwnd hr=0x%08X", hr);

    hr = g_compDev->CreateVisual(&g_compVisual);
    Log("InitOverlay: CreateVisual hr=0x%08X", hr);

    IDXGIAdapter* adapter = nullptr;
    dxgiDev->GetAdapter(&adapter);
    IDXGIFactory2* factory2 = nullptr;
    adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory2);
    adapter->Release();
    dxgiDev->Release();

    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = w;
    scd.Height = h;
    scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.BufferCount = 2;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.SampleDesc.Count = 1;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    IDXGISwapChain1* sc1 = nullptr;
    hr = factory2->CreateSwapChainForComposition(g_overlayDev, &scd, nullptr, &sc1);
    factory2->Release();

    if (FAILED(hr) || !sc1) {
        Log("InitOverlay: CreateSwapChainForComposition failed hr=0x%08X", hr);
        g_overlayDev->Release(); g_overlayDev = nullptr;
        DestroyWindow(g_overlayHwnd); g_overlayHwnd = nullptr;
        return false;
    }
    sc1->QueryInterface(__uuidof(IDXGISwapChain), (void**)&g_overlaySC);

    g_compVisual->SetContent(sc1);
    g_compTarget->SetRoot(g_compVisual);
    g_compDev->Commit();
    sc1->Release();
    Log("InitOverlay: DirectComposition committed");

    if (!g_d2dFactory) {
        Log("InitOverlay: g_d2dFactory is NULL (d2d1.dll not loaded?) — cannot create render target");
        return false;
    }

    IDXGISurface* surface = nullptr;
    hr = g_overlaySC->GetBuffer(0, __uuidof(IDXGISurface), (void**)&surface);
    if (FAILED(hr) || !surface) {
        Log("InitOverlay: GetBuffer failed hr=0x%08X", hr);
        return false;
    }

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED),
        0, 0, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);

    hr = g_d2dFactory->CreateDxgiSurfaceRenderTarget(surface, props, &g_overlayRT);
    surface->Release();
    if (FAILED(hr) || !g_overlayRT) {
        Log("InitOverlay: CreateRT failed hr=0x%08X", hr);
        return false;
    }

    Log("InitOverlay: OK overlay=%p sc=%p rt=%p", g_overlayHwnd, g_overlaySC, g_overlayRT);
    return true;
}

// ── Render frame (D3D12 path via overlay window) ──

static bool g_overlayVisible = true;

static void RenderFrameD3D12(IDXGISwapChain* pSwapChain) {
    static int diagCount = 0;
    bool diag = (diagCount < 5);
    if (!g_overlaySC || !g_overlayRT) return;

    {
        static bool endWasDown = false;
        bool endDown = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
        if (endDown && !endWasDown) {
            g_overlayVisible = !g_overlayVisible;
            ShowWindow(g_overlayHwnd, g_overlayVisible ? SW_SHOWNOACTIVATE : SW_HIDE);
            Log("END key: overlay %s", g_overlayVisible ? "shown" : "hidden");
        }
        endWasDown = endDown;
        if (!g_overlayVisible) return;
    }

    static int posUpdate = 0;
    if (posUpdate++ % 120 == 0 && g_gameHwnd) {
        RECT rc;
        GetWindowRect(g_gameHwnd, &rc);
        SetWindowPos(g_overlayHwnd, HWND_TOPMOST,
            rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
            SWP_NOACTIVATE);
    }

    MSG msg;
    while (PeekMessageW(&msg, g_overlayHwnd, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);

    D2D1_SIZE_F sz = g_overlayRT->GetSize();
    g_screenW = sz.width;
    g_screenH = sz.height;

    g_overlayRT->BeginDraw();
    g_overlayRT->Clear(D2D1::ColorF(0, 0, 0, 0));

    g_rt = g_overlayRT;
    g_menu.HandleInput();

    static LARGE_INTEGER pf = {};
    if (!pf.QuadPart) QueryPerformanceFrequency(&pf);
    LARGE_INTEGER pt0, pt1, pt2, pt3;
    QueryPerformanceCounter(&pt0);
    g_game.Update();
    QueryPerformanceCounter(&pt1);
    g_aimbot.Update(g_game);
    if (g_esp) g_esp->Render(g_game, g_aimbot);
    QueryPerformanceCounter(&pt2);
    g_menu.Render(g_overlayRT);
    g_rt = nullptr;

    HRESULT hr = g_overlayRT->EndDraw();
    g_overlaySC->Present(0, 0);
    QueryPerformanceCounter(&pt3);

    {
        static double acc_update = 0, acc_render = 0, acc_present = 0;
        static int acc_n = 0;
        acc_update  += (double)(pt1.QuadPart - pt0.QuadPart) / pf.QuadPart * 1000.0;
        acc_render  += (double)(pt2.QuadPart - pt1.QuadPart) / pf.QuadPart * 1000.0;
        acc_present += (double)(pt3.QuadPart - pt2.QuadPart) / pf.QuadPart * 1000.0;
        acc_n++;
        if (acc_n >= 120) {
            Log("HOOK [%d frames] update=%.2fms render=%.2fms present=%.2fms total=%.2fms",
                acc_n, acc_update/acc_n, acc_render/acc_n, acc_present/acc_n,
                (acc_update + acc_render + acc_present)/acc_n);
            acc_update = acc_render = acc_present = 0;
            acc_n = 0;
        }
    }

    if (diag) {
        int drawable = 0, dead = 0, zeroPos = 0;
        for (auto& p : g_game.players) {
            if (p.is_local) continue;
            if (p.is_dead) { dead++; continue; }
            if (p.position.x == 0 && p.position.y == 0 && p.position.z == 0) { zeroPos++; continue; }
            drawable++;
        }
        Log("D3D12: %dx%d total=%d drawable=%d dead=%d zero=%d cam_ok=%d fov=%.1f",
            (int)g_screenW, (int)g_screenH, (int)g_game.players.size(), drawable, dead, zeroPos,
            g_game.camera_ok, g_game.fov);
        Log("  cam=(%.0f,%.0f,%.0f) rot=(%.1f,%.1f,%.1f)",
            g_game.cam_pos.x, g_game.cam_pos.y, g_game.cam_pos.z,
            g_game.cam_rot.pitch, g_game.cam_rot.yaw, g_game.cam_rot.roll);
    }
    diagCount++;
}

// ── Render frame (D3D11 path — original) ──

static void RenderFrameD3D11(IDXGISwapChain* pSwapChain) {
    static int diagCount = 0;
    bool diag = (diagCount < 5);

    IDXGISurface* surface = nullptr;
    HRESULT hr = pSwapChain->GetBuffer(0, __uuidof(IDXGISurface), (void**)&surface);
    if (FAILED(hr) || !surface) {
        if (diag) Log("RenderFrame: GetBuffer failed hr=0x%08X", hr);
        diagCount++;
        return;
    }

    DXGI_SURFACE_DESC desc;
    surface->GetDesc(&desc);
    g_screenW = (float)desc.Width;
    g_screenH = (float)desc.Height;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED),
        0, 0, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);

    if (g_rt) { g_rt->Release(); g_rt = nullptr; }
    hr = g_d2dFactory->CreateDxgiSurfaceRenderTarget(surface, props, &g_rt);
    surface->Release();
    if (FAILED(hr) || !g_rt) {
        if (diag) Log("RenderFrame: CreateRT failed hr=0x%08X", hr);
        diagCount++;
        return;
    }

    g_rt->BeginDraw();
    g_menu.HandleInput();
    g_game.Update();
    g_aimbot.Update(g_game);
    int playerCount = (int)g_game.players.size();
    if (g_esp) g_esp->Render(g_game, g_aimbot);
    g_menu.Render(g_rt);
    hr = g_rt->EndDraw();

    if (diag) Log("RenderFrame: OK %dx%d players=%d endDraw=0x%08X", (int)g_screenW, (int)g_screenH, playerCount, hr);
    diagCount++;

    g_rt->Release();
    g_rt = nullptr;
}

// ── Render frame dispatcher ──

static void RenderFrame(IDXGISwapChain* pSwapChain) {
    if (g_isD3D12 && g_overlaySC)
        RenderFrameD3D12(pSwapChain);
    else
        RenderFrameD3D11(pSwapChain);
}

// ── Initialization ──

static bool g_initDone = false;

static HRESULT SafeD2D1Create(ID2D1Factory** ppFactory) {
    __try {
        HMODULE hD2D1 = GetModuleHandleA("d2d1.dll");
        if (!hD2D1) hD2D1 = LoadLibraryA("d2d1.dll");
        if (!hD2D1) {
            Log("d2d1.dll: LoadLibrary failed err=%d", GetLastError());
            return E_FAIL;
        }
        typedef HRESULT (WINAPI *PFN_D2D1CreateFactory)(
            D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
        auto pfn = (PFN_D2D1CreateFactory)GetProcAddress(hD2D1, "D2D1CreateFactory");
        if (!pfn) {
            Log("d2d1.dll: GetProcAddress failed");
            return E_FAIL;
        }
        return pfn(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                    __uuidof(ID2D1Factory), nullptr, (void**)ppFactory);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        Log("D2D1CreateFactory EXCEPTION 0x%08X", GetExceptionCode());
        return E_FAIL;
    }
}

static HRESULT SafeDWriteCreate(IDWriteFactory** ppFactory) {
    __try {
        HMODULE hDW = GetModuleHandleA("DWrite.dll");
        if (!hDW) hDW = LoadLibraryA("DWrite.dll");
        if (!hDW) {
            Log("DWrite.dll: LoadLibrary failed err=%d", GetLastError());
            return E_FAIL;
        }
        typedef HRESULT (WINAPI *PFN_DWriteCreateFactory)(
            DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
        auto pfn = (PFN_DWriteCreateFactory)GetProcAddress(hDW, "DWriteCreateFactory");
        if (!pfn) {
            Log("DWrite.dll: GetProcAddress failed");
            return E_FAIL;
        }
        return pfn(DWRITE_FACTORY_TYPE_SHARED,
                    __uuidof(IDWriteFactory),
                    reinterpret_cast<IUnknown**>(ppFactory));
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        Log("DWriteCreateFactory EXCEPTION 0x%08X", GetExceptionCode());
        return E_FAIL;
    }
}

static void InitOnce(IDXGISwapChain* pSwapChain) {
    if (g_initDone) return;
    g_initDone = true;

    Log("InitOnce: starting game reader");
    g_game.Init();
    g_game.FullScan();

    Log("InitOnce: creating D2D1 factory");
    HRESULT hr = SafeD2D1Create(&g_d2dFactory);
    Log("InitOnce: D2D1CreateFactory hr=0x%08X factory=%p", hr, g_d2dFactory);

    hr = SafeDWriteCreate(&g_dwFactory);
    Log("InitOnce: DWriteCreateFactory hr=0x%08X", hr);

    if (g_isD3D12) {
        Log("InitOnce: D3D12 detected, creating overlay window");
        if (!InitOverlay(pSwapChain))
            Log("InitOnce: overlay init FAILED — rendering will not work");
    }

    g_esp = new ESPRenderer();
    g_ready = true;
    Log("InitOnce: ready (isD3D12=%d, overlay=%p)", g_isD3D12, g_overlayHwnd);
}

// ═══════════════════════════════════════════════════════
//  VMT hook Present
// ═══════════════════════════════════════════════════════

static HRESULT STDMETHODCALLTYPE hkPresentVMT(IDXGISwapChain* pSwapChain, UINT sync, UINT flags) {
    static int frameCount = 0;
    if (frameCount < 5) {
        Log("hkPresentVMT frame %d", frameCount);
        frameCount++;
    }

    if (g_ready && g_d2dFactory)
        RenderFrame(pSwapChain);

    return ((PresentFn)g_origVtable[8])(pSwapChain, sync, flags);
}

static void SwitchToVMT(IDXGISwapChain* pSwapChain) {
    g_swapChain = pSwapChain;
    g_origVtable = *(void***)pSwapChain;

    int vtSize = 40;
    g_fakeVtable = new void*[vtSize];
    memcpy(g_fakeVtable, g_origVtable, vtSize * sizeof(void*));
    g_fakeVtable[8] = (void*)hkPresentVMT;

    *(void***)pSwapChain = g_fakeVtable;
    g_vmtActive = true;
    Log("SwitchToVMT: active, origVtable=%p", g_origVtable);
}

// ═══════════════════════════════════════════════════════
//  Inline detour (temporary — capture swap chain)
// ═══════════════════════════════════════════════════════

static void RemoveInlineDetour() {
    constexpr int STEAL = 15;
    DWORD old;
    VirtualProtect((void*)g_presentAddr, STEAL, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void*)g_presentAddr, g_savedBytes, STEAL);
    VirtualProtect((void*)g_presentAddr, STEAL, old, &old);
    if (g_trampoline) {
        VirtualFree(g_trampoline, 0, MEM_RELEASE);
        g_trampoline = nullptr;
    }
    Log("RemoveInlineDetour: restored %d bytes", STEAL);
}

static HRESULT STDMETHODCALLTYPE hkPresentCapture(IDXGISwapChain* pSwapChain, UINT sync, UINT flags) {
    static bool once = false;
    if (!once) {
        once = true;
        Log("hkPresentCapture: captured swapchain %p", pSwapChain);
        InitOnce(pSwapChain);
        SwitchToVMT(pSwapChain);
        RemoveInlineDetour();
        // g_oPresent points to freed trampoline — call original directly
        return ((PresentFn)g_presentAddr)(pSwapChain, sync, flags);
    }

    if (g_ready && g_d2dFactory && !g_vmtActive)
        RenderFrame(pSwapChain);

    return g_oPresent(pSwapChain, sync, flags);
}

static bool InstallInlineDetour(void* target, void* detour, PresentFn* original) {
    uint8_t* tramp = (uint8_t*)VirtualAlloc(nullptr, 64,
                                             MEM_COMMIT | MEM_RESERVE,
                                             PAGE_EXECUTE_READWRITE);
    if (!tramp) return false;

    constexpr int STEAL = 15;
    memcpy(tramp, target, STEAL);

    tramp[STEAL]     = 0xFF;
    tramp[STEAL + 1] = 0x25;
    *(uint32_t*)(tramp + STEAL + 2) = 0;
    *(uint64_t*)(tramp + STEAL + 6) = (uint64_t)target + STEAL;

    *original = (PresentFn)tramp;
    g_trampoline = tramp;
    memcpy(g_savedBytes, target, STEAL);

    DWORD old;
    VirtualProtect(target, STEAL, PAGE_EXECUTE_READWRITE, &old);
    uint8_t* p = (uint8_t*)target;
    p[0] = 0xFF; p[1] = 0x25;
    *(uint32_t*)(p + 2) = 0;
    *(uint64_t*)(p + 6) = (uint64_t)detour;
    for (int i = 14; i < STEAL; i++) p[i] = 0x90;
    VirtualProtect(target, STEAL, old, &old);

    Log("InstallInlineDetour: target=%p detour=%p tramp=%p", target, detour, tramp);
    return true;
}

// ── Public API ──

bool HookInit() {
    Log("HookInit: starting");

    // Try D3D12 first (UE5 games typically use D3D12)
    IDXGIFactory4* factory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void**)&factory);
    if (SUCCEEDED(hr) && factory) {
        Log("HookInit: got DXGI factory, trying D3D12");

        ID3D12Device* d3d12dev = nullptr;
        hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0,
                               __uuidof(ID3D12Device), (void**)&d3d12dev);
        if (SUCCEEDED(hr) && d3d12dev) {
            Log("HookInit: D3D12 device created");

            D3D12_COMMAND_QUEUE_DESC queueDesc = {};
            queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ID3D12CommandQueue* cmdQueue = nullptr;
            hr = d3d12dev->CreateCommandQueue(&queueDesc, __uuidof(ID3D12CommandQueue), (void**)&cmdQueue);

            if (SUCCEEDED(hr) && cmdQueue) {
                WNDCLASSEXW wc = {sizeof(wc), 0, DefWindowProcW, 0, 0,
                                  GetModuleHandleW(NULL), NULL, NULL, NULL, NULL,
                                  L"DX12", NULL};
                RegisterClassExW(&wc);
                HWND hw = CreateWindowExW(0, L"DX12", L"", WS_OVERLAPPEDWINDOW,
                                          0, 0, 2, 2, NULL, NULL, wc.hInstance, NULL);

                DXGI_SWAP_CHAIN_DESC1 scd = {};
                scd.BufferCount = 2;
                scd.Width = 2; scd.Height = 2;
                scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                scd.SampleDesc.Count = 1;

                IDXGISwapChain1* sc1 = nullptr;
                hr = factory->CreateSwapChainForHwnd(cmdQueue, hw, &scd, nullptr, nullptr, &sc1);
                if (SUCCEEDED(hr) && sc1) {
                    void** vtable = *(void***)sc1;
                    g_presentAddr = (uintptr_t)vtable[8];
                    g_isD3D12 = true;
                    Log("HookInit: D3D12 Present addr=%p", (void*)g_presentAddr);
                    sc1->Release();
                }

                cmdQueue->Release();
                DestroyWindow(hw);
                UnregisterClassW(L"DX12", wc.hInstance);
            }
            d3d12dev->Release();
        }
        factory->Release();
    }

    // Fallback to D3D11 if D3D12 didn't work
    if (g_presentAddr == 0) {
        Log("HookInit: D3D12 failed, trying D3D11");

        WNDCLASSEXW wc = {sizeof(wc), 0, DefWindowProcW, 0, 0,
                          GetModuleHandleW(NULL), NULL, NULL, NULL, NULL,
                          L"DX", NULL};
        RegisterClassExW(&wc);
        HWND hw = CreateWindowExW(0, L"DX", L"", WS_OVERLAPPEDWINDOW,
                                  0, 0, 2, 2, NULL, NULL, wc.hInstance, NULL);

        DXGI_SWAP_CHAIN_DESC sd = {};
        sd.BufferCount = 1;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferDesc.Width = 2; sd.BufferDesc.Height = 2;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hw;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        ID3D11Device* dev = nullptr;
        IDXGISwapChain* sc = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        D3D_FEATURE_LEVEL fl;

        hr = D3D11CreateDeviceAndSwapChain(
            NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
            NULL, 0, D3D11_SDK_VERSION,
            &sd, &sc, &dev, &fl, &ctx);

        if (SUCCEEDED(hr) && sc) {
            void** vtable = *(void***)sc;
            g_presentAddr = (uintptr_t)vtable[8];
            Log("HookInit: D3D11 Present addr=%p", (void*)g_presentAddr);
            sc->Release();
            dev->Release();
            ctx->Release();
        }

        DestroyWindow(hw);
        UnregisterClassW(L"DX", wc.hInstance);
    }

    if (g_presentAddr == 0) {
        Log("HookInit: FAILED - no Present address found");
        return false;
    }

    Log("HookInit: installing inline detour at %p (isD3D12=%d)", (void*)g_presentAddr, g_isD3D12);
    g_hooked = InstallInlineDetour((void*)g_presentAddr, (void*)hkPresentCapture, &g_oPresent);
    Log("HookInit: detour installed = %d", g_hooked);
    return g_hooked;
}

void HookRemove() {
    Log("HookRemove: start");
    if (g_vmtActive && g_swapChain && g_origVtable) {
        *(void***)g_swapChain = g_origVtable;
        g_vmtActive = false;
    }
    if (g_fakeVtable) { delete[] g_fakeVtable; g_fakeVtable = nullptr; }

    if (g_hooked && !g_vmtActive && g_presentAddr) {
        RemoveInlineDetour();
    }
    g_hooked = false;

    if (g_esp) { delete g_esp; g_esp = nullptr; }
    if (g_rt)        { g_rt->Release();         g_rt = nullptr; }
    if (g_overlayRT) { g_overlayRT->Release();  g_overlayRT = nullptr; }
    if (g_compVisual) { g_compVisual->Release(); g_compVisual = nullptr; }
    if (g_compTarget) { g_compTarget->Release(); g_compTarget = nullptr; }
    if (g_compDev)    { g_compDev->Release();    g_compDev = nullptr; }
    if (g_overlaySC) { g_overlaySC->Release();  g_overlaySC = nullptr; }
    if (g_overlayDev){ g_overlayDev->Release();  g_overlayDev = nullptr; }
    if (g_overlayHwnd){ DestroyWindow(g_overlayHwnd); g_overlayHwnd = nullptr; }
    if (g_dwFactory) { g_dwFactory->Release();  g_dwFactory = nullptr; }
    if (g_d2dFactory){ g_d2dFactory->Release();  g_d2dFactory = nullptr; }
    Log("HookRemove: done");
}
