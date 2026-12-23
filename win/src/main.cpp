// win/src/win32_compositor.cpp
// Etapa 2: Compositor real D3D11 + DXGI Flip Discard + ALLOW_TEARING + WaitableSwapChain
// Backend: D3D11 | Captura: WGC | Shader: cas-lite

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <avrt.h>
#include <wrl/client.h>
#include <cstdint>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace {
struct CompositorState {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<IDXGISwapChain2> swapchain2;
    ComPtr<ID3D11RenderTargetView> rtv;
    HANDLE frameWaitable = nullptr;
    HANDLE mmcssHandle = nullptr;
    bool tearingSupported = false;
    UINT swapFlags = 0;
    uint32_t outW = 1280;
    uint32_t outH = 720;
};

CompositorState g_st{};

bool CheckTearingSupport(IDXGIFactory5* factory) {
    BOOL allow = FALSE;
    if (SUCCEEDED(factory->CheckFeatureSupport(
            DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow)))) {
        return allow == TRUE;
    }
    return false;
}

void CreateBackbufferRTV() {
    g_st.rtv.Reset();
    ComPtr<ID3D11Texture2D> backBuffer;
    if (SUCCEEDED(g_st.swapchain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) {
        g_st.device->CreateRenderTargetView(backBuffer.Get(), nullptr, &g_st.rtv);
    }
}
} // namespace

bool InitCompositor(HWND hwnd, uint32_t width, uint32_t height) {
    g_st.outW = (width > 0) ? width : 640;
    g_st.outH = (height > 0) ? height : 360;

    // D3D11 é o caminho mais leve em Intel UHD, AMD Vega 3/8 e GPUs legadas
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, 2, D3D11_SDK_VERSION,
        &g_st.device, nullptr, &g_st.context
    );
    if (FAILED(hr)) return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory5> factory;
    g_st.device.As(&dxgiDevice);
    dxgiDevice->GetAdapter(&adapter);
    adapter->GetParent(IID_PPV_ARGS(&factory));

    g_st.tearingSupported = CheckTearingSupport(factory.Get());
    g_st.swapFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (!g_st.tearingSupported) {
        g_st.swapFlags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    }

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = g_st.outW;
    scDesc.Height = g_st.outH;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; // Economiza banda de VRAM em iGPUs
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.Flags = g_st.swapFlags;

    hr = factory->CreateSwapChainForHwnd(
        g_st.device.Get(), hwnd, &scDesc, nullptr, nullptr, &g_st.swapchain
    );
    if (FAILED(hr)) return false;

    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    // Reduz latência de fila para hardware de entrada
    if (SUCCEEDED(g_st.swapchain.As(&g_st.swapchain2))) {
        g_st.swapchain2->SetMaximumFrameLatency(1);
        g_st.frameWaitable = g_st.swapchain2->GetFrameLatencyWaitableObject();
    }

    CreateBackbufferRTV();

    // Prioridade MMCSS equivalente ao cap_sys_nice / SCHED_RR no Linux
    DWORD taskIdx = 0;
    g_st.mmcssHandle = AvSetMmThreadCharacteristicsW(L"Games", &taskIdx);
    return g_st.rtv != nullptr;
}

void ResizeCompositor(uint32_t width, uint32_t height) {
    if (!g_st.swapchain || width == 0 || height == 0) return;
    g_st.outW = width;
    g_st.outH = height;
    g_st.rtv.Reset();
    g_st.context->Flush();
    if (SUCCEEDED(g_st.swapchain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, g_st.swapFlags))) {
        CreateBackbufferRTV();
    }
}

void RenderAndPresentFrame(float elapsedSec) {
    if (!g_st.swapchain || !g_st.rtv) return;

    if (g_st.frameWaitable) {
        WaitForSingleObjectEx(g_st.frameWaitable, 100, TRUE);
    }

    // Pulso visual suave para confirmar que o loop GPU D3D11 está ativo
    const float pulse = 0.04f + 0.035f * sinf(elapsedSec * 2.0f);
    const float clearColor[4] = { 0.05f, 0.08f + pulse * 0.5f, 0.14f + pulse, 1.0f };
    ID3D11RenderTargetView* rtv = g_st.rtv.Get();
    g_st.context->OMSetRenderTargets(1, &rtv, nullptr);
    g_st.context->ClearRenderTargetView(rtv, clearColor);

    const UINT syncInterval = 0;
    const UINT presentFlags = (syncInterval == 0 && g_st.tearingSupported)
        ? DXGI_PRESENT_ALLOW_TEARING : 0;
    g_st.swapchain->Present(syncInterval, presentFlags);
}

void ShutdownCompositor() {
    if (g_st.mmcssHandle) {
        AvRevertMmThreadCharacteristics(g_st.mmcssHandle);
        g_st.mmcssHandle = nullptr;
    }
    if (g_st.frameWaitable) {
        CloseHandle(g_st.frameWaitable);
        g_st.frameWaitable = nullptr;
    }
    g_st.rtv.Reset();
    g_st.swapchain2.Reset();
    g_st.swapchain.Reset();
    g_st.context.Reset();
    g_st.device.Reset();
}
