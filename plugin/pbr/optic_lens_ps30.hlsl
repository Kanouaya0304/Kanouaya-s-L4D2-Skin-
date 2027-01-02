// Unified D3D9 optic reticle shader for R-99 1x HCOG, Flatline 1x HCOG, and Flatline 2x Bruiser.
// c0.x < 0.5: 1x HCOG dot (matches R-99 45/512 diameter on 0.493232 quad).
// c0.x >= 0.5: 2x Bruiser chevron + side ticks + two drop dots.
// Color: exact sRGB (0, 255, 125) (#00FF7D) encoded in linear space for D3DRS_SRGBWRITEENABLE=TRUE.
float4 lensMode : register(c0);

float sdSegment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate(dot(pa, ba) / dot(ba, ba));
    return length(pa - ba * h);
}

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float2 p = uv - 0.5;
    float d;
    if (lensMode.x < 0.5) {
        d = length(p) - (22.5 / 512.0);
    } else {
        float2 ap = float2(abs(p.x), p.y);
        float dArm  = sdSegment(ap, float2(0.0, 0.0), float2(39.5 / 512.0, 28.5 / 512.0)) - (2.7 / 512.0);
        float dTick = sdSegment(ap, float2(46.5 / 512.0, 28.5 / 512.0), float2(69.5 / 512.0, 28.5 / 512.0)) - (2.0 / 512.0);
        float dDot1 = length(p - float2(0.0, 54.5 / 512.0)) - (3.3 / 512.0);
        float dDot2 = length(p - float2(0.0, 81.5 / 512.0)) - (2.9 / 512.0);
        d = min(min(dArm, dTick), min(dDot1, dDot2));
    }
    float aa = max(fwidth(d) * 0.75, 0.0012);
    float alpha = 1.0 - smoothstep(-aa, aa, d);
    // Linear RGB for exact sRGB (0, 255, 125): ((125/255 + 0.055)/1.055)^2.4 = 0.20507874.
    return float4(0.0, 1.0, 0.20507874, alpha);
}
