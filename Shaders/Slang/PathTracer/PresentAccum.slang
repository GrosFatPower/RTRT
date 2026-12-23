// Fullscreen GPU presentation of PathTracer progressive HDR film (BDA float4* -> Exposure + ACES + sRGB)

import ClipSpace;
import ToneMapping;

struct PresentAccumPush
{
  float4 * _RadianceBuffer;
  uint     _Width;
  uint     _Height;
  float    _Exposure;
  uint     _ToneMapping;
};

[[vk::push_constant]]
PresentAccumPush gPush;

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

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  uint px = min(uint(iIn._Uv.x * float(gPush._Width)),  max(gPush._Width,  1u) - 1u);
  uint py = min(uint(iIn._Uv.y * float(gPush._Height)), max(gPush._Height, 1u) - 1u);
  float3 hdr = gPush._RadianceBuffer[py * gPush._Width + px].rgb;

  float3 exposed = hdr * gPush._Exposure;
  float3 mapped  = ( gPush._ToneMapping != 0u ) ? ToneMapACES(exposed) : saturate(exposed);
  float3 srgb    = LinearToSrgb(mapped);
  return float4(srgb, 1.0f);
}
