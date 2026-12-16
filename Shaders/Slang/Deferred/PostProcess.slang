// Vulkan 1.3 Deferred Post-Process Pass (Exposure + ACES Tone Mapping + Linear->sRGB)

import ToneMapping;

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

struct PostProcessPushParams
{
  uint  _HdrTexIdx;
  uint  _SamplerIdx;
  float _Exposure;
  uint  _ToneMapping;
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
  o._Position = float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  float3 hdr = gBindlessTextures[NonUniformResourceIndex(gPush._HdrTexIdx)]
    .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._SamplerIdx)], iIn._Uv).rgb;

  if ( gPush._ToneMapping == 2u )
    return float4(hdr, 1.0f);

  float3 exposed = hdr * gPush._Exposure;
  float3 mapped  = ( gPush._ToneMapping != 0u ) ? ToneMapACES(exposed) : saturate(exposed);
  float3 srgb    = LinearToSrgb(mapped);
  return float4(srgb, 1.0f);
}
