sampler2D exposure : register(s3);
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

// The BC3 bundle mixes linear t2 coverage (R) with sRGB t0/t3 (G)
// and t1 RGB stored in A. Hardware sRGB would also transform R and miss A.
float shellLinear(float x)
{
    return x <= .04045 ? x / 12.92 : pow(abs((x + .055) / 1.055), 2.4);
}

float4 finish(float3 rgb, float alpha, float energy)
{
    rgb *= energy * cGlobal.z * cGlobal.w;
    alpha = saturate(alpha);
    return float4(rgb * alpha, alpha);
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
    base = shellLinear(base);
    maskEmit.y = shellLinear(maskEmit.y);
    float edge = 1 - saturate(i.parm.x);
    float facing = 1 - edge*edge;
    float3 rgb = i.col.rgb * base * (1 + maskEmit.y * lerp(3,5,fast) * facing);
    float alpha = i.col.a * maskEmit.x * facing / (1 - .19 * saturate(i.parm.y));
    // The shell is a two-sided additive mesh. Avoid painting its silhouette
    // when opposing vertex normals meet; keep the front-facing pattern.
    float2 meter=tex2D(exposure,.5).rg;
    float dark=saturate(meter.y / 1.09861229);
    float feather=smoothstep(0,.55,abs(i.uv.z));
    float3 calibrated=i.col.rgb * lerp(1,i.col.rgb,.84);
    float3 tint=lerp(i.col.rgb,calibrated,.60+.40*dark);
    float boundary=lerp(.08,1,smoothstep(0,.62,i.uv.w));
    float mist=lerp(.42,1,smoothstep(0,.07,i.col.a));
    float density=lerp(1,.75,dark)*lerp(.15,1,feather)*boundary*mist;
    float3 adjusted=tint * base * (1 + maskEmit.y * lerp(3,5,fast) * facing);
    rgb=lerp(rgb,adjusted*density,cGlobal.y);
    // Add only to the steady stage-3 energy, not its transient pulse.
    float energy=i.parm.z+cEdge.w;
    // cMid.w holds only early-stage steady energy. The transient and
    // stages 2/3, including the stage-3 lift, retain B30 exposure.
    if(meter.x>1.0)
        energy -= cMid.w*(1.0-rsqrt(max(1.0,meter.x)));
    return finish(rgb,alpha,energy);
}
