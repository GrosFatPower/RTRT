// Screen-Space Sun/Moon Shafts (Half-Res Occlusion Mask + 24-Tap Radial Blur Composite)

import Bindless;
import ClipSpace;

struct SunShaftsPushParams
{
  uint   _SourceTexIdx;
  uint   _DepthTexIdx;
  uint   _LinearSamplerIdx;
  uint   _PointSamplerIdx;

  float2 _LightScreenUv;
  float  _Aspect;
  float  _Intensity;

  float2 _TexelSize;
  float  _Decay;
  float  _Density;

  float3 _LightColor;
  float  _Pad0;
};

[[vk::push_constant]]
SunShaftsPushParams gPush;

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

// Half-resolution occlusion & radial corona source mask
[shader("fragment")]
float4 FSMask( VSOut iIn ) : SV_Target0
{
  float depth = GetBindlessTexture(gPush._DepthTexIdx)
    .SampleLevel(GetBindlessSampler(gPush._PointSamplerIdx), iIn._Uv, 0.0f).r;
  if ( depth < 0.99995f )
    return float4(0.0f, 0.0f, 0.0f, 0.0f);

  float3 hdr = GetBindlessTexture(gPush._SourceTexIdx)
    .SampleLevel(GetBindlessSampler(gPush._LinearSamplerIdx), iIn._Uv, 0.0f).rgb;

  float2 d = iIn._Uv - gPush._LightScreenUv;
  d.x *= gPush._Aspect;
  float radialMask = exp(-dot(d, d) * 4.5f);

  float3 clampedHdr = min(max(hdr, float3(0.0f)), float3(12.0f));
  float  maxC       = max(gPush._LightColor.x, max(gPush._LightColor.y, gPush._LightColor.z));
  float3 lightTint  = gPush._LightColor / max(maxC, 1e-4f);
  float3 src        = lerp(clampedHdr, clampedHdr * lightTint, 0.35f) * radialMask;
  return float4(src, 1.0f);
}

// Full-resolution 24-tap jittered radial blur (additively composited onto HDR target)
[shader("fragment")]
float4 FSComposite( VSOut iIn ) : SV_Target0
{
  static const int kNumSamples = 24;

  float2 delta   = (iIn._Uv - gPush._LightScreenUv) * (gPush._Density / float(kNumSamples));
  float  stepLen = length(delta);
  if ( stepLen > 0.04f )
    delta *= (0.04f / stepLen);

  float jitter = frac(52.9829189f * frac(dot(iIn._Position.xy, float2(0.06711056f, 0.00583715f))));
  float2 uv    = iIn._Uv - delta * jitter;

  Texture2D    maskTex = GetBindlessTexture(gPush._SourceTexIdx);
  SamplerState linSamp = GetBindlessSampler(gPush._LinearSamplerIdx);
  float2 minUv = gPush._TexelSize * 0.5f;
  float2 maxUv = float2(1.0f) - minUv;

  float3 accum            = float3(0.0f);
  float  illuminationDecay = 1.0f;

  for ( int s = 0; s < kNumSamples; ++s )
  {
    float inBounds = ( ( uv.x >= 0.0f ) && ( uv.x <= 1.0f ) && ( uv.y >= 0.0f ) && ( uv.y <= 1.0f ) ) ? 1.0f : 0.0f;
    float3 sampleRgb = maskTex.SampleLevel(linSamp, clamp(uv, minUv, maxUv), 0.0f).rgb;
    accum += sampleRgb * (illuminationDecay * inBounds);
    illuminationDecay *= gPush._Decay;
    uv -= delta;
  }

  float3 shafts = max(accum * (gPush._Intensity / float(kNumSamples)), float3(0.0f));
  return float4(shafts, 0.0f);
}
