// Vulkan 1.3 / Metal Deferred OBB Projected Decals Pass
// Blends decal albedo into GBufferAlbedoMetal.rgb prior to Deferred_Lighting
// while checking GBufferMotion.w (decal receiver mask) and GBufferNormalRough.xyz.

import Bindless;
import ClipSpace;
import PBR;

struct GpuDecalData
{
  float4x4 _InvWorldMatrix;
  float4   _NdcRect;       // (minX, minY, maxX, maxY) in canonical Vulkan Y-down NDC
  float4   _ColorTint;     // (r, g, b linear, effectiveOpacity)
  float4   _NormalAndCos;  // (worldNormal.xyz, minNormalCos)
  uint     _AlbedoTexIdx;
  uint     _Flags;         // bit 0: IgnoreReceiverMask, bit 1: ProceduralRadialMask
  float    _FadePower;
  uint     _Pad0;
};

struct DecalPushParams
{
  float4x4       _InvViewProj;
  GpuDecalData * _Decals;
  uint           _Width;
  uint           _Height;
  uint           _DepthTexIdx;
  uint           _NormalRoughTexIdx;
  uint           _MotionTexIdx;
  uint           _PointSamplerIdx;
  uint           _LinearSamplerIdx;
  uint           _DecalCount;
  uint           _Pad0;
  uint           _Pad1;
};

[[vk::push_constant]]
DecalPushParams gPush;

struct VSOut
{
  float4               _ClipPos    : SV_Position;
  nointerpolation uint _DecalIndex : TEXCOORD0;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  uint decalIdx  = iVertexId / 6u;
  uint cornerIdx = iVertexId % 6u;

  GpuDecalData d = gPush._Decals[decalIdx];

  float2 corners[6] = {
    float2(d._NdcRect.x, d._NdcRect.y),
    float2(d._NdcRect.z, d._NdcRect.y),
    float2(d._NdcRect.z, d._NdcRect.w),
    float2(d._NdcRect.x, d._NdcRect.y),
    float2(d._NdcRect.z, d._NdcRect.w),
    float2(d._NdcRect.x, d._NdcRect.w)
  };

  VSOut o;
  o._ClipPos    = ClipPosToApi(float4(corners[cornerIdx], 0.0f, 1.0f));
  o._DecalIndex = decalIdx;
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  float2 invRes   = 1.0f / float2(float(max(gPush._Width, 1u)), float(max(gPush._Height, 1u)));
  float2 screenUv = iIn._ClipPos.xy * invRes;

  SamplerState pointSamp = GetBindlessSampler(gPush._PointSamplerIdx);
  float depth = GetBindlessTexture(gPush._DepthTexIdx).SampleLevel(pointSamp, screenUv, 0.0f).r;
  if ( depth >= 0.99999f )
    discard;

  GpuDecalData d = gPush._Decals[iIn._DecalIndex];

  // Respect G-Buffer DecalReceiverMask (MotionDielF0.w) so floor craters / splatters
  // never swim across dynamic skinned characters standing inside the decal OBB.
  if ( ( ( d._Flags & 1u ) == 0u ) && ( gPush._MotionTexIdx != 0xFFFFFFFFu ) )
  {
    float receiverMask = GetBindlessTexture(gPush._MotionTexIdx).SampleLevel(pointSamp, screenUv, 0.0f).w;
    if ( receiverMask < 0.5f )
      discard;
  }

  // Reject grazing surfaces nearly perpendicular to the decal projection axis
  if ( gPush._NormalRoughTexIdx != 0xFFFFFFFFu )
  {
    float3 surfN = normalize(GetBindlessTexture(gPush._NormalRoughTexIdx).SampleLevel(pointSamp, screenUv, 0.0f).xyz);
    float  ndotd = dot(surfN, d._NormalAndCos.xyz);
    if ( ndotd < d._NormalAndCos.w )
      discard;
  }

  float3 worldPos = ReconstructWorldPosFromDepth(screenUv, depth, gPush._InvViewProj);
  float3 localPos = mul(d._InvWorldMatrix, float4(worldPos, 1.0f)).xyz;
  if ( any(abs(localPos) > 1.0f) )
    discard;

  float2 decalUv   = localPos.xy * 0.5f + 0.5f;
  float  depthFade = 1.0f - smoothstep(0.65f, 1.0f, abs(localPos.z));

  float3 albedo = d._ColorTint.rgb;
  float  alpha  = d._ColorTint.a * depthFade;

  if ( d._AlbedoTexIdx != 0xFFFFFFFFu )
  {
    SamplerState linSamp = GetBindlessSampler(gPush._LinearSamplerIdx);
    float4 texCol = GetBindlessTexture(d._AlbedoTexIdx).SampleLevel(linSamp, decalUv, 0.0f);
    albedo *= SrgbToLinear(texCol.rgb);
    alpha  *= texCol.a;
  }
  else if ( ( d._Flags & 2u ) != 0u )
  {
    float r = length(localPos.xy);
    if ( r > 1.0f )
      discard;
    alpha *= ( 1.0f - smoothstep(0.55f, 1.0f, r) );
  }

  if ( alpha <= 1e-3f )
    discard;

  return float4(saturate(albedo), saturate(alpha));
}
