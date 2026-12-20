sampler2D plate:register(s0);
float4 display:register(c0); // exposure, daylight, radius in normalized coordinates
float4 film:register(c1); // bloom, contrast, shoulder, saturation
float3 bright(float2 uv,float2 delta) {
    float3 s=tex2D(plate,uv+delta*display.zw).rgb*display.x;
    float peak=max(s.r,max(s.g,s.b));
    return s*(saturate((peak-.7)*1.1)*min(1,5/max(peak,.001)));
}
float3 ring(float2 uv,float r) {
    float2 d=float2(r,0);
    return (bright(uv,d)+bright(uv,-d)+bright(uv,d.yx)+bright(uv,-d.yx)
       +bright(uv,float2(r,r)*.707)+bright(uv,float2(-r,r)*.707)
       +bright(uv,float2(r,-r)*.707)+bright(uv,float2(-r,-r)*.707))*.125;
}
float4 cViewport:register(c2);
float4 main(float2 vpos:VPOS):COLOR0 {
    float2 uv=(vpos-cViewport.xy+0.5)*cViewport.zw;
    float4 src=tex2D(plate,uv);
    float3 x=src.rgb*display.x;
    if (display.y<.5) return float4(x/(1+x),src.a);
    float3 bloom=ring(uv,1.45)*.45+ring(uv,3.7)*.35+ring(uv,7.5)*.20;
    x=x/max(src.a,.25)+bloom*film.x;
    x=max(0,lerp(dot(x,float3(.2126,.7152,.0722)),x,film.w));
    float3 s=pow(abs(min(x,100)*film.z),film.y);
    return float4(s/(1+s),src.a);
}

