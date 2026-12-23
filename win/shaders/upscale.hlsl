// win/shaders/upscale.hlsl
// Etapa 5: 6 upscalers (pixel, linear, cas, sgsr, fsr, nis) + PSDemo (Cubo 3D + Anel FurMark).

struct PSInput {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

cbuffer ScaleConstants : register(b0) {
    float2 texelSize;
    float  sharpness;  // 0.0 a 1.0 (padrao: 0.50)
    float  filterMode; // 0=pixel, 1=linear, 2=cas, 3=sgsr, 4=fsr, 5=nis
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

    // 0 = Pixel/Nearest | 1 = Linear
    if (filterMode < 1.5) {
        return float4(c, 1.0);
    }

    float3 n = srcTex.SampleLevel(mainSampler, uv + float2(0.0, -texelSize.y), 0).rgb;
    float3 s = srcTex.SampleLevel(mainSampler, uv + float2(0.0,  texelSize.y), 0).rgb;
    float3 w = srcTex.SampleLevel(mainSampler, uv + float2(-texelSize.x, 0.0), 0).rgb;
    float3 e = srcTex.SampleLevel(mainSampler, uv + float2( texelSize.x, 0.0), 0).rgb;

    float3 mn = min(c, min(min(n, s), min(w, e)));
    float3 mx = max(c, max(max(n, s), max(w, e)));

    // 3 = SGSR-lite
    if (filterMode > 2.5 && filterMode < 3.5) {
        float lc = dot(c, float3(0.299, 0.587, 0.114));
        float ln = dot(n, float3(0.299, 0.587, 0.114));
        float ls = dot(s, float3(0.299, 0.587, 0.114));
        float lw = dot(w, float3(0.299, 0.587, 0.114));
        float le = dot(e, float3(0.299, 0.587, 0.114));
        float edge = (4.0 * lc - (ln + ls + lw + le));
        float3 col = saturate(c + edge * (0.45 * sharpness));
        return float4(col, 1.0);
    }

    // 2 = CAS-lite | 4 = FSR/RCAS-lite | 5 = NIS-lite
    float peak = (filterMode > 4.5) ? 0.24 : (filterMode > 3.5) ? 0.21 : 0.16;
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-4));
    float3 weight = -amp * lerp(0.0, peak, sharpness);
    float3 outColor = (c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight);
    return float4(saturate(outColor), 1.0);
}

// ---------- Cena GPU Demo: Cubo 3D + Anel radial estilo FurMark ----------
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
