
float4 cGlobal : register(c0);
float4 cCore   : register(c1);
float4 cMid    : register(c2);
float4 cEdge   : register(c3);
sampler2D sMain  : register(s0);
sampler2D weaponDepth : register(s2);
float4 depthViewport : register(c4); // viewport origin and reciprocal dimensions
float softIntersection(float2 pixel, float particleW)
{
    float2 uv = (pixel - depthViewport.xy + 0.5) * depthViewport.zw;
    // Zero is the clear sentinel. Do not interpolate across silhouettes.
    float sceneW = tex2D(weaponDepth, uv).r;
    return sceneW > 0 ? saturate(abs(sceneW - particleW) * 0.2) : 1.0;
}

struct PSInput {
    float4 uv   : TEXCOORD0;
    float4 parm : TEXCOORD1;
    float4 col  : TEXCOORD2;
    float4 clip : TEXCOORD3;
};

float4 finish(float3 rgb, float alpha, float energy)
{
    rgb *= energy * cGlobal.z * cGlobal.w;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    rgb *= min(1.0, cGlobal.y / max(peak, 1e-5));
    alpha = saturate(alpha);
    return float4(rgb * alpha, alpha);
}

float adsFade(float4 clip, float ads, float innerRadius, float outerRadius)
{
    float2 ndc = clip.xy / max(abs(clip.w), 1e-4);
    return lerp(1.0, smoothstep(innerRadius, outerRadius, length(ndc)), saturate(ads));
}

float4 main(PSInput i, float2 pixel : VPOS) : COLOR0
{
    float2 grid = float2(2.0, 1.0);
    float2 atlas = i.uv.xy * grid;
    float2 tile = float2(floor(clamp(atlas.x, 0.0, 1.99999)), 0.0);
    float2 local = atlas - tile;
    float2 gradX = ddx(atlas);
    float2 gradY = ddy(atlas);
    float gradU = max(abs(gradX.x), abs(gradY.x));
    float scale = min(1.0, 0.0625 / max(gradU, 1e-6));
    float insetX = max(2.0 / 256.0, 2.0 * gradU * scale);
    float2 sampleUv = float2((clamp(local.x, insetX, 1.0 - insetX) + tile.x) * 0.5, saturate(local.y));
    float4 tex = tex2Dgrad(sMain, sampleUv, gradX * scale / grid, gradY * scale / grid);
    float rootSoft = smoothstep(0.0, 0.055, i.uv.y) * smoothstep(1.0, 0.96, i.uv.y);
    float sig = saturate(tex.r * tex.a * rootSoft);
    float body = (sig * 8.0) / (1.0 + sig * 7.0);
    float bulb = pow(sig, 2.4);
    float3 tint = lerp(cEdge.rgb, i.col.rgb, body);
    float3 rgb = tint * (body * 1.45) + cCore.rgb * (bulb * 0.48);
    float alpha = saturate(i.col.a * adsFade(i.clip, i.parm.y, 0.05, 0.16));
    return finish(rgb, alpha * softIntersection(pixel, i.clip.w), i.parm.z);
}
