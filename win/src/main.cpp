// win/src/main.cpp
// Etapa 3: Captura real DXGI + upscale.hlsl + atalhos F2 (fonte), F3 (nitidez), F4 (zoom).
// Feche pelo botão X, tecla ESC ou atalho global Ctrl+Alt+Q.

#include <windows.h>
#include <cstdint>
#include <cstdio>

bool InitCompositor(HWND hwnd, uint32_t width, uint32_t height);
void ResizeCompositor(uint32_t width, uint32_t height);
void RenderAndPresentFrame(float elapsedSec);
void ShutdownCompositor();
void ToggleCaptureMode();
void CycleSharpness();
void CycleZoom();
bool IsUsingCapture();
bool IsShaderReady();
float GetSharpness();
float GetZoom();
void FramePacerInit();
void FramePacerWait(double targetFps);

namespace {
bool g_running = true;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            ResizeCompositor(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            g_running = false;
            PostQuitMessage(0);
            return 0;
        }
        if (wParam == VK_F2) { ToggleCaptureMode(); return 0; }
        if (wParam == VK_F3) { CycleSharpness(); return 0; }
        if (wParam == VK_F4) { CycleZoom(); return 0; }
        break;
    case WM_DESTROY:
        g_running = false;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WinScopeWindowClass";
    RegisterClassExW(&wc);

    RECT rc{ 0, 0, 960, 540 };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"winscope — Etapa 3 (F2 Tela/Teste | F3 Nitidez | F4 Zoom | ESC Fecha)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;

    if (!InitCompositor(hwnd, 960, 540)) {
        MessageBoxW(hwnd, L"Falha ao inicializar D3D11.", L"winscope", MB_OK | MB_ICONERROR);
        DestroyWindow(hwnd);
        return 2;
    }

    RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT, 'Q');
    ShowWindow(hwnd, nCmdShow);
    FramePacerInit();

    LARGE_INTEGER freq{}, start{}, lastTitle{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    lastTitle = start;
    uint32_t frames = 0;

    MSG msg{};
    while (g_running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT || (msg.message == WM_HOTKEY && msg.wParam == 1)) {
                g_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        QueryPerformanceCounter(&now);
        const float elapsedSec = static_cast<float>(
            static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart)
        );

        RenderAndPresentFrame(elapsedSec);
        frames++;

        const double dtTitle =
            static_cast<double>(now.QuadPart - lastTitle.QuadPart) / static_cast<double>(freq.QuadPart);
        if (dtTitle >= 0.4) {
            const double fps = static_cast<double>(frames) / dtTitle;
            wchar_t title[200]{};
            swprintf_s(
                title,
                L"winscope | %.1f FPS | %s | Shader: %s | Nitidez: %.0f%% | Zoom: %.1fx | F2/F3/F4",
                fps,
                IsUsingCapture() ? L"CAPTURA" : L"TESTE",
                IsShaderReady() ? L"OK" : L"ERRO",
                GetSharpness() * 100.0f,
                GetZoom()
            );
            SetWindowTextW(hwnd, title);
            frames = 0;
            lastTitle = now;
        }

        FramePacerWait(60.0);
    }

    UnregisterHotKey(nullptr, 1);
    ShutdownCompositor();
    return 0;
}
