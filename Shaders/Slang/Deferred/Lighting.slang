// Vulkan 1.3 Deferred PBR Lighting Pass (Fullscreen Triangle + Bindless G-Buffer + BDA Lights + Optional Hybrid RT)

import GpuScene;
import PBR;

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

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
  uint     _Pad0;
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
  uint                _HybridFlags; // bit 0: RT Shadows, bit 1: RT GI/Reflections
  uint                _Pad0;
};

[[vk::push_constant]]
LightingPushParams gPush;

struct VSOut
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  VSOut o;
  float2 uv = float2(float((iVertexId << 1) & 2), float(iVertexId & 2));
  o._Uv = uv;
  o._Position = float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SamplerState samp = gBindlessSamplers[NonUniformResourceIndex(gPush._SamplerIdx)];
  DeferredCameraGpu cam = gPush._Camera[0];

  float depth = gBindlessTextures[NonUniformResourceIndex(gPush._DepthTexIdx)].Sample(samp, iIn._Uv).r;
  if ( depth >= 0.99999f )
  {
    if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
    {
      SamplerState envSamp = gBindlessSamplers[NonUniformResourceIndex(cam._EnvMapSamplerIdx)];
      float3 farPos = ReconstructWorldPosFromDepth(iIn._Uv, 1.0f, cam._InvViewProj);
      float3 skyDir = normalize(farPos - cam._CameraPos);
      float2 eqUv   = DirectionToEquirectUv(skyDir, cam._SkyRotationRad);
      float3 skyRad = gBindlessTextures[NonUniformResourceIndex(cam._EnvMapTexIdx)].SampleLevel(envSamp, eqUv, 0.0f).rgb;
      return float4(skyRad, 1.0f);
    }
    return float4(cam._BackgroundColor, 1.0f);
  }

  float4 albedoMetal   = gBindlessTextures[NonUniformResourceIndex(gPush._AlbedoMetalTexIdx)].Sample(samp, iIn._Uv);
  float4 normalRough   = gBindlessTextures[NonUniformResourceIndex(gPush._NormalRoughTexIdx)].Sample(samp, iIn._Uv);
  float4 emissionViewZ = gBindlessTextures[NonUniformResourceIndex(gPush._EmissionViewZTexIdx)].Sample(samp, iIn._Uv);

  float3 albedo    = albedoMetal.rgb;
  float  metallic  = albedoMetal.a;
  float3 N         = normalize(normalRough.xyz);
  float  roughness = normalRough.a;
  float3 emission  = emissionViewZ.rgb;

  float3 worldPos = ReconstructWorldPosFromDepth(iIn._Uv, depth, cam._InvViewProj);
  float3 V        = normalize(cam._CameraPos - worldPos);

  uint px = min(uint(iIn._Position.x), max(cam._Width,  1u) - 1u);
  uint py = min(uint(iIn._Position.y), max(cam._Height, 1u) - 1u);
  uint pixelIdx = py * max(cam._Width, 1u) + px;

  float shadowFactor = 1.0f;
  if ( ( gPush._HybridFlags & 1u ) != 0u )
    shadowFactor = saturate(gPush._ShadowMask[pixelIdx]);

  float3 F0        = lerp(float3(0.04f), albedo, metallic);
  float  NdotV     = max(dot(N, V), 1e-4f);
  float3 roughF    = FresnelSchlickRoughness(NdotV, F0, roughness);
  float3 kD        = (float3(1.0f) - roughF) * (1.0f - metallic);

  float3 ambient = albedo * kD * 0.03f;
  if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    SamplerState envSamp = gBindlessSamplers[NonUniformResourceIndex(cam._EnvMapSamplerIdx)];
    // Multi-tap coarse-mip diffuse sky irradiance (matches PathTracer hemispherical sky integral)
    float3 d0 = gBindlessTextures[NonUniformResourceIndex(cam._EnvMapTexIdx)]
      .SampleLevel(envSamp, DirectionToEquirectUv(N, cam._SkyRotationRad), 6.5f).rgb;
    float3 d1 = gBindlessTextures[NonUniformResourceIndex(cam._EnvMapTexIdx)]
      .SampleLevel(envSamp, DirectionToEquirectUv(normalize(N + float3(0.45f, 0.55f, 0.2f)), cam._SkyRotationRad), 7.0f).rgb;
    float3 d2 = gBindlessTextures[NonUniformResourceIndex(cam._EnvMapTexIdx)]
      .SampleLevel(envSamp, DirectionToEquirectUv(normalize(N + float3(-0.45f, 0.55f, -0.2f)), cam._SkyRotationRad), 7.0f).rgb;
    float3 envDiffuse = min(d0 * 0.5f + (d1 + d2) * 0.25f, float3(4.0f));
    ambient = albedo * kD * envDiffuse * 0.65f;

    // Crossfade pre-filtered rough specular IBL with sharp RT reflections in [0.15, 0.42]
    float iblSpecWeight = ( ( gPush._HybridFlags & 2u ) != 0u ) ? smoothstep(0.15f, 0.42f, roughness) : 1.0f;
    if ( iblSpecWeight > 1e-3f )
    {
      float3 R       = reflect(-V, N);
      float2 reflUv  = DirectionToEquirectUv(R, cam._SkyRotationRad);
      float  envLod  = clamp(roughness * 6.5f, 0.0f, 6.5f);
      float3 envSpec = min(gBindlessTextures[NonUniformResourceIndex(cam._EnvMapTexIdx)]
        .SampleLevel(envSamp, reflUv, envLod).rgb, float3(8.0f));
      float  specAtten = (1.0f - roughness) * (1.0f - roughness);
      ambient += envSpec * roughF * specAtten * 0.45f * iblSpecWeight;
    }
  }
  float3 color = emission + ambient;

  for ( uint i = 0u; i < gPush._LightCount; ++i )
  {
    GpuLightData light = gPush._Lights[i];
    float3 L;
    float3 radiance;
    float  maxShadowT;
    EvaluateLightSample(light, worldPos, float2(0.5f, 0.5f), L, radiance, maxShadowT);
    float vis = ( i == 0u ) ? shadowFactor : 1.0f;
    color += EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, radiance) * vis;
  }

  if ( ( gPush._HybridFlags & 2u ) != 0u )
  {
    float3 gi   = gPush._DiffuseGi[pixelIdx].rgb;
    float3 refl = gPush._SpecularRefl[pixelIdx].rgb;
    color += gi * albedo * (1.0f - metallic) * 0.5f + refl * roughF;
  }

  return float4(color, 1.0f);
}
