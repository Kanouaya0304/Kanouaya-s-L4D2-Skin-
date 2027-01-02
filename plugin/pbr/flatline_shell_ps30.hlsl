float4 cGlobal : register(c0);
float4 cCore   : register(c1);
float4 cMid    : register(c2);
float4 cEdge   : register(c3);
sampler2D sMain       : register(s0);
sampler2D sNoise      : register(s1);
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

// flatline_s4_glow / _fast. B10 packed s0: R=t2 G=t0/t3 A=t1; s1.rg=t4.
float4 main(PSInput i) : COLOR0
{
    float t = cGlobal.x;
    float fast = i.parm.w;
    float2 uv = i.uv.xy;
    float2 a = uv + t * lerp(float2(-.25,.5), float2(0,3), fast);
    float2 b = uv + t * lerp(float2(0,.1), float2(-1,1.6), fast);
    float2 f = uv + t * lerp(float2(-.15,.1), float2(-.2,1), fast);
    f.y *= lerp(1,.1,fast);
    float2 flow = (tex2D(sNoise,f).rg * 2 - 1) * float2(.1,lerp(.1,.5,fast));
    float base = tex2D(sMain,a + flow).g;
    float2 maskEmit = tex2D(sMain,(b + flow)*.5).ra;
    float edge = 1 - saturate(i.parm.x);
    float facing = 1 - edge*edge;
    float3 rgb = i.col.rgb * base * (1 + maskEmit.y * lerp(3,5,fast) * facing);
    // Recover midtones lost when multiplying the sparse vertex and BC3 masks.
    // Fade the correction in with evolution. A zero in either mask stays zero.
    float coverage = saturate(i.col.a * maskEmit.x);
    float gain = lerp(.23,.82,fast) * saturate(i.parm.z / 2.5);
    float detail = smoothstep(.46,.84,base);
    float lifted = sqrt(coverage) * lerp(.64,1.30,detail);
    float alpha = lerp(coverage,max(coverage,lifted),gain) * facing * adsFade(i.clip,i.parm.y,.05,.16);
    // uv.z marks stage 3 only; fast mode also runs at stage 2 and during kills.
    float4 result = finish(rgb,alpha,i.parm.z);
    result.rgb *= 1.0 + .08 * i.uv.z;
    return result;
}
