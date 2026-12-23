// win/shaders/upscale.hlsl (Modo RCAS leve inspirado em FSR 1.0)
// Projetado para Intel UHD, AMD Vega 3/8 e notebooks com 4-8 GB de RAM.
struct PSInput {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

cbuffer ScaleConstants : register(b0) {
    float2 texelSize;  // 1.0 / srcW, 1.0 / srcH
    float  sharpness;  // 0.0 a 1.0 (padrão: 0.50)
    float  _pad0;
    float2 uvOffset;
    float2 uvScale;
};

Texture2D    srcTex : register(t0);
SamplerState mainSampler : register(s0);

// Triângulo fullscreen sem vertex buffer (zero custo extra de memória)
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
    float3 n = srcTex.SampleLevel(mainSampler, uv + float2(0.0, -texelSize.y), 0).rgb;
    float3 s = srcTex.SampleLevel(mainSampler, uv + float2(0.0,  texelSize.y), 0).rgb;
    float3 w = srcTex.SampleLevel(mainSampler, uv + float2(-texelSize.x, 0.0), 0).rgb;
    float3 e = srcTex.SampleLevel(mainSampler, uv + float2( texelSize.x, 0.0), 0).rgb;

    float3 mn = min(c, min(min(n, s), min(w, e)));
    float3 mx = max(c, max(max(n, s), max(w, e)));
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-4));
    float3 weight = -amp * lerp(0.0, 0.22, sharpness);

    float3 outColor = (c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight);
    return float4(saturate(outColor), 1.0);
}
