// History stores linear HDR plus signed clip W. Zero is not covered. Negative
// seeds a new history but does not replace this frame's original plate.
sampler2D plate:register(s0);
sampler2D prior:register(s1);
float4 size:register(c0); // reciprocal width/height, width/height
float4 gate:register(c1); // reuse, motion limit in plate pixels
float3 enc(float3 s) {
    float y=dot(s,float3(.25,.5,.25));
    return float3(y,s.g-y,(s.r-s.b)*.5)/(1+y);
}
float3 dec(float3 q) {
    return max(0,float3(q.x-q.y+q.z,q.x+q.y,q.x-q.y-q.z)/max(1-q.x,1./65504));
}
float3 tap(float2 uv,float2 delta) {
    return enc(tex2Dlod(plate,float4(uv+delta*size.xy,0,0)).rgb);
}
float4 main(float2 pixel:VPOS,float4 old:TEXCOORD0,float depth:TEXCOORD1):COLOR0 {
    float2 uv=(pixel+.5)*size.xy;
    float4 now=tex2Dlod(plate,float4(uv,0,0));
    float2 prev=(old.xy/max(old.w,.0001)*float2(.5,-.5)+.5)*size.zw;
    float2 shift=prev-pixel;
    float4 last=tex2Dlod(prior,float4((prev+.5)*size.xy,0,0));
    float dw=abs(ddx(old.w))+abs(ddy(old.w));
    // Allow half a pixel of slope and FP16 quantization, never a different face.
    float eps=min(.01*old.w,.5*dw+.001*old.w);
    if(now.a<.999 || depth<=0) return 0;
    if(gate.x==0 || old.w<=0 || last.a==0 || abs(abs(last.a)-old.w)>eps ||
       any(prev<0) || any(prev>size.zw-1) || dot(shift,shift)>gate.y*gate.y)
        return float4(now.rgb,-depth);
    float3 q=enc(now.rgb);
    float3 a=tap(uv,float2(1,0)),b=tap(uv,float2(-1,0));
    float3 c=tap(uv,float2(0,1)),d=tap(uv,float2(0,-1));
    float3 lo=min(q,min(min(a,b),min(c,d))),hi=max(q,max(max(a,b),max(c,d)));
    float3 h=enc(last.rgb);
    float3 crossBound=clamp(h,lo,hi);
    a=tap(uv,float2(1,1)); b=tap(uv,float2(-1,1));
    c=tap(uv,float2(1,-1)); d=tap(uv,float2(-1,-1));
    lo=min(lo,min(min(a,b),min(c,d))); hi=max(hi,max(max(a,b),max(c,d)));
    float3 boxBound=clamp(h,lo,hi);
    return float4(dec(q*.25+(crossBound+boxBound)*.375),depth);
}
