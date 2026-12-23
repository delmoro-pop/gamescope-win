// win/src/main.cpp
// Etapa 5: CLI completo (estilo gamescope), perfis (entrada/media/topo), launcher de game.exe e Demo 3D.
// Exemplo: winscope.exe --profile entrada -w 960 -h 540 -W 1280 -H 720 -F cas -r 60 -- "C:\Jogos\jogo.exe"

#include <windows.h>
#include <shellapi.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

struct WinScopeOptions {
    uint32_t inW;
    uint32_t inH;
    uint32_t outW;
    uint32_t outH;
    double targetFps;
    int filterMode;
    int scalerMode;
    float sharpness;
    UINT monitorIndex;
    bool fullscreen;
    bool allowTearing;
    bool demoMode;
    const wchar_t* profileName;
};

bool InitCompositor(HWND hwnd, const WinScopeOptions& opts);
void ResizeCompositor(uint32_t width, uint32_t height);
void RenderAndPresentFrame(float elapsedSec);
void ShutdownCompositor();
void ToggleDemoMode();
void CycleMonitor();
void CycleFilterMode();
void CycleScalerMode();
void CycleSharpness();
void CycleZoom();
bool IsDemoMode();
const wchar_t* GetFilterLabel();
const wchar_t* GetScalerLabel();
UINT GetMonitorIndex();
UINT GetMonitorCount();
float GetSharpness();
float GetZoom();
void FramePacerInit();
void FramePacerWait(double targetFps);

namespace {
bool g_running = true;
bool g_fullscreen = false;
WINDOWPLACEMENT g_prevPlacement{ sizeof(g_prevPlacement) };
DWORD g_prevStyle = 0;

int ParseFilter(const std::wstring& s) {
    if (s == L"pixel" || s == L"nearest") return 0;
    if (s == L"linear") return 1;
    if (s == L"cas" || s == L"cas-lite") return 2;
    if (s == L"sgsr") return 3;
    if (s == L"fsr" || s == L"fsr1") return 4;
    if (s == L"nis") return 5;
    return 2;
}

int ParseScaler(const std::wstring& s) {
    if (s == L"fill") return 1;
    if (s == L"integer" || s == L"int") return 2;
    if (s == L"stretch") return 3;
    return 0;
}

void ApplyProfilePreset(WinScopeOptions& opts, const std::wstring& prof) {
    if (prof == L"media" || prof == L"mid") {
        opts.profileName = L"MEDIA";
        opts.inW = 1280; opts.inH = 720;
        opts.outW = 1920; opts.outH = 1080;
        opts.targetFps = 60.0;
        opts.filterMode = 4; // FSR
        opts.sharpness = 0.60f;
        opts.allowTearing = true;
    } else if (prof == L"topo" || prof == L"high") {
        opts.profileName = L"TOPO";
        opts.inW = 1920; opts.inH = 1080;
        opts.outW = 2560; opts.outH = 1440;
        opts.targetFps = 144.0;
        opts.filterMode = 5; // NIS
        opts.sharpness = 0.70f;
        opts.allowTearing = true;
    } else {
        opts.profileName = L"ENTRADA";
        opts.inW = 960; opts.inH = 540;
        opts.outW = 1280; opts.outH = 720;
        opts.targetFps = 60.0;
        opts.filterMode = 2; // CAS-lite
        opts.sharpness = 0.50f;
        opts.allowTearing = true;
    }
}

void ToggleBorderlessFullscreen(HWND hwnd) {
    if (!g_fullscreen) {
        g_prevStyle = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
        if (GetWindowPlacement(hwnd, &g_prevPlacement)) {
            MONITORINFO mi{ sizeof(mi) };
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                SetWindowLongW(hwnd, GWL_STYLE, g_prevStyle & ~WS_OVERLAPPEDWINDOW);
                SetWindowPos(
                    hwnd, HWND_TOP,
                    mi.rcMonitor.left, mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED
                );
                g_fullscreen = true;
            }
        }
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, g_prevStyle);
        SetWindowPlacement(hwnd, &g_prevPlacement);
        SetWindowPos(
            hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED
        );
        g_fullscreen = false;
    }
}

HANDLE LaunchGameCommand(const std::wstring& cmdLine) {
    if (cmdLine.empty()) return nullptr;
    std::vector<wchar_t> buf(cmdLine.begin(), cmdLine.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        return pi.hProcess;
    }
    return nullptr;
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            ResizeCompositor(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) { g_running = false; PostQuitMessage(0); return 0; }
        if (wParam == VK_F2) { ToggleDemoMode(); return 0; }
        if (wParam == VK_F3) { CycleSharpness(); return 0; }
        if (wParam == VK_F4) { CycleZoom(); return 0; }
        if (wParam == VK_F5) { CycleMonitor(); return 0; }
        if (wParam == VK_F6) { CycleFilterMode(); return 0; }
        if (wParam == VK_F7) { CycleScalerMode(); return 0; }
        if (wParam == VK_F11) { ToggleBorderlessFullscreen(hwnd); return 0; }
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
    WinScopeOptions opts{
        960, 540,
        1280, 720,
        60.0,
        2,
        0,
        0.50f,
        0,
        true,
        true,
        false,
        L"ENTRADA"
    };

    std::wstring gameCmd;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        bool afterDash = false;
        for (int i = 1; i < argc; ++i) {
            std::wstring a = argv[i];
            if (afterDash) {
                if (!gameCmd.empty()) gameCmd += L" ";
                gameCmd += (a.find(L' ') != std::wstring::npos) ? (L"\"" + a + L"\"") : a;
                continue;
            }
            if (a == L"--") { afterDash = true; continue; }
            if (a == L"--help" || a == L"-?") {
                MessageBoxW(
                    nullptr,
                    L"Uso: winscope.exe [opções] [-- game.exe]\n\n"
                    L"  --profile <entrada|media|topo>\n"
                    L"  -w <inW> -h <inH>   Resolução interna\n"
                    L"  -W <outW> -H <outH> Resolução de saída\n"
                    L"  -r <fps>            Limite de FPS\n"
                    L"  -F <pixel|linear|cas|sgsr|fsr|nis>\n"
                    L"  -S <fit|fill|integer|stretch>\n"
                    L"  --sharpness <0-10>\n"
                    L"  --monitor <0|1|2>\n"
                    L"  -f / --fullscreen   Tela cheia sem borda\n"
                    L"  --immediate-flips / --vsync\n"
                    L"  --demo              Cubo 3D + Anel FurMark na GPU\n\n"
                    L"Teclas: F2 Demo/Tela | F3 Nitidez | F4 Zoom | F5 Monitor | F6 Upscaler | F7 Escala | F11 Cheia",
                    L"winscope — Ajuda CLI",
                    MB_OK | MB_ICONINFORMATION
                );
                LocalFree(argv);
                return 0;
            }
            if (a == L"--profile" && i + 1 < argc) { ApplyProfilePreset(opts, argv[++i]); continue; }
            if (a == L"-w" && i + 1 < argc) { opts.inW = static_cast<uint32_t>(_wtoi(argv[++i])); continue; }
            if (a == L"-h" && i + 1 < argc) { opts.inH = static_cast<uint32_t>(_wtoi(argv[++i])); continue; }
            if (a == L"-W" && i + 1 < argc) { opts.outW = static_cast<uint32_t>(_wtoi(argv[++i])); continue; }
            if (a == L"-H" && i + 1 < argc) { opts.outH = static_cast<uint32_t>(_wtoi(argv[++i])); continue; }
            if (a == L"-r" && i + 1 < argc) { opts.targetFps = _wtof(argv[++i]); continue; }
            if (a == L"-F" && i + 1 < argc) { opts.filterMode = ParseFilter(argv[++i]); continue; }
            if (a == L"-S" && i + 1 < argc) { opts.scalerMode = ParseScaler(argv[++i]); continue; }
            if (a == L"--sharpness" && i + 1 < argc) {
                int sh = _wtoi(argv[++i]);
                if (sh < 0) sh = 0;
                if (sh > 10) sh = 10;
                opts.sharpness = static_cast<float>(sh) / 10.0f;
                continue;
            }
            if (a == L"--monitor" && i + 1 < argc) { opts.monitorIndex = static_cast<UINT>(_wtoi(argv[++i])); continue; }
            if (a == L"-f" || a == L"--fullscreen") { opts.fullscreen = true; continue; }
            if (a == L"--windowed") { opts.fullscreen = false; continue; }
            if (a == L"--immediate-flips") { opts.allowTearing = true; continue; }
            if (a == L"--vsync") { opts.allowTearing = false; continue; }
            if (a == L"--demo") { opts.demoMode = true; continue; }
            // Argumento posicional sem '--' vira comando de jogo
            if (a[0] != L'-') {
                afterDash = true;
                gameCmd = (a.find(L' ') != std::wstring::npos) ? (L"\"" + a + L"\"") : a;
            }
        }
        LocalFree(argv);
    }

    // Sempre que houver jogo, desliga o demo interno
    if (!gameCmd.empty()) {
        opts.demoMode = false;
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WinScopeWindowClass";
    RegisterClassExW(&wc);

    RECT rc{ 0, 0, static_cast<LONG>(opts.outW), static_cast<LONG>(opts.outH) };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"winscope — Etapa 5 (F2 Demo/Tela | F6 Upscaler | F7 Escala | F11 Cheia)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;

    if (!InitCompositor(hwnd, opts)) {
        MessageBoxW(hwnd, L"Falha ao inicializar D3D11.", L"winscope", MB_OK | MB_ICONERROR);
        DestroyWindow(hwnd);
        return 2;
    }

    HANDLE gameProc = nullptr;
    if (!gameCmd.empty()) {
        gameProc = LaunchGameCommand(gameCmd);
        if (gameProc) opts.demoMode = false;
    }

    RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT, 'Q');
    RegisterHotKey(nullptr, 2, MOD_CONTROL | MOD_ALT, 'F');
    ShowWindow(hwnd, nCmdShow);
    if (opts.fullscreen) {
        ToggleBorderlessFullscreen(hwnd);
    }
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
            if (msg.message == WM_HOTKEY && msg.wParam == 2) {
                ToggleBorderlessFullscreen(hwnd);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        if (gameProc && WaitForSingleObject(gameProc, 0) == WAIT_OBJECT_0) {
            CloseHandle(gameProc);
            gameProc = nullptr;
        }

        QueryPerformanceCounter(&now);
        const float elapsedSec = static_cast<float>(
            static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart)
        );

        RenderAndPresentFrame(elapsedSec);
        frames++;

        const double dtTitle =
            static_cast<double>(now.QuadPart - lastTitle.QuadPart) / static_cast<double>(freq.QuadPart);
        if (dtTitle >= 0.4 && !g_fullscreen) {
            const double fps = static_cast<double>(frames) / dtTitle;
            wchar_t title[320]{};
            swprintf_s(
                title,
                L"winscope [%s] | %.1f FPS | %s M%u/%u | %ux%u->%ux%u | %s/%s %.0f%% | %.1fx",
                opts.profileName,
                fps,
                IsDemoMode() ? L"DEMO" : L"CAPTURA",
                GetMonitorIndex(),
                GetMonitorCount(),
                opts.inW, opts.inH,
                opts.outW, opts.outH,
                GetFilterLabel(),
                GetScalerLabel(),
                GetSharpness() * 100.0f,
                GetZoom()
            );
            SetWindowTextW(hwnd, title);
            frames = 0;
            lastTitle = now;
        }

        FramePacerWait(opts.targetFps > 1.0 ? opts.targetFps : 60.0);
    }

    if (gameProc) CloseHandle(gameProc);
    UnregisterHotKey(nullptr, 2);
    UnregisterHotKey(nullptr, 1);
    ShutdownCompositor();
    return 0;
}
