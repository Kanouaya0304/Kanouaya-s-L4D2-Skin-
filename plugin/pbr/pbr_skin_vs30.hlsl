column_major float4x4 cViewProj : register(c8);
#ifdef R99_BODY
float4 r99Displacement : register(c12);
float4 cBones[84] : register(c16);
#else
float4 cBones[72] : register(c16);
#endif
float3 skin(float4 p,int i,int j,float2 w) {
    float4 a=cBones[i]*w.x+cBones[j]*w.y;
    float4 b=cBones[i+1]*w.x+cBones[j+1]*w.y;
    float4 d=cBones[i+2]*w.x+cBones[j+2]*w.y;
    return float3(dot(a,p),dot(b,p),dot(d,p));
}
struct LightInfo {
    float4 color;      // .w = directional
    float4 dir;        // .xyz = direction, .w = spot
    float4 pos;        // .xyz = world position
    float4 spotParams; // .x = exponent, .z = outerCos, .w = 1/(inner - outer)
    float4 atten;      // .xyz = constant, linear, quadratic
};
#ifdef R99_BODY
LightInfo cLightInfo[4] : register(c100);
float4 cLightEnabled : register(c120);
#else
LightInfo cLightInfo[4] : register(c96);
float4 cLightEnabled : register(c116);
#endif
float calcLightAtten(LightInfo light, float3 world)
{
    float3 delta = light.pos.xyz - world;
    float d2 = dot(delta, delta);
    float invD = rsqrt(max(d2, 1e-12));
    float3 L = delta * invD;
    float distAtten = rcp(max(dot(light.atten.xyz, float3(1.0, d2 * invD, d2)), 1e-6));
    float spotDot = dot(light.dir.xyz, -L);
    float spotCone = saturate((spotDot - light.spotParams.z) * light.spotParams.w);
    float spotFactor = min(pow(max(spotCone, 1e-4), light.spotParams.x), 1.0);
    float pointOrSpot = lerp(distAtten, distAtten * spotFactor, light.dir.w);
    return lerp(pointOrSpot, 1.0, light.color.w);
}

struct Output {
    float4 clip:POSITION0;
    float2 uv:TEXCOORD0;
    float3 p:TEXCOORD1;
    float3 n:TEXCOORD2;
    float4 t:TEXCOORD3;
    float2 flowUV:TEXCOORD4;
    float4 lightAtten:TEXCOORD5;
    float4 exactPoint:TEXCOORD6;
#ifdef FL_PLUME_DEPTH
    float linearW:TEXCOORD7;
#endif
#ifdef R99_BODY
    float3 bitangent:TEXCOORD7;
#endif
};
Output main(float3 p:POSITION0,float4 ids:BLENDINDICES0,float2 w:BLENDWEIGHT0,float3 n:NORMAL0,float4 t:TANGENT0,float2 uv:TEXCOORD0,float2 flowUV:TEXCOORD1) {
    int i=(int)ids.x*3,j=(int)ids.y*3;
    float3 worldPos=skin(float4(p,1),i,j,w);
#ifdef R99_BODY
    // cutout_vs %94..115: normalize after model scale, then add signed VXD * cb17.y.
    if(r99Displacement.x!=0)
        worldPos+=normalize(skin(float4(n,0),i,j,w))*flowUV.x*r99Displacement.x;
#endif
    float4 clip=mul(float4(worldPos,1),cViewProj);
    Output o;
    o.clip=clip; o.p=worldPos;
#ifdef FL_PLUME_DEPTH
    o.linearW=clip.w;
#endif
    o.n=skin(float4(n,0),i,j,w);
    o.t=float4(skin(float4(t.xyz,0),i,j,w),t.w);
#ifdef R99_BODY
    o.bitangent=cross(o.n,o.t.xyz)*o.t.w;
#endif
    o.uv=uv; o.flowUV=flowUV;
    [unroll] for(int k=0;k<4;k++) {
        LightInfo light=cLightInfo[k];
        o.lightAtten[k]=calcLightAtten(light,worldPos)*cLightEnabled[k];
        // A reciprocal of squared distance does not interpolate linearly.
        o.exactPoint[k]=(light.color.w==0 && light.dir.w==0 && all(light.atten.xyz==float3(1,0,1))) ? cLightEnabled[k] : 0;
    }
    return o;
}
