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
    return float4(cam._BackgroundColor, 1.0f);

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

  float3 color = emission + albedo * 0.02f;

  for ( uint i = 0u; i < gPush._LightCount; ++i )
  {
    GpuLightData light = gPush._Lights[i];
    float3 toLight = light._Position - worldPos;
    float  distSq  = max(dot(toLight, toLight), 1e-4f);
    float3 L       = toLight * rsqrt(distSq);

    float3 radiance = light._Emission * light._Intensity / distSq;
    float vis = ( i == 0u ) ? shadowFactor : 1.0f;
    color += EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, radiance) * vis;
  }

  if ( ( gPush._HybridFlags & 2u ) != 0u )
  {
    float3 gi   = gPush._DiffuseGi[pixelIdx].rgb;
    float3 refl = gPush._SpecularRefl[pixelIdx].rgb;
    float3 F0   = lerp(float3(0.04f), albedo, metallic);
    float3 F    = FresnelSchlick(max(dot(N, V), 0.0f), F0);
    color += gi * albedo * (1.0f - metallic) * 0.5f + refl * F;
  }

  return float4(color, 1.0f);
}
