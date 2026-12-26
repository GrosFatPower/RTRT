// Cross-backend (Vulkan 1.3 & Metal) 3D Thick-Line Debug Draw Pass
// Expands 6 vertices per segment via SV_VertexID into camera-facing pixel-width quads,
// sampling optional GBufferDepth for crisp unoccluded + X-ray occluded rendering.

import Bindless;
import ClipSpace;

struct GpuDebugSegment
{
  float _StartX;
  float _StartY;
  float _StartZ;
  float _ThicknessPx;
  float _EndX;
  float _EndY;
  float _EndZ;
  float _XrayAlphaScale; // 0.0 = strict depth clip, >0.0 = occluded ghost opacity multiplier
  float _ColorR;
  float _ColorG;
  float _ColorB;
  float _ColorA;
};

struct DebugDrawPushParams
{
  float4x4          _ViewProj;
  GpuDebugSegment * _Segments;
  uint              _TargetWidth;
  uint              _TargetHeight;
  uint              _DepthTexIdx;
  uint              _SamplerIdx;
  uint              _Pad0;
  uint              _Pad1;
};

[[vk::push_constant]]
DebugDrawPushParams gPush;

struct VSOut
{
  float4 _ClipPos        : SV_Position;
  float4 _Color          : TEXCOORD0;
  float  _EdgeCoord      : TEXCOORD1;
  float  _ThicknessPx    : TEXCOORD2;
  float  _XrayAlphaScale : TEXCOORD3;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  uint segIdx    = iVertexId / 6u;
  uint cornerIdx = iVertexId % 6u;

  GpuDebugSegment seg = gPush._Segments[segIdx];
  float3 startPos = float3(seg._StartX, seg._StartY, seg._StartZ);
  float3 endPos   = float3(seg._EndX,   seg._EndY,   seg._EndZ);

  float4 clip0 = mul(gPush._ViewProj, float4(startPos, 1.0f));
  float4 clip1 = mul(gPush._ViewProj, float4(endPos,   1.0f));

  VSOut o;
  o._Color          = float4(seg._ColorR, seg._ColorG, seg._ColorB, seg._ColorA);
  o._ThicknessPx    = max(seg._ThicknessPx, 1.0f);
  o._XrayAlphaScale = seg._XrayAlphaScale;
  o._EdgeCoord      = 0.0f;

  // Near-plane clipping in [0, 1] clip-Z space
  if ( ( clip0.z < 0.0f ) && ( clip1.z < 0.0f ) )
  {
    o._ClipPos = float4(2.0f, 2.0f, 2.0f, 1.0f);
    return o;
  }

  if ( clip0.z < 0.0f )
  {
    float denom = clip1.z - clip0.z;
    float t     = ( abs(denom) > 1e-6f ) ? saturate(-clip0.z / denom) : 0.0f;
    clip0       = lerp(clip0, clip1, t);
  }
  else if ( clip1.z < 0.0f )
  {
    float denom = clip0.z - clip1.z;
    float t     = ( abs(denom) > 1e-6f ) ? saturate(-clip1.z / denom) : 0.0f;
    clip1       = lerp(clip1, clip0, t);
  }

  float w0 = max(clip0.w, 1e-5f);
  float w1 = max(clip1.w, 1e-5f);
  float2 ndc0 = clip0.xy / w0;
  float2 ndc1 = clip1.xy / w1;

  float2 vpSize = float2(max(float(gPush._TargetWidth), 1.0f), max(float(gPush._TargetHeight), 1.0f));
  float2 deltaPx = (ndc1 - ndc0) * 0.5f * vpSize;
  float lenPx    = length(deltaPx);
  float2 dirPx   = ( lenPx > 1e-4f ) ? ( deltaPx / lenPx ) : float2(1.0f, 0.0f);
  float2 perpPx  = float2(-dirPx.y, dirPx.x);

  // Quad corners: (endSelect in {0, 1}, sideSign in {-1, +1})
  // Tri 0: (0,-1), (1,-1), (1,+1) | Tri 1: (0,-1), (1,+1), (0,+1)
  uint   endSel   = ( ( cornerIdx == 1u ) || ( cornerIdx == 2u ) || ( cornerIdx == 4u ) ) ? 1u : 0u;
  float  sideSign = ( ( cornerIdx == 2u ) || ( cornerIdx == 4u ) || ( cornerIdx == 5u ) ) ? 1.0f : -1.0f;

  float4 baseClip  = ( endSel == 0u ) ? clip0 : clip1;
  float  baseW     = ( endSel == 0u ) ? w0    : w1;
  float2 baseNdc   = ( endSel == 0u ) ? ndc0  : ndc1;

  // Add 0.5 px feather margin for smooth anti-aliased edges
  float halfWidthPx = 0.5f * o._ThicknessPx + 0.5f;
  float2 offsetNdc  = (perpPx * (halfWidthPx * sideSign)) * (2.0f / vpSize);

  float4 outClip = float4((baseNdc + offsetNdc) * baseW, baseClip.z, baseW);
  o._ClipPos   = ClipPosToApi(outClip);
  o._EdgeCoord = sideSign;
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  float halfWidthPx = 0.5f * iIn._ThicknessPx + 0.5f;
  float distFromCenterPx = abs(iIn._EdgeCoord) * halfWidthPx;
  float edgeCoverage = saturate(0.5f * iIn._ThicknessPx + 0.5f - distFromCenterPx);

  float alpha = iIn._Color.a * edgeCoverage;

  if ( gPush._DepthTexIdx != 0xFFFFFFFFu )
  {
    float2 vpSize   = float2(max(float(gPush._TargetWidth), 1.0f), max(float(gPush._TargetHeight), 1.0f));
    float2 screenUv = iIn._ClipPos.xy / vpSize;

    Texture2D depthTex = GetBindlessTexture(gPush._DepthTexIdx);
    SamplerState samp  = GetBindlessSampler(gPush._SamplerIdx);
    float sceneDepth   = depthTex.SampleLevel(samp, screenUv, 0.0f).r;

    if ( iIn._ClipPos.z > sceneDepth + 0.00015f )
      alpha *= iIn._XrayAlphaScale;
  }

  if ( alpha <= 0.002f )
    discard;

  return float4(iIn._Color.rgb, alpha);
}
