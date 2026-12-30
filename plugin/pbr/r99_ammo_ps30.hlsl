sampler2D atlas : register(s0);
float4 ammo : register(c0); // clip, lights, tier, normalized emission

float4 main(float3 uvk : TEXCOORD0) : COLOR0
{
    float2 uv = uvk.xy;
    float2 aa = max(fwidth(uv), .0001);
    // Nearest of five rectangles, centers .265625 through .734375.
    float lamp = clamp(floor((uv.x-.5)/.1171875+.5), -2, 2);
    float2 dl = abs(uv-float2(.5+lamp*.1171875,.109375)) - float2(.040625,.04625);
    float2 cover = saturate(.5-dl/aa);
    float lights = cover.x*cover.y;

    float tens = floor(ammo.x*.1);
    float right = step(.5,uv.x);
    float digit = lerp(tens, ammo.x-10*tens, right);
    float row = floor(digit*.25);
    float2 cell = float2(digit-4*row,row);
    float2 pos = (uv-float2(.36+.28*right,.541))/float2(.296,.8266667)+.5;
    float2 local = clamp(pos,float2(.004,.002),float2(.996,.998));
    float2 glyph = tex2D(atlas,(cell+local)/float2(4,3)).rg;
    glyph *= saturate(16*(.5-max(abs(pos.x-.5),abs(pos.y-.5))));

    // Inset rails in the lower RUI side bands; fold inward at the lower bevel.
    float x = min(uv.x,1-uv.x);
    float rail = abs(x-.033);
    float bevel = abs(uv.y-.952+.52*(x-.033))*.43;
    float dist = min(rail, max(bevel,max(.033-x,x-.141)));
    float edge = saturate(.5+(.0045-dist)/max(aa.x,.43*aa.y));
    float trim = smoothstep(.04,.36,uv.y)*saturate((.962-uv.y)/aa.y);
    float halo = glyph.g*.34 + .23*exp2(-45*length(max(dl,0))) + trim*.12*exp2(-90*dist);

    // Linear FP16, before the 1.25 contrast/shoulder and sRGB resolve.
    float3 core = ammo.z < .5 ? float3(2.44,4.4,5.35) :
                  ammo.z < 1.5 ? float3(5.25,1.96,1.03) : float3(5.4,.84,.66);
    float3 tint = ammo.z < .5 ? float3(.074,.761,1) :
                  ammo.z < 1.5 ? float3(1,.136,.0103) : float3(.604,.00091,0);
    float ink = max(glyph.r,lights);
    float3 base = float3(.006,.012,.019) + tint*(halo+trim*edge*.46)*ammo.w;
    return float4(lerp(base,core*ammo.w,ink),lerp(.92,1,max(ink,trim*edge)));
}
