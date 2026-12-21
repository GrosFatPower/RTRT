// Vulkan 1.3 Deferred G-Buffer Pass (Vertex-pulling via BDA + Bindless Textures + Motion Vectors)

import GpuScene;
import PBR;

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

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
  uint     _Pad0;
  float4x4 _UnjitteredViewProj;
};

struct GBufferPushParams
{
  GpuVertex *         _Vertices;
  GpuInstanceData *   _Instances;
  GpuMaterialData *   _Materials;
  DeferredCameraGpu * _Camera;
  uint                _InstanceIndex;
  uint                _DefaultSamplerIdx;
};

[[vk::push_constant]]
GBufferPushParams gPush;

struct VSOut
{
  float4 _ClipPos     : SV_Position;
  float4 _CurClip     : TEXCOORD0;
  float4 _PrevClip    : TEXCOORD1;
  float3 _WorldNormal : TEXCOORD2;
  float2 _Uv          : TEXCOORD3;
  float  _LinearViewZ : TEXCOORD4;
  float3 _WorldPos    : TEXCOORD5;
  nointerpolation uint _MaterialIndex : TEXCOORD6;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  GpuInstanceData inst = gPush._Instances[gPush._InstanceIndex];
  GpuVertex v = gPush._Vertices[inst._VertexOffset + iVertexId];

  float4 worldPos     = mul(inst._WorldMatrix, float4(v._Position, 1.0f));
  float4 prevWorldPos = mul(inst._PrevWorldMatrix, float4(v._Position, 1.0f));

  DeferredCameraGpu cam = gPush._Camera[0];
  float4 clipPos        = mul(cam._ViewProj, worldPos);
  float4 unjitClipPos   = mul(cam._UnjitteredViewProj, worldPos);
  float4 prevClipPos    = mul(cam._PrevViewProj, prevWorldPos);

  float3 worldNrm = mul((float3x3)inst._WorldMatrix, v._Normal);
  float nLen = length(worldNrm);
  worldNrm = ( nLen > 1e-6f ) ? ( worldNrm / nLen ) : float3(0.0f, 1.0f, 0.0f);

  VSOut o;
  o._ClipPos       = clipPos;
  o._CurClip       = unjitClipPos;
  o._PrevClip      = prevClipPos;
  o._WorldNormal   = worldNrm;
  o._Uv            = float2(v._U, v._V);
  o._LinearViewZ   = clipPos.w;
  o._WorldPos      = worldPos.xyz;
  o._MaterialIndex = inst._MaterialIndex;
  return o;
}

struct GBufferOut
{
  float4 _AlbedoMetal   : SV_Target0; // RGBA16Float
  float4 _NormalRough   : SV_Target1; // RGBA16Float
  float4 _EmissionViewZ : SV_Target2; // RGBA16Float
  float4 _MotionDielF0  : SV_Target3; // RGBA16Float (xy: motion, z: dielectric F0, w: reserved)
};

[shader("fragment")]
GBufferOut FSMain( VSOut iIn, bool iFrontFace : SV_IsFrontFace )
{
  GpuMaterialData mat = gPush._Materials[iIn._MaterialIndex];

  float3 albedo    = mat._Albedo;
  float  alpha     = mat._Opacity;
  float  metallic  = mat._Metallic;
  float  roughness = mat._Roughness;
  float3 emission  = mat._Emission;

  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    float4 texColor = gBindlessTextures[NonUniformResourceIndex(mat._BaseColorTexIdx)]
      .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._DefaultSamplerIdx)], iIn._Uv);
    albedo *= SrgbToLinear(texColor.rgb);
    alpha  *= texColor.a;
  }

  if ( ( mat._AlphaMode == 2u ) && ( alpha < max(mat._AlphaCutoff, 0.05f) ) )
    discard;
  if ( ( mat._AlphaMode == 1u ) && ( mat._BaseColorTexIdx != 0xFFFFFFFFu ) && ( alpha < 0.15f ) )
    discard;

  if ( mat._MetalRoughTexIdx != 0xFFFFFFFFu )
  {
    float4 mr = gBindlessTextures[NonUniformResourceIndex(mat._MetalRoughTexIdx)]
      .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._DefaultSamplerIdx)], iIn._Uv);
    roughness *= mr.g;
    metallic  *= mr.b;
  }

  if ( mat._EmissionTexIdx != 0xFFFFFFFFu )
  {
    float4 em = gBindlessTextures[NonUniformResourceIndex(mat._EmissionTexIdx)]
      .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._DefaultSamplerIdx)], iIn._Uv);
    emission *= SrgbToLinear(em.rgb);
  }

  float3 N = normalize(iIn._WorldNormal);
  if ( !iFrontFace )
    N = -N;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    float3 mapN = gBindlessTextures[NonUniformResourceIndex(mat._NormalTexIdx)]
      .Sample(gBindlessSamplers[NonUniformResourceIndex(gPush._DefaultSamplerIdx)], iIn._Uv).xyz;
    N = PerturbNormalScreenSpace(N, iIn._WorldPos, iIn._Uv, mapN);
  }

  float2 curNdc  = iIn._CurClip.xy  / max(abs(iIn._CurClip.w),  1e-6f);
  float2 prevNdc = iIn._PrevClip.xy / max(abs(iIn._PrevClip.w), 1e-6f);
  float2 motion  = (curNdc - prevNdc) * 0.5f;

  float ior    = max(mat._IOR, 1.0f);
  float dielF0 = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);

  GBufferOut o;
  o._AlbedoMetal   = float4(saturate(albedo), saturate(metallic));
  o._NormalRough   = float4(N, clamp(roughness, 0.045f, 1.0f));
  o._EmissionViewZ = float4(emission, iIn._LinearViewZ);
  o._MotionDielF0  = float4(motion, dielF0, 1.0f);
  return o;
}
