// win/src/main.cpp
// Etapa 2: Janela real D3D11 com loop de frame pacing e FPS no título.
// Feche pelo botão X, tecla ESC ou atalho global Ctrl+Alt+Q.

#include <windows.h>
#include <cstdint>
#include <cstdio>

bool InitCompositor(HWND hwnd, uint32_t width, uint32_t height);
void ResizeCompositor(uint32_t width, uint32_t height);
void RenderAndPresentFrame(float elapsedSec);
void ShutdownCompositor();
void FramePacerInit();
void FramePacerWait(double targetFps);

namespace {
bool g_running = true;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            const uint32_t w = LOWORD(lParam);
            const uint32_t h = HIWORD(lParam);
            ResizeCompositor(w, h);
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            g_running = false;
            PostQuitMessage(0);
            return 0;
        }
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

    // Janela segura (800x450) para validar D3D11/FPS antes do modo fullscreen overlay
    RECT rc{ 0, 0, 800, 450 };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"winscope — Etapa 2 (D3D11 Flip Discard | ESC ou Ctrl+Alt+Q fecha)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;

    if (!InitCompositor(hwnd, 800, 450)) {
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
        if (dtTitle >= 0.5) {
            const double fps = static_cast<double>(frames) / dtTitle;
            wchar_t title[160]{};
            swprintf_s(
                title,
                L"winscope | %.1f FPS (alvo 60) | D3D11 TEARING | ESC fecha",
                fps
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
