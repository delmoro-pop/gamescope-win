// win/src/main.cpp
// Ponto de entrada mínimo do winscope (MVP Windows).

#include <windows.h>

struct CompositorState;
bool InitWin32OverlayAndDevice(CompositorState& st, HINSTANCE hInst);
void PresentFrame(CompositorState& st);
void FramePacerWait(double targetFps);

// Declaração externa simplificada para o esqueleto inicial
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    // Atalho global Ctrl+Alt+Q para fechar com segurança o overlay
    RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT, 'Q');

    MessageBoxW(
        nullptr,
        L"Base do winscope compilada com sucesso!\n"
        L"Próximo passo: integrar InitWin32OverlayAndDevice e a captura de tela.",
        L"winscope — MVP Windows",
        MB_OK | MB_ICONINFORMATION
    );

    UnregisterHotKey(nullptr, 1);
    return 0;
}
