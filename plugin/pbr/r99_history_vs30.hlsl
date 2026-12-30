// R99 VM: part 9 in weapon-local space. Rasterize using the current pose,
// project the very same point with the previous view and weapon transforms.
column_major float4x4 vp:register(c8);
float4 bone[3]:register(c16);
float4 previous[4]:register(c0);
struct Output { float4 clip:POSITION0; float4 old:TEXCOORD0; float depth:TEXCOORD1; };
Output main(float3 p:POSITION0) {
    float4 v=float4(p,1);
    float4 world=float4(dot(v,bone[0]),dot(v,bone[1]),dot(v,bone[2]),1);
    Output o;
    o.clip=mul(world,vp);
    o.depth=o.clip.w;
    o.old=float4(dot(v,previous[0]),dot(v,previous[1]),dot(v,previous[2]),dot(v,previous[3]));
    return o;
}
