column_major float4x4 cViewProj : register(c8);
#ifdef R99_BODY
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
float4 main(float3 p:POSITION0,float4 ids:BLENDINDICES0,float2 w:BLENDWEIGHT0):POSITION0 {
    int i=(int)ids.x*3,j=(int)ids.y*3;
    float3 worldPos=skin(float4(p,1),i,j,w);
    float4 clip=mul(float4(worldPos,1),cViewProj);
    return clip;
}
