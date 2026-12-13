// Fullscreen triangle blit shader (Vulkan 1.3 bindless Set 0)
// Shared by SoftwareBlitPass and presentation passes.

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

struct BlitPushParams
{
  uint _TextureIdx;
  uint _SamplerIdx;
  uint _FlipY;
  uint _Pad0;
};

[[vk::push_constant]]
BlitPushParams gPush;

struct FullscreenVertexOutput
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

[shader("vertex")]
FullscreenVertexOutput VSMain( uint iVertexId : SV_VertexID )
{
  FullscreenVertexOutput o;
  float2 uv = float2(float((iVertexId << 1) & 2), float(iVertexId & 2));
  o._Uv = uv;
  o._Position = float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
  return o;
}

[shader("fragment")]
float4 FSMain( FullscreenVertexOutput iIn ) : SV_Target0
{
  float2 uv = ( gPush._FlipY != 0u ) ? float2(iIn._Uv.x, 1.0f - iIn._Uv.y) : iIn._Uv;
  return gBindlessTextures[NonUniformResourceIndex(gPush._TextureIdx)]
    .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._SamplerIdx)], uv);
}
