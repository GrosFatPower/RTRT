// Fullscreen MRT pack pass: converts PathTracer BDA AOV buffers into VkImage textures for NVIDIA DLSS-SR / DLSS-RR

import ClipSpace;

struct PackDlssPush
{
  float4 * _RadianceBuf;       // rgb = HDR radiance
  float4 * _NormalRoughBuf;    // xyz = world normal, w = linear roughness
  float4 * _MotionDepthHitBuf; // xy = motion (prevUV - curUV), z = NDC depth, w = specular hit dist
  float4 * _DiffAlbedoBuf;     // rgb = diffuse albedo
  float4 * _SpecAlbedoBuf;     // rgb = specular albedo
  uint     _Width;
  uint     _Height;
};

[[vk::push_constant]]
PackDlssPush gPush;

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

struct PackDlssOut
{
  float4 _ColorIn         : SV_Target0; // RGBA16F
  float2 _Motion          : SV_Target1; // RG16F
  float  _Depth           : SV_Target2; // R32F
  float4 _NormalRoughness : SV_Target3; // RGBA16F
  float4 _DiffuseAlbedo   : SV_Target4; // RGBA16F
  float4 _SpecularAlbedo  : SV_Target5; // RGBA16F
  float  _SpecularHitDist : SV_Target6; // R16F
};

[shader("fragment")]
PackDlssOut FSMain( VSOut iIn )
{
  uint px  = min(uint(iIn._Uv.x * float(gPush._Width)),  max(gPush._Width,  1u) - 1u);
  uint py  = min(uint(iIn._Uv.y * float(gPush._Height)), max(gPush._Height, 1u) - 1u);
  uint idx = py * gPush._Width + px;

  float4 rad     = gPush._RadianceBuf[idx];
  float4 nrmRgh  = gPush._NormalRoughBuf[idx];
  float4 mvDepHt = gPush._MotionDepthHitBuf[idx];
  float4 diffAlb = gPush._DiffAlbedoBuf[idx];
  float4 specAlb = gPush._SpecAlbedoBuf[idx];

  PackDlssOut o;
  o._ColorIn         = float4(max(rad.rgb, float3(0.0f)), 1.0f);
  o._Motion          = mvDepHt.xy;
  o._Depth           = mvDepHt.z;
  o._NormalRoughness = nrmRgh;
  o._DiffuseAlbedo   = float4(saturate(diffAlb.rgb), 1.0f);
  o._SpecularAlbedo  = float4(saturate(specAlb.rgb), 1.0f);
  o._SpecularHitDist = max(mvDepHt.w, 0.0f);
  return o;
}
