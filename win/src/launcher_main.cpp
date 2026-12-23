// win/src/launcher_main.cpp
// Launcher nativo (.exe) estilo Magpie / Lossless Scaling com suporte completo a Gamepad (XInput),
// Teclado e Mouse. Zero dependências externas — compilado junto no GitHub Actions.

#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <xinput.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace {

// ---- Dados de configuração ----
struct ProfileDef {
    const wchar_t* key;
    const wchar_t* title;
    const wchar_t* sub;
    int inW, inH, outW, outH;
    int fps;
    int filterIdx;
    int scalerIdx;
    int sharp; // 0..10
};

struct ResPreset {
    int inW, inH, outW, outH;
    const wchar_t* label;
};

constexpr const wchar_t* kFilters[] = { L"pixel", L"linear", L"cas", L"sgsr", L"fsr", L"nis" };
constexpr const wchar_t* kFilterLabels[] = {
    L"PIXEL (Retro)", L"LINEAR (Bilinear)", L"CAS (AMD leve)",
    L"SGSR (Qualcomm)", L"FSR 1 (EASU+RCAS)", L"NIS (NVIDIA)"
};
constexpr int kFilterCount = 6;

constexpr const wchar_t* kScalers[] = { L"fit", L"fill", L"integer", L"stretch" };
constexpr const wchar_t* kScalerLabels[] = { L"fit (proporção)", L"fill (preencher)", L"integer (exato)", L"stretch (esticar)" };
constexpr int kScalerCount = 4;

constexpr int kFpsOptions[] = { 30, 60, 75, 90, 120, 144, 165, 240 };
constexpr int kFpsCount = 8;

constexpr int kDelayOptions[] = { 0, 3, 5 };
constexpr const wchar_t* kDelayLabels[] = { L"Imediato", L"3 seg", L"5 seg" };
constexpr int kDelayCount = 3;

constexpr ProfileDef kProfiles[] = {
    { L"entrada", L"Entrada / iGPU", L"540p → 720p · CAS",    960,  540,  1280, 720,  60,  2, 0, 5 },
    { L"media",   L"Média / 1080p",  L"720p → 1080p · FSR",   1280, 720,  1920, 1080, 60,  4, 0, 6 },
    { L"topo",    L"Topo / 1440p",   L"1080p → 1440p · NIS",  1920, 1080, 2560, 1440, 144, 5, 0, 7 },
    { L"entrada", L"Retro / Pixel",  L"360p → 720p · Pixel",  640,  360,  1280, 720,  60,  0, 2, 0 },
};
constexpr int kProfileCount = 4;

constexpr ResPreset kResPresets[] = {
    { 640,  360,  1280, 720,  L"360p → 720p" },
    { 960,  540,  1280, 720,  L"540p → 720p" },
    { 1280, 720,  1920, 1080, L"720p → 1080p" },
    { 1600, 900,  1920, 1080, L"900p → 1080p" },
    { 1920, 1080, 2560, 1440, L"1080p → 1440p" },
    { 1920, 1080, 3840, 2160, L"1080p → 4K" },
};
constexpr int kResPresetCount = 6;

// IDs de foco (navegáveis por Gamepad, Teclado e Mouse)
enum FocusId {
    F_PROF_0 = 0,
    F_PROF_1,
    F_PROF_2,
    F_PROF_3,
    F_FILTER,
    F_SCALER,
    F_SHARP,
    F_RES,
    F_FPS,
    F_MONITOR,
    F_FULLSCREEN,
    F_TEARING,
    F_GAME,
    F_DELAY,
    F_SCALE_BTN,
    F_DEMO_BTN,
    F_COUNT
};

// Paleta escura minimalista
constexpr COLORREF cBgMain    = RGB(14, 17, 23);
constexpr COLORREF cBgSide    = RGB(19, 24, 33);
constexpr COLORREF cBgCard    = RGB(24, 30, 41);
constexpr COLORREF cBgCtrl    = RGB(15, 19, 27);
constexpr COLORREF cBgHover   = RGB(30, 44, 68);
constexpr COLORREF cBorder    = RGB(44, 55, 72);
constexpr COLORREF cAccent    = RGB(79, 142, 247);
constexpr COLORREF cAccentLit = RGB(103, 160, 255);
constexpr COLORREF cAccentDk  = RGB(8, 17, 31);
constexpr COLORREF cTextMain  = RGB(237, 241, 247);
constexpr COLORREF cTextSub   = RGB(152, 164, 181);
constexpr COLORREF cTextMute  = RGB(118, 130, 148);
constexpr COLORREF cBlueTxt   = RGB(147, 197, 253);
constexpr COLORREF cGreenTxt  = RGB(110, 231, 183);

// Estado global
struct AppState {
    HWND hwnd = nullptr;
    float dpiScale = 1.0f;
    int activeProfile = 0;
    int focus = F_SCALE_BTN;
    int filterIdx = 2;
    int scalerIdx = 0;
    int sharp = 5;
    int resIdx = 1;
    int fpsIdx = 1;
    int monitorIdx = 0;
    bool fullscreen = true;
    bool allowTearing = true;
    int delayIdx = 1; // 3 seg
    std::wstring gamePath;

    int countdown = 0;
    ULONGLONG lastTickMs = 0;
    std::wstring statusText = L"Pronto. Use mouse, teclado ou controle (D-Pad / A / B / LB / RB).";

    bool gamepadConnected = false;
    int gamepadIndex = -1;
    WORD prevButtons = 0;
    int prevStickX = 0;
    int prevStickY = 0;
    ULONGLONG nextRepeatMs = 0;

    RECT rects[F_COUNT]{};

    HFONT fBrand = nullptr;
    HFONT fTitle = nullptr;
    HFONT fBody = nullptr;
    HFONT fBold = nullptr;
    HFONT fSmall = nullptr;
    HFONT fMono = nullptr;
};

AppState g;

int S(int px) {
    return static_cast<int>(std::lround(static_cast<float>(px) * g.dpiScale));
}

void CreateFonts() {
    auto mk = [](int size, int weight, const wchar_t* face) {
        return CreateFontW(
            -S(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face
        );
    };
    g.fBrand = mk(21, FW_SEMIBOLD, L"Segoe UI");
    g.fTitle = mk(14, FW_SEMIBOLD, L"Segoe UI");
    g.fBody  = mk(13, FW_NORMAL,   L"Segoe UI");
    g.fBold  = mk(13, FW_SEMIBOLD, L"Segoe UI");
    g.fSmall = mk(11, FW_NORMAL,   L"Segoe UI");
    g.fMono  = mk(12, FW_NORMAL,   L"Consolas");
}

void DestroyFonts() {
    HFONT* list[] = { &g.fBrand, &g.fTitle, &g.fBody, &g.fBold, &g.fSmall, &g.fMono };
    for (HFONT* f : list) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

void FindMatchingResAndFps(int inW, int inH, int outW, int outH, int fps) {
    for (int i = 0; i < kResPresetCount; ++i) {
        if (kResPresets[i].inW == inW && kResPresets[i].inH == inH &&
            kResPresets[i].outW == outW && kResPresets[i].outH == outH) {
            g.resIdx = i;
            break;
        }
    }
    for (int i = 0; i < kFpsCount; ++i) {
        if (kFpsOptions[i] == fps) { g.fpsIdx = i; break; }
    }
}

void ApplyProfile(int idx) {
    idx = (idx + kProfileCount) % kProfileCount;
    g.activeProfile = idx;
    const ProfileDef& p = kProfiles[idx];
    g.filterIdx = p.filterIdx;
    g.scalerIdx = p.scalerIdx;
    g.sharp = p.sharp;
    FindMatchingResAndFps(p.inW, p.inH, p.outW, p.outH, p.fps);
    g.statusText = std::wstring(L"Perfil selecionado: ") + p.title;
}

void ComputeLayout() {
    const int sideW = S(210);
    // Sidebar profiles
    int py = S(84);
    for (int i = 0; i < kProfileCount; ++i) {
        g.rects[F_PROF_0 + i] = { S(12), py, sideW - S(12), py + S(58) };
        py += S(66);
    }

    const int x0 = sideW + S(20);
    const int cw = S(530);
    const int inL = x0 + S(16);
    const int inR = x0 + cw - S(16);
    const int halfW = (inR - inL - S(14)) / 2;

    // Card 1: Escalonamento (y = 18 .. 166)
    g.rects[F_FILTER] = { inL, S(76), inL + halfW, S(112) };
    g.rects[F_SCALER] = { inL + halfW + S(14), S(76), inR, S(112) };
    g.rects[F_SHARP]  = { inL, S(124), inR, S(156) };

    // Card 2: Captura e desempenho (y = 180 .. 310)
    const int thirdW = (inR - inL - S(24)) / 3;
    g.rects[F_RES]     = { inL, S(234), inL + thirdW + S(32), S(268) };
    g.rects[F_FPS]     = { g.rects[F_RES].right + S(12), S(234), g.rects[F_RES].right + S(12) + thirdW - S(18), S(268) };
    g.rects[F_MONITOR] = { g.rects[F_FPS].right + S(12), S(234), inR, S(268) };
    g.rects[F_FULLSCREEN] = { inL, S(276), inL + halfW, S(302) };
    g.rects[F_TEARING]    = { inL + halfW + S(14), S(276), inR, S(302) };

    // Card 3: Alvo e ativação (y = 324 .. 416)
    g.rects[F_GAME]  = { inL, S(358), inR - S(136), S(394) };
    g.rects[F_DELAY] = { inR - S(124), S(358), inR, S(394) };

    // Botões principais (y = 434 .. 488)
    g.rects[F_SCALE_BTN] = { x0, S(434), x0 + S(340), S(488) };
    g.rects[F_DEMO_BTN]  = { x0 + S(354), S(434), x0 + cw, S(488) };
}

std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

void LaunchWinScope(bool forceDemo) {
    const std::wstring dir = GetExeDirectory();
    const std::wstring exePath = dir + L"\\winscope.exe";

    DWORD attrs = GetFileAttributesW(exePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        g.statusText = L"Erro: winscope.exe não encontrado na mesma pasta.";
        InvalidateRect(g.hwnd, nullptr, FALSE);
        return;
    }

    const ProfileDef& prof = kProfiles[g.activeProfile];
    const ResPreset& res = kResPresets[g.resIdx];
    const int fps = kFpsOptions[g.fpsIdx];

    wchar_t args[512]{};
    swprintf_s(
        args,
        L"--profile %s -w %d -h %d -W %d -H %d -r %d -F %s -S %s --sharpness %d --monitor %d %s%s",
        prof.key,
        res.inW, res.inH,
        res.outW, res.outH,
        fps,
        kFilters[g.filterIdx],
        kScalers[g.scalerIdx],
        g.sharp,
        g.monitorIdx,
        (g.fullscreen && !forceDemo) ? L"-f " : L"",
        g.allowTearing ? L"--immediate-flips" : L"--vsync"
    );

    std::wstring cmd = L"\"" + exePath + L"\" " + args;
    if (forceDemo) {
        cmd += L" --demo";
    } else if (!g.gamePath.empty()) {
        cmd += L" -- \"" + g.gamePath + L"\"";
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(
            exePath.c_str(),
            &cmd[0],
            nullptr, nullptr, FALSE, 0, nullptr,
            dir.c_str(),
            &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        g.statusText = forceDemo
            ? L"Demo Cubo 3D aberto! (Ctrl+Alt+Q ou ESC para fechar)"
            : L"Overlay iniciado! (Ctrl+Alt+Q ou ESC para fechar)";
    } else {
        g.statusText = L"Falha ao abrir winscope.exe.";
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void BrowseGameExe() {
    wchar_t path[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Executáveis (*.exe)\0*.exe\0Todos (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        g.gamePath = path;
        g.statusText = L"Jogo selecionado!";
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void StartScaling() {
    const int delaySec = kDelayOptions[g.delayIdx];
    if (delaySec <= 0) {
        LaunchWinScope(false);
        return;
    }
    g.countdown = delaySec;
    g.lastTickMs = GetTickCount64();
    g.statusText = L"Contagem iniciada — clique no jogo alvo...";
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void AdjustValue(int id, int delta) {
    switch (id) {
        case F_PROF_0:
        case F_PROF_1:
        case F_PROF_2:
        case F_PROF_3:
            if (delta > 0) g.focus = F_FILTER;
            break;
        case F_FILTER:
            g.filterIdx = (g.filterIdx + delta + kFilterCount) % kFilterCount;
            break;
        case F_SCALER:
            g.scalerIdx = (g.scalerIdx + delta + kScalerCount) % kScalerCount;
            break;
        case F_SHARP:
            g.sharp = std::clamp(g.sharp + delta, 0, 10);
            break;
        case F_RES:
            g.resIdx = (g.resIdx + delta + kResPresetCount) % kResPresetCount;
            break;
        case F_FPS:
            g.fpsIdx = (g.fpsIdx + delta + kFpsCount) % kFpsCount;
            break;
        case F_MONITOR:
            g.monitorIdx = (g.monitorIdx + delta + 3) % 3;
            break;
        case F_FULLSCREEN:
            g.fullscreen = !g.fullscreen;
            break;
        case F_TEARING:
            g.allowTearing = !g.allowTearing;
            break;
        case F_DELAY:
            g.delayIdx = (g.delayIdx + delta + kDelayCount) % kDelayCount;
            break;
        case F_GAME:
            if (delta < 0 && !g.gamePath.empty()) {
                g.gamePath.clear();
                g.statusText = L"Modo captura de janela ativa restaurado.";
            }
            break;
        case F_SCALE_BTN:
            if (delta > 0) g.focus = F_DEMO_BTN;
            break;
        case F_DEMO_BTN:
            if (delta < 0) g.focus = F_SCALE_BTN;
            break;
        default:
            break;
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void ActivateItem(int id) {
    if (id >= F_PROF_0 && id <= F_PROF_3) {
        ApplyProfile(id - F_PROF_0);
    } else if (id == F_GAME) {
        BrowseGameExe();
    } else if (id == F_SCALE_BTN) {
        StartScaling();
    } else if (id == F_DEMO_BTN) {
        g.countdown = 0;
        LaunchWinScope(true);
    } else {
        AdjustValue(id, 1);
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void MoveFocus(int dirY) {
    int next = (g.focus + dirY + F_COUNT) % F_COUNT;
    g.focus = next;
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void PollGamepad() {
    XINPUT_STATE st{};
    bool found = false;
    int idx = -1;
    for (DWORD i = 0; i < 4; ++i) {
        if (XInputGetState(i, &st) == ERROR_SUCCESS) {
            found = true;
            idx = static_cast<int>(i);
            break;
        }
    }

    if (found != g.gamepadConnected || idx != g.gamepadIndex) {
        g.gamepadConnected = found;
        g.gamepadIndex = idx;
        InvalidateRect(g.hwnd, nullptr, FALSE);
    }

    if (!found || GetForegroundWindow() != g.hwnd) {
        g.prevButtons = 0;
        g.prevStickX = 0;
        g.prevStickY = 0;
        return;
    }

    const WORD btn = st.Gamepad.wButtons;
    const WORD pressed = static_cast<WORD>(btn & ~g.prevButtons);
    const ULONGLONG now = GetTickCount64();

    // Botões de disparo único
    if (pressed & XINPUT_GAMEPAD_A) ActivateItem(g.focus);
    if (pressed & XINPUT_GAMEPAD_X) { g.countdown = 0; LaunchWinScope(true); }
    if (pressed & XINPUT_GAMEPAD_START) StartScaling();
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) { ApplyProfile(g.activeProfile - 1); InvalidateRect(g.hwnd, nullptr, FALSE); }
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) { ApplyProfile(g.activeProfile + 1); InvalidateRect(g.hwnd, nullptr, FALSE); }
    if (pressed & XINPUT_GAMEPAD_B) {
        if (g.countdown > 0) {
            g.countdown = 0;
            g.statusText = L"Contagem cancelada.";
            InvalidateRect(g.hwnd, nullptr, FALSE);
        } else {
            PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
        }
    }

    // Direções (D-Pad + analógico esquerdo com repeat)
    constexpr SHORT kDz = 16000;
    int dirY = 0;
    if ((btn & XINPUT_GAMEPAD_DPAD_UP) || st.Gamepad.sThumbLY > kDz) dirY = -1;
    else if ((btn & XINPUT_GAMEPAD_DPAD_DOWN) || st.Gamepad.sThumbLY < -kDz) dirY = 1;

    int dirX = 0;
    if ((btn & XINPUT_GAMEPAD_DPAD_LEFT) || st.Gamepad.sThumbLX < -kDz) dirX = -1;
    else if ((btn & XINPUT_GAMEPAD_DPAD_RIGHT) || st.Gamepad.sThumbLX > kDz) dirX = 1;

    const bool stickChanged = (dirX != g.prevStickX) || (dirY != g.prevStickY);
    if ((dirX != 0 || dirY != 0) && (stickChanged || now >= g.nextRepeatMs)) {
        if (dirY != 0) MoveFocus(dirY);
        if (dirX != 0) AdjustValue(g.focus, dirX);
        g.nextRepeatMs = now + (stickChanged ? 280ULL : 120ULL);
    }

    g.prevButtons = btn;
    g.prevStickX = dirX;
    g.prevStickY = dirY;
}

// ---- Desenho GDI Double-Buffered ----
void DrawRoundBox(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, borderW, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, S(radius), S(radius));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void DrawTxt(HDC hdc, const std::wstring& txt, RECT r, HFONT font, COLORREF color, UINT flags) {
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextW(hdc, txt.c_str(), static_cast<int>(txt.size()), &r, flags | DT_NOPREFIX);
}

void PaintControlField(HDC hdc, int id, const wchar_t* label, const std::wstring& value, bool mono = false) {
    const RECT& r = g.rects[id];
    const bool focused = (g.focus == id);
    DrawTxt(hdc, label, { r.left, r.top - S(18), r.right, r.top - S(2) }, g.fSmall, cTextMute, DT_LEFT | DT_SINGLELINE);
    DrawRoundBox(hdc, r, 6, cBgCtrl, focused ? cAccent : cBorder, focused ? 2 : 1);
    DrawTxt(hdc, value, { r.left + S(10), r.top, r.right - S(22), r.bottom },
        mono ? g.fMono : g.fBody, cTextMain, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTxt(hdc, L"◂▸", { r.right - S(24), r.top, r.right - S(6), r.bottom },
        g.fSmall, focused ? cBlueTxt : cTextMute, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

void PaintUI(HDC hdc, int width, int height) {
    // Fundo principal
    RECT all{ 0, 0, width, height };
    HBRUSH bgBr = CreateSolidBrush(cBgMain);
    FillRect(hdc, &all, bgBr);
    DeleteObject(bgBr);

    // Sidebar esquerda
    const int sideW = S(210);
    RECT side{ 0, 0, sideW, height };
    HBRUSH sideBr = CreateSolidBrush(cBgSide);
    FillRect(hdc, &side, sideBr);
    DeleteObject(sideBr);

    HPEN divPen = CreatePen(PS_SOLID, 1, cBorder);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, sideW, 0, nullptr);
    LineTo(hdc, sideW, height);
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    // Logo / Título
    DrawTxt(hdc, L"winscope", { S(18), S(16), sideW - S(12), S(48) }, g.fBrand, cTextMain, DT_LEFT | DT_SINGLELINE);
    DrawTxt(hdc, L"Perfis (LB / RB)", { S(18), S(56), sideW - S(12), S(76) }, g.fSmall, cTextMute, DT_LEFT | DT_SINGLELINE);

    // Botões de perfil
    for (int i = 0; i < kProfileCount; ++i) {
        const RECT& r = g.rects[F_PROF_0 + i];
        const bool active = (g.activeProfile == i);
        const bool focused = (g.focus == F_PROF_0 + i);
        DrawRoundBox(hdc, r, 8, active ? cBgHover : cBgSide, focused ? cAccent : (active ? cBgHover : cBgSide), focused ? 2 : 1);
        DrawTxt(hdc, kProfiles[i].title, { r.left + S(12), r.top + S(10), r.right - S(8), r.top + S(32) },
            g.fBold, active ? cBlueTxt : cTextMain, DT_LEFT | DT_SINGLELINE);
        DrawTxt(hdc, kProfiles[i].sub, { r.left + S(12), r.top + S(32), r.right - S(8), r.bottom - S(6) },
            g.fSmall, cTextSub, DT_LEFT | DT_SINGLELINE);
    }

    // Indicador de entrada na base da sidebar
    DrawTxt(
        hdc,
        g.gamepadConnected ? L"Controle XInput ativo" : L"Teclado / Mouse",
        { S(16), height - S(46), sideW - S(10), height - S(26) },
        g.fSmall,
        g.gamepadConnected ? cGreenTxt : cTextMute,
        DT_LEFT | DT_SINGLELINE
    );
    DrawTxt(
        hdc,
        L"A: Ok · X: Demo · B: Sair",
        { S(16), height - S(26), sideW - S(10), height - S(8) },
        g.fSmall,
        cTextMute,
        DT_LEFT | DT_SINGLELINE
    );

    // Cards à direita
    const int x0 = sideW + S(20);
    const int cw = S(530);
    RECT card1{ x0, S(18), x0 + cw, S(166) };
    RECT card2{ x0, S(180), x0 + cw, S(310) };
    RECT card3{ x0, S(324), x0 + cw, S(416) };
    DrawRoundBox(hdc, card1, 10, cBgCard, cBorder);
    DrawRoundBox(hdc, card2, 10, cBgCard, cBorder);
    DrawRoundBox(hdc, card3, 10, cBgCard, cBorder);

    DrawTxt(hdc, L"Escalonamento", { card1.left + S(16), card1.top + S(12), card1.right - S(16), card1.top + S(36) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    PaintControlField(hdc, F_FILTER, L"Algoritmo (-F)", kFilterLabels[g.filterIdx]);
    PaintControlField(hdc, F_SCALER, L"Modo (-S)", kScalerLabels[g.scalerIdx]);

    // Slider de Nitidez
    {
        const RECT& sr = g.rects[F_SHARP];
        const bool focused = (g.focus == F_SHARP);
        if (focused) DrawRoundBox(hdc, sr, 6, cBgCard, cAccent, 2);
        wchar_t sharpTxt[32]{};
        swprintf_s(sharpTxt, L"Nitidez: %d%%", g.sharp * 10);
        DrawTxt(hdc, sharpTxt, { sr.left + S(8), sr.top, sr.left + S(112), sr.bottom }, g.fBody, cTextSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const int barL = sr.left + S(118);
        const int barR = sr.right - S(14);
        const int midY = (sr.top + sr.bottom) / 2;
        DrawRoundBox(hdc, { barL, midY - S(4), barR, midY + S(4) }, 4, cBgCtrl, cBorder);
        const int fillR = barL + static_cast<int>((barR - barL) * (g.sharp / 10.0f));
        if (fillR > barL) DrawRoundBox(hdc, { barL, midY - S(4), fillR, midY + S(4) }, 4, cAccent, cAccent);
        DrawRoundBox(hdc, { fillR - S(7), midY - S(8), fillR + S(7), midY + S(8) }, 8, cTextMain, cAccent, 2);
    }

    // Card 2
    DrawTxt(hdc, L"Captura e desempenho", { card2.left + S(16), card2.top + S(12), card2.right - S(16), card2.top + S(36) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    PaintControlField(hdc, F_RES, L"Resolução (in → out)", kResPresets[g.resIdx].label, true);
    wchar_t fpsTxt[24]{};
    swprintf_s(fpsTxt, L"%d FPS", kFpsOptions[g.fpsIdx]);
    PaintControlField(hdc, F_FPS, L"Limite (-r)", fpsTxt, true);
    wchar_t monTxt[24]{};
    swprintf_s(monTxt, L"Monitor %d", g.monitorIdx + 1);
    PaintControlField(hdc, F_MONITOR, L"Tela (--monitor)", monTxt);

    auto paintCheck = [&](int id, const wchar_t* label, bool checked) {
        const RECT& r = g.rects[id];
        const bool focused = (g.focus == id);
        if (focused) DrawRoundBox(hdc, r, 6, cBgCard, cAccent, 1);
        RECT box{ r.left + S(6), r.top + S(5), r.left + S(22), r.top + S(21) };
        DrawRoundBox(hdc, box, 4, checked ? cAccent : cBgCtrl, checked ? cAccent : cBorder);
        if (checked) DrawTxt(hdc, L"✓", box, g.fSmall, cAccentDk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTxt(hdc, label, { box.right + S(8), r.top, r.right, r.bottom }, g.fSmall, cTextSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    };
    paintCheck(F_FULLSCREEN, L"Tela cheia sem borda (-f)", g.fullscreen);
    paintCheck(F_TEARING, L"Baixa latência (sem VSync)", g.allowTearing);

    // Card 3
    DrawTxt(hdc, L"Jogo (opcional) e ativação", { card3.left + S(16), card3.top + S(12), card3.right - S(16), card3.top + S(34) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    {
        const RECT& gr = g.rects[F_GAME];
        const bool focused = (g.focus == F_GAME);
        DrawRoundBox(hdc, gr, 6, cBgCtrl, focused ? cAccent : cBorder, focused ? 2 : 1);
        std::wstring show = g.gamePath.empty() ? L"Janela ativa (clique ou A para escolher .exe)" : g.gamePath;
        DrawTxt(hdc, show, { gr.left + S(10), gr.top, gr.right - S(10), gr.bottom },
            g.fMono, g.gamePath.empty() ? cTextMute : cTextMain, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }
    PaintControlField(hdc, F_DELAY, L"Atraso", kDelayLabels[g.delayIdx]);

    // Botões principais
    {
        const RECT& bs = g.rects[F_SCALE_BTN];
        const bool focused = (g.focus == F_SCALE_BTN);
        wchar_t lbl[64]{};
        if (g.countdown > 0) swprintf_s(lbl, L"Clique no jogo... %ds", g.countdown);
        else wcscpy_s(lbl, L"Escalar agora  [Start]");
        DrawRoundBox(hdc, bs, 8, focused ? cAccentLit : cAccent, focused ? cTextMain : cAccent, focused ? 2 : 1);
        DrawTxt(hdc, lbl, bs, g.fTitle, cAccentDk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        const RECT& bd = g.rects[F_DEMO_BTN];
        const bool focD = (g.focus == F_DEMO_BTN);
        DrawRoundBox(hdc, bd, 8, cBgCard, focD ? cAccent : cBorder, focD ? 2 : 1);
        DrawTxt(hdc, L"Demo Cubo 3D  [X]", bd, g.fBold, cTextMain, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Status
    DrawTxt(hdc, g.statusText, { x0, S(500), x0 + cw, S(524) }, g.fSmall, cTextSub, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

int HitTest(int x, int y) {
    POINT pt{ x, y };
    for (int i = 0; i < F_COUNT; ++i) {
        if (PtInRect(&g.rects[i], pt)) return i;
    }
    return -1;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            const int w = cr.right - cr.left;
            const int h = cr.bottom - cr.top;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintUI(mem, w, h);
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER: {
            PollGamepad();
            if (g.countdown > 0) {
                ULONGLONG now = GetTickCount64();
                if (now - g.lastTickMs >= 1000ULL) {
                    g.lastTickMs = now;
                    g.countdown--;
                    if (g.countdown <= 0) {
                        LaunchWinScope(false);
                    } else {
                        wchar_t st[64]{};
                        swprintf_s(st, L"Ativando em %d segundo(s)...", g.countdown);
                        g.statusText = st;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const int mx = static_cast<short>(LOWORD(lParam));
            const int my = static_cast<short>(HIWORD(lParam));
            const int id = HitTest(mx, my);
            if (id >= 0) {
                g.focus = id;
                if (id == F_SHARP) {
                    const int barL = g.rects[F_SHARP].left + S(118);
                    const int barR = g.rects[F_SHARP].right - S(14);
                    float t = static_cast<float>(mx - barL) / static_cast<float>(std::max(1, barR - barL));
                    g.sharp = std::clamp(static_cast<int>(std::lround(t * 10.0f)), 0, 10);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    ActivateItem(id);
                }
            }
            return 0;
        }
        case WM_KEYDOWN: {
            switch (wParam) {
                case VK_UP:    MoveFocus(-1); break;
                case VK_DOWN:  MoveFocus(1);  break;
                case VK_TAB:   MoveFocus((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1); break;
                case VK_LEFT:  AdjustValue(g.focus, -1); break;
                case VK_RIGHT: AdjustValue(g.focus, 1);  break;
                case VK_RETURN:
                case VK_SPACE: ActivateItem(g.focus); break;
                case 'Q':
                case 'q':      ApplyProfile(g.activeProfile - 1); InvalidateRect(hwnd, nullptr, FALSE); break;
                case 'E':
                case 'e':      ApplyProfile(g.activeProfile + 1); InvalidateRect(hwnd, nullptr, FALSE); break;
                case 'X':
                case 'x':      g.countdown = 0; LaunchWinScope(true); break;
                case VK_ESCAPE:
                    if (g.countdown > 0) {
                        g.countdown = 0;
                        g.statusText = L"Contagem cancelada.";
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            DestroyFonts();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    g.dpiScale = static_cast<float>(GetDeviceCaps(sdc, LOGPIXELSX)) / 96.0f;
    ReleaseDC(nullptr, sdc);
    if (g.dpiScale < 1.0f) g.dpiScale = 1.0f;

    FindMatchingResAndFps(960, 540, 1280, 720, 60);
    CreateFonts();
    ComputeLayout();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WinScopeLauncherClass";
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{ 0, 0, S(780), S(540) };
    AdjustWindowRect(&wr, style, FALSE);
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    const int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"winscope — Launcher",
        style, posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;
    g.hwnd = hwnd;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    SetTimer(hwnd, 1, 16, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
// win/src/launcher_main.cpp
// Launcher nativo (.exe) estilo Magpie / Lossless Scaling com suporte completo a Gamepad (XInput),
// Teclado e Mouse. Zero dependências externas — compilado junto no GitHub Actions.

#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <xinput.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace {

// ---- Dados de configuração ----
struct ProfileDef {
    const wchar_t* key;
    const wchar_t* title;
    const wchar_t* sub;
    int inW, inH, outW, outH;
    int fps;
    int filterIdx;
    int scalerIdx;
    int sharp; // 0..10
};

struct ResPreset {
    int inW, inH, outW, outH;
    const wchar_t* label;
};

constexpr const wchar_t* kFilters[] = { L"pixel", L"linear", L"cas", L"sgsr", L"fsr", L"nis" };
constexpr const wchar_t* kFilterLabels[] = {
    L"PIXEL (Retro)", L"LINEAR (Bilinear)", L"CAS (AMD leve)",
    L"SGSR (Qualcomm)", L"FSR 1 (EASU+RCAS)", L"NIS (NVIDIA)"
};
constexpr int kFilterCount = 6;

constexpr const wchar_t* kScalers[] = { L"fit", L"fill", L"integer", L"stretch" };
constexpr const wchar_t* kScalerLabels[] = { L"fit (proporção)", L"fill (preencher)", L"integer (exato)", L"stretch (esticar)" };
constexpr int kScalerCount = 4;

constexpr int kFpsOptions[] = { 30, 60, 75, 90, 120, 144, 165, 240 };
constexpr int kFpsCount = 8;

constexpr int kDelayOptions[] = { 0, 3, 5 };
constexpr const wchar_t* kDelayLabels[] = { L"Imediato", L"3 seg", L"5 seg" };
constexpr int kDelayCount = 3;

constexpr ProfileDef kProfiles[] = {
    { L"entrada", L"Entrada / iGPU", L"540p → 720p · CAS",    960,  540,  1280, 720,  60,  2, 0, 5 },
    { L"media",   L"Média / 1080p",  L"720p → 1080p · FSR",   1280, 720,  1920, 1080, 60,  4, 0, 6 },
    { L"topo",    L"Topo / 1440p",   L"1080p → 1440p · NIS",  1920, 1080, 2560, 1440, 144, 5, 0, 7 },
    { L"entrada", L"Retro / Pixel",  L"360p → 720p · Pixel",  640,  360,  1280, 720,  60,  0, 2, 0 },
};
constexpr int kProfileCount = 4;

constexpr ResPreset kResPresets[] = {
    { 640,  360,  1280, 720,  L"360p → 720p" },
    { 960,  540,  1280, 720,  L"540p → 720p" },
    { 1280, 720,  1920, 1080, L"720p → 1080p" },
    { 1600, 900,  1920, 1080, L"900p → 1080p" },
    { 1920, 1080, 2560, 1440, L"1080p → 1440p" },
    { 1920, 1080, 3840, 2160, L"1080p → 4K" },
};
constexpr int kResPresetCount = 6;

// IDs de foco (navegáveis por Gamepad, Teclado e Mouse)
enum FocusId {
    F_PROF_0 = 0,
    F_PROF_1,
    F_PROF_2,
    F_PROF_3,
    F_FILTER,
    F_SCALER,
    F_SHARP,
    F_RES,
    F_FPS,
    F_MONITOR,
    F_FULLSCREEN,
    F_TEARING,
    F_GAME,
    F_DELAY,
    F_SCALE_BTN,
    F_DEMO_BTN,
    F_COUNT
};

// Paleta escura minimalista
constexpr COLORREF cBgMain    = RGB(14, 17, 23);
constexpr COLORREF cBgSide    = RGB(19, 24, 33);
constexpr COLORREF cBgCard    = RGB(24, 30, 41);
constexpr COLORREF cBgCtrl    = RGB(15, 19, 27);
constexpr COLORREF cBgHover   = RGB(30, 44, 68);
constexpr COLORREF cBorder    = RGB(44, 55, 72);
constexpr COLORREF cAccent    = RGB(79, 142, 247);
constexpr COLORREF cAccentLit = RGB(103, 160, 255);
constexpr COLORREF cAccentDk  = RGB(8, 17, 31);
constexpr COLORREF cTextMain  = RGB(237, 241, 247);
constexpr COLORREF cTextSub   = RGB(152, 164, 181);
constexpr COLORREF cTextMute  = RGB(118, 130, 148);
constexpr COLORREF cBlueTxt   = RGB(147, 197, 253);
constexpr COLORREF cGreenTxt  = RGB(110, 231, 183);

// Estado global
struct AppState {
    HWND hwnd = nullptr;
    float dpiScale = 1.0f;
    int activeProfile = 0;
    int focus = F_SCALE_BTN;
    int filterIdx = 2;
    int scalerIdx = 0;
    int sharp = 5;
    int resIdx = 1;
    int fpsIdx = 1;
    int monitorIdx = 0;
    bool fullscreen = true;
    bool allowTearing = true;
    int delayIdx = 1; // 3 seg
    std::wstring gamePath;

    int countdown = 0;
    ULONGLONG lastTickMs = 0;
    std::wstring statusText = L"Pronto. Use mouse, teclado ou controle (D-Pad / A / B / LB / RB).";

    bool gamepadConnected = false;
    int gamepadIndex = -1;
    WORD prevButtons = 0;
    int prevStickX = 0;
    int prevStickY = 0;
    ULONGLONG nextRepeatMs = 0;

    RECT rects[F_COUNT]{};

    HFONT fBrand = nullptr;
    HFONT fTitle = nullptr;
    HFONT fBody = nullptr;
    HFONT fBold = nullptr;
    HFONT fSmall = nullptr;
    HFONT fMono = nullptr;
};

AppState g;

int S(int px) {
    return static_cast<int>(std::lround(static_cast<float>(px) * g.dpiScale));
}

void CreateFonts() {
    auto mk = [](int size, int weight, const wchar_t* face) {
        return CreateFontW(
            -S(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face
        );
    };
    g.fBrand = mk(21, FW_SEMIBOLD, L"Segoe UI");
    g.fTitle = mk(14, FW_SEMIBOLD, L"Segoe UI");
    g.fBody  = mk(13, FW_NORMAL,   L"Segoe UI");
    g.fBold  = mk(13, FW_SEMIBOLD, L"Segoe UI");
    g.fSmall = mk(11, FW_NORMAL,   L"Segoe UI");
    g.fMono  = mk(12, FW_NORMAL,   L"Consolas");
}

void DestroyFonts() {
    HFONT* list[] = { &g.fBrand, &g.fTitle, &g.fBody, &g.fBold, &g.fSmall, &g.fMono };
    for (HFONT* f : list) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

void FindMatchingResAndFps(int inW, int inH, int outW, int outH, int fps) {
    for (int i = 0; i < kResPresetCount; ++i) {
        if (kResPresets[i].inW == inW && kResPresets[i].inH == inH &&
            kResPresets[i].outW == outW && kResPresets[i].outH == outH) {
            g.resIdx = i;
            break;
        }
    }
    for (int i = 0; i < kFpsCount; ++i) {
        if (kFpsOptions[i] == fps) { g.fpsIdx = i; break; }
    }
}

void ApplyProfile(int idx) {
    idx = (idx + kProfileCount) % kProfileCount;
    g.activeProfile = idx;
    const ProfileDef& p = kProfiles[idx];
    g.filterIdx = p.filterIdx;
    g.scalerIdx = p.scalerIdx;
    g.sharp = p.sharp;
    FindMatchingResAndFps(p.inW, p.inH, p.outW, p.outH, p.fps);
    g.statusText = std::wstring(L"Perfil selecionado: ") + p.title;
}

void ComputeLayout() {
    const int sideW = S(210);
    // Sidebar profiles
    int py = S(84);
    for (int i = 0; i < kProfileCount; ++i) {
        g.rects[F_PROF_0 + i] = { S(12), py, sideW - S(12), py + S(58) };
        py += S(66);
    }

    const int x0 = sideW + S(20);
    const int cw = S(530);
    const int inL = x0 + S(16);
    const int inR = x0 + cw - S(16);
    const int halfW = (inR - inL - S(14)) / 2;

    // Card 1: Escalonamento (y = 18 .. 166)
    g.rects[F_FILTER] = { inL, S(76), inL + halfW, S(112) };
    g.rects[F_SCALER] = { inL + halfW + S(14), S(76), inR, S(112) };
    g.rects[F_SHARP]  = { inL, S(124), inR, S(156) };

    // Card 2: Captura e desempenho (y = 180 .. 310)
    const int thirdW = (inR - inL - S(24)) / 3;
    g.rects[F_RES]     = { inL, S(234), inL + thirdW + S(32), S(268) };
    g.rects[F_FPS]     = { g.rects[F_RES].right + S(12), S(234), g.rects[F_RES].right + S(12) + thirdW - S(18), S(268) };
    g.rects[F_MONITOR] = { g.rects[F_FPS].right + S(12), S(234), inR, S(268) };
    g.rects[F_FULLSCREEN] = { inL, S(276), inL + halfW, S(302) };
    g.rects[F_TEARING]    = { inL + halfW + S(14), S(276), inR, S(302) };

    // Card 3: Alvo e ativação (y = 324 .. 416)
    g.rects[F_GAME]  = { inL, S(358), inR - S(136), S(394) };
    g.rects[F_DELAY] = { inR - S(124), S(358), inR, S(394) };

    // Botões principais (y = 434 .. 488)
    g.rects[F_SCALE_BTN] = { x0, S(434), x0 + S(340), S(488) };
    g.rects[F_DEMO_BTN]  = { x0 + S(354), S(434), x0 + cw, S(488) };
}

std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

void LaunchWinScope(bool forceDemo) {
    const std::wstring dir = GetExeDirectory();
    const std::wstring exePath = dir + L"\\winscope.exe";

    DWORD attrs = GetFileAttributesW(exePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        g.statusText = L"Erro: winscope.exe não encontrado na mesma pasta.";
        InvalidateRect(g.hwnd, nullptr, FALSE);
        return;
    }

    const ProfileDef& prof = kProfiles[g.activeProfile];
    const ResPreset& res = kResPresets[g.resIdx];
    const int fps = kFpsOptions[g.fpsIdx];

    wchar_t args[512]{};
    swprintf_s(
        args,
        L"--profile %s -w %d -h %d -W %d -H %d -r %d -F %s -S %s --sharpness %d --monitor %d %s%s",
        prof.key,
        res.inW, res.inH,
        res.outW, res.outH,
        fps,
        kFilters[g.filterIdx],
        kScalers[g.scalerIdx],
        g.sharp,
        g.monitorIdx,
        (g.fullscreen && !forceDemo) ? L"-f " : L"",
        g.allowTearing ? L"--immediate-flips" : L"--vsync"
    );

    std::wstring cmd = L"\"" + exePath + L"\" " + args;
    if (forceDemo) {
        cmd += L" --demo";
    } else if (!g.gamePath.empty()) {
        cmd += L" -- \"" + g.gamePath + L"\"";
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(
            exePath.c_str(),
            &cmd[0],
            nullptr, nullptr, FALSE, 0, nullptr,
            dir.c_str(),
            &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        g.statusText = forceDemo
            ? L"Demo Cubo 3D aberto! (Ctrl+Alt+Q ou ESC para fechar)"
            : L"Overlay iniciado! (Ctrl+Alt+Q ou ESC para fechar)";
    } else {
        g.statusText = L"Falha ao abrir winscope.exe.";
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void BrowseGameExe() {
    wchar_t path[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Executáveis (*.exe)\0*.exe\0Todos (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        g.gamePath = path;
        g.statusText = L"Jogo selecionado!";
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void StartScaling() {
    const int delaySec = kDelayOptions[g.delayIdx];
    if (delaySec <= 0) {
        LaunchWinScope(false);
        return;
    }
    g.countdown = delaySec;
    g.lastTickMs = GetTickCount64();
    g.statusText = L"Contagem iniciada — clique no jogo alvo...";
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void AdjustValue(int id, int delta) {
    switch (id) {
        case F_PROF_0:
        case F_PROF_1:
        case F_PROF_2:
        case F_PROF_3:
            if (delta > 0) g.focus = F_FILTER;
            break;
        case F_FILTER:
            g.filterIdx = (g.filterIdx + delta + kFilterCount) % kFilterCount;
            break;
        case F_SCALER:
            g.scalerIdx = (g.scalerIdx + delta + kScalerCount) % kScalerCount;
            break;
        case F_SHARP:
            g.sharp = std::clamp(g.sharp + delta, 0, 10);
            break;
        case F_RES:
            g.resIdx = (g.resIdx + delta + kResPresetCount) % kResPresetCount;
            break;
        case F_FPS:
            g.fpsIdx = (g.fpsIdx + delta + kFpsCount) % kFpsCount;
            break;
        case F_MONITOR:
            g.monitorIdx = (g.monitorIdx + delta + 3) % 3;
            break;
        case F_FULLSCREEN:
            g.fullscreen = !g.fullscreen;
            break;
        case F_TEARING:
            g.allowTearing = !g.allowTearing;
            break;
        case F_DELAY:
            g.delayIdx = (g.delayIdx + delta + kDelayCount) % kDelayCount;
            break;
        case F_GAME:
            if (delta < 0 && !g.gamePath.empty()) {
                g.gamePath.clear();
                g.statusText = L"Modo captura de janela ativa restaurado.";
            }
            break;
        case F_SCALE_BTN:
            if (delta > 0) g.focus = F_DEMO_BTN;
            break;
        case F_DEMO_BTN:
            if (delta < 0) g.focus = F_SCALE_BTN;
            break;
        default:
            break;
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void ActivateItem(int id) {
    if (id >= F_PROF_0 && id <= F_PROF_3) {
        ApplyProfile(id - F_PROF_0);
    } else if (id == F_GAME) {
        BrowseGameExe();
    } else if (id == F_SCALE_BTN) {
        StartScaling();
    } else if (id == F_DEMO_BTN) {
        g.countdown = 0;
        LaunchWinScope(true);
    } else {
        AdjustValue(id, 1);
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void MoveFocus(int dirY) {
    int next = (g.focus + dirY + F_COUNT) % F_COUNT;
    g.focus = next;
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void PollGamepad() {
    XINPUT_STATE st{};
    bool found = false;
    int idx = -1;
    for (DWORD i = 0; i < 4; ++i) {
        if (XInputGetState(i, &st) == ERROR_SUCCESS) {
            found = true;
            idx = static_cast<int>(i);
            break;
        }
    }

    if (found != g.gamepadConnected || idx != g.gamepadIndex) {
        g.gamepadConnected = found;
        g.gamepadIndex = idx;
        InvalidateRect(g.hwnd, nullptr, FALSE);
    }

    if (!found || GetForegroundWindow() != g.hwnd) {
        g.prevButtons = 0;
        g.prevStickX = 0;
        g.prevStickY = 0;
        return;
    }

    const WORD btn = st.Gamepad.wButtons;
    const WORD pressed = static_cast<WORD>(btn & ~g.prevButtons);
    const ULONGLONG now = GetTickCount64();

    // Botões de disparo único
    if (pressed & XINPUT_GAMEPAD_A) ActivateItem(g.focus);
    if (pressed & XINPUT_GAMEPAD_X) { g.countdown = 0; LaunchWinScope(true); }
    if (pressed & XINPUT_GAMEPAD_START) StartScaling();
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) { ApplyProfile(g.activeProfile - 1); InvalidateRect(g.hwnd, nullptr, FALSE); }
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) { ApplyProfile(g.activeProfile + 1); InvalidateRect(g.hwnd, nullptr, FALSE); }
    if (pressed & XINPUT_GAMEPAD_B) {
        if (g.countdown > 0) {
            g.countdown = 0;
            g.statusText = L"Contagem cancelada.";
            InvalidateRect(g.hwnd, nullptr, FALSE);
        } else {
            PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
        }
    }

    // Direções (D-Pad + analógico esquerdo com repeat)
    constexpr SHORT kDz = 16000;
    int dirY = 0;
    if ((btn & XINPUT_GAMEPAD_DPAD_UP) || st.Gamepad.sThumbLY > kDz) dirY = -1;
    else if ((btn & XINPUT_GAMEPAD_DPAD_DOWN) || st.Gamepad.sThumbLY < -kDz) dirY = 1;

    int dirX = 0;
    if ((btn & XINPUT_GAMEPAD_DPAD_LEFT) || st.Gamepad.sThumbLX < -kDz) dirX = -1;
    else if ((btn & XINPUT_GAMEPAD_DPAD_RIGHT) || st.Gamepad.sThumbLX > kDz) dirX = 1;

    const bool stickChanged = (dirX != g.prevStickX) || (dirY != g.prevStickY);
    if ((dirX != 0 || dirY != 0) && (stickChanged || now >= g.nextRepeatMs)) {
        if (dirY != 0) MoveFocus(dirY);
        if (dirX != 0) AdjustValue(g.focus, dirX);
        g.nextRepeatMs = now + (stickChanged ? 280ULL : 120ULL);
    }

    g.prevButtons = btn;
    g.prevStickX = dirX;
    g.prevStickY = dirY;
}

// ---- Desenho GDI Double-Buffered ----
void DrawRoundBox(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, borderW, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, S(radius), S(radius));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void DrawTxt(HDC hdc, const std::wstring& txt, RECT r, HFONT font, COLORREF color, UINT flags) {
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextW(hdc, txt.c_str(), static_cast<int>(txt.size()), &r, flags | DT_NOPREFIX);
}

void PaintControlField(HDC hdc, int id, const wchar_t* label, const std::wstring& value, bool mono = false) {
    const RECT& r = g.rects[id];
    const bool focused = (g.focus == id);
    DrawTxt(hdc, label, { r.left, r.top - S(18), r.right, r.top - S(2) }, g.fSmall, cTextMute, DT_LEFT | DT_SINGLELINE);
    DrawRoundBox(hdc, r, 6, cBgCtrl, focused ? cAccent : cBorder, focused ? 2 : 1);
    DrawTxt(hdc, value, { r.left + S(10), r.top, r.right - S(22), r.bottom },
        mono ? g.fMono : g.fBody, cTextMain, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTxt(hdc, L"◂▸", { r.right - S(24), r.top, r.right - S(6), r.bottom },
        g.fSmall, focused ? cBlueTxt : cTextMute, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

void PaintUI(HDC hdc, int width, int height) {
    // Fundo principal
    RECT all{ 0, 0, width, height };
    HBRUSH bgBr = CreateSolidBrush(cBgMain);
    FillRect(hdc, &all, bgBr);
    DeleteObject(bgBr);

    // Sidebar esquerda
    const int sideW = S(210);
    RECT side{ 0, 0, sideW, height };
    HBRUSH sideBr = CreateSolidBrush(cBgSide);
    FillRect(hdc, &side, sideBr);
    DeleteObject(sideBr);

    HPEN divPen = CreatePen(PS_SOLID, 1, cBorder);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, sideW, 0, nullptr);
    LineTo(hdc, sideW, height);
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    // Logo / Título
    DrawTxt(hdc, L"winscope", { S(18), S(16), sideW - S(12), S(48) }, g.fBrand, cTextMain, DT_LEFT | DT_SINGLELINE);
    DrawTxt(hdc, L"Perfis (LB / RB)", { S(18), S(56), sideW - S(12), S(76) }, g.fSmall, cTextMute, DT_LEFT | DT_SINGLELINE);

    // Botões de perfil
    for (int i = 0; i < kProfileCount; ++i) {
        const RECT& r = g.rects[F_PROF_0 + i];
        const bool active = (g.activeProfile == i);
        const bool focused = (g.focus == F_PROF_0 + i);
        DrawRoundBox(hdc, r, 8, active ? cBgHover : cBgSide, focused ? cAccent : (active ? cBgHover : cBgSide), focused ? 2 : 1);
        DrawTxt(hdc, kProfiles[i].title, { r.left + S(12), r.top + S(10), r.right - S(8), r.top + S(32) },
            g.fBold, active ? cBlueTxt : cTextMain, DT_LEFT | DT_SINGLELINE);
        DrawTxt(hdc, kProfiles[i].sub, { r.left + S(12), r.top + S(32), r.right - S(8), r.bottom - S(6) },
            g.fSmall, cTextSub, DT_LEFT | DT_SINGLELINE);
    }

    // Indicador de entrada na base da sidebar
    DrawTxt(
        hdc,
        g.gamepadConnected ? L"Controle XInput ativo" : L"Teclado / Mouse",
        { S(16), height - S(46), sideW - S(10), height - S(26) },
        g.fSmall,
        g.gamepadConnected ? cGreenTxt : cTextMute,
        DT_LEFT | DT_SINGLELINE
    );
    DrawTxt(
        hdc,
        L"A: Ok · X: Demo · B: Sair",
        { S(16), height - S(26), sideW - S(10), height - S(8) },
        g.fSmall,
        cTextMute,
        DT_LEFT | DT_SINGLELINE
    );

    // Cards à direita
    const int x0 = sideW + S(20);
    const int cw = S(530);
    RECT card1{ x0, S(18), x0 + cw, S(166) };
    RECT card2{ x0, S(180), x0 + cw, S(310) };
    RECT card3{ x0, S(324), x0 + cw, S(416) };
    DrawRoundBox(hdc, card1, 10, cBgCard, cBorder);
    DrawRoundBox(hdc, card2, 10, cBgCard, cBorder);
    DrawRoundBox(hdc, card3, 10, cBgCard, cBorder);

    DrawTxt(hdc, L"Escalonamento", { card1.left + S(16), card1.top + S(12), card1.right - S(16), card1.top + S(36) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    PaintControlField(hdc, F_FILTER, L"Algoritmo (-F)", kFilterLabels[g.filterIdx]);
    PaintControlField(hdc, F_SCALER, L"Modo (-S)", kScalerLabels[g.scalerIdx]);

    // Slider de Nitidez
    {
        const RECT& sr = g.rects[F_SHARP];
        const bool focused = (g.focus == F_SHARP);
        if (focused) DrawRoundBox(hdc, sr, 6, cBgCard, cAccent, 2);
        wchar_t sharpTxt[32]{};
        swprintf_s(sharpTxt, L"Nitidez: %d%%", g.sharp * 10);
        DrawTxt(hdc, sharpTxt, { sr.left + S(8), sr.top, sr.left + S(112), sr.bottom }, g.fBody, cTextSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const int barL = sr.left + S(118);
        const int barR = sr.right - S(14);
        const int midY = (sr.top + sr.bottom) / 2;
        DrawRoundBox(hdc, { barL, midY - S(4), barR, midY + S(4) }, 4, cBgCtrl, cBorder);
        const int fillR = barL + static_cast<int>((barR - barL) * (g.sharp / 10.0f));
        if (fillR > barL) DrawRoundBox(hdc, { barL, midY - S(4), fillR, midY + S(4) }, 4, cAccent, cAccent);
        DrawRoundBox(hdc, { fillR - S(7), midY - S(8), fillR + S(7), midY + S(8) }, 8, cTextMain, cAccent, 2);
    }

    // Card 2
    DrawTxt(hdc, L"Captura e desempenho", { card2.left + S(16), card2.top + S(12), card2.right - S(16), card2.top + S(36) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    PaintControlField(hdc, F_RES, L"Resolução (in → out)", kResPresets[g.resIdx].label, true);
    wchar_t fpsTxt[24]{};
    swprintf_s(fpsTxt, L"%d FPS", kFpsOptions[g.fpsIdx]);
    PaintControlField(hdc, F_FPS, L"Limite (-r)", fpsTxt, true);
    wchar_t monTxt[24]{};
    swprintf_s(monTxt, L"Monitor %d", g.monitorIdx + 1);
    PaintControlField(hdc, F_MONITOR, L"Tela (--monitor)", monTxt);

    auto paintCheck = [&](int id, const wchar_t* label, bool checked) {
        const RECT& r = g.rects[id];
        const bool focused = (g.focus == id);
        if (focused) DrawRoundBox(hdc, r, 6, cBgCard, cAccent, 1);
        RECT box{ r.left + S(6), r.top + S(5), r.left + S(22), r.top + S(21) };
        DrawRoundBox(hdc, box, 4, checked ? cAccent : cBgCtrl, checked ? cAccent : cBorder);
        if (checked) DrawTxt(hdc, L"✓", box, g.fSmall, cAccentDk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTxt(hdc, label, { box.right + S(8), r.top, r.right, r.bottom }, g.fSmall, cTextSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    };
    paintCheck(F_FULLSCREEN, L"Tela cheia sem borda (-f)", g.fullscreen);
    paintCheck(F_TEARING, L"Baixa latência (sem VSync)", g.allowTearing);

    // Card 3
    DrawTxt(hdc, L"Jogo (opcional) e ativação", { card3.left + S(16), card3.top + S(12), card3.right - S(16), card3.top + S(34) }, g.fTitle, cTextMain, DT_LEFT | DT_SINGLELINE);
    {
        const RECT& gr = g.rects[F_GAME];
        const bool focused = (g.focus == F_GAME);
        DrawRoundBox(hdc, gr, 6, cBgCtrl, focused ? cAccent : cBorder, focused ? 2 : 1);
        std::wstring show = g.gamePath.empty() ? L"Janela ativa (clique ou A para escolher .exe)" : g.gamePath;
        DrawTxt(hdc, show, { gr.left + S(10), gr.top, gr.right - S(10), gr.bottom },
            g.fMono, g.gamePath.empty() ? cTextMute : cTextMain, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }
    PaintControlField(hdc, F_DELAY, L"Atraso", kDelayLabels[g.delayIdx]);

    // Botões principais
    {
        const RECT& bs = g.rects[F_SCALE_BTN];
        const bool focused = (g.focus == F_SCALE_BTN);
        wchar_t lbl[64]{};
        if (g.countdown > 0) swprintf_s(lbl, L"Clique no jogo... %ds", g.countdown);
        else wcscpy_s(lbl, L"Escalar agora  [Start]");
        DrawRoundBox(hdc, bs, 8, focused ? cAccentLit : cAccent, focused ? cTextMain : cAccent, focused ? 2 : 1);
        DrawTxt(hdc, lbl, bs, g.fTitle, cAccentDk, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        const RECT& bd = g.rects[F_DEMO_BTN];
        const bool focD = (g.focus == F_DEMO_BTN);
        DrawRoundBox(hdc, bd, 8, cBgCard, focD ? cAccent : cBorder, focD ? 2 : 1);
        DrawTxt(hdc, L"Demo Cubo 3D  [X]", bd, g.fBold, cTextMain, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Status
    DrawTxt(hdc, g.statusText, { x0, S(500), x0 + cw, S(524) }, g.fSmall, cTextSub, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

int HitTest(int x, int y) {
    POINT pt{ x, y };
    for (int i = 0; i < F_COUNT; ++i) {
        if (PtInRect(&g.rects[i], pt)) return i;
    }
    return -1;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            const int w = cr.right - cr.left;
            const int h = cr.bottom - cr.top;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintUI(mem, w, h);
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER: {
            PollGamepad();
            if (g.countdown > 0) {
                ULONGLONG now = GetTickCount64();
                if (now - g.lastTickMs >= 1000ULL) {
                    g.lastTickMs = now;
                    g.countdown--;
                    if (g.countdown <= 0) {
                        LaunchWinScope(false);
                    } else {
                        wchar_t st[64]{};
                        swprintf_s(st, L"Ativando em %d segundo(s)...", g.countdown);
                        g.statusText = st;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const int mx = static_cast<short>(LOWORD(lParam));
            const int my = static_cast<short>(HIWORD(lParam));
            const int id = HitTest(mx, my);
            if (id >= 0) {
                g.focus = id;
                if (id == F_SHARP) {
                    const int barL = g.rects[F_SHARP].left + S(118);
                    const int barR = g.rects[F_SHARP].right - S(14);
                    float t = static_cast<float>(mx - barL) / static_cast<float>(std::max(1, barR - barL));
                    g.sharp = std::clamp(static_cast<int>(std::lround(t * 10.0f)), 0, 10);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    ActivateItem(id);
                }
            }
            return 0;
        }
        case WM_KEYDOWN: {
            switch (wParam) {
                case VK_UP:    MoveFocus(-1); break;
                case VK_DOWN:  MoveFocus(1);  break;
                case VK_TAB:   MoveFocus((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1); break;
                case VK_LEFT:  AdjustValue(g.focus, -1); break;
                case VK_RIGHT: AdjustValue(g.focus, 1);  break;
                case VK_RETURN:
                case VK_SPACE: ActivateItem(g.focus); break;
                case 'Q':
                case 'q':      ApplyProfile(g.activeProfile - 1); InvalidateRect(hwnd, nullptr, FALSE); break;
                case 'E':
                case 'e':      ApplyProfile(g.activeProfile + 1); InvalidateRect(hwnd, nullptr, FALSE); break;
                case 'X':
                case 'x':      g.countdown = 0; LaunchWinScope(true); break;
                case VK_ESCAPE:
                    if (g.countdown > 0) {
                        g.countdown = 0;
                        g.statusText = L"Contagem cancelada.";
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            DestroyFonts();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    g.dpiScale = static_cast<float>(GetDeviceCaps(sdc, LOGPIXELSX)) / 96.0f;
    ReleaseDC(nullptr, sdc);
    if (g.dpiScale < 1.0f) g.dpiScale = 1.0f;

    FindMatchingResAndFps(960, 540, 1280, 720, 60);
    CreateFonts();
    ComputeLayout();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"WinScopeLauncherClass";
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{ 0, 0, S(780), S(540) };
    AdjustWindowRect(&wr, style, FALSE);
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    const int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"winscope — Launcher",
        style, posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr
    );
    if (!hwnd) return 1;
    g.hwnd = hwnd;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    SetTimer(hwnd, 1, 16, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
