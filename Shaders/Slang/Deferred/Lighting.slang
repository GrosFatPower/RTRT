// Vulkan 1.3 Deferred PBR Lighting Pass (Fullscreen Triangle + Bindless G-Buffer + BDA Lights + Optional Hybrid RT)

import Bindless;
import ClipSpace;
import GpuScene;
import PBR;
import SkyAtmosphereCommon;

struct DeferredCameraGpu
{
  float4x4 _ViewProj;
  float4x4 _InvViewProj;
  float4x4 _PrevViewProj;
  float3   _CameraPos;
  float    _Near;
  float3   _BackgroundColor;
  float    _Far;
  float    _Exposure;
  uint     _ToneMapping;
  uint     _Width;
  uint     _Height;
  uint     _EnvMapTexIdx;
  uint     _EnvMapSamplerIdx;
  float    _SkyRotationRad;
  uint     _ShowLights;
  float4x4 _UnjitteredViewProj;
  uint64_t _SkyParamsAddr;
  uint64_t _SkyPad;
  float4x4 _SunViewProj;
  uint     _StaticSunMap;
  uint     _DynamicSunMap;
};

struct LightingPushParams
{
  GpuLightData *      _Lights;
  DeferredCameraGpu * _Camera;
  float *             _ShadowMask;
  float4 *            _DiffuseGi;
  float4 *            _SpecularRefl;
  uint                _LightCount;
  uint                _AlbedoMetalTexIdx;
  uint                _NormalRoughTexIdx;
  uint                _EmissionViewZTexIdx;
  uint                _DepthTexIdx;
  uint                _SamplerIdx;
  uint                _HybridFlags; // bit 0: RT Shadows, bit 1: RT GI/Reflections, bit 2: environment specular only, bit 3: raster sun
  uint                _MotionDielF0TexIdx;
};

[[vk::push_constant]]
LightingPushParams gPush;

struct VSOut
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

// Four depth comparisons with bilinear weights. Fade out at the coverage boundary.
float SunVisibility( uint iMap, float2 iNdc, float iDepth, float iSize )
{
  float edge = max(abs(iNdc.x), abs(iNdc.y));
  if ( edge >= 1.0f || iDepth <= 0.0f || iDepth >= 1.0f )
    return 1.0f;
  Texture2D map = GetBindlessTexture(iMap);
  float2 texel = (iNdc * 0.5f + 0.5f) * iSize - 0.5f;
  int2 p = int2(clamp(floor(texel), 0.0f, iSize - 2.0f));
  float2 f = frac(texel);
  float4 depth = float4(map.Load(int3(p, 0)).r, map.Load(int3(p + int2(1, 0), 0)).r,
                        map.Load(int3(p + int2(0, 1), 0)).r, map.Load(int3(p + 1, 0)).r);
  float4 visible = step(iDepth.xxxx, depth);
  float visibility = lerp(lerp(visible.x, visible.y, f.x), lerp(visible.z, visible.w, f.x), f.y);
  return lerp(visibility, 1.0f, smoothstep(0.90f, 1.0f, edge));
}

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  VSOut o;
  float2 uv = float2(float((iVertexId << 1) & 2), float(iVertexId & 2));
  o._Uv = uv;
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SamplerState samp = GetBindlessSampler(gPush._SamplerIdx);
  DeferredCameraGpu cam = gPush._Camera[0];

  float depth = GetBindlessTexture(gPush._DepthTexIdx).Sample(samp, iIn._Uv).r;
  if ( depth >= 0.99999f )
  {
    if ( ( cam._ShowLights != 0u ) && ( gPush._LightCount > 0u ) )
    {
      float3 nearPos = ReconstructWorldPosFromDepth(iIn._Uv, 0.0f, cam._InvViewProj);
      float3 farPos  = ReconstructWorldPosFromDepth(iIn._Uv, 1.0f, cam._InvViewProj);
      float3 rayDir  = normalize(farPos - nearPos);
      float3 lightCol;
      float  lightDist;
      if ( TraceVisibleLight(gPush._Lights, gPush._LightCount, nearPos, rayDir, 1e20f, lightCol, lightDist) )
        return float4(lightCol, 1.0f);
    }

    if ( cam._SkyParamsAddr != 0u )
    {
      SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)cam._SkyParamsAddr)[0];
      float3 farPos = ReconstructWorldPosFromDepth(iIn._Uv, 1.0f, cam._InvViewProj);
      float3 skyDir = normalize(farPos - cam._CameraPos);
      float3 skyRad = EvaluateSkyRadiance(skyP, skyDir, true);
      return float4(skyRad, 1.0f);
    }

    if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
    {
      SamplerState envSamp = GetBindlessSampler(cam._EnvMapSamplerIdx);
      float3 farPos = ReconstructWorldPosFromDepth(iIn._Uv, 1.0f, cam._InvViewProj);
      float3 skyDir = normalize(farPos - cam._CameraPos);
      float2 eqUv   = DirectionToEquirectUv(skyDir, cam._SkyRotationRad);
      float3 skyRad = GetBindlessTexture(cam._EnvMapTexIdx).SampleLevel(envSamp, eqUv, 0.0f).rgb;
      return float4(skyRad, 1.0f);
    }
    return float4(cam._BackgroundColor, 1.0f);
  }

  float4 albedoMetal   = GetBindlessTexture(gPush._AlbedoMetalTexIdx).Sample(samp, iIn._Uv);
  float4 normalRough   = GetBindlessTexture(gPush._NormalRoughTexIdx).Sample(samp, iIn._Uv);
  float4 emissionViewZ = GetBindlessTexture(gPush._EmissionViewZTexIdx).Sample(samp, iIn._Uv);
  float4 motionDielF0  = GetBindlessTexture(gPush._MotionDielF0TexIdx).Sample(samp, iIn._Uv);

  float3 albedo    = albedoMetal.rgb;
  float  metallic  = albedoMetal.a;
  float3 N         = normalize(normalRough.xyz);
  float  roughness = normalRough.a;
  float3 emission  = emissionViewZ.rgb;
  float  dielF0    = saturate(motionDielF0.z);
  float  absPackedW = abs(motionDielF0.w);
  float  materialAo = ( absPackedW >= 0.5f ) ? saturate(absPackedW - 1.0f) : 1.0f;

  float3 worldPos = ReconstructWorldPosFromDepth(iIn._Uv, depth, cam._InvViewProj);
  if ( ( cam._ShowLights != 0u ) && ( gPush._LightCount > 0u ) )
  {
    float3 nearPos = ReconstructWorldPosFromDepth(iIn._Uv, 0.0f, cam._InvViewProj);
    float3 toSurf  = worldPos - nearPos;
    float  surfDist = length(toSurf);
    if ( surfDist > 1e-4f )
    {
      float3 lightCol;
      float  lightDist;
      if ( TraceVisibleLight(gPush._Lights, gPush._LightCount, nearPos, toSurf / surfDist, surfDist, lightCol, lightDist) )
        return float4(lightCol, 1.0f);
    }
  }
  float3 V        = normalize(cam._CameraPos - worldPos);

  uint px = min(uint(iIn._Position.x), max(cam._Width,  1u) - 1u);
  uint py = min(uint(iIn._Position.y), max(cam._Height, 1u) - 1u);
  uint pixelIdx = py * max(cam._Width, 1u) + px;

  float shadowFactor = 1.0f;
  if ( ( gPush._HybridFlags & 1u ) != 0u )
    shadowFactor = saturate(gPush._ShadowMask[pixelIdx]);
  else if ( ( gPush._HybridFlags & 8u ) != 0u )
  {
    // Both maps have 9.375 cm texels. Bias toward the receiver normal and the sun.
    float3 lightPos = mul(cam._SunViewProj, float4(worldPos + N * 0.085f, 1.0f)).xyz;
    float z = lightPos.z - 0.00006f;
    shadowFactor = min(SunVisibility(cam._StaticSunMap, lightPos.xy, z, 2048.0f),
                       SunVisibility(cam._DynamicSunMap, lightPos.xy * 2.0f, z, 1024.0f));
  }

  float3 F0        = lerp(float3(dielF0), albedo, metallic);
  float  NdotV     = max(dot(N, V), 1e-4f);
  float2 brdfAB    = EnvBRDFApproxAB(roughness, NdotV);
  float3 F90       = saturate(50.0f * F0);
  float3 specSingle = saturate(F0 * brdfAB.x + F90 * brdfAB.y);
  float  E_ss      = saturate(brdfAB.x + brdfAB.y);
  float3 specMulti = F0 * saturate(1.0f - E_ss);
  float3 kS        = saturate(specSingle + specMulti);
  float3 kD        = (float3(1.0f) - kS) * (1.0f - metallic);
  float  specOcclusion = ComputeSpecularOcclusion(NdotV, materialAo, roughness);

  float3 ambient = float3(0.0f);
  bool   useHybridGi = ( ( gPush._HybridFlags & 2u ) != 0u );

  if ( useHybridGi )
  {
    float4 giSample = gPush._DiffuseGi[pixelIdx];
    float3 giIrr    = max(giSample.rgb, float3(0.0f));
    float  skyVis   = saturate(giSample.a);

    // Ray-traced occluded diffuse IBL + 1-bounce diffuse GI + multi-scattering specular compensation
    ambient = (albedo * kD * giIrr + specMulti * giIrr) * materialAo;

    // Crossfade pre-filtered rough specular IBL (occluded by skyVis) with crisp RT specular reflections
    float iblSpecWeight = ( ( gPush._HybridFlags & 4u ) != 0u ? 1.0f : smoothstep(0.04f, 0.18f, roughness) ) * skyVis;
    if ( ( cam._EnvMapTexIdx != 0xFFFFFFFFu ) && ( iblSpecWeight > 1e-3f ) )
    {
      SamplerState envSamp = GetBindlessSampler(cam._EnvMapSamplerIdx);
      Texture2D    envTex  = GetBindlessTexture(cam._EnvMapTexIdx);
      uint envW, envH, envMips;
      envTex.GetDimensions(0, envW, envH, envMips);
      float maxMip     = max(float(envMips) - 1.0f, 0.0f);
      float3 R         = reflect(-V, N);
      float3 dominantR = normalize(lerp(R, N, roughness * roughness));
      float2 reflUv    = DirectionToEquirectUv(dominantR, cam._SkyRotationRad);
      float  envLod    = clamp(roughness * max(maxMip - 2.0f, 0.0f), 0.0f, maxMip);
      float3 envSpec   = min(envTex.SampleLevel(envSamp, reflUv, envLod).rgb, float3(64.0f));
      ambient += envSpec * specSingle * iblSpecWeight * specOcclusion;
    }
  }
  else if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    SamplerState envSamp = GetBindlessSampler(cam._EnvMapSamplerIdx);
    Texture2D    envTex  = GetBindlessTexture(cam._EnvMapTexIdx);
    uint envW, envH, envMips;
    envTex.GetDimensions(0, envW, envH, envMips);
    float maxMip   = max(float(envMips) - 1.0f, 0.0f);
    float diffLod0 = max(maxMip - 3.0f, 0.0f);
    float diffLod1 = max(maxMip - 2.0f, 0.0f);

    // 5-tap hemisphere-basis coarse-mip diffuse sky irradiance (pure raster deferred fallback)
    float3 upRef = ( abs(N.y) < 0.99f ) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T     = normalize(cross(upRef, N));
    float3 B     = cross(N, T);
    float3 d0 = envTex.SampleLevel(envSamp, DirectionToEquirectUv(N, cam._SkyRotationRad), diffLod0).rgb;
    float3 d1 = envTex.SampleLevel(envSamp, DirectionToEquirectUv(normalize(N + T * 0.75f), cam._SkyRotationRad), diffLod1).rgb;
    float3 d2 = envTex.SampleLevel(envSamp, DirectionToEquirectUv(normalize(N - T * 0.75f), cam._SkyRotationRad), diffLod1).rgb;
    float3 d3 = envTex.SampleLevel(envSamp, DirectionToEquirectUv(normalize(N + B * 0.75f), cam._SkyRotationRad), diffLod1).rgb;
    float3 d4 = envTex.SampleLevel(envSamp, DirectionToEquirectUv(normalize(N - B * 0.75f), cam._SkyRotationRad), diffLod1).rgb;
    float3 envDiffuse = min(d0 * 0.28f + (d1 + d2 + d3 + d4) * 0.18f, float3(64.0f));

    ambient = (albedo * kD * envDiffuse + specMulti * envDiffuse) * materialAo;

    float3 R         = reflect(-V, N);
    float3 dominantR = normalize(lerp(R, N, roughness * roughness));
    float2 reflUv    = DirectionToEquirectUv(dominantR, cam._SkyRotationRad);
    float  envLod    = clamp(roughness * max(maxMip - 2.0f, 0.0f), 0.0f, maxMip);
    float3 envSpec   = min(envTex.SampleLevel(envSamp, reflUv, envLod).rgb, float3(64.0f));
    ambient += envSpec * specSingle * specOcclusion;
  }
  float3 color = emission + ambient;

  bool hasSkyAtmo = ( cam._SkyParamsAddr != 0u );
  SkyAtmosphereGpuParams skyP;
  if ( hasSkyAtmo )
    skyP = ((SkyAtmosphereGpuParams *)cam._SkyParamsAddr)[0];

  for ( uint i = 0u; i < gPush._LightCount; ++i )
  {
    GpuLightData light = gPush._Lights[i];
    float3 L;
    float3 radiance;
    float  maxShadowT;
    EvaluateLightSample(light, worldPos, float2(0.5f, 0.5f), L, radiance, maxShadowT);
    float vis = ( i == 0u ) ? shadowFactor : 1.0f;
    if ( ( i == 0u ) && hasSkyAtmo && ( light._Type == 2u ) )
      vis *= EvaluateCloudShadow(skyP, worldPos, L);
    color += EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, radiance) * vis;
  }

  if ( useHybridGi )
  {
    float3 refl = gPush._SpecularRefl[pixelIdx].rgb;
    color += refl * specSingle * specOcclusion;
  }

  if ( hasSkyAtmo )
  {
    float3 toWorld  = worldPos - cam._CameraPos;
    float  viewDist = length(toWorld);
    float4 ap = EvaluateAerialPerspective(skyP, iIn._Uv, viewDist);
    color = color * ap.a + ap.rgb;
    float4 fog = EvaluateHeightFog(skyP, cam._CameraPos, worldPos, toWorld, viewDist);
    color = lerp(color, fog.rgb, fog.a);
  }

  return float4(color, 1.0f);
}
