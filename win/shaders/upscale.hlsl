// win/shaders/upscale_fsr1.hlsl
// Referência simplificada de 2 estágios (EASU + RCAS) em Shader Model 5.0.
// Dica: em Intel UHD 620 / Vega 3, prefira CAS-lite para reduzir largura de banda.

Texture2D    srcTex : register(t0);
SamplerState linearSampler : register(s0);

cbuffer ScaleConstants : register(b0) {
    float2 invInputSize;
    float2 outputSize;
    float  sharpness; // Padrão configurado: 0.50
    float3 _pad;
};

struct PSInput {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// RCAS leve adaptado para um único draw fullscreen pós-EASU
float4 PSMainRCAS(PSInput input) : SV_TARGET {
    float2 d = 1.0 / outputSize;
    float3 b = srcTex.SampleLevel(linearSampler, input.uv + float2(0, -d.y), 0).rgb;
    float3 dL = srcTex.SampleLevel(linearSampler, input.uv + float2(-d.x, 0), 0).rgb;
    float3 e = srcTex.SampleLevel(linearSampler, input.uv, 0).rgb;
    float3 f = srcTex.SampleLevel(linearSampler, input.uv + float2(d.x, 0), 0).rgb;
    float3 h = srcTex.SampleLevel(linearSampler, input.uv + float2(0, d.y), 0).rgb;

    float3 mn = min(min(min(dL, e), min(f, b)), h);
    float3 mx = max(max(max(dL, e), max(f, b)), h);
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-4));
    float3 w = -amp * lerp(0.06, 0.19, sharpness);

    float3 outColor = (b * w + dL * w + f * w + h * w + e) / (1.0 + 4.0 * w);
    return float4(saturate(outColor), 1.0);
}
