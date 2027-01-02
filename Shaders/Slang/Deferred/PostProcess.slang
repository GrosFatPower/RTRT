// Vulkan 1.3 Deferred Post-Process Pass (Exposure + ACES Tone Mapping + Linear->sRGB)

import Bindless;
import ClipSpace;
import ToneMapping;

struct PostProcessPushParams
{
  uint  _HdrTexIdx;
  uint  _SamplerIdx;
  float _Exposure;
  uint  _ToneMapping;
  float2 _FxaaTexelSize;
  uint   _Velocity;
  uint   _ViewZ;
  uint   _PointSampler;
  uint   _Pairs;
  float2 _OutputSize;
  float  _Shutter;
  float  _MaxPixels;
};

[[vk::push_constant]]
PostProcessPushParams gPush;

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
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

float3 SampleColor( float2 uv )
{
  float2 halfPixel = 0.5f * gPush._FxaaTexelSize;
  float3 hdr = GetBindlessTexture(gPush._HdrTexIdx)
    .SampleLevel(GetBindlessSampler(gPush._SamplerIdx), clamp(uv, halfPixel, 1.0f - halfPixel), 0.0f).rgb;

  if ( gPush._ToneMapping == 2u || gPush._ToneMapping == 3u )
    return hdr;

  float3 exposed = hdr * gPush._Exposure;
  float3 mapped  = ( gPush._ToneMapping != 0u ) ? ToneMapACES(exposed) : saturate(exposed);
  return LinearToSrgb(mapped);
}

float Luma( float3 color )
{
  float y = dot(color, float3(0.299f, 0.587f, 0.114f));
  if ( gPush._ToneMapping == 3u )
  {
    // Estimate display contrast cheaply and tone-map only the filtered result.
    y = max(y * gPush._Exposure, 0.0f);
    return y / (1.0f + y);
  }
  return y;
}

float4 FilterColor( VSOut iIn )
{
  float2 uv = iIn._Uv;
  float2 px = gPush._FxaaTexelSize;
  float3 center = SampleColor(uv);
  if ( px.x == 0.0f || gPush._ToneMapping == 2u )
    return float4(center, 1.0f);

  // FXAA estimates the edge direction from diagonal luminance samples.
  float nw = Luma(SampleColor(uv - px));
  float ne = Luma(SampleColor(uv + float2(px.x, -px.y)));
  float sw = Luma(SampleColor(uv + float2(-px.x, px.y)));
  float se = Luma(SampleColor(uv + px));
  float lo = min(Luma(center), min(min(nw, ne), min(sw, se)));
  float hi = max(Luma(center), max(max(nw, ne), max(sw, se)));
  if ( hi - lo < max(0.03125f, hi * 0.125f) )
    return float4(center, 1.0f);

  float2 dir = float2(sw + se - nw - ne, nw + sw - ne - se);
  float reduce = max((nw + ne + sw + se) / 32.0f, 1.0f / 128.0f);
  dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), -8.0f, 8.0f) * px;
  float3 inner = 0.5f * (SampleColor(uv - dir / 6.0f) + SampleColor(uv + dir / 6.0f));
  float3 wide = 0.5f * inner + 0.25f * (SampleColor(uv - dir * 0.5f) + SampleColor(uv + dir * 0.5f));
  float luma = Luma(wide);
  return float4((luma < lo || luma > hi) ? inner : wide, 1.0f);
}

float3 BlurObject( float2 uv, float3 center )
{
  let point = GetBindlessSampler(gPush._PointSampler);
  let velocity = GetBindlessTexture(gPush._Velocity);
  float2 span = velocity.SampleLevel(point, uv, 0.0f).xy * gPush._OutputSize * gPush._Shutter;
  float squared = dot(span, span);
  if ( squared < 1.0f )
    return center;
  float pixels = sqrt(squared);

  let depth = GetBindlessTexture(gPush._ViewZ);
  float z = depth.SampleLevel(point, uv, 0.0f).w;
  float extent = min(pixels, gPush._MaxPixels);
  // Medium uses a single symmetric pair through four pixels of travel.
  int pairs = gPush._Pairs == 2u ? (extent <= 4.0f ? 1 : 2)
                               : min(int(gPush._Pairs), int(ceil(extent * 0.5f)));
  float2 stepUv = (span / pixels) * (0.5f * extent / float(pairs)) / gPush._OutputSize;
  float3 sum = center;
  float weight = 1.0f;
  for ( int i = -pairs; i <= pairs; ++i )
  {
    float2 tap = uv + float(i) * stepUv;
    if ( i == 0 || any(tap <= 0.0f) || any(tap >= 1.0f) )
      continue;
    float tapZ = depth.SampleLevel(point, tap, 0.0f).w;
    float2 v = velocity.SampleLevel(point, tap, 0.0f).xy;
    if ( abs(tapZ - z) < max(0.025f, z * 0.02f) && dot(v, span) > 0.0f )
    {
      sum += SampleColor(tap);
      weight += 1.0f;
    }
  }
  return sum / weight;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  float4 color = FilterColor(iIn);
  if ( gPush._Pairs != 0u )
    color.rgb = BlurObject(iIn._Uv, color.rgb);
  if ( gPush._ToneMapping == 3u )
    color.rgb = LinearToSrgb(ToneMapACES(color.rgb * gPush._Exposure));
  return color;
}
