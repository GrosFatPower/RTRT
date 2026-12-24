// Fullscreen MRT guide pack pass for NVIDIA DLSS Ray Reconstruction in DeferredPipeline
// Derives DiffuseAlbedo, integrated-BRDF SpecularAlbedo, and SpecularHitDist from G-Buffer + RT buffer.

import Bindless;
import ClipSpace;
import PBR;

struct DeferredCameraGpu
{
  float4x4 _ViewProj;
  float4x4 _InvViewProj;
  float4x4 _PrevViewProj;
  float3   _CameraPos;
  float    _Near;
  float3   _BackgroundColor;
  float    _Far;
  float    _Exposure;
  uint     _ToneMapping;
  uint     _Width;
  uint     _Height;
  uint     _EnvMapTexIdx;
  uint     _EnvMapSamplerIdx;
  float    _SkyRotationRad;
  uint     _ShowLights;
};

struct PackDeferredDlssPush
{
  DeferredCameraGpu * _Camera;
  float4 *            _SpecularRefl;
  uint                _AlbedoMetalTexIdx;
  uint                _NormalRoughTexIdx;
  uint                _MotionDielF0TexIdx;
  uint                _DepthTexIdx;
  uint                _SamplerIdx;
  uint                _HasSpecReflBuf;
};

[[vk::push_constant]]
PackDeferredDlssPush gPush;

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

struct PackDlssOut
{
  float4 _DiffuseAlbedo   : SV_Target0; // RGBA16Float
  float4 _SpecularAlbedo  : SV_Target1; // RGBA16Float
  float  _SpecularHitDist : SV_Target2; // R16Float
  float2 _MotionVectors   : SV_Target3; // RG16Float (prevUV - curUV)
};

[shader("fragment")]
PackDlssOut FSMain( VSOut iIn )
{
  SamplerState samp = GetBindlessSampler(gPush._SamplerIdx);
  DeferredCameraGpu cam = gPush._Camera[0];

  float depth = GetBindlessTexture(gPush._DepthTexIdx).SampleLevel(samp, iIn._Uv, 0.0f).r;
  PackDlssOut o;
  if ( depth >= 0.99999f )
  {
    o._DiffuseAlbedo   = float4(0.0f, 0.0f, 0.0f, 1.0f);
    o._SpecularAlbedo  = float4(0.0f, 0.0f, 0.0f, 1.0f);
    o._SpecularHitDist = 0.0f;
    o._MotionVectors   = float2(0.0f, 0.0f);
    return o;
  }

  float4 albedoMetal  = GetBindlessTexture(gPush._AlbedoMetalTexIdx).SampleLevel(samp, iIn._Uv, 0.0f);
  float4 normalRough  = GetBindlessTexture(gPush._NormalRoughTexIdx).SampleLevel(samp, iIn._Uv, 0.0f);
  float4 motionDielF0 = GetBindlessTexture(gPush._MotionDielF0TexIdx).SampleLevel(samp, iIn._Uv, 0.0f);

  float3 albedo    = saturate(albedoMetal.rgb);
  float  metallic  = saturate(albedoMetal.a);
  float3 N         = normalize(normalRough.xyz);
  float  roughness = clamp(normalRough.a, 0.045f, 1.0f);
  float  dielF0    = saturate(motionDielF0.z);

  float3 worldPos  = ReconstructWorldPosFromDepth(iIn._Uv, depth, cam._InvViewProj);
  float3 V         = normalize(cam._CameraPos - worldPos);
  float  NdotV     = max(dot(N, V), 1e-4f);

  float3 F0        = lerp(float3(dielF0), albedo, metallic);
  float2 brdfAB    = EnvBRDFApproxAB(roughness, NdotV);
  float3 F90       = saturate(50.0f * F0);
  float3 specAlb   = saturate(F0 * brdfAB.x + F90 * brdfAB.y);
  float3 diffAlb   = saturate(albedo * (1.0f - metallic));

  float hitDist = 0.0f;
  if ( gPush._HasSpecReflBuf != 0u )
  {
    uint px = min(uint(iIn._Position.x), max(cam._Width,  1u) - 1u);
    uint py = min(uint(iIn._Position.y), max(cam._Height, 1u) - 1u);
    uint pixelIdx = py * max(cam._Width, 1u) + px;
    hitDist = max(gPush._SpecularRefl[pixelIdx].w, 0.0f);
  }

  o._DiffuseAlbedo   = float4(diffAlb, 1.0f);
  o._SpecularAlbedo  = float4(specAlb, 1.0f);
  o._SpecularHitDist = hitDist;
  o._MotionVectors   = -motionDielF0.xy; // GBuffer stores curUV - prevUV; DLSS expects prevUV - curUV
  return o;
}
