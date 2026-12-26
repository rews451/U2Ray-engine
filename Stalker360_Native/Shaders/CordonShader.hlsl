// Stalker360_Native — X-Ray style Xbox 360 Xenos HLSL Shaders (vs_3_0 / ps_3_0)
// Features:
// - Tiled mipmapped albedo textures + anisotropic filtering + world-space macro variation
// - Cool overcast Chornobyl morning directional + hemisphere ambient lighting
// - Two warm branchless point lights (Bunker lamp + flickering ATP campfire)
// - Dynamic camera-mounted flashlight spotlight cone (LB toggle)
// - Gloomy gray-green exponential Zone fog (exp2) whose colour/density follow the weather,
//   plus a light SoC-style colour grade (desaturation, soft contrast, split-tone)
// - Procedural two-layer stratiform cloud Skybox (day sun / dusk afterglow / night moon halo)
//   whose horizon always matches the Zone fog
// - Batched billboard & bullet tracer shader
// - Minimal 2D screen-space HUD shader

float4x4 g_World         : register(c0);
float4x4 g_WorldViewProj : register(c4);
float4x4 g_LightViewProj : register(c8);
float4   g_UvScale       : register(c12); // xy = UV tiling multiplier

sampler2D g_AlbedoSampler : register(s0);
sampler2D g_ShadowSampler : register(s1);

// Pixel shader constants
float4 g_MatColor       : register(c0); // rgb = albedo tint, a = surface grain strength
float4 g_CamPos         : register(c1); // xyz = camera world pos, w = flashlight on (0/1)
float4 g_CamFwd         : register(c2); // xyz = camera forward dir, w = time
float4 g_SunDir         : register(c3); // xyz = normalized dir toward sun
float4 g_SunColor       : register(c4); // rgb = overcast morning directional light
float4 g_AmbientColor   : register(c5); // rgb = cold sky/ground ambient
float4 g_FogColor       : register(c6); // rgb = fog color, w = fog density
float4 g_PointLight0Pos : register(c7); // xyz = bunker lamp pos, w = invRange
float4 g_PointLight0Col : register(c8); // rgb = warm amber color, w = intensity
float4 g_PointLight1Pos : register(c9); // xyz = campfire pos, w = invRange
float4 g_PointLight1Col : register(c10);// rgb = fiery orange color, w = intensity
float4 g_FlashLightCol  : register(c11);// rgb = muzzle flash boost, w = unlit flag (1 = emissive)
float4 g_ShadowParams   : register(c12);// x = 1/1024, y = depthBias, z = strength, w = enable (0/1)
float4 g_FlashParams    : register(c13);// x = invRange (1/42), y = intensity (2.8)

struct VS_WORLD_IN
{
    float3 Pos    : POSITION;
    float3 Normal : NORMAL;
    float2 UV     : TEXCOORD0;
};

struct VS_WORLD_OUT
{
    float4 HPos      : POSITION;
    float2 UV        : TEXCOORD0;
    float3 WorldPos  : TEXCOORD1;
    float3 Normal    : TEXCOORD2;
    float4 ShadowPos : TEXCOORD3;
};

VS_WORLD_OUT VS_World(VS_WORLD_IN input)
{
    VS_WORLD_OUT output;
    float4 wp = mul(float4(input.Pos, 1.0f), g_World);
    output.HPos = mul(float4(input.Pos, 1.0f), g_WorldViewProj);
    output.UV = input.UV * g_UvScale.xy;
    output.WorldPos = wp.xyz;
    output.Normal = normalize(mul(input.Normal, (float3x3)g_World));
    output.ShadowPos = mul(wp, g_LightViewProj);
    return output;
}

float EvalSunShadow(float4 shadowPos, float ndl)
{
    if (g_ShadowParams.w < 0.5f)
        return 1.0f;

    float3 sp = shadowPos.xyz / max(shadowPos.w, 1e-6f);
    float inDepth = step(0.0f, sp.z) * step(sp.z, 1.0f);
    float edgeFade = 1.0f - smoothstep(0.84f, 0.99f, max(abs(sp.x), abs(sp.y)));
    float weight = edgeFade * inDepth;
    if (weight <= 0.001f)
        return 1.0f;

    float2 suv = float2(sp.x * 0.5f + 0.5f, -sp.y * 0.5f + 0.5f);
    float texel = g_ShadowParams.x;
    float bias = g_ShadowParams.y + (1.0f - ndl) * 0.0028f;
    float zTest = sp.z - bias;
    float off = texel * 0.75f;

    // 4-tap PCF filter on 1024x1024 R32F shadow map
    float lit = 0.0f;
    lit += (zTest <= tex2D(g_ShadowSampler, suv + float2(-off, -off)).r) ? 1.0f : 0.0f;
    lit += (zTest <= tex2D(g_ShadowSampler, suv + float2( off, -off)).r) ? 1.0f : 0.0f;
    lit += (zTest <= tex2D(g_ShadowSampler, suv + float2(-off,  off)).r) ? 1.0f : 0.0f;
    lit += (zTest <= tex2D(g_ShadowSampler, suv + float2( off,  off)).r) ? 1.0f : 0.0f;
    float pcf = lit * 0.25f;

    return lerp(1.0f, lerp(1.0f - g_ShadowParams.z, 1.0f, pcf), weight);
}

float3 EvalPointLight(float3 worldPos, float3 N, float4 lightPosInvR, float4 lightColInt)
{
    float3 toL = lightPosInvR.xyz - worldPos;
    float distSq = dot(toL, toL);
    float dist = sqrt(max(distSq, 1e-6f));
    float atten = saturate(1.0f - dist * lightPosInvR.w);
    atten = atten * atten;
    float ndl = saturate(dot(N, toL / dist));
    return lightColInt.rgb * (lightColInt.w * atten * (0.30f + 0.70f * ndl));
}

float3 ApplyStalkerTonemap(float3 c)
{
    // Subtle exposure lift + ACES-like filmic curve
    c = max(c * 1.12f, 0.0f);
    c = saturate((c * (2.51f * c + 0.03f)) / (c * (2.43f * c + 0.59f) + 0.14f));

    // Clean high-contrast S-curve tonemap (no muddy desaturation or warm tint)
    float3 sCurve = c * c * (3.0f - 2.0f * c);
    c = lerp(c, sCurve, 0.12f);
    return saturate(c);
}

float EvalZoneFog(float dist)
{
    // Stalker exponential fog; density is set per weather mode (g_FogColor.w)
    return saturate(exp2(-dist * g_FogColor.w));
}

float3 ApplyStalkerGrade(float3 c)
{
    // Light SoC colour grade: 15% desaturation so photo albedo reads grim, soft contrast
    // around mid grey, and a subtle cool-shadow / warm-highlight split-tone
    float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    c = lerp((float3)lum, c, 0.85f);
    c = saturate((c - 0.5f) * 1.07f + 0.5f);
    float3 splitTint = lerp(float3(0.965f, 1.000f, 1.045f), float3(1.035f, 1.000f, 0.955f), smoothstep(0.12f, 0.72f, lum));
    return saturate(c * splitTint);
}

float4 PS_World(VS_WORLD_OUT input) : COLOR0
{
    // Unlit/emissive shortcut (muzzle flash, campfire embers, artifacts, floating HP) with height fog
    if (g_FlashLightCol.w > 0.5f)
    {
        float fogFactorE = EvalZoneFog(length(input.WorldPos - g_CamPos.xyz));
        return float4(ApplyStalkerGrade(ApplyStalkerTonemap(lerp(g_FogColor.rgb, g_MatColor.rgb, fogFactorE))), 1.0f);
    }

    float3 N = normalize(input.Normal);
    float3 wp = input.WorldPos;
    float3 V = normalize(g_CamPos.xyz - wp);
    float3 Lsun = normalize(g_SunDir.xyz);

    // Sample mipmapped tiled surface texture + subtle macro variation
    float3 texCol = tex2D(g_AlbedoSampler, input.UV).rgb;
    float grainA = sin(wp.x * 5.7f + wp.z * 4.3f) * cos(wp.y * 6.1f - wp.z * 5.1f);
    float grain = 1.0f + (grainA * 0.035f) * g_MatColor.a;

    // World-space macro colour variation for horizontal surfaces (N.y > 0.65): a
    // low-frequency sum of sin/cos over (wp.x, wp.z) hides the repeating texture
    // "tile" on ground and asphalt. Range is clamped to 0.85..1.12 with a slight
    // green/brown tint drift. The camera-local viewmodel stays within ~0.3 m of eye
    // height, so it is excluded and the weapon does not pulse while walking.
    float macroMask = smoothstep(0.65f, 0.85f, N.y) * saturate((abs(wp.y - g_CamPos.y) - 0.35f) * 4.0f);
    float2 macroS0, macroC0, macroS1, macroC1;
    sincos(float2(wp.x * 0.043f + wp.z * 0.031f, wp.x * 0.117f - wp.z * 0.093f + 1.7f), macroS0, macroC0);
    sincos(float2((wp.x + wp.z) * 0.420f + 0.6f, (wp.x - wp.z) * 0.071f - 2.4f), macroS1, macroC1);
    float macroSum  = macroS0.x * 0.32f + macroC0.y * 0.28f + macroS1.x * 0.24f + macroC1.y * 0.16f; // [-1..1]
    float macroTint = macroC0.x - macroS1.y;                                                         // [-2..2]
    float3 macroMul = (0.985f + macroSum * 0.135f) * float3(1.0f + macroTint * 0.022f, 1.0f + macroTint * 0.038f, 1.0f - macroTint * 0.027f);
    macroMul = clamp(macroMul, 0.85f, 1.12f);
    float3 albedo = texCol * g_MatColor.rgb * grain * lerp(float3(1.0f, 1.0f, 1.0f), macroMul, macroMask);

    // 1. Hemisphere ambient (cool sky above / darker warm earth bounce below) + directional light
    float upFactor   = saturate(N.y * 0.5f + 0.5f);
    float3 skyAmb    = g_AmbientColor.rgb * float3(1.06f, 1.10f, 1.18f);
    float3 groundAmb = g_AmbientColor.rgb * float3(0.58f, 0.50f, 0.42f);
    float contactAO  = lerp(0.84f, 1.00f, saturate(wp.y * 0.55f));
    float underShade = 0.84f + 0.16f * upFactor;

    float ndl = saturate(dot(N, Lsun));
    float shadowFac = EvalSunShadow(input.ShadowPos, ndl);
    float3 lit = lerp(groundAmb, skyAmb, upFactor) * (contactAO * underShade) + g_SunColor.rgb * (ndl * shadowFac);

    // Subtle Blinn-Phong sun/moon specular highlight (shadowed)
    float specMask = saturate(1.05f - g_MatColor.a * 0.95f);
    float3 Hsun = normalize(Lsun + V);
    float sunSpec = pow(saturate(dot(N, Hsun)), 28.0f) * ndl * (0.22f * specMask) * shadowFac;
    float3 specLit = g_SunColor.rgb * sunSpec;

    // 2. Branchless warm local point lights (Bunker lamp + Campfire flicker)
    lit += EvalPointLight(wp, N, g_PointLight0Pos, g_PointLight0Col);
    lit += EvalPointLight(wp, N, g_PointLight1Pos, g_PointLight1Col);

    // 3. Player Flashlight Spot Cone (LB toggle) + Blinn-Phong specular glint.
    //    Kept apart from `lit`: this term is faded by the fog far slower (see step 4).
    float3 litFlash  = float3(0.0f, 0.0f, 0.0f);
    float3 specFlash = float3(0.0f, 0.0f, 0.0f);
    if (g_CamPos.w > 0.5f)
    {
        float3 toFrag = wp - g_CamPos.xyz;
        float fDist = length(toFrag);
        float3 fDir = toFrag / max(fDist, 0.001f);
        float spotCos = dot(fDir, normalize(g_CamFwd.xyz));
        float outerCone = saturate((spotCos - 0.83f) / 0.15f);
        float innerCore = saturate((spotCos - 0.94f) / 0.05f);
        float cone = outerCone * 0.70f + innerCore * 0.55f;
        float fAtten = saturate(1.0f - fDist * g_FlashParams.x);
        fAtten = fAtten * fAtten;
        float fNdl = saturate(dot(N, -fDir));
        litFlash += float3(1.08f, 1.00f, 0.86f) * (cone * fAtten * (0.35f + 0.65f * fNdl) * g_FlashParams.y);

        float3 Hflash = normalize(-fDir + V);
        float flashSpec = pow(saturate(dot(N, Hflash)), 24.0f) * fNdl * cone * fAtten * (0.28f * specMask) * g_FlashParams.y;
        specFlash += float3(1.05f, 0.98f, 0.88f) * flashSpec;
    }

    // Subtle Rim-light to separate buildings, trees, and NPCs against overcast mist
    float fresnel = pow(1.0f - saturate(dot(N, V)), 3.2f);
    float backMask = saturate(dot(-V, Lsun) * 0.5f + 0.5f);
    float3 rimCol = (g_SunColor.rgb * 0.55f + g_AmbientColor.rgb * 0.45f) * (fresnel * (0.14f + 0.16f * backMask) * upFactor);

    // Brief muzzle flash illumination near player
    if (g_FlashLightCol.r > 0.01f)
    {
        float mDist = length(wp - g_CamPos.xyz);
        float mAtten = saturate(1.0f - mDist / 11.0f);
        lit += g_FlashLightCol.rgb * (mAtten * mAtten);
    }

    float3 finalColor = albedo * lit + specLit + rimCol;

    // 4. Stalker Zone Fog: exp2(-dist * density). Colour and density follow the weather mode
    //    (day = light grey-green haze on the horizon, dusk = lead-orange murk, night = dense dark).
    float fogFactor = EvalZoneFog(length(wp - g_CamPos.xyz));
    finalColor = lerp(g_FogColor.rgb, finalColor, fogFactor);

    // The flashlight (LB) cuts through the murk: its light fades 1.6x slower than ambient light,
    // so at night the beam keeps reaching while everything else drowns in the fog.
    finalColor += (albedo * litFlash + specFlash) * saturate(fogFactor * 1.6f);

    return float4(ApplyStalkerGrade(ApplyStalkerTonemap(finalColor)), 1.0f);
}

// ---------------------------------------------------------------------------
// Procedural Overcast Skybox Shader (Horizon seamlessly matches Zone Fog)
// ---------------------------------------------------------------------------
struct VS_SKY_OUT
{
    float4 HPos     : POSITION;
    float3 LocalDir : TEXCOORD0;
};

VS_SKY_OUT VS_Sky(VS_WORLD_IN input)
{
    VS_SKY_OUT output;
    float4 hp = mul(float4(input.Pos, 1.0f), g_WorldViewProj);
    output.HPos = hp.xyww;
    output.LocalDir = input.Pos;
    return output;
}

float4 PS_Sky(VS_SKY_OUT input) : COLOR0
{
    float3 d = normalize(input.LocalDir);
    float3 L = normalize(g_SunDir.xyz);
    float horizonBlend = smoothstep(0.0f, 0.36f, saturate(d.y));

    // Weather weights come from the existing light constants (no extra registers):
    // dusk = warm red sun colour, night = dim bluish light with a high "moon".
    float sunLum = dot(g_SunColor.rgb, float3(0.30f, 0.59f, 0.11f));
    float nightW = saturate((0.20f - sunLum) * 10.0f) * saturate((g_SunDir.y - 0.52f) * 12.0f);
    float dayW   = 1.0f - nightW;
    float duskW  = saturate((g_SunColor.r - g_SunColor.b - 0.08f) * 6.0f) * dayW;
    dayW *= (1.0f - duskW);

    // Zenith follows the ambient light so the gradient always matches the mode
    float3 skyCol = lerp(g_FogColor.rgb, g_AmbientColor.rgb * float3(0.62f, 0.70f, 0.80f) + float3(0.005f, 0.006f, 0.012f), horizonBlend);

    // Sun / moon alignment: cheap powers (no exp/log)
    float sunAlign = saturate(dot(d, L));
    float sunA2 = sunAlign * sunAlign;
    float sunA4 = sunA2 * sunA2;
    float sunA16 = sunA4 * sunA4;
    sunA16 *= sunA16;
    float sunA64 = sunA16 * sunA16;
    sunA64 *= sunA64;

    // Horizon alignment with the sun azimuth (safe normalize) for the dusk afterglow
    float2 hDir = d.xz * rsqrt(dot(d.xz, d.xz) + 1e-4f);
    float azGlow = saturate(dot(hDir, normalize(L.xz)));
    azGlow *= azGlow;
    azGlow *= azGlow;
    float horizonBand = (1.0f - horizonBlend) * (0.25f + 0.75f * azGlow);
    skyCol += float3(0.42f, 0.15f, 0.045f) * (duskW * horizonBand);

    // Two cloud layers on the ray's sky-plane projection: cheap sin/cos fBM with
    // domain warp. Layer 1 = slow low stratiform banks stretched along X,
    // layer 2 = higher scattered clumps drifting the other way.
    float t = g_CamFwd.w;
    float2 p = d.xz / (max(d.y, 0.0f) + 0.18f);
    float4 phA = float4(
        p.x * 0.70f + p.y * 1.10f - t * 0.006f + 1.9f,   // layer-1 warp
        p.x * 1.30f - p.y * 0.80f + t * 0.014f + 4.1f,   // layer-2 warp
        p.x * 1.60f + p.y * 3.40f + t * 0.012f,          // layer-1 base
        p.x * 4.60f + p.y * 3.90f + t * 0.021f);         // layer-2 base
    float4 sA, cA;
    sincos(phA, sA, cA);
    float2 sB, cB;
    sincos(float2(p.x * 0.90f + p.y * 2.60f - t * 0.009f + 0.80f * cA.x,
                  p.x * 3.10f - p.y * 5.30f + t * 0.017f + 0.70f * sA.y), sB, cB);

    // Free "octaves": sin*cos products fold in sum/difference frequencies
    float f1 = sA.z + 0.55f * sB.x + 0.30f * (cA.z * cB.x);
    float f2 = sA.w + 0.55f * sB.y + 0.30f * (cA.w * cB.y);
    float cloud1 = smoothstep(0.18f, 0.74f, 0.50f + f1 * 0.34f);
    float cloud2 = smoothstep(0.34f, 0.86f, 0.50f + f2 * 0.36f);
    float density = saturate(cloud1 * 0.80f + cloud2 * 0.45f);
    // Fade only at the fog line: perspective-compressed rows read as distant strata
    float cloudVis = smoothstep(0.015f, 0.16f, d.y);

    // Day: grey stratiform sheets - thin edges catch light, dense bases go dark
    float3 cloudCol = lerp(float3(0.300f, 0.330f, 0.340f), float3(0.110f, 0.125f, 0.135f), density);
    // Dusk: cloud bottoms underlit by warm orange near the horizon toward the set sun
    float underlight = saturate(1.0f - d.y * 1.6f) * (0.25f + 0.75f * azGlow) * (1.0f - density * 0.55f);
    cloudCol = lerp(cloudCol, lerp(float3(0.070f, 0.062f, 0.095f), float3(0.92f, 0.36f, 0.10f), underlight), duskW);
    // Night: dark storm clouds with a faint cool rim toward the moon
    float3 nightCloud = lerp(float3(0.005f, 0.007f, 0.013f), float3(0.075f, 0.090f, 0.130f), sunA16 * (1.0f - density * 0.60f));
    cloudCol = lerp(cloudCol, nightCloud, nightW);

    skyCol = lerp(skyCol, cloudCol, cloudVis * density);

    // Soft sun disc dimmed behind the overcast (orange at dusk) + broad diffused haze
    float discDay = smoothstep(0.9975f, 0.9993f, sunAlign);
    float haze = sunA4 * 0.35f + sunA16;
    float3 sunTint = lerp(float3(1.00f, 0.93f, 0.78f), float3(1.00f, 0.52f, 0.20f), duskW);
    skyCol += sunTint * (0.60f * discDay * (1.0f - density * 0.72f) * dayW
                       + 0.20f * haze * cloudVis * (0.75f * dayW + 1.60f * duskW) * (1.0f - density * 0.50f));

    // Night: moon disc (partly hidden by clouds) with a soft wide halo
    float discMoon = smoothstep(0.9996f, 0.99985f, sunAlign);
    float3 moonTint = float3(0.62f, 0.70f, 0.86f);
    skyCol += moonTint * (nightW * (0.85f * discMoon * (1.0f - density * 0.60f)
                                  + (sunA64 * 0.22f + sunA16 * 0.085f) * cloudVis * (1.0f - density * 0.50f)));

    // Same grade as PS_World so the fog line stays seamless with the world geometry
    return float4(ApplyStalkerGrade(ApplyStalkerTonemap(skyCol)), 1.0f);
}

// ---------------------------------------------------------------------------
// Batched Billboard Particle & Bullet Tracer Shader
// ---------------------------------------------------------------------------
struct VS_PARTICLE_IN
{
    float3 Pos   : POSITION;
    float2 UV    : TEXCOORD0;
    float4 Color : COLOR0;
};

struct VS_PARTICLE_OUT
{
    float4 HPos  : POSITION;
    float2 UV    : TEXCOORD0;
    float4 Color : COLOR0;
};

VS_PARTICLE_OUT VS_Particle(VS_PARTICLE_IN input)
{
    VS_PARTICLE_OUT output;
    output.HPos  = mul(float4(input.Pos, 1.0f), g_WorldViewProj);
    output.UV    = input.UV;
    output.Color = input.Color;
    return output;
}

float4 PS_Particle(VS_PARTICLE_OUT input) : COLOR0
{
    float mask;
    if (input.UV.x < -0.5f)
    {
        // Bullet tracer ribbon taper across width
        float vNorm = input.UV.y * 2.0f - 1.0f;
        mask = saturate(1.0f - vNorm * vNorm);
    }
    else
    {
        // Soft circular billboard sprite with smooth radial fade and zero hard quad corners
        float2 c = input.UV * 2.0f - 1.0f;
        mask = saturate(1.0f - dot(c, c));
        mask = mask * mask * mask;
        clip(mask - 0.004f);
    }
    return float4(input.Color.rgb, input.Color.a * mask);
}

// ---------------------------------------------------------------------------
// Minimal 2D HUD Shader (NDC coordinates [-1..1], direct RGBA color)
// ---------------------------------------------------------------------------
struct VS_HUD_IN
{
    float2 Pos : POSITION;
};

struct VS_HUD_OUT
{
    float4 HPos : POSITION;
};

VS_HUD_OUT VS_HUD(VS_HUD_IN input)
{
    VS_HUD_OUT output;
    output.HPos = float4(input.Pos.x, input.Pos.y, 0.0f, 1.0f);
    return output;
}

float4 PS_HUD(VS_HUD_OUT input) : COLOR0
{
    return g_MatColor;
}

// ---------------------------------------------------------------------------
// XENRAY Splash Intro (STATE_SPLASH_INTRO): full-screen unlit textured quad.
// Reuses the particle vertex layout (Pos/UV/Color) with an identity
// WorldViewProj, so the fade is a vertex alpha and the logo is drawn 1:1.
// ---------------------------------------------------------------------------
float4 PS_SPLASH(VS_PARTICLE_OUT input) : COLOR0
{
    float4 tex = tex2D(g_AlbedoSampler, input.UV);
    return float4(tex.rgb * input.Color.rgb, tex.a * input.Color.a);
}

// ---------------------------------------------------------------------------
// Directional Sun Shadow Map Shaders (1024x1024 R32F Depth in EDRAM -> Resolve)
// ---------------------------------------------------------------------------
struct VS_SHADOW_OUT
{
    float4 HPos    : POSITION;
    float2 DepthZW : TEXCOORD0;
};

VS_SHADOW_OUT VS_Shadow(VS_WORLD_IN input)
{
    VS_SHADOW_OUT output;
    float4 hp = mul(float4(input.Pos, 1.0f), g_WorldViewProj);
    output.HPos = hp;
    output.DepthZW = hp.zw;
    return output;
}

float4 PS_Shadow(VS_SHADOW_OUT input) : COLOR0
{
    float d = input.DepthZW.x / max(input.DepthZW.y, 1e-6f);
    return float4(d, d, d, 1.0f);
}
