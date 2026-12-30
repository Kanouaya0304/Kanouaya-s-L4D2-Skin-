sampler2D historyTex:register(s0);
float4 size:register(c0);
float4 main(float2 pixel:VPOS):COLOR0 {
    float4 h=tex2Dlod(historyTex,float4((pixel+.5)*size.xy,0,0));
    clip(h.a-.0001);
    return float4(h.rgb,1);
}
