float3 film(float3 rgb) {
    float3 x=max(0,lerp(dot(rgb,float3(.2126,.7152,.0722)),rgb,1.07));
    float3 y=pow(min(x,100)*1.25,1.25);
    return y/(1+y);
}
sampler2D sprite:register(s0);
float4 cParams:register(c0);
sampler2D weaponPlate:register(s1);
float4 viewportBounds:register(c1);
float4 main(float2 pixel:VPOS,float2 uv:TEXCOORD0,float4 col:TEXCOORD2):COLOR0 {
    float4 s=tex2D(sprite,uv)*col;
    if(cParams.w>0) {
        float2 at=(pixel-viewportBounds.xy+.5)*viewportBounds.zw;
        s.a*=saturate(tex2Dlod(weaponPlate,float4(at,0,0)).a);
    }
    return float4(film(s.rgb*cParams.y)*(cParams.z>0?s.a:1),s.a);
}
