// 1x Digital Threat (cro_threat_optic) lens glass: tactical tint, holographic reticle,
// and strictly depth-tested, lens-masked red thermal enemy highlight.
sampler2D threatTex : register(s0);
float4 vpBounds : register(c0); // vp.X, vp.Y, 1/vp.W, 1/vp.H
float4 params   : register(c1); // ads_eased, threat_active, brightness_norm, time_sec

float sample_threat(float2 suv)
{
    // threat_rt is cleared to neon magenta (1, 0, 1); any visible infected pixel
    // drawn by its own shader overwrites this sentinel with natural RGB (dist >> 0.06).
    float3 c = tex2D(threatTex, saturate(suv)).rgb;
    float dist = abs(c.r - 1.0) + c.g + abs(c.b - 1.0);
    return saturate((dist - 0.06) * 8.0);
}

float4 main(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0
{
    float2 aa = max(fwidth(uv), 0.002);
    float aar = max(aa.x, aa.y);
    float r = length(uv);
    float ads = smoothstep(0.15, 0.65, params.x);
    float bright = clamp(params.z, 0.5, 1.5);

    // 1. Subtle cool tactical glass tint + gentle edge vignette (linear RGB for sRGB RT).
    float vig = smoothstep(0.52, 1.08, length(uv * float2(0.95, 1.28)));
    float3 glassCol = lerp(float3(0.008, 0.022, 0.032), float3(0.020, 0.045, 0.060), vig);
    float glassAlpha = lerp(0.08, 0.24, vig);

    // Subtle ADS corner HUD ticks near the octagonal glass corners.
    float2 auv = abs(uv);
    float cornerBox = smoothstep(0.66 - aar, 0.66 + aar, auv.x) * smoothstep(0.46 - aar, 0.46 + aar, auv.y);
    float cornerLine = saturate(1.0 - min(abs(auv.x - 0.78), abs(auv.y - 0.56)) / (0.010 + aar));
    float cornerHud = cornerBox * cornerLine * ads * 0.28;

    // 2. Thermal red enemy highlight strictly inside the 3D lens glass.
    float2 suv = (vpos + 0.5 - vpBounds.xy) * vpBounds.zw;
    float2 px = vpBounds.zw * 1.8;
    float m0 = sample_threat(suv);
    float mL = sample_threat(suv + float2(-px.x, 0));
    float mR = sample_threat(suv + float2( px.x, 0));
    float mU = sample_threat(suv + float2(0, -px.y));
    float mD = sample_threat(suv + float2(0,  px.y));
    float mMin = min(min(mL, mR), min(mU, mD));
    float mMax = max(max(mL, mR), max(mU, mD));
    float edge = saturate((m0 - mMin) * 1.45 + (mMax - m0) * 0.95);
    float scan = 0.90 + 0.10 * sin(vpos.y * 2.094 + params.w * 4.0);
    float thMask = params.y * ads;
    float thFill = m0 * thMask;
    float thEdge = edge * thMask;
    float3 thCol = float3(1.15, 0.015, 0.008) * scan * bright * thFill
                 + float3(2.20, 0.070, 0.020) * bright * thEdge;
    float thAlpha = saturate(thFill * 0.52 + thEdge * 0.92);

    // 3. Authentic Apex 1x Digital Threat holographic reticle centered at uv=(0,0).
    float dotCore = 1.0 - smoothstep(0.018 - aar, 0.025 + aar, r);
    float dotHalo = exp2(-r * 28.0) * 0.45;

    // Segmented outer ring (r = 0.235) with clean gaps at the 4 cardinal axes.
    float ringBand = 1.0 - smoothstep(0.009 - aar, 0.014 + aar, abs(r - 0.235));
    float ringGap = smoothstep(0.052 - aar, 0.062 + aar, min(auv.x, auv.y));
    float ring = ringBand * ringGap;

    // Cardinal ticks: left/right + bottom + short top.
    float hLine = (1.0 - smoothstep(0.006 - aa.y, 0.011 + aa.y, auv.y))
                * smoothstep(0.105 - aa.x, 0.115 + aa.x, auv.x)
                * (1.0 - smoothstep(0.325 - aa.x, 0.340 + aa.x, auv.x));
    float bLine = (1.0 - smoothstep(0.006 - aa.x, 0.011 + aa.x, auv.x))
                * smoothstep(0.105 - aa.y, 0.115 + aa.y, -uv.y)
                * (1.0 - smoothstep(0.325 - aa.y, 0.340 + aa.y, -uv.y));
    float tLine = (1.0 - smoothstep(0.006 - aa.x, 0.011 + aa.x, auv.x))
                * smoothstep(0.145 - aa.y, 0.155 + aa.y, uv.y)
                * (1.0 - smoothstep(0.265 - aa.y, 0.280 + aa.y, uv.y));
    float retCore = saturate(max(dotCore, max(ring * 0.72, max(hLine, max(bLine, tLine)) * 0.82)));
    float retGlow = saturate(dotHalo + ring * 0.22 + (hLine + bLine + tLine) * 0.18);
    float3 retCol = lerp(float3(1.45, 0.055, 0.020), float3(2.35, 0.48, 0.32), dotCore) * bright;

    // Composite glass -> thermal -> reticle.
    float3 col = glassCol + float3(0.25, 0.55, 0.65) * cornerHud;
    float alpha = saturate(glassAlpha + cornerHud);

    col = lerp(col, thCol / max(thAlpha, 0.001), thAlpha);
    alpha = saturate(alpha + thAlpha * (1.0 - alpha));

    float retAlpha = saturate(retCore * 0.96 + retGlow * 0.45);
    col = lerp(col, retCol, retCore) + float3(1.20, 0.04, 0.015) * bright * retGlow * (1.0 - retCore);
    alpha = saturate(alpha + retAlpha * (1.0 - alpha));

    return float4(col, alpha);
}
