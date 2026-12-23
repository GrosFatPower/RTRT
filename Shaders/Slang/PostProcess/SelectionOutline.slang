// Vulkan 1.3 Selection Silhouette Outline Composite Pass
// Fullscreen triangle sampling the R8Unorm selection mask and alpha-blending an anti-aliased outer silhouette.

import Bindless;
import ClipSpace;

struct SelectionOutlinePushParams
{
  uint  _MaskTexIdx;
  uint  _SamplerIdx;
  uint  _Width;
  uint  _Height;
  float _ColorR;
  float _ColorG;
  float _ColorB;
  float _Alpha;
  float _ThicknessPx;
  float _Pad0;
  uint  _Pad1;
  uint  _Pad2;
};

[[vk::push_constant]]
SelectionOutlinePushParams gPush;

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
  o._Uv       = uv;
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  Texture2D maskTex = GetBindlessTexture(gPush._MaskTexIdx);
  SamplerState samp = GetBindlessSampler(gPush._SamplerIdx);

  float center = maskTex.SampleLevel(samp, iIn._Uv, 0.0f).r;
  if ( center > 0.5f )
    discard;

  float thickness = clamp(gPush._ThicknessPx, 1.0f, 6.0f);
  int radius = int(ceil(thickness));
  float maxDistSq = (thickness + 0.5f) * (thickness + 0.5f);
  float2 texelSize = float2(1.0f / max(float(gPush._Width), 1.0f), 1.0f / max(float(gPush._Height), 1.0f));

  float minDistSq = 1e9f;
  for ( int dy = -radius; dy <= radius; ++dy )
  {
    for ( int dx = -radius; dx <= radius; ++dx )
    {
      if ( ( dx == 0 ) && ( dy == 0 ) )
        continue;

      float distSq = float(dx * dx + dy * dy);
      if ( ( distSq > maxDistSq ) || ( distSq >= minDistSq ) )
        continue;

      float2 sampleUv = iIn._Uv + float2(float(dx), float(dy)) * texelSize;
      if ( maskTex.SampleLevel(samp, sampleUv, 0.0f).r > 0.5f )
      {
        minDistSq = distSq;
        if ( minDistSq <= 1.0f )
          break;
      }
    }
    if ( minDistSq <= 1.0f )
      break;
  }

  if ( minDistSq > maxDistSq )
    discard;

  float minDist   = sqrt(minDistSq);
  float edgeAlpha = saturate(thickness + 0.5f - minDist) * gPush._Alpha;
  if ( edgeAlpha <= 0.001f )
    discard;

  return float4(gPush._ColorR, gPush._ColorG, gPush._ColorB, edgeAlpha);
}
