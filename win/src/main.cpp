// win/src/win32_compositor.cpp
// Etapa 5: CLI completo, 6 upscalers (pixel/linear/cas/sgsr/fsr/nis), 4 modos de escala,
// renderização GPU do Demo 3D (cubo + anel estilo FurMark) em resolução interna (-w/-h) -> saída (-W/-H).

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <avrt.h>
#include <wrl/client.h>
#include <cstdint>
#include <cmath>
#include <string>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

using Microsoft::WRL::ComPtr;

// Códigos compartilhados com main.cpp
// filterMode: 0=pixel, 1=linear, 2=cas, 3=sgsr, 4=fsr, 5=nis
// scalerMode: 0=fit, 1=fill, 2=integer, 3=stretch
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

namespace {
struct ScaleConstants {
    float texelSize[2];
    float sharpness;
    float filterMode;
    float uvOffset[2];
    float uvScale[2];
    float demoRes[2];
    float time;
    float pad0;
};

struct CompositorState {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<IDXGISwapChain2> swapchain2;
    ComPtr<ID3D11RenderTargetView> rtv;

    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> psUpscale;
    ComPtr<ID3D11PixelShader> psDemo;
    ComPtr<ID3D11SamplerState> samplerLinear;
    ComPtr<ID3D11SamplerState> samplerPoint;
    ComPtr<ID3D11RasterizerState> rastNoCull;
    ComPtr<ID3D11Buffer> constBuf;
    bool shaderReady = false;

    // Render target offscreen do modo --demo (cubo 3D + anel FurMark na resolução -w/-h)
    ComPtr<ID3D11Texture2D> demoTex;
    ComPtr<ID3D11RenderTargetView> demoRtv;
    ComPtr<ID3D11ShaderResourceView> demoSrv;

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
    bool demoMode = false;
    ULONGLONG lastRetryMs = 0;

    HANDLE frameWaitable = nullptr;
    HANDLE mmcssHandle = nullptr;
    bool tearingSupported = false;
    bool allowTearing = true;
    UINT swapFlags = 0;

    uint32_t inW = 960;
    uint32_t inH = 540;
    uint32_t outW = 1280;
    uint32_t outH = 720;
    int filterMode = 2; // cas
    int scalerMode = 0; // fit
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

void CreateDemoRenderTarget(uint32_t w, uint32_t h) {
    g_st.demoTex.Reset();
    g_st.demoRtv.Reset();
    g_st.demoSrv.Reset();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (w > 16) ? w : 640;
    td.Height = (h > 16) ? h : 360;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_st.device->CreateTexture2D(&td, nullptr, &g_st.demoTex))) {
        g_st.device->CreateRenderTargetView(g_st.demoTex.Get(), nullptr, &g_st.demoRtv);
        g_st.device->CreateShaderResourceView(g_st.demoTex.Get(), nullptr, &g_st.demoSrv);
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

const char kEmbeddedHlsl[] = R"HLSL(
struct PSInput {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

cbuffer ScaleConstants : register(b0) {
    float2 texelSize;
    float  sharpness;
    float  filterMode;
    float2 uvOffset;
    float2 uvScale;
    float2 demoRes;
    float  time;
    float  _pad0;
};

Texture2D    srcTex : register(t0);
SamplerState mainSampler : register(s0);

PSInput VSMain(uint id : SV_VertexID) {
    PSInput o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float2 uv = uvOffset + input.uv * uvScale;
    float3 c = srcTex.SampleLevel(mainSampler, uv, 0).rgb;
    if (filterMode < 1.5) return float4(c, 1.0);

    float3 n = srcTex.SampleLevel(mainSampler, uv + float2(0.0, -texelSize.y), 0).rgb;
    float3 s = srcTex.SampleLevel(mainSampler, uv + float2(0.0,  texelSize.y), 0).rgb;
    float3 w = srcTex.SampleLevel(mainSampler, uv + float2(-texelSize.x, 0.0), 0).rgb;
    float3 e = srcTex.SampleLevel(mainSampler, uv + float2( texelSize.x, 0.0), 0).rgb;

    if (filterMode > 2.5 && filterMode < 3.5) {
        float lc = dot(c, float3(0.299, 0.587, 0.114));
        float ln = dot(n, float3(0.299, 0.587, 0.114));
        float ls = dot(s, float3(0.299, 0.587, 0.114));
        float lw = dot(w, float3(0.299, 0.587, 0.114));
        float le = dot(e, float3(0.299, 0.587, 0.114));
        float edge = (4.0 * lc - (ln + ls + lw + le));
        return float4(saturate(c + edge * (0.45 * sharpness)), 1.0);
    }

    float3 mn = min(c, min(min(n, s), min(w, e)));
    float3 mx = max(c, max(max(n, s), max(w, e)));
    float peak = (filterMode > 4.5) ? 0.24 : (filterMode > 3.5) ? 0.21 : 0.16;
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-4));
    float3 weight = -amp * lerp(0.0, peak, sharpness);
    float3 outColor = (c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight);
    return float4(saturate(outColor), 1.0);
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

float4 PSDemo(PSInput input) : SV_TARGET {
    float aspect = demoRes.x / max(demoRes.y, 1.0);
    float2 p = input.uv * 2.0 - 1.0;
    p.x *= aspect;
    p.y = -p.y;

    float r = length(p);
    float ang = atan2(p.y + 1e-5, p.x);
    float rays = 0.5 + 0.5 * cos(ang * 24.0 + time * 2.5 - r * 10.0);
    float ring = smoothstep(0.70, 0.58, r) * smoothstep(0.30, 0.42, r);
    float3 ringCol = lerp(float3(0.18, 0.45, 0.95), float3(0.98, 0.55, 0.16), rays);
    float3 bg = float3(0.04, 0.06, 0.11) + ringCol * ring * (0.60 + 0.40 * rays);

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

HRESULT CompileShaderEntry(const std::wstring& path, const char* entry, const char* target, ID3DBlob** outBlob, bool allowEmbeddedFallback) {
    ComPtr<ID3DBlob> err;
    HRESULT hr = D3DCompileFromFile(
        path.c_str(), nullptr, nullptr, entry, target,
        D3DCOMPILE_OPTIMIZATION_LEVEL2, 0, outBlob, &err
    );
    if (SUCCEEDED(hr)) return hr;

    if (allowEmbeddedFallback) {
        err.Reset();
        hr = D3DCompile(
            kEmbeddedHlsl, sizeof(kEmbeddedHlsl) - 1, "embedded_upscale.hlsl",
            nullptr, nullptr, entry, target,
            D3DCOMPILE_OPTIMIZATION_LEVEL2, 0, outBlob, &err
        );
        if (SUCCEEDED(hr)) return hr;
    }

    if (err && err->GetBufferSize() > 0) {
        std::string msg(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
        MessageBoxA(nullptr, msg.c_str(), "winscope - Erro ao compilar shader HLSL", MB_OK | MB_ICONERROR);
    }
    return hr;
}

bool LoadUpscaleShader() {
    const std::wstring shaderPath = GetShaderPath();
    ComPtr<ID3DBlob> vsBlob, psBlob, demoBlob;

    if (FAILED(CompileShaderEntry(shaderPath, "VSMain", "vs_5_0", &vsBlob, true))) {
        return false;
    }
    if (FAILED(CompileShaderEntry(shaderPath, "PSMain", "ps_5_0", &psBlob, true))) {
        return false;
    }
    if (FAILED(g_st.device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &g_st.vs))) {
        return false;
    }
    if (FAILED(g_st.device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &g_st.psUpscale))) {
        return false;
    }

    // Se upscale.hlsl externo for antigo (sem PSDemo), cai automaticamente para o shader embutido
    if (SUCCEEDED(CompileShaderEntry(shaderPath, "PSDemo", "ps_5_0", &demoBlob, true))) {
        g_st.device->CreatePixelShader(
            demoBlob->GetBufferPointer(), demoBlob->GetBufferSize(), nullptr, &g_st.psDemo);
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
    if (g_st.demoMode) return;

    // Se a captura caiu (ex: troca de monitor/fullscreen) ou ainda nao subiu, tenta reconectar a cada 0.5s
    if (!g_st.captureReady || !g_st.dupl) {
        const ULONGLONG now = GetTickCount64();
        if (g_st.device && now - g_st.lastRetryMs >= 500ULL) {
            g_st.lastRetryMs = now;
            ComPtr<IDXGIDevice> dxgiDevice;
            ComPtr<IDXGIAdapter> adapter;
            g_st.device.As(&dxgiDevice);
            if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter))) {
                InitDesktopCapture(adapter.Get(), g_st.outputIndex);
            }
        }
        return;
    }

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

bool InitCompositor(HWND hwnd, const WinScopeOptions& opts) {
    g_st.inW = (opts.inW > 16) ? opts.inW : 960;
    g_st.inH = (opts.inH > 16) ? opts.inH : 540;
    g_st.outW = (opts.outW > 16) ? opts.outW : 1280;
    g_st.outH = (opts.outH > 16) ? opts.outH : 720;
    g_st.filterMode = opts.filterMode;
    g_st.scalerMode = opts.scalerMode;
    g_st.sharpness = opts.sharpness;
    g_st.allowTearing = opts.allowTearing;
    g_st.demoMode = opts.demoMode;
    g_st.outputIndex = opts.monitorIndex;

    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    if (FAILED(D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, 2, D3D11_SDK_VERSION, &g_st.device, nullptr, &g_st.context))) {
        return false;
    }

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

    if (FAILED(factory->CreateSwapChainForHwnd(
            g_st.device.Get(), hwnd, &scDesc, nullptr, nullptr, &g_st.swapchain))) {
        return false;
    }

    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    if (SUCCEEDED(g_st.swapchain.As(&g_st.swapchain2))) {
        g_st.swapchain2->SetMaximumFrameLatency(1);
        g_st.frameWaitable = g_st.swapchain2->GetFrameLatencyWaitableObject();
    }

    CreateBackbufferRTV();
    CreateDemoRenderTarget(g_st.inW, g_st.inH);
    g_st.shaderReady = LoadUpscaleShader();
    InitDesktopCapture(adapter.Get(), g_st.outputIndex);

    DWORD taskIdx = 0;
    g_st.mmcssHandle = AvSetMmThreadCharacteristicsW(L"Games", &taskIdx);
    return g_st.rtv != nullptr;
}

void ToggleDemoMode() {
    g_st.demoMode = !g_st.demoMode;
    if (!g_st.demoMode && !g_st.captureReady && g_st.device) {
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
        g_st.demoMode = false;
        InitDesktopCapture(adapter.Get(), g_st.outputIndex + 1);
    }
}

void CycleFilterMode() { g_st.filterMode = (g_st.filterMode + 1) % 6; }
void CycleScalerMode() { g_st.scalerMode = (g_st.scalerMode + 1) % 4; }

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

bool IsDemoMode() { return g_st.demoMode; }
const wchar_t* GetFilterLabel() {
    switch (g_st.filterMode) {
    case 0: return L"PIXEL";
    case 1: return L"LINEAR";
    case 2: return L"CAS";
    case 3: return L"SGSR";
    case 4: return L"FSR";
    case 5: return L"NIS";
    default: return L"CAS";
    }
}
const wchar_t* GetScalerLabel() {
    switch (g_st.scalerMode) {
    case 0: return L"FIT";
    case 1: return L"FILL";
    case 2: return L"INT";
    case 3: return L"STRETCH";
    default: return L"FIT";
    }
}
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
    if (!g_st.swapchain || !g_st.rtv) return;
    if (g_st.frameWaitable) {
        WaitForSingleObjectEx(g_st.frameWaitable, 100, TRUE);
    }

    // Corrige deadlock anterior: sempre tenta capturar o quadro real da tela quando nao estiver em demoMode
    if (!g_st.demoMode) {
        UpdateCaptureFrame();
    }

    const bool drawDemo = g_st.demoMode;

    ID3D11ShaderResourceView* nullSrvPre[1] = { nullptr };
    g_st.context->PSSetShaderResources(0, 1, nullSrvPre);

    // O modo demo integrado só roda se for explicitamente ativado (o padrao agora eh o winscope-cube.exe separado)
    if (drawDemo && g_st.demoRtv) {
        ID3D11RenderTargetView* demoRtv = g_st.demoRtv.Get();
        g_st.context->OMSetRenderTargets(1, &demoRtv, nullptr);
        if (g_st.shaderReady && g_st.psDemo) {
            D3D11_VIEWPORT dvp{ 0.0f, 0.0f, static_cast<float>(g_st.inW), static_cast<float>(g_st.inH), 0.0f, 1.0f };
            g_st.context->RSSetViewports(1, &dvp);

            ScaleConstants dcb{
                { 1.0f / static_cast<float>(g_st.inW), 1.0f / static_cast<float>(g_st.inH) },
                g_st.sharpness,
                static_cast<float>(g_st.filterMode),
                { 0.0f, 0.0f },
                { 1.0f, 1.0f },
                { static_cast<float>(g_st.inW), static_cast<float>(g_st.inH) },
                elapsedSec,
                0.0f
            };
            g_st.context->UpdateSubresource(g_st.constBuf.Get(), 0, nullptr, &dcb, 0, 0);
            g_st.context->IASetInputLayout(nullptr);
            g_st.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_st.context->RSSetState(g_st.rastNoCull.Get());
            g_st.context->VSSetShader(g_st.vs.Get(), nullptr, 0);
            g_st.context->PSSetShader(g_st.psDemo.Get(), nullptr, 0);
            ID3D11Buffer* cbs[1] = { g_st.constBuf.Get() };
            g_st.context->PSSetConstantBuffers(0, 1, cbs);
            g_st.context->Draw(3, 0);
        } else {
            const float fallbackCol[4] = { 0.08f, 0.14f, 0.24f, 1.0f };
            g_st.context->ClearRenderTargetView(demoRtv, fallbackCol);
        }
    }

    // Pass final de upscaling para o backbuffer (-W/-H)
    ID3D11RenderTargetView* rtv = g_st.rtv.Get();
    g_st.context->OMSetRenderTargets(1, &rtv, nullptr);
    const float bg[4] = { 0.05f, 0.07f, 0.10f, 1.0f };
    g_st.context->ClearRenderTargetView(rtv, bg);

    ID3D11ShaderResourceView* srv = drawDemo ? g_st.demoSrv.Get() : g_st.capSrv.Get();
    const float srcW = static_cast<float>(drawDemo ? g_st.inW : g_st.capW);
    const float srcH = static_cast<float>(drawDemo ? g_st.inH : g_st.capH);

    if (g_st.shaderReady && srv && srcW > 0.0f && srcH > 0.0f) {
        const float uvScale = 1.0f / g_st.zoom;
        const float uvOffset = (1.0f - uvScale) * 0.5f;
        const float outW = static_cast<float>(g_st.outW);
        const float outH = static_cast<float>(g_st.outH);
        const float cropW = srcW * uvScale;
        const float cropH = srcH * uvScale;

        D3D11_VIEWPORT vp{};
        vp.MaxDepth = 1.0f;
        if (g_st.scalerMode == 3) { // STRETCH
            vp.Width = outW;
            vp.Height = outH;
        } else if (g_st.scalerMode == 2) { // INTEGER
            const float minR = (outW / cropW < outH / cropH) ? (outW / cropW) : (outH / cropH);
            const float factor = (minR >= 1.0f) ? floorf(minR) : minR;
            vp.Width = cropW * factor;
            vp.Height = cropH * factor;
            vp.TopLeftX = (outW - vp.Width) * 0.5f;
            vp.TopLeftY = (outH - vp.Height) * 0.5f;
        } else if (g_st.scalerMode == 1) { // FILL
            const float fillR = (outW / cropW > outH / cropH) ? (outW / cropW) : (outH / cropH);
            vp.Width = cropW * fillR;
            vp.Height = cropH * fillR;
            vp.TopLeftX = (outW - vp.Width) * 0.5f;
            vp.TopLeftY = (outH - vp.Height) * 0.5f;
        } else { // FIT
            const float fitR = (outW / cropW < outH / cropH) ? (outW / cropW) : (outH / cropH);
            vp.Width = cropW * fitR;
            vp.Height = cropH * fitR;
            vp.TopLeftX = (outW - vp.Width) * 0.5f;
            vp.TopLeftY = (outH - vp.Height) * 0.5f;
        }
        g_st.context->RSSetViewports(1, &vp);

        ScaleConstants cb{
            { 1.0f / srcW, 1.0f / srcH },
            g_st.sharpness,
            static_cast<float>(g_st.filterMode),
            { uvOffset, uvOffset },
            { uvScale, uvScale },
            { srcW, srcH },
            elapsedSec,
            0.0f
        };
        g_st.context->UpdateSubresource(g_st.constBuf.Get(), 0, nullptr, &cb, 0, 0);

        g_st.context->IASetInputLayout(nullptr);
        g_st.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_st.context->RSSetState(g_st.rastNoCull.Get());
        g_st.context->VSSetShader(g_st.vs.Get(), nullptr, 0);
        g_st.context->PSSetShader(g_st.psUpscale.Get(), nullptr, 0);
        ID3D11Buffer* cbs[1] = { g_st.constBuf.Get() };
        g_st.context->PSSetConstantBuffers(0, 1, cbs);
        g_st.context->PSSetShaderResources(0, 1, &srv);
        ID3D11SamplerState* samp = (g_st.filterMode == 0) ? g_st.samplerPoint.Get() : g_st.samplerLinear.Get();
        g_st.context->PSSetSamplers(0, 1, &samp);
        g_st.context->Draw(3, 0);

        ID3D11ShaderResourceView* nullSrv[1] = { nullptr };
        g_st.context->PSSetShaderResources(0, 1, nullSrv);
    }

    const UINT syncInterval = g_st.allowTearing ? 0 : 1;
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
    g_st.demoSrv.Reset();
    g_st.demoRtv.Reset();
    g_st.demoTex.Reset();
    g_st.constBuf.Reset();
    g_st.rastNoCull.Reset();
    g_st.samplerPoint.Reset();
    g_st.samplerLinear.Reset();
    g_st.psDemo.Reset();
    g_st.psUpscale.Reset();
    g_st.vs.Reset();
    g_st.rtv.Reset();
    g_st.swapchain2.Reset();
    g_st.swapchain.Reset();
    g_st.context.Reset();
    g_st.device.Reset();
}
