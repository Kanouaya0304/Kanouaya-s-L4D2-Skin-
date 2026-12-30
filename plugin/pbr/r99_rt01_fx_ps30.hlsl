sampler2D t0:register(s0), t1:register(s1), t2:register(s2);
sampler2D t3:register(s3), t4:register(s4), t5:register(s5);
float4 cParams:register(c0), cMod:register(c1);
float2 D(sampler2D tex,float2 uv) { return tex2D(tex,uv).rg*2-1; }
float3 film(float3 rgb) {
    float3 x=max(0,lerp(dot(rgb,float3(.2126,.7152,.0722)),rgb,1.07));
    float3 y=pow(min(x,100)*1.25,1.25);
    return y/(1+y);
}
#if RT_G2
float dither16(float2 pixel) {
    float4 inv=float4(.5,.25,.125,.0625);
    float4 x=floor(frac(floor(pixel.x)*inv)*2);
    float4 y=floor(frac(floor(pixel.y)*inv)*2);
    return dot(abs(x-y)*2+y,float4(64,16,4,1))/255.0;
}
float4 main(float2 u:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
#else
float4 main(float2 u:TEXCOORD0,float2 flowUV:TEXCOORD4):COLOR0 {
#endif
    float t=cParams.x;
#if RT_HEX
    float2 r=(u+t*float2(.2,-.1))*float2(1,20);
    float2 W=D(t4,r)*float2(.04,.015)+D(t5,(u+float2(.05,-.4))*float2(5,2))*float2(.003,.005);
    float2 q=(u+float2(0,-.25)+W)*float2(4,1);
    float4 A=tex2D(t0,u);
    float3 base=A.rgb*float3(.214041188,.03310477,.050876092);
    float3 emit=tex2D(t1,q).rgb*cMod.rgb*tex2D(t3,r).rgb;
    float alpha=A.a*cMod.a*tex2D(t2,q).r, a=max(alpha,1e-5);
    // C10.y=0: do not dim the emissive term a second time.
    if(cParams.z>0) return float4(base*alpha+emit*cParams.w*(alpha/a),alpha);
    return float4(film(base+emit*cParams.y/a)*alpha,alpha);
#else
#if RT_G2T
    #define DIST1 t4
    #define DIST2 t5
    #define MODULATOR t3
#else
    #define DIST1 t3
    #define DIST2 t4
    #define MODULATOR t2
#endif
    float2 W=D(DIST1,(u+t*float2(.15,-.15))*float2(.5,1))*float2(.045,.0375)
            +D(DIST2,(u+t*float2(-.025,.2))*float2(1./.9,1./2.7))*float2(.06,.0375);
    float4 A=tex2D(t0,(u+t*float2(-.1,-.2)+W)*float2(.5,1));
    float3 base=A.rgb*cMod.rgb*float3(.214041188,.100481518,.100481518);
    float3 glow=tex2D(MODULATOR,(u+t*float2(.5,.1))*1.25).rgb;
#if RT_G2T
    float3 emit=tex2D(t1,u).rgb*cMod.rgb*3.0*glow;
    float m=tex2D(t2,u+W).r*A.a, h=.1;
    float x=saturate((1.-cMod.a*flowUV.y-m+h)/(2.*h));
    float alpha=(1.-x*x*(3.-2.*x))*min(10.*m,1.);
    float3 rgb=cParams.z>0 ? base+emit*cParams.w : film(base+emit*cParams.y);
    return float4(rgb*alpha,alpha);
#else
    float3 emit=tex2D(t1,u).rgb*cMod.rgb*float3(.9,2.7,4.5)*glow;
    if(cParams.z>0) clip(cMod.a-dither16(pixel));
    // VM resident front_02 goes through the same linear plate as Hex.
    // World and transient cutouts still output to the host target.
    if(cParams.w>0) return float4(base+emit*cParams.y,1);
    return float4(film(base+emit*cParams.y),1);
#endif
#endif
}
