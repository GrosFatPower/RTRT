// Fullscreen triangle blit shader (Vulkan / SPIR-V via Slang)
// Shared by SoftwareBlitPass and post-process presentation passes.

struct FullscreenVertexOutput
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

[[vk::binding(0, 0)]]
Sampler2D gSourceTexture;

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
  return gSourceTexture.Sample(iIn._Uv);
}
