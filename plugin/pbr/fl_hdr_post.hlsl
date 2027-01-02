// Flatline: scene luminance, exposure history, linear bloom and display contribution.
// D3D9 XYZRHW screen vertices have the half pixel correction on the CPU.
sampler2D source : register(s0);
sampler2D aux : register(s1);
sampler2D wide : register(s2);
sampler2D meter : register(s3);
sampler2D background : register(s4);
float4 info : register(c0); // dx,dy,SDR input,history invalid
float4 region : register(c1); // scale, bias of host viewport
float4 weights[11] : register(c2);
float luma(float3 x){return dot(x,float3(.2126,.7152,.0722));}
float3 linearize(float3 x){
    x=max(x,0);
    return info.z>0 ? lerp(x/12.92,pow((x+.055)/1.055,2.4),step(.04045,x)) : x;
}
float3 display(float3 x){
    x=max(0,x);
    return lerp(x*12.92,1.055*pow(x,1./2.4)-.055,step(.0031308,x));
}
// Per-device, procedurally evaluated 33^3 grid tiled along X. No external color LUT.
sampler2D toneTable:register(s5);
float3 pq(float3 x){
    float3 p=pow(saturate(x*.01),2610./16384.);
    return pow((.8359375+18.8515625*p)/(1+18.6875*p),2523./32.);
}
float3 unpq(float3 x){
    float3 p=pow(saturate(x),32./2523.);
    return 100*pow(max(0,p-.8359375)/(18.8515625-18.6875*p),16384./2610.);
}
float3 opponents(float3 rgb){
    const float3x3 a=float3x3(.29575291,.62310606,.08117442,.15613891,.72727495,.11651953,.03508816,.15660496,.80832297);
    const float3x3 b=float3x3(.5,.5,0,1.6137,-3.3234,1.7097,4.3781,-4.2455,-.1325);
    return mul(b,pq(mul(a,rgb)));
}
float3 rgbFromOpp(float3 v){
    const float3x3 a=float3x3(1,.009,.111,1,-.009,-.111,1,.56,-.321);
    const float3x3 b=float3x3(6.17229366,-5.31988907,.14704737,-1.32321072,2.55957365,-.23609054,-.01157106,-.26493716,1.27648628);
    return clamp(mul(b,unpq(mul(a,v))),0,100);
}
float3 roll(float3 x){
    return min(x,.35)+.65*(1-exp(-max(x-.35,0)/.65));
}
float3 curve(float3 x){
    float3 v=opponents(x);
    float3 a=rgbFromOpp(float3(v.x,v.yz*pow(smoothstep(0,.7,1-v.x),1.3)));
    float m=max(max(a.x,a.y),a.z);
    float3 u=opponents(lerp(roll(a),a*(roll(m.xxx).x/max(m,1e-7)),.6));
    u.yz=lerp(u.yz,v.yz*(u.x/max(.001,v.x)),.3*smoothstep(0,.5,1-v.x));
    return rgbFromOpp(u);
}
float3 tonemap(float3 x){
    float3 p=pq(x)*32;
    float z=min(floor(p.z),31);
    float2 a=(p.xy+float2(33*z+.5,.5))/float2(1089,33);
    float3 c=tex2D(toneTable,a).rgb;
    float3 d=tex2D(toneTable,a+float2(1./33.,0)).rgb;
    return unpq(lerp(c,d,p.z-z));
}
float3 pick(float3 c,float E,float exponent,float cutoff){
    float3 x=pow(max(c,0),exponent);
    float Y=luma(x)*E;
    return x*(min(min(Y,10),max(0,2*(Y-cutoff)))/max(Y,1e-8));
}
float4 main(float2 uv:TEXCOORD0):COLOR0 {
#if STEP == 7
    float2 ij=floor(uv*float2(1089,33));
    float slice=floor(ij.x/33.);
    float3 key=float3(ij.x-33*slice,ij.y,slice)/32.;
    return float4(pq(curve(unpq(key))),1);
#elif STEP == 0
    float L=min(10,luma(linearize(tex2D(source,((uv-.5)*.8+.5)*region.xy+region.zw).rgb)));
    return L.xxxx;
#elif STEP == 1 || STEP == 2
    float L=0;
    [unroll] for(int j=0;j<4;j++) [unroll] for(int i=0;i<4;i++)
        L+=tex2D(source,uv+(float2(i,j)-1.5)*info.xy).r;
    L*=.0625;
#if STEP == 1
    return L.xxxx;
#else
    float T=clamp(L,.18,1)/max(L,1e-5);
    float old=tex2D(aux,.5).r;
    float E=clamp(info.w>0 ? T:lerp(old,T,saturate(.1/max(T,old))),.5,3);
    return float4(E,log(E),T,1);
#endif
#elif STEP == 3
    return float4(pick(tex2D(source,uv).rgb,tex2D(meter,.5).r,1,1.5),0);
#elif STEP == 4
    float E=tex2D(meter,.5).r;
    float3 sum=0;
    [unroll] for(int j=-1;j<=1;j+=2) [unroll] for(int i=-1;i<=1;i+=2)
        sum+=pick(tex2D(source,uv+float2(i,j)*info.xy).rgb,E,1.4,0);
    return float4(.25*sum,0);
#elif STEP == 5
    float3 sum=weights[0].x*tex2D(source,uv).rgb;
    [unroll] for(int i=1;i<=10;i++) {
        float2 shift=weights[i].y*info.xy;
        sum+=(tex2D(source,uv+shift).rgb+tex2D(source,uv-shift).rgb)*weights[i].x;
    }
    return float4(sum,0);
#else
    float3 c=tex2D(source,uv).rgb+.1*tex2D(aux,uv).rgb+.4*tex2D(wide,uv).rgb;
    float3 light=max(0,c)*tex2D(meter,.5).r;
    // FP16 hosts still have their own output transform. Never remap the whole scene.
    if(info.z==0)return float4(light,0);
    float3 scene=linearize(tex2D(background,uv*region.xy+region.zw).rgb);
    float3 delta=display(tonemap(scene+light))-display(tonemap(scene));
    return float4(max(0,delta),0);
#endif
}
