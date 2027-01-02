
float4 cGlobal : register(c0);
float4 cCore   : register(c1);
float4 cMid    : register(c2);
float4 cEdge   : register(c3);
sampler2D sMain  : register(s0);
sampler2D sNoise : register(s1);

#ifdef FL_ARC_DEPTH
sampler2D weaponDepth : register(s2);
float4 depthViewport : register(c4);
#endif

struct PSInput {
#ifdef FL_ARC_DEPTH
    float4 clip : TEXCOORD3;
#endif
    float4 uv   : TEXCOORD0;
    float4 parm : TEXCOORD1;
    float4 col  : TEXCOORD2;
};

float4 finish(float3 rgb, float alpha, float energy)
{
    rgb *= energy * cGlobal.z * cGlobal.w;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    rgb *= min(1.0, cGlobal.y / max(peak, 1e-5));
    alpha = saturate(alpha);
    return float4(rgb * alpha, alpha);
}

float4 sampleTile(float2 local, float2 tile, float2 grid, float tilePixels,
                  float2 gradX, float2 gradY)
{
    // Keep the filter footprint inside the frame, including trilinear filtering.
    float gradient = max(length(gradX), length(gradY));
    float scale = min(1.0, 0.0625 / max(gradient, 1e-6));
    float inset = max(2.0 / tilePixels, 2.0 * gradient * scale);
    float2 inside = step(0.0, local) * step(local, 1.0);
    return tex2Dgrad(sMain, (clamp(local, inset, 1.0 - inset) + tile) / grid,
                     gradX * scale / grid, gradY * scale / grid) * inside.x * inside.y;
}

float4 main(PSInput i
#ifdef FL_ARC_DEPTH
    , float2 pixel : VPOS
#endif
) : COLOR0
{
    float phase = i.parm.x;
    float2 uv = i.uv.xy;
    float2 gradX = ddx(uv);
    float2 gradY = ddy(uv);
    float m;
    float core;
    float halo;
    if (i.parm.w < 0.5) {
        uv.y=i.uv.w;
        float u = (i.uv.z < 0.0) ? (1.0 - uv.x) : uv.x;
        float v = uv.y * 1.15 + phase + cGlobal.x * 0.20;
        float4 tex = tex2D(sMain, float2(u, v));
        float raw = saturate(max(tex.r, tex.a));
        float edgeU = smoothstep(0.0, 0.05, u) * smoothstep(1.0, 0.95, u);
        float ends = smoothstep(0.0, 0.12, uv.y) * smoothstep(1.0, 0.88, uv.y);
        float mask = edgeU * ends;
        float shimmer = 0.84 + 0.32 * tex2D(sNoise, float2(uv.y * 2.2 + phase, cGlobal.x * 1.8 + phase)).r;
        m = pow(raw, 1.38) * mask * shimmer;
        core = pow(raw, 3.10) * mask * shimmer;
        halo = pow(raw, 0.92) * 0.42 * mask;
    } else {
        // Apex fork atlas 0x992198250888F8F2.
        float2 tile = floor(clamp(uv * 2.0, 0.0, 1.99999));
        float2 local = uv * 2.0 - tile;
        float4 sampleVal = sampleTile(local, tile, float2(2.0, 2.0), 512.0, gradX * 2.0, gradY * 2.0);
        float raw = saturate(max(sampleVal.r, sampleVal.a));
        float shimmer = 0.86 + 0.28 * tex2D(sNoise, local * 1.6 + float2(phase, cGlobal.x * 1.6)).r;
        m = pow(raw, 1.35) * shimmer;
        core = pow(raw, 3.00) * shimmer;
        halo = pow(raw, 0.92) * 0.46;
    }
    // Account for thin lines filtered into a subpixel texel. No additive floor.
    float body = sqrt(saturate(m));
    // Confine the white center to high coverage without shrinking the violet envelope.
    float hot = smoothstep(.22,.72,m) * .70 + core * .30;
    float fringe = sqrt(saturate(halo)) * .44;
    float3 rgb = cEdge.rgb * fringe + cMid.rgb * i.col.rgb * body * .92
               + cCore.rgb * hot * 1.22;
    float alpha = (i.parm.w < .5 ? i.parm.y : 1) * i.col.a * saturate(body * 1.35 + fringe);
#ifdef FL_ARC_DEPTH
    // Both surfaces store positive clip.w. Zero means no weapon at this pixel.
    // Keep the front side bright; feather only the first 0.10 units behind it.
    float2 uvDepth = (pixel - depthViewport.xy + .5) * depthViewport.zw;
    float sceneW = tex2D(weaponDepth,uvDepth).r;
    alpha *= sceneW > 0 ? saturate(1 - (i.clip.w - sceneW) * 10) : 1;
#endif
    return finish(rgb, alpha, i.parm.z * (i.parm.w < .5 ? .76 : .63));
}
