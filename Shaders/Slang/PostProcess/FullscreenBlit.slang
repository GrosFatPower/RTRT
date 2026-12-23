// Fullscreen triangle blit shader (Vulkan 1.3 bindless Set 0)
// Shared by SoftwareBlitPass and presentation passes (self-contained, zero external imports).

#if defined(RTRT_BACKEND_METAL)
struct BlitBindlessHeap
{
  Texture2D    _Textures[4096];
  SamplerState _Samplers[64];
};
ParameterBlock<BlitBindlessHeap> gBindless;
#else
[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];
#endif

struct BlitPushParams
{
  uint  _TextureIdx;
  uint  _SamplerIdx;
  uint  _FlipY;
  uint  _PostProcess; // 0: raw passthrough, 1: exposure + linear->sRGB, 2: exposure + ACES + linear->sRGB
  float _Exposure;
  uint  _Pad0;
  uint  _Pad1;
  uint  _Pad2;
};

[[vk::push_constant]]
BlitPushParams gPush;

struct FullscreenVertexOutput
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

float3 BlitToneMapACES( float3 iColor )
{
  const float a = 2.51f;
  const float b = 0.03f;
  const float c = 2.43f;
  const float d = 0.59f;
  const float e = 0.14f;
  return saturate((iColor * (a * iColor + b)) / (iColor * (c * iColor + d) + e));
}

float3 BlitLinearToSrgb( float3 iLinear )
{
  float3 c = max(iLinear, float3(0.0f));
  float3 lo = c * 12.92f;
  float3 hi = 1.055f * pow(c, float3(1.0f / 2.4f)) - 0.055f;
  return float3(
    c.x <= 0.0031308f ? lo.x : hi.x,
    c.y <= 0.0031308f ? lo.y : hi.y,
    c.z <= 0.0031308f ? lo.z : hi.z);
}

[shader("vertex")]
FullscreenVertexOutput VSMain( uint iVertexId : SV_VertexID )
{
  FullscreenVertexOutput o;
  float2 uv = float2(float((iVertexId << 1) & 2), float(iVertexId & 2));
  o._Uv = uv;
#if defined(RTRT_BACKEND_METAL)
  o._Position = float4(uv.x * 2.0f - 1.0f, -(uv.y * 2.0f - 1.0f), 0.0f, 1.0f);
#else
  o._Position = float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
#endif
  return o;
}

[shader("fragment")]
float4 FSMain( FullscreenVertexOutput iIn ) : SV_Target0
{
  float2 uv = ( gPush._FlipY != 0u ) ? float2(iIn._Uv.x, 1.0f - iIn._Uv.y) : iIn._Uv;
#if defined(RTRT_BACKEND_METAL)
  float4 texel = gBindless._Textures[NonUniformResourceIndex(gPush._TextureIdx)]
    .Sample(gBindless._Samplers[NonUniformResourceIndex(gPush._SamplerIdx)], uv);
#else
  float4 texel = gBindlessTextures[NonUniformResourceIndex(gPush._TextureIdx)]
    .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._SamplerIdx)], uv);
#endif

  if ( gPush._PostProcess == 0u )
    return texel;

  float3 exposed = texel.rgb * gPush._Exposure;
  float3 mapped  = ( gPush._PostProcess == 2u ) ? BlitToneMapACES(exposed) : saturate(exposed);
  return float4(BlitLinearToSrgb(mapped), 1.0f);
}
