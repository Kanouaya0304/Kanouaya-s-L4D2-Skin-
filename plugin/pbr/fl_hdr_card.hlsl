#ifdef PLUME_LINEAR
sampler2D secondFrame:register(s1);
sampler2D plumeMeter:register(s4);
// B20 display calibration only. Four bilinear taps average all 16 meter cells.
float plumeDisplay(float along) {
    float L=.25*(tex2D(plumeMeter,float2(.25,.25)).r+
                 tex2D(plumeMeter,float2(.75,.25)).r+
                 tex2D(plumeMeter,float2(.25,.75)).r+
                 tex2D(plumeMeter,float2(.75,.75)).r);
    float day=smoothstep(.025,.5,L);
    float tail=smoothstep(.15,.62,along);
    return (1-.12*day*smoothstep(.04,.25,along))*(1-lerp(.92,.985,day)*tail);
}
#endif
sampler2D image:register(s0);
sampler2D depthTex:register(s2);
sampler2D exposure:register(s3);
float4 depthViewport:register(c4);
float4 globals:register(c0);
#if CARD == 0
float4 ventControl:register(c3);
#endif
float4 params:register(c5); // OB, K, depth available, brightness
struct Input { float4 uv:TEXCOORD0; float4 parm:TEXCOORD1; float4 color:TEXCOORD2; float4 clip:TEXCOORD3; };
float4 main(Input p,float2 screen:VPOS):COLOR0 {
    float2 uv=p.uv.xy;
#if CARD == 2
    float2 grid=float2(2,1);
#elif CARD == 3
    float2 grid=2;
#endif
#ifdef PLUME_LINEAR
    // Reverse the existing SDR atlas encoding at the vertices' exact endpoints.
    float layer=step(.5,uv.x);
    float2 localUV=float2((uv.x-layer*.5-.001)/.498,uv.y);
    // Array slice is discrete. Derive the footprint from the continuous
    // intra-slice coordinates, never from a helper lane's layer selection.
    float2 dx=ddx(uv)*float2(1./.498,1);
    float2 dy=ddy(uv)*float2(1./.498,1);
    float4 sampleColor=lerp(tex2Dgrad(image,localUV,dx,dy),tex2Dgrad(secondFrame,localUV,dx,dy),layer);
#elif CARD >= 2
    float2 tile=min(grid-1,floor(max(0,uv*grid)));
    float2 dx=ddx(uv),dy=ddy(uv);
    float2 pad=min(.24/grid,max(1./512.,max(abs(dx),abs(dy))));
    uv=clamp(uv,tile/grid+pad,(tile+1)/grid-pad);
    float4 sampleColor=tex2Dgrad(image,uv,dx,dy);
#else
    float4 sampleColor=tex2D(image,uv);
#endif
#if CARD == 1 || CARD == 3
    // Recover local luminance detail without moving the coverage threshold.
#if CARD == 3
    float3 fine=tex2Dgrad(image,uv,dx*.66,dy*.66).rgb;
#else
    float3 fine=tex2Dbias(image,float4(uv,0,-.60)).rgb;
#endif
    float3 detail=clamp(.62*(fine-sampleColor.rgb),-.10*sampleColor.rgb,.24*sampleColor.rgb);
    sampleColor.rgb=saturate(sampleColor.rgb+globals.y*detail);
#endif
#if CARD == 0
    // 5E67F933C051EC9A is RGBA8 sRGB. Only the RGB is encoded.
    float3 encoded=sampleColor.rgb;
    sampleColor.rgb=lerp(encoded/12.92,pow(abs((encoded+.055)/1.055),2.4),step(.04045,encoded));
#endif
    float fade=1;
    if(params.z>0){
        float scene=tex2D(depthTex,(screen-depthViewport.xy+.5)*depthViewport.zw).r;
#if CARD == 0
        // Keep the original feather on visible pixels. The private weapon
        // plate is not guaranteed to be in the host Z buffer after resolve.
        if(scene>0)fade=saturate((scene-p.clip.w)*.2);
#elif CARD == 2
        if(scene>0)fade=saturate(abs(scene-p.clip.w)*.2);
#else
        if(scene>0)fade=saturate(1+(scene-p.clip.w)*10);
#endif
    }
    float gain=params.x*exp(-params.y*tex2D(exposure,.5).g);
    float a=saturate(p.color.a*sampleColor.a)*fade;
#if CARD == 1
    // OP140: the first lifetime track erodes the sampled mask.
    // The second track fades the surviving texels independently.
    float edge=saturate(((1-saturate(p.color.a*globals.w))-sampleColor.a+1e-5)/2e-5);
    float coverage=(1-edge*edge*(3-2*edge))*saturate(10*sampleColor.a)*p.parm.y;
    clip(coverage-.001);
    a=coverage*fade;
#endif
#ifdef PLUME_LINEAR
    clip(a-.001);
#endif
    float3 c=sampleColor.rgb*p.color.rgb*gain*params.w;
#if CARD == 0
    float dark=saturate(tex2D(exposure,.5).g / 1.09861229);
    float2 radial=2*p.uv.xy-1;
    float rim=1-smoothstep(.50,1,dot(radial,radial));
    float3 tint=lerp(1,p.color.rgb,.84*(.60+.40*dark));
    c*=lerp(1,tint*lerp(1,.72,dark)*rim,globals.y);
    c*=1+ventControl.w;
#endif
#if CARD == 3
    c*=3;
#endif
#ifdef PLUME_LINEAR
    c*=plumeDisplay(p.uv.y);
#endif
#if CARD == 1 || CARD == 3 || defined(PLUME_LINEAR)
    // Expand chroma relative to the original tint's strongest channel.
    // Preserve that channel even for the non-unit yellow arc (252/255).
    float3 tint=max(p.color.rgb,.001);
    float peak=max(tint.r,max(tint.g,tint.b));
    float signal=tint.b==peak ? c.b : (tint.g==peak ? c.g : c.r);
    float boost=globals.y*.16*(1-smoothstep(.55,2.5,signal*a));
    c*=max(0,1-boost*(peak-tint)/tint);
#endif
    return float4(c*a,a);
}
