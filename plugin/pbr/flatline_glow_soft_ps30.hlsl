float4 cGlobal : register(c0);
float4 cCore   : register(c1);
float4 cMid    : register(c2);
float4 cEdge   : register(c3);
sampler2D sMain       : register(s0);
sampler2D sNoise      : register(s1);
sampler2D weaponDepth : register(s2);
float4 depthViewport  : register(c4); // viewport origin and reciprocal dimensions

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
    float phase = i.parm.x;
    float t = cGlobal.x;
    float4 mask = tex2D(sMain, i.uv.xy);
    float raw = max(mask.r, mask.a);
    float m = pow(saturate(raw), 1.85);
    float core = pow(saturate(raw), 3.6);
    float noise = tex2D(sNoise, i.uv.zw + float2(t * 0.13, phase)).r;
    float breath = 0.93 + 0.04 * sin(t * 2.6 + phase * 6.2832) + 0.08 * noise;
    float3 surround = lerp(cEdge.rgb, cMid.rgb * i.col.rgb, smoothstep(0.10, 0.60, m));
    float3 rgb = surround * (1.55 * m) + cCore.rgb * core * (0.55 * cCore.w);
    float adsHole = adsFade(i.clip, i.parm.y, 0.05, 0.16);
    return finish(rgb * breath, i.col.a * adsHole * softIntersection(pixel, i.clip.w), i.parm.z);
}
