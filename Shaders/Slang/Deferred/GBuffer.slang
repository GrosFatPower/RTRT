// Vulkan 1.3 Deferred G-Buffer Pass (Vertex-pulling via BDA + Bindless Textures + Motion Vectors)

import Bindless;
import ClipSpace;
import GpuScene;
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
  uint                _VelocityOffset;
  float               _DeltaSeconds;
  uint2 *             _Packed;
  uint                _Compact;
  uint                _Pad;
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
  nointerpolation uint _InstanceFlags : TEXCOORD7;
};

VSOut BuildVertex( uint iVertexId )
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
  o._ClipPos       = ClipPosToApi(clipPos);
  o._CurClip       = unjitClipPos;
  o._PrevClip      = prevClipPos;
  // Reflections reverse winding. Compensate before the two-sided face flip in FSMain.
  o._WorldNormal   = ( determinant((float3x3)inst._WorldMatrix) < 0.0f ) ? -worldNrm : worldNrm;
  o._Uv            = float2(v._U, v._V);
  o._LinearViewZ   = clipPos.w;
  o._WorldPos      = worldPos.xyz;
  o._MaterialIndex = inst._MaterialIndex;
  o._InstanceFlags = inst._Flags;
  return o;
}

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  return BuildVertex(iVertexId);
}

// Keep both stages in the same order. Slang assigns separate out parameters
// before the return value when allocating SPIR-V locations.
struct BlurVaryings
{
  VSOut  _Base;
  float4 _ObjectClip : TEXCOORD8;
};

[shader("vertex")]
BlurVaryings VSBlur( uint iVertexId : SV_VertexID )
{
  BlurVaryings o;
  o._Base = BuildVertex(iVertexId);
  o._ObjectClip = o._Base._CurClip;
  if ( gPush._VelocityOffset != 0u )
  {
    GpuInstanceData inst = gPush._Instances[gPush._InstanceIndex];
    float3 pos = gPush._Vertices[inst._VertexOffset + iVertexId]._Position;
    float3 velocity;
    if ( gPush._Compact != 0u )
    {
      uint2 bits = gPush._Packed[iVertexId];
      velocity = f16tof32(uint3(bits.x & 0xFFFFu, bits.x >> 16u, bits.y));
    }
    else
      velocity = gPush._Vertices[gPush._VelocityOffset + iVertexId]._Position;
    float4 previous = mul(inst._PrevWorldMatrix, float4(pos - velocity * gPush._DeltaSeconds, 1.0f));
    // Project both poses with today's unjittered camera to cancel all camera motion.
    o._ObjectClip = mul(gPush._Camera[0]._UnjitteredViewProj, previous);
  }
  return o;
}

struct GBufferOut
{
  float4 _AlbedoMetal   : SV_Target0; // RGBA16Float
  float4 _NormalRough   : SV_Target1; // RGBA16Float
  float4 _EmissionViewZ : SV_Target2; // RGBA16Float
  float4 _MotionDielF0  : SV_Target3; // RGBA16Float (xy: motion, z: dielectric F0, w: signed +-(1 + materialAo) encoding decal receiver sign)
};

GBufferOut BuildGBuffer( VSOut iIn, bool iFrontFace )
{
  GpuMaterialData mat = gPush._Materials[iIn._MaterialIndex];

  float3 albedo    = mat._Albedo;
  float  alpha     = mat._Opacity;
  float  metallic  = mat._Metallic;
  float  roughness = mat._Roughness;
  float3 emission  = mat._Emission;

  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    float4 texColor = GetBindlessTexture(mat._BaseColorTexIdx)
      .Sample(GetBindlessSampler(gPush._DefaultSamplerIdx), iIn._Uv);
    albedo *= SrgbToLinear(texColor.rgb);
    alpha  *= texColor.a;
  }

  if ( ( mat._AlphaMode == 2u ) && ( alpha < max(mat._AlphaCutoff, 0.05f) ) )
    discard;
  if ( ( mat._AlphaMode == 1u ) && ( alpha < 0.99f ) )
    discard;

  float materialAo = 1.0f;
  if ( mat._MetalRoughTexIdx != 0xFFFFFFFFu )
  {
    float4 mr = GetBindlessTexture(mat._MetalRoughTexIdx)
      .Sample(GetBindlessSampler(gPush._DefaultSamplerIdx), iIn._Uv);
    roughness *= mr.g;
    metallic  *= mr.b;
    if ( ( mat._Flags & 1u ) != 0u )
    {
      float aoStrength = float(( mat._Flags >> 8u ) & 0xFFu) / 255.0f;
      materialAo = lerp(1.0f, saturate(mr.r), aoStrength);
    }
  }

  if ( mat._EmissionTexIdx != 0xFFFFFFFFu )
  {
    float4 em = GetBindlessTexture(mat._EmissionTexIdx)
      .Sample(GetBindlessSampler(gPush._DefaultSamplerIdx), iIn._Uv);
    emission *= SrgbToLinear(em.rgb);
  }

  float3 N = normalize(iIn._WorldNormal);
  if ( !iFrontFace )
    N = -N;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    float3 mapN = GetBindlessTexture(mat._NormalTexIdx)
      .Sample(GetBindlessSampler(gPush._DefaultSamplerIdx), iIn._Uv).xyz;
    N = PerturbNormalScreenSpace(N, iIn._WorldPos, iIn._Uv, mapN);
  }

  // Soft camera-relative fill for first-person meshes only. Preserve world shadows and material detail.
  if ( ( iIn._InstanceFlags & 32u ) != 0u )
  {
    DeferredCameraGpu cam = gPush._Camera[0];
    float3 V = normalize(cam._CameraPos - iIn._WorldPos);
    float3 up = -normalize(cam._ViewProj[1].xyz);
    float3 right = normalize(cam._ViewProj[0].xyz);
    float3 L = normalize(V + 0.9f * up - 0.55f * right);
    float wrap = saturate(0.5f + 0.5f * dot(N, L));
    float gloss = pow(saturate(dot(N, normalize(L + V))), lerp(40.0f, 6.0f, roughness));
    float3 spec = lerp(float3(0.04f), albedo, metallic);
    emission += materialAo * (albedo * (0.25f + 0.85f * wrap * wrap) + spec * gloss * 1.4f);
  }

  float2 curNdc  = iIn._CurClip.xy  / max(abs(iIn._CurClip.w),  1e-6f);
  float2 prevNdc = iIn._PrevClip.xy / max(abs(iIn._PrevClip.w), 1e-6f);
  float2 motion  = (curNdc - prevNdc) * 0.5f;

  float ior    = max(mat._IOR, 1.0f);
  float dielF0 = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);

  bool  isDecalReceiver  = ( ( iIn._InstanceFlags & 16u ) != 0u );
  float encodedAo        = clamp(materialAo, 0.0f, 1.0f) + 1.0f; // [1.0, 2.0]
  float packedReceiverAo = isDecalReceiver ? encodedAo : -encodedAo;

  GBufferOut o;
  o._AlbedoMetal   = float4(saturate(albedo), saturate(metallic));
  o._NormalRough   = float4(N, clamp(roughness, 0.045f, 1.0f));
  o._EmissionViewZ = float4(emission, iIn._LinearViewZ);
  o._MotionDielF0  = float4(motion, dielF0, packedReceiverAo);
  return o;
}

[shader("fragment")]
GBufferOut FSMain( VSOut iIn, bool iFrontFace : SV_IsFrontFace )
{
  return BuildGBuffer(iIn, iFrontFace);
}

// A separate velocity out parameter would take Vulkan location 0 and shift the G-buffer.
struct BlurGBufferOut
{
  GBufferOut _Base;
  float2     _Velocity : SV_Target4;
};

[shader("fragment")]
BlurGBufferOut FSBlur( BlurVaryings iIn, bool iFrontFace : SV_IsFrontFace )
{
  BlurGBufferOut o;
  o._Base = BuildGBuffer(iIn._Base, iFrontFace);
  o._Velocity = float2(0.0f);
  if ( iIn._ObjectClip.w > 1e-4f && ( iIn._Base._InstanceFlags & 34u ) == 2u )
    o._Velocity = 0.5f * (iIn._Base._CurClip.xy / iIn._Base._CurClip.w - iIn._ObjectClip.xy / iIn._ObjectClip.w);
  return o;
}
