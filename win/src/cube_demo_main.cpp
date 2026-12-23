// win/src/cube_demo_main.cpp
// Executável separado (winscope-cube.exe) que emula um jogo 3D real.
// Uso: winscope-cube.exe [-w 960] [-h 540] [-r 60] [-f]

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdio>
#include <string>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

using Microsoft::WRL::ComPtr;

namespace {
struct CubeCB {
    float res[2];
    float time;
    float pad;
};

const char kCubeHlsl[] = R"HLSL(
struct PSInput {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

cbuffer CubeCB : register(b0) {
    float2 res;
    float  time;
    float  pad;
};

PSInput VSMain(uint id : SV_VertexID) {
    PSInput o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float3x3 RotYX(float ay, float ax) {
    float cy = cos(ay), sy = sin(ay);
    float cx = cos(ax), sx = sin(ax);
    return mul(
        float3x3(1, 0, 0,  0, cx, -sx,  0, sx, cx),
        float3x3(cy, 0, sy,  0, 1, 0,  -sy, 0, cy)
    );
}

float sdBox(float3 p, float3 b) {
    float3 q = abs(p) - b;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);
}

float mapDemo(float3 p) {
    float3 q = mul(RotYX(time * 0.85, time * 0.52), p);
    return sdBox(q, float3(0.72, 0.72, 0.72)) - 0.05;
}

float3 calcNormal(float3 p) {
    float2 e = float2(0.0025, -0.0025);
    return normalize(
        e.xyy * mapDemo(p + e.xyy) +
        e.yyx * mapDemo(p + e.yyx) +
        e.yxy * mapDemo(p + e.yxy) +
        e.xxx * mapDemo(p + e.xxx)
    );
}

float4 PSMain(PSInput input) : SV_TARGET {
    float aspect = res.x / max(res.y, 1.0);
    float2 p = input.uv * 2.0 - 1.0;
    p.x *= aspect;
    p.y = -p.y;

    // Fundo com anel radial estilo FurMark + grade fina para comparar nitidez dos upscalers
    float r = length(p);
    float ang = atan2(p.y + 1e-5, p.x);
    float rays = 0.5 + 0.5 * cos(ang * 24.0 + time * 2.5 - r * 10.0);
    float ring = smoothstep(0.72, 0.58, r) * smoothstep(0.30, 0.42, r);
    float3 ringCol = lerp(float3(0.18, 0.45, 0.95), float3(0.98, 0.55, 0.16), rays);
    float2 grid = abs(frac(input.uv * float2(32.0, 18.0)) - 0.5);
    float lineMask = step(0.47, max(grid.x, grid.y)) * 0.12;
    float3 bg = float3(0.04, 0.06, 0.11) + lineMask + ringCol * ring * (0.60 + 0.40 * rays);

    float3 ro = float3(0.0, 0.0, 3.0);
    float3 rd = normalize(float3(p, -1.75));
    float t = 0.0;
    bool hit = false;
    for (int i = 0; i < 40; ++i) {
        float3 pos = ro + rd * t;
        float d = mapDemo(pos);
        if (d < 0.004) { hit = true; break; }
        t += d;
        if (t > 6.5) break;
    }

    if (!hit) return float4(bg, 1.0);

    float3 pos = ro + rd * t;
    float3 n = calcNormal(pos);
    float3 ldir = normalize(float3(0.6, 0.75, 0.9));
    float diff = max(dot(n, ldir), 0.0);
    float spec = pow(max(dot(reflect(-ldir, n), -rd), 0.0001), 28.0);
    float3 faceCol = 0.35 + 0.55 * abs(n);
    float3 col = faceCol * (0.25 + 0.85 * diff) + float3(1.0, 0.95, 0.88) * spec * 0.65;
    return float4(saturate(col), 1.0);
}
)HLSL";

struct State {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> sc;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11RasterizerState> rast;
    uint32_t w = 960;
    uint32_t h = 540;
    double targetFps = 60.0;
    bool fullscreen = false;
    bool running = true;
    WINDOWPLACEMENT prevPl{ sizeof(prevPl) };
    DWORD prevStyle = 0;
};

State g_s{};

void RecreateRtv() {
    g_s.rtv.Reset();
    ComPtr<ID3D11Texture2D> bb;
    if (SUCCEEDED(g_s.sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) {
        g_s.dev->CreateRenderTargetView(bb.Get(), nullptr, &g_s.rtv);
    }
}

void ToggleFullscreen(HWND hwnd) {
    if (!g_s.fullscreen) {
        g_s.prevStyle = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
        if (GetWindowPlacement(hwnd, &g_s.prevPl)) {
            MONITORINFO mi{ sizeof(mi) };
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                SetWindowLongW(hwnd, GWL_STYLE, g_s.prevStyle & ~WS_OVERLAPPEDWINDOW);
                SetWindowPos(hwnd, HWND_TOP,
                    mi.rcMonitor.left, mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
                g_s.fullscreen = true;
            }
        }
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, g_s.prevStyle);
        SetWindowPlacement(hwnd, &g_s.prevPl);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_s.fullscreen = false;
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED && g_s.sc) {
                g_s.w = LOWORD(lp);
                g_s.h = HIWORD(lp);
                if (g_s.w > 0 && g_s.h > 0) {
                    g_s.rtv.Reset();
                    g_s.ctx->Flush();
                    g_s.sc->ResizeBuffers(0, g_s.w, g_s.h, DXGI_FORMAT_UNKNOWN, 0);
                    RecreateRtv();
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { g_s.running = false; PostQuitMessage(0); return 0; }
            if (wp == VK_F11) { ToggleFullscreen(hwnd); return 0; }
            break;
        case WM_DESTROY:
            g_s.running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring a = argv[i];
            if (a == L"-w" && i + 1 < argc) g_s.w = static_cast<uint32_t>(_wtoi(argv[++i]));
            else if (a == L"-h" && i + 1 < argc) g_s.h = static_cast<uint32_t>(_wtoi(argv[++i]));
            else if (a == L"-r" && i + 1 < argc) g_s.targetFps = _wtof(argv[++i]);
            else if (a == L"-f" || a == L"--fullscreen") g_s.fullscreen = true;
        }
        LocalFree(argv);
    }
    if (g_s.w < 320) g_s.w = 960;
    if (g_s.h < 200) g_s.h = 540;
    if (g_s.targetFps < 15.0) g_s.targetFps = 60.0;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WinScopeCubeClass";
    RegisterClassExW(&wc);

    RECT rc{ 0, 0, static_cast<LONG>(g_s.w), static_cast<LONG>(g_s.h) };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"winscope-cube (Simulador de Jogo 3D)",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &g_s.dev, nullptr, &g_s.ctx))) {
        MessageBoxW(hwnd, L"Falha ao criar dispositivo D3D11.", L"winscope-cube", MB_OK | MB_ICONERROR);
        return 2;
    }

    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> fac;
    g_s.dev.As(&dxgiDev);
    dxgiDev->GetAdapter(&adapter);
    adapter->GetParent(IID_PPV_ARGS(&fac));

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = g_s.w;
    sd.Height = g_s.h;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(fac->CreateSwapChainForHwnd(g_s.dev.Get(), hwnd, &sd, nullptr, nullptr, &g_s.sc))) {
        return 3;
    }
    RecreateRtv();

    ComPtr<ID3DBlob> vsB, psB, err;
    if (FAILED(D3DCompile(kCubeHlsl, sizeof(kCubeHlsl) - 1, "cube.hlsl", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsB, &err)) ||
        FAILED(D3DCompile(kCubeHlsl, sizeof(kCubeHlsl) - 1, "cube.hlsl", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psB, &err))) {
        return 4;
    }
    g_s.dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &g_s.vs);
    g_s.dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &g_s.ps);

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(CubeCB);
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_s.dev->CreateBuffer(&cbd, nullptr, &g_s.cb);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    g_s.dev->CreateRasterizerState(&rd, &g_s.rast);

    ShowWindow(hwnd, nCmdShow);
    if (g_s.fullscreen) ToggleFullscreen(hwnd);

    timeBeginPeriod(1);
    LARGE_INTEGER freq{}, start{}, lastTitle{}, lastFrame{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    lastTitle = lastFrame = start;
    uint32_t frames = 0;

    MSG msg{};
    while (g_s.running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_s.running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_s.running) break;

        QueryPerformanceCounter(&now);
        float t = static_cast<float>(static_cast<double>(now.QuadPart - start.QuadPart) / freq.QuadPart);

        ID3D11RenderTargetView* rtv = g_s.rtv.Get();
        g_s.ctx->OMSetRenderTargets(1, &rtv, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(g_s.w), static_cast<float>(g_s.h), 0.0f, 1.0f };
        g_s.ctx->RSSetViewports(1, &vp);

        CubeCB cb{ { static_cast<float>(g_s.w), static_cast<float>(g_s.h) }, t, 0.0f };
        g_s.ctx->UpdateSubresource(g_s.cb.Get(), 0, nullptr, &cb, 0, 0);
        g_s.ctx->IASetInputLayout(nullptr);
        g_s.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_s.ctx->RSSetState(g_s.rast.Get());
        g_s.ctx->VSSetShader(g_s.vs.Get(), nullptr, 0);
        g_s.ctx->PSSetShader(g_s.ps.Get(), nullptr, 0);
        ID3D11Buffer* cbs[1] = { g_s.cb.Get() };
        g_s.ctx->PSSetConstantBuffers(0, 1, cbs);
        g_s.ctx->Draw(3, 0);
        g_s.sc->Present(0, 0);
        frames++;

        double dtTitle = static_cast<double>(now.QuadPart - lastTitle.QuadPart) / freq.QuadPart;
        if (dtTitle >= 0.4 && !g_s.fullscreen) {
            wchar_t title[128]{};
            swprintf_s(title, L"winscope-cube | %ux%u | %.1f FPS | F11 Cheia | ESC Sair",
                g_s.w, g_s.h, static_cast<double>(frames) / dtTitle);
            SetWindowTextW(hwnd, title);
            frames = 0;
            lastTitle = now;
        }

        const double targetMs = 1000.0 / g_s.targetFps;
        for (;;) {
            QueryPerformanceCounter(&now);
            double elapsedMs = static_cast<double>(now.QuadPart - lastFrame.QuadPart) * 1000.0 / freq.QuadPart;
            if (elapsedMs >= targetMs) { lastFrame = now; break; }
            if (targetMs - elapsedMs > 2.0) Sleep(1);
            else YieldProcessor();
        }
    }
    return 0;
}
