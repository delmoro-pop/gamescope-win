// win/src/win32_compositor.cpp
// Etapa 4: Multi-monitor (F5), Filtro CAS-lite/Nearest (F6), Proporção (Fit) + D3D11 zero-copy
// Backend: D3D11 | Shader: fsr1

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <avrt.h>
#include <wrl/client.h>
#include <cstdint>
#include <cmath>
#include <vector>
#include <string>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

using Microsoft::WRL::ComPtr;

namespace {
struct ScaleConstants {
    float texelSize[2];
    float sharpness;
    float pad0;
    float uvOffset[2];
    float uvScale[2];
};

struct CompositorState {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<IDXGISwapChain2> swapchain2;
    ComPtr<ID3D11RenderTargetView> rtv;

    // Pipeline de upscaling (triângulo fullscreen via SV_VertexID)
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> samplerLinear;
    ComPtr<ID3D11SamplerState> samplerPoint;
    ComPtr<ID3D11RasterizerState> rastNoCull;
    ComPtr<ID3D11Buffer> constBuf;
    bool shaderReady = false;

    // Padrão de teste em VRAM (garante imagem nítida mesmo sem captura)
    ComPtr<ID3D11Texture2D> testTex;
    ComPtr<ID3D11ShaderResourceView> testSrv;
    uint32_t testW = 640;
    uint32_t testH = 360;

    // Captura real DXGI Desktop Duplication (zero-copy na GPU)
    ComPtr<IDXGIOutputDuplication> dupl;
    ComPtr<ID3D11Texture2D> capTex;
    ComPtr<ID3D11ShaderResourceView> capSrv;
    uint32_t capW = 0;
    uint32_t capH = 0;
    DXGI_FORMAT capFormat = DXGI_FORMAT_UNKNOWN;
    UINT outputIndex = 0;
    UINT outputCount = 1;
    bool captureReady = false;
    bool useCapture = true;
    bool pixelMode = false;

    HANDLE frameWaitable = nullptr;
    HANDLE mmcssHandle = nullptr;
    bool tearingSupported = false;
    UINT swapFlags = 0;
    uint32_t outW = 1920;
    uint32_t outH = 1080;
    float sharpness = 0.50f;
    float zoom = 1.0f;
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

std::wstring GetShaderPath() {
    wchar_t exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring path(exePath, len);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path = path.substr(0, slash + 1);
    }
    return path + L"upscale.hlsl";
}

bool LoadUpscaleShader() {
    const std::wstring shaderPath = GetShaderPath();
    ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;

    HRESULT hr = D3DCompileFromFile(
        shaderPath.c_str(), nullptr, nullptr,
        "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
        &vsBlob, &errBlob
    );
    if (FAILED(hr) || !vsBlob) return false;

    hr = D3DCompileFromFile(
        shaderPath.c_str(), nullptr, nullptr,
        "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
        &psBlob, &errBlob
    );
    if (FAILED(hr) || !psBlob) return false;

    if (FAILED(g_st.device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &g_st.vs))) {
        return false;
    }
    if (FAILED(g_st.device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &g_st.ps))) {
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(ScaleConstants);
    cbDesc.Usage = D3D11_USAGE_DEFAULT;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(g_st.device->CreateBuffer(&cbDesc, nullptr, &g_st.constBuf))) return false;

    D3D11_SAMPLER_DESC samp{};
    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    g_st.device->CreateSamplerState(&samp, &g_st.samplerLinear);

    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    g_st.device->CreateSamplerState(&samp, &g_st.samplerPoint);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    g_st.device->CreateRasterizerState(&rd, &g_st.rastNoCull);
    return true;
}

void CreateTestPatternTexture() {
    std::vector<uint32_t> pixels(static_cast<size_t>(g_st.testW) * g_st.testH);
    for (uint32_t y = 0; y < g_st.testH; ++y) {
        for (uint32_t x = 0; x < g_st.testW; ++x) {
            const uint32_t cell = ((x / 16) + (y / 16)) & 1;
            const bool grid = (x % 64 == 0) || (y % 64 == 0);
            const bool fineLine = ((x + y) % 90 == 0);
            uint8_t r = static_cast<uint8_t>(cell ? 38 : 22);
            uint8_t g = static_cast<uint8_t>(cell ? 52 + (y * 120 / g_st.testH) : 34 + (y * 90 / g_st.testH));
            uint8_t b = static_cast<uint8_t>(cell ? 84 + (x * 130 / g_st.testW) : 58 + (x * 100 / g_st.testW));
            if (grid) { r = 110; g = 180; b = 255; }
            if (fineLine) { r = 245; g = 210; b = 120; }
            pixels[static_cast<size_t>(y) * g_st.testW + x] =
                (255u << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = g_st.testW;
    td.Height = g_st.testH;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = g_st.testW * 4;
    if (SUCCEEDED(g_st.device->CreateTexture2D(&td, &init, &g_st.testTex))) {
        g_st.device->CreateShaderResourceView(g_st.testTex.Get(), nullptr, &g_st.testSrv);
    }
}

UINT CountOutputs(IDXGIAdapter* adapter) {
    UINT count = 0;
    ComPtr<IDXGIOutput> tmp;
    while (SUCCEEDED(adapter->EnumOutputs(count, &tmp))) {
        tmp.Reset();
        count++;
    }
    return count > 0 ? count : 1;
}

bool InitDesktopCapture(IDXGIAdapter* adapter, UINT index) {
    g_st.dupl.Reset();
    g_st.capTex.Reset();
    g_st.capSrv.Reset();
    g_st.capW = 0;
    g_st.capH = 0;
    g_st.captureReady = false;
    g_st.outputCount = CountOutputs(adapter);
    g_st.outputIndex = index % g_st.outputCount;

    ComPtr<IDXGIOutput> output;
    if (FAILED(adapter->EnumOutputs(g_st.outputIndex, &output))) return false;
    ComPtr<IDXGIOutput1> output1;
    if (FAILED(output.As(&output1))) return false;
    if (FAILED(output1->DuplicateOutput(g_st.device.Get(), &g_st.dupl))) return false;
    g_st.captureReady = true;
    return true;
}

void UpdateCaptureFrame() {
    if (!g_st.captureReady || !g_st.dupl || !g_st.useCapture) return;

    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> res;
    HRESULT hr = g_st.dupl->AcquireNextFrame(0, &info, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return;
    if (FAILED(hr)) {
        g_st.captureReady = false;
        g_st.dupl.Reset();
        return;
    }

    ComPtr<ID3D11Texture2D> srcTex;
    if (SUCCEEDED(res.As(&srcTex))) {
        D3D11_TEXTURE2D_DESC desc{};
        srcTex->GetDesc(&desc);
        if (!g_st.capTex || g_st.capW != desc.Width || g_st.capH != desc.Height || g_st.capFormat != desc.Format) {
            g_st.capTex.Reset();
            g_st.capSrv.Reset();
            D3D11_TEXTURE2D_DESC copyDesc{};
            copyDesc.Width = desc.Width;
            copyDesc.Height = desc.Height;
            copyDesc.MipLevels = 1;
            copyDesc.ArraySize = 1;
            copyDesc.Format = desc.Format;
            copyDesc.SampleDesc.Count = 1;
            copyDesc.Usage = D3D11_USAGE_DEFAULT;
            copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(g_st.device->CreateTexture2D(&copyDesc, nullptr, &g_st.capTex))) {
                g_st.device->CreateShaderResourceView(g_st.capTex.Get(), nullptr, &g_st.capSrv);
                g_st.capW = desc.Width;
                g_st.capH = desc.Height;
                g_st.capFormat = desc.Format;
            }
        }
        if (g_st.capTex) {
            g_st.context->CopyResource(g_st.capTex.Get(), srcTex.Get());
        }
    }
    g_st.dupl->ReleaseFrame();
}
} // namespace

bool InitCompositor(HWND hwnd, uint32_t width, uint32_t height) {
    g_st.outW = (width > 0) ? width : 960;
    g_st.outH = (height > 0) ? height : 540;

    // Impede efeito espelho infinito quando captura a própria tela (Win10 2004+/11)
    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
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
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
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
    if (SUCCEEDED(g_st.swapchain.As(&g_st.swapchain2))) {
        g_st.swapchain2->SetMaximumFrameLatency(1);
        g_st.frameWaitable = g_st.swapchain2->GetFrameLatencyWaitableObject();
    }

    CreateBackbufferRTV();
    CreateTestPatternTexture();
    g_st.shaderReady = LoadUpscaleShader();
    InitDesktopCapture(adapter.Get(), 0);

    DWORD taskIdx = 0;
    g_st.mmcssHandle = AvSetMmThreadCharacteristicsW(L"Games", &taskIdx);
    return g_st.rtv != nullptr;
}

void ToggleCaptureMode() {
    g_st.useCapture = !g_st.useCapture;
    if (g_st.useCapture && !g_st.captureReady && g_st.device) {
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        g_st.device.As(&dxgiDevice);
        if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter))) {
            InitDesktopCapture(adapter.Get(), g_st.outputIndex);
        }
    }
}

void CycleMonitor() {
    if (!g_st.device) return;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    g_st.device.As(&dxgiDevice);
    if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter))) {
        g_st.useCapture = true;
        InitDesktopCapture(adapter.Get(), g_st.outputIndex + 1);
    }
}

void ToggleFilterMode() {
    g_st.pixelMode = !g_st.pixelMode;
}

void CycleSharpness() {
    if (g_st.sharpness < 0.25f) g_st.sharpness = 0.35f;
    else if (g_st.sharpness < 0.55f) g_st.sharpness = 0.65f;
    else if (g_st.sharpness < 0.90f) g_st.sharpness = 1.0f;
    else g_st.sharpness = 0.0f;
}

void CycleZoom() {
    if (g_st.zoom < 1.2f) g_st.zoom = 1.5f;
    else if (g_st.zoom < 1.8f) g_st.zoom = 2.0f;
    else g_st.zoom = 1.0f;
}

bool IsUsingCapture() { return g_st.useCapture && g_st.capSrv != nullptr; }
bool IsPixelMode() { return g_st.pixelMode; }
UINT GetMonitorIndex() { return g_st.outputIndex + 1; }
UINT GetMonitorCount() { return g_st.outputCount; }
float GetSharpness() { return g_st.sharpness; }
float GetZoom() { return g_st.zoom; }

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
    UNREFERENCED_PARAMETER(elapsedSec);
    if (!g_st.swapchain || !g_st.rtv) return;
    if (g_st.frameWaitable) {
        WaitForSingleObjectEx(g_st.frameWaitable, 100, TRUE);
    }

    UpdateCaptureFrame();

    ID3D11RenderTargetView* rtv = g_st.rtv.Get();
    g_st.context->OMSetRenderTargets(1, &rtv, nullptr);

    // Fundo escuro para bordas letterbox ao preservar proporção
    const float bg[4] = { 0.04f, 0.05f, 0.08f, 1.0f };
    g_st.context->ClearRenderTargetView(rtv, bg);

    ID3D11ShaderResourceView* srv = (g_st.useCapture && g_st.capSrv) ? g_st.capSrv.Get() : g_st.testSrv.Get();
    const float srcW = static_cast<float>((g_st.useCapture && g_st.capSrv) ? g_st.capW : g_st.testW);
    const float srcH = static_cast<float>((g_st.useCapture && g_st.capSrv) ? g_st.capH : g_st.testH);

    if (g_st.shaderReady && srv && srcW > 0.0f && srcH > 0.0f) {
        const float uvScale = 1.0f / g_st.zoom;
        const float uvOffset = (1.0f - uvScale) * 0.5f;

        // Viewport preservando proporção (Fit / Letterbox)
        const float outW = static_cast<float>(g_st.outW);
        const float outH = static_cast<float>(g_st.outH);
        const float cropW = srcW * uvScale;
        const float cropH = srcH * uvScale;
        const float sx = outW / cropW;
        const float sy = outH / cropH;
        const float fit = (sx < sy) ? sx : sy;

        D3D11_VIEWPORT vp{};
        vp.Width = cropW * fit;
        vp.Height = cropH * fit;
        vp.TopLeftX = (outW - vp.Width) * 0.5f;
        vp.TopLeftY = (outH - vp.Height) * 0.5f;
        vp.MaxDepth = 1.0f;
        g_st.context->RSSetViewports(1, &vp);

        ScaleConstants cb{
            { 1.0f / srcW, 1.0f / srcH },
            g_st.pixelMode ? 0.0f : g_st.sharpness,
            0.0f,
            { uvOffset, uvOffset },
            { uvScale, uvScale }
        };
        g_st.context->UpdateSubresource(g_st.constBuf.Get(), 0, nullptr, &cb, 0, 0);

        g_st.context->IASetInputLayout(nullptr);
        g_st.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_st.context->RSSetState(g_st.rastNoCull.Get());
        g_st.context->VSSetShader(g_st.vs.Get(), nullptr, 0);
        g_st.context->PSSetShader(g_st.ps.Get(), nullptr, 0);
        ID3D11Buffer* cbs[1] = { g_st.constBuf.Get() };
        g_st.context->PSSetConstantBuffers(0, 1, cbs);
        g_st.context->PSSetShaderResources(0, 1, &srv);
        ID3D11SamplerState* samp = g_st.pixelMode ? g_st.samplerPoint.Get() : g_st.samplerLinear.Get();
        g_st.context->PSSetSamplers(0, 1, &samp);
        g_st.context->Draw(3, 0);

        ID3D11ShaderResourceView* nullSrv[1] = { nullptr };
        g_st.context->PSSetShaderResources(0, 1, nullSrv);
    }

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
    g_st.dupl.Reset();
    g_st.capSrv.Reset();
    g_st.capTex.Reset();
    g_st.testSrv.Reset();
    g_st.testTex.Reset();
    g_st.constBuf.Reset();
    g_st.rastNoCull.Reset();
    g_st.samplerPoint.Reset();
    g_st.samplerLinear.Reset();
    g_st.ps.Reset();
    g_st.vs.Reset();
    g_st.rtv.Reset();
    g_st.swapchain2.Reset();
    g_st.swapchain.Reset();
    g_st.context.Reset();
    g_st.device.Reset();
}
