// Compact textures use luminance for R and alpha for G.
#ifdef PBR_A8L8
#define PBR_RG ra
#else
#define PBR_RG rg
#endif
// DIRECTIONAL is a build-time permutation, not a pixel branch.
#if DIRECTIONAL
sampler2D directionMap:register(s7); // cos, stretch, -sin
sampler2D iridescenceRamp:register(s11);
#endif
#ifdef R99_BODY
sampler2D r99WarpB:register(s7);
#endif
sampler2D albedo:register(s0);
sampler2D normalMap:register(s1);
sampler2D gac:register(s2);
sampler2D specular:register(s3);
sampler2D emissive:register(s4);
sampler2D multiplyMap:register(s5);
sampler2D distortion:register(s6);
samplerCUBE mapCube:register(s9);
samplerCUBE outdoorCube:register(s10);
float4 eye:register(c0);
float4 envTint:register(c1); // rgb, mapBlend
float4 cAppearance:register(c2); // environment, gloss, masked LOD cut, gold environment gain
float4 cLightCount:register(c28); // count, lightScale, indoor trim, shadow lift
#ifdef R99_BODY
float4 r99DlightPos:register(c29);
float4 r99DlightCol:register(c30);
#endif
float4 cNativeLights[6]:register(c32);
float4 tint:register(c3); // emission RGB, map mip scale
float4 motion:register(c4); // distortion.xy, time, primary flow flag (directional) or log exposure
float4 edge:register(c5);
float4 ambient[6]:register(c6);
float4 first:register(c12); // cos, sin, scale
float4 firstOrigin:register(c13); // pivot, speed
float4 second:register(c14);
float4 secondOrigin:register(c15);
float4 modulation:register(c16); // g_modelInst.diffuseModulation
float4 diffuseTint:register(c17);
float4 environment:register(c18); // light scale, mip bias, probe half-size, skin id
float4 axes[3]:register(c19);
float3 world(float3 a) {return float3(dot(axes[0].xyz,a),dot(axes[1].xyz,a),dot(axes[2].xyz,a));}
// Direct BRDF for one unshadowed light; the caller supplies radiance and attenuation.
// DXIL main %1551..1644 (also the coincident-directions case of %1999..2103).
float fifth(float x) { float q=x*x; return q*q*x; }
void directTerms(float3 n,float3 v,float3 l,float nv,float r,float3 f0,float3 base,
#if DIRECTIONAL
                 float3 axis,float wide,
#endif
                 out float3 diffuse,out float3 spec) {
    float nl=saturate(dot(n,l));
    float3 sum=l+v;
    float len2=dot(sum,sum);
    float3 h=len2>0 ? sum*rsqrt(max(len2,1e-30)) : n;
    float nh=saturate(dot(n,h)),lh=saturate(dot(l,h));
    float g=saturate(.5*(1+dot(l,v)));
    float a=r*r, a2=a*a;
    float remain=1-dot(f0,float3(.2126,.7152,.0722));
    float rough=(nh+.5)*g*(.93749994-.41666667*g)/max(.05,nh);
    float grazing=1-.5*fifth(1-nl);
    float primary=lerp(1.05*grazing*grazing,rough*remain,a);
    float secondary=a*.3792708*remain;
    diffuse=(primary+secondary*base)*base*nl;
    float3 F=f0+(1-f0)*fifth(1-lh);
#if DIRECTIONAL
    // Elliptical GGX: replace the wide-axis term in |H_t|^2.
    float ratio=a/(wide*wide);
    float along=dot(h,axis);
    float q=max(a2,1+(nh*a2-nh)*nh-(1-ratio*ratio)*along*along);
#else
    float ratio=1;
    float q=1+(nh*a2-nh)*nh;
#endif
    float visibility=max(.00125,lerp(2*nl*nv,nl+nv,a));
    spec=nl*F*a2*ratio/(2*visibility*q*q);
}
// Native level before camera bias. Outdoor probe has all nine levels.
float reflectionLevel(float r,float nv) {
    float a=r*r;
    float front=-.185+r*3.69+26.8*a-44.9*r*a+22.6*a*a;
    float edgeLevel=-.0882-11.4*a-11*a*a+(23.5*a+3.55)*r;
    return clamp(lerp(front,edgeLevel,(1-nv)*(1-nv)),0,8);
}
float3 reflectionWeight(float r,float nv,float3 f0) {
    float3 F=f0+(1-f0)*fifth(1-nv);
    float nv2=nv*nv;
    float visibility=max(.00125,2*lerp(nv2,nv,r*r));
    return F*(2*nv2/visibility)*(1-.5*saturate(2*r-1));
}
// Static flag bit 0 is set in both rt03 blocks. Screen-space factors are neutral.
float2 occlusionWeights(float aoValue,float cavityValue) {
    float2 bytes=floor(saturate(float2(aoValue,cavityValue))*255)/255;
    return float2(bytes.y,min(bytes.x,bytes.y));
}

float2 sampleUV(float2 uv,float4 basis,float4 origin) {
    float2 a=uv+motion.z*origin.zw-origin.xy;
    return origin.xy+basis.zw*float2(a.x*basis.x-a.y*basis.y,dot(a,basis.yx));
}
float4 main(float2 uv:TEXCOORD0,float3 p:TEXCOORD1,float3 N:TEXCOORD2,float4 T:TEXCOORD3,float2 flowUV:TEXCOORD4,float4 lightAtten:TEXCOORD5,float4 exactPoint:TEXCOORD6
#ifdef R99_BODY
    ,float3 B:TEXCOORD7
#endif
#ifdef FL_PLUME_DEPTH
    ,float linearW:TEXCOORD7, out float4 weaponDepth:COLOR1
#endif
):COLOR0 {
#ifdef FL_PLUME_DEPTH
    weaponDepth=float4(linearW,0,0,1);
#endif
    float3 n=normalize(N);
    float3 t=normalize(T.xyz-n*dot(n,T.xyz));
    // DXIL %768-790: signed slope, not a unit hemisphere reconstructed from RG.
    float3 geometric=n;
    float2 xy=tex2D(normalMap,uv).PBR_RG*2.8676605224609375-1.439453125;

    float3 v=normalize(eye.xyz-p);

    float3 base=tex2D(albedo,uv).rgb*diffuseTint.rgb;
    float3 f0=tex2D(specular,uv).rgb;
    float4 data=tex2D(gac,uv);
#if DIRECTIONAL
    // Select from the original spec/gloss inputs, before the red iridescence ramp.
    float silverProfile=saturate(1-abs(environment.w-3));
    float neutral=1-smoothstep(.035,.14,max(f0.r,f0.g)-min(f0.b,f0.g));
    float chrome=silverProfile*neutral*smoothstep(.42,.83,f0.g)*(1-data.a);
#endif
#ifdef R99_BODY
    // PS 487B80225ADADD6B: combine the three interpolants before normalization.
    n=normalize(N+B*xy.y+T.xyz*xy.x);
#else
    n=normalize(n+t*xy.x+cross(n,t)*T.w*xy.y);
#endif
    float nv=max(1.192093e-7,saturate(dot(n,v)));
#if DIRECTIONAL
    // DXIL t7 is the specular ramp weight, NOT a coverage test.
    f0=lerp(f0,tex2D(iridescenceRamp,float2(nv,0)).rgb,data.a);
    float3 orient=tex2D(directionMap,uv).rgb;
    float2 cs=orient.rb*2-1;
    float3 tangent=normalize(t-n*dot(t,n));
    float3 axis=normalize(tangent*cs.x+cross(n,tangent)*T.w*cs.y);
#endif
    float gloss=data.r*cAppearance.y;
    float r=max(.04,1-gloss);
#if DIRECTIONAL
    float wide=max(r,1-gloss+orient.g*gloss);
#endif
    float2 weights=occlusionWeights(data.g,data.b);
    float3 direct=0;
    [unroll] for(int k=0;k<4;k++) {
        float3 power=float3(cNativeLights[0].w,cNativeLights[1].w,cNativeLights[2].w);
        float3 lamp=float3(cNativeLights[3].w,cNativeLights[4].w,cNativeLights[5].w);
        if(k<3) {power=cNativeLights[2*min(k,2)].xyz;lamp=cNativeLights[2*min(k,2)+1].xyz;}
        float3 d=lamp-p;
        float3 l=d*rsqrt(max(dot(d,d),1e-20));
        float3 diffuse,spec;
        directTerms(n,v,l,nv,r,f0,base,
#if DIRECTIONAL
                    axis,wide,
#endif
                    diffuse,spec);
        if(exactPoint[k]>.5) lightAtten[k]=rcp(1+dot(d,d));
        direct+=(diffuse+spec)*weights.x*power*lightAtten[k]*cLightCount.y*(k<cLightCount.x?1:0);
    }
#ifdef R99_BODY
    if(r99DlightCol.w>.5) {
        float3 dd=r99DlightPos.xyz-p;
        float d2=dot(dd,dd);
        float atten=saturate(1-d2*r99DlightPos.w);
        atten*=atten*rcp(1+d2*.02);
        float3 dl_diff,dl_spec;
        directTerms(n,v,dd*rsqrt(max(d2,1e-20)),nv,r,f0,base,dl_diff,dl_spec);
        direct+=(dl_diff+dl_spec)*weights.x*r99DlightCol.rgb*atten;
    }
#endif
    float3 reflectedDir=2*nv*n-v;
#if DIRECTIONAL
    float stretch=min(.99999,1-fifth(1-orient.g));
    float3 ray=world(normalize(reflectedDir-axis*(dot(reflectedDir,axis)*stretch)));
#else
    float3 ray=world(reflectedDir);
#endif
    n=world(n);
    float3 w=n*n;
    float3 irradiance=w.x*(n.x>0?ambient[0].rgb:ambient[1].rgb)
                     +w.y*(n.y>0?ambient[2].rgb:ambient[3].rgb)
                     +w.z*(n.z>0?ambient[4].rgb:ambient[5].rgb);
    float level=reflectionLevel(r,nv)-environment.y;
#if DIRECTIONAL
    float reflectionMask=chrome;
#else
    // Gold uses original specular RGB, not painted albedo. Optic cut is zero.
    float reflectionMask=smoothstep(.12,.36,f0.r-f0.b)*smoothstep(.10,.25,f0.g);
#endif
    level*=1-cAppearance.z*reflectionMask;
    // Suppress subpixel highlights only when a pixel spans multiple probe texels.
    float3 dx=ddx(ray),dy=ddy(ray);
    float footprint=max(dot(dx,dx),dot(dy,dy))*environment.z*environment.z;
    level=max(level,min(4.5,.5*log2(max(1e-8,footprint))));
    float3 env=texCUBElod(outdoorCube,float4(ray,level)).rgb*envTint.rgb*environment.x;
    if(envTint.w>0) env=lerp(env,texCUBElod(mapCube,float4(ray,min(level * tint.w, 5.0))).rgb * cLightCount.y,saturate(envTint.w));
    float3 reflected=env*cAppearance.x*reflectionWeight(r,nv,f0);
#if !DIRECTIONAL
    reflected*=1+cAppearance.w*reflectionMask;
#endif
    float3 indirect=(base*irradiance+reflected)*weights.y;
#ifdef R99_BODY
    // cb0 byte offsets 16,40,48,64,120,128. motion.w selects the HCOG.
    float2 warpA=tex2D(distortion,flowUV+motion.z*.05).PBR_RG*2-1;
    float2 warpB=tex2D(r99WarpB,(flowUV-motion.z*.05)*.5).rg*2-1;
    float2 flow=flowUV+motion.z*float2(.05,-.05)+warpA+warpB*.5;
    float3 layer=tex2D(multiplyMap,flow).rgb;
    float3 glow=tex2D(emissive,uv).rgb*tint.rgb*lerp(layer,1,motion.w);
#else
    float2 warpUV=flowUV;
#if DIRECTIONAL
    // Piston: main UV0/UV0; rt01 UV1/UV0; rt02 UV1/UV1 (flow/warp).
    warpUV=edge.w>.5?flowUV:uv;
    flowUV=motion.w>.5?uv:flowUV;
#endif
    float2 warp=tex2D(distortion,sampleUV(warpUV,second,secondOrigin)).PBR_RG*2-1;
    float2 flow=sampleUV(flowUV,first,firstOrigin)+warp*motion.xy*first.x*first.zw;
    float3 factor=modulation.rgb;
    if(edge.w>0.5) {
        float grazing=saturate(1-abs(dot(geometric,v)));
        factor=max(0,lerp(edge.y,edge.z,pow(grazing,edge.x)));
    }
    float3 glow=tex2D(emissive,uv).rgb*tex2D(multiplyMap,flow).rgb*tint.rgb*factor;
#if !DIRECTIONAL
    glow*=exp(-motion.w);
#endif
#endif
    // Lift the non-emissive response only. Fade to unity before bright metal
    // and keep a single RGB multiplier to preserve saturated paint hues.
    float3 surface=direct+indirect;
    float peak=max(surface.r,max(surface.g,surface.b));
    float shadow=saturate(1-peak*1.6);
    surface*=(1+cLightCount.w*shadow*shadow)*(1-cLightCount.z);
    float3 radiance=max(0,surface+glow);
#ifdef WORLD_PASS
    // Same film response as resolve, without allocating a supersampled plate per world gun.
    float3 x=max(0,lerp(dot(radiance,float3(.2126,.7152,.0722)),radiance,1.07));
    float3 film=pow(min(x,100)*1.25,1.25);
    return float4(film/(1+film),1);
#else
    return float4(min(radiance,65504),1);
#endif
}
