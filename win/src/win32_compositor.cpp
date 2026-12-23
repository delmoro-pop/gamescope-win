// win/src/win32_compositor.cpp
// Esqueleto minimalista inspirado no Gamescope, reescrito para Windows low-end.
// Backend: D3D11 | Captura: WGC | Shader: fsr1

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <avrt.h>
#include <wrl/client.h>
#include <cstdint>

using Microsoft::WRL::ComPtr;

struct CompositorState {
    HWND hwnd = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<IDXGISwapChain2> swapchain2;
    ComPtr<ID3D11RenderTargetView> rtv;
    HANDLE frameWaitable = nullptr;
    bool tearingSupported = false;
    uint32_t outW = 1920;
    uint32_t outH = 1080;
};

static bool CheckTearingSupport(IDXGIFactory5* factory) {
    BOOL allow = FALSE;
    if (SUCCEEDED(factory->CheckFeatureSupport(
            DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow)))) {
        return allow == TRUE;
    }
    return false;
}

bool InitWin32OverlayAndDevice(CompositorState& st, HINSTANCE hInst) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.lpszClassName = L"WinScopeOverlayClass";
    RegisterClassExW(&wc);

    // Janela click-through sem borda (substitui o compositor Wayland aninhado)
    DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
    st.hwnd = CreateWindowExW(
        exStyle, wc.lpszClassName, L"winscope",
        WS_POPUP, 0, 0, st.outW, st.outH,
        nullptr, nullptr, hInst, nullptr
    );
    if (!st.hwnd) return false;
    SetLayeredWindowAttributes(st.hwnd, 0, 255, LWA_ALPHA);

    // D3D11 é o caminho mais leve em Intel UHD, AMD Vega 3/8 e GPUs legadas
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, 2, D3D11_SDK_VERSION,
        &st.device, nullptr, &st.context
    );
    if (FAILED(hr)) return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory5> factory;
    st.device.As(&dxgiDevice);
    dxgiDevice->GetAdapter(&adapter);
    adapter->GetParent(IID_PPV_ARGS(&factory));

    st.tearingSupported = CheckTearingSupport(factory.Get());

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = st.outW;
    scDesc.Height = st.outH;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; // Economiza banda de VRAM em iGPUs
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    hr = factory->CreateSwapChainForHwnd(
        st.device.Get(), st.hwnd, &scDesc, nullptr, nullptr, &st.swapchain
    );
    if (FAILED(hr)) return false;

    // Reduz latência de fila para hardware de entrada
    if (SUCCEEDED(st.swapchain.As(&st.swapchain2))) {
        st.swapchain2->SetMaximumFrameLatency(1);
        st.frameWaitable = st.swapchain2->GetFrameLatencyWaitableObject();
    }

    ComPtr<ID3D11Texture2D> backBuffer;
    st.swapchain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    st.device->CreateRenderTargetView(backBuffer.Get(), nullptr, &st.rtv);

    // Prioridade MMCSS equivalente ao cap_sys_nice / SCHED_RR no Linux
    DWORD taskIdx = 0;
    AvSetMmThreadCharacteristicsW(L"Games", &taskIdx);

    ShowWindow(st.hwnd, SW_SHOWNOACTIVATE);
    return true;
}

void PresentFrame(CompositorState& st) {
    if (st.frameWaitable) {
        WaitForSingleObjectEx(st.frameWaitable, 100, TRUE);
    }
    const UINT syncInterval = 0;
    const UINT presentFlags = (syncInterval == 0 && st.tearingSupported)
        ? DXGI_PRESENT_ALLOW_TEARING : 0;
    st.swapchain->Present(syncInterval, presentFlags);
}
