float3 film(float3 rgb) {
    float3 x=max(0,lerp(dot(rgb,float3(.2126,.7152,.0722)),rgb,1.07));
    float3 y=pow(min(x,100)*1.25,1.25);
    return y/(1+y);
}
sampler2D albedoTex:register(s0);
sampler2D maskTex:register(s1);
sampler2D uvDist1:register(s2);
sampler2D uvDist2:register(s3);
float4 cParams:register(c0);
float4 cMod:register(c1);

#if R99_CUTOUT
// OP135 cutout PS variants 1/3 use t64[(int2)SV_Position & 15].
// Reconstruct the R8_UNORM tile in registers: quadrant order 0,2 / 3,1.
// No additional texture binding or blend state required.
float dither16(float2 pixel) {
    float4 inv=float4(.5,.25,.125,.0625);
    float4 x=floor(frac(floor(pixel.x)*inv)*2);
    float4 y=floor(frac(floor(pixel.y)*inv)*2);
    return dot(abs(x-y)*2+y,float4(64,16,4,1)) / 255.0;
}
float4 main(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {

#else
float4 main(float2 uv:TEXCOORD0,float2 flowUV:TEXCOORD4):COLOR0 {
#endif
    float t=cParams.x;
    float2 d1=tex2D(uvDist1,(uv+t*float2(-2,-.3))*float2(.5,1)).rg*2-1;
    float2 d2=tex2D(uvDist2,(uv+t*float2(.05,.4))*float2(1.0/.9,1.0/2.7)).rg*2-1;
    float2 warp=d1*float2(.07,.07)+d2*float2(.10,.06);
    float2 scale=float2((1.0/1.7),1);
    float2 uvCol=(uv+t*float2(-.1,-.2))*scale+warp*scale;
    // t0 and t1 decode to identical RGBA for this skin. cb22.yzw / cb23.yzw.
    float4 col=tex2D(albedoTex,uvCol);
    float3 rgb=film(col.rgb*cMod.rgb*(.21404114+3.0*cParams.y));
#if R99_CUTOUT
    float m=tex2D(maskTex,uv+t*float2(-.01,-.01)+warp).r*col.a;
    clip(m-.05);
    // 1P PS variants 1/3: alpha controls ordered visibility, not black radiance.
    if(cParams.z>0) clip(cMod.a-dither16(pixel));
    return float4(rgb,1);
#else
    float alpha=cMod.a*flowUV.y*col.a*tex2D(maskTex,uv+warp).r;
    // VM: premultiplied radiance on the FP16 plate; tone-map once at resolve.
    if(cParams.z>0) rgb=col.rgb*cMod.rgb*cParams.w;
    return float4(rgb*alpha,alpha);
#endif
}
