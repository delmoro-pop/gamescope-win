// win/src/capture_wgc.cpp
// Camada de captura zero-copy (Windows.Graphics.Capture).

#include <windows.h>
#include <d3d11.h>

bool InitCaptureBackend(ID3D11Device* /*device*/, HWND /*targetWindow*/) {
    // TODO (Etapa 2): conectar IGraphicsCaptureItem + Direct3D11CaptureFramePool
    // mantendo a textura capturada direto na VRAM (sem copiar para a RAM).
    return true;
}

ID3D11Texture2D* AcquireCapturedFrame() {
    return nullptr;
}
