// Vulkan 1.3 / Metal Deferred Particle Shaders
// 1. Soft-depth HDR Billboards & Velocity-Stretched Quads (PremultipliedAlpha & Additive)
// 2. Hardware-Instanced 3D Mesh Particles (gibs, stone debris, brass shell casings)

import Bindless;
import ClipSpace;
import GpuScene;
import PBR;

struct ParticleFrameParamsGpu
{
  float4x4       _ViewProj;
  float4x4       _InvViewProj;
  float4         _CameraPos;
  float4         _CameraForward;
  GpuVertex *    _Vertices;
  GpuLightData * _Lights;
  uint           _LightCount;
  uint           _Width;
  uint           _Height;
  uint           _DepthTexIdx;
  uint           _PointSamplerIdx;
  uint           _LinearSamplerIdx;
  uint           _Pad0;
  uint           _Pad1;
};

struct GpuBillboardParticle
{
  float4 _PosAndSize; // worldPos.xyz, halfSize
  float4 _AxisRight;  // worldRight.xyz, softInvFade
  float4 _AxisUp;     // worldUp.xyz, pad
  float4 _ColorHdr;   // linear HDR rgb, opacity
  uint   _TexIdx;
  uint   _Flags;       // bit 0: Additive
  uint   _AtlasPacked; // cols[0..7] | rows[8..15] | tile[16..31]
  uint   _Pad1;
};

struct GpuMeshParticle
{
  float4x4 _WorldMatrix;
  float4   _ColorAndRough; // linear HDR rgb, roughness
  uint     _VertexOffset;
  uint     _TexIdx;
  uint     _Pad0;
  uint     _Pad1;
};

struct ParticleDrawPushParams
{
  ParticleFrameParamsGpu * _Params;
  uint64_t                 _ParticlesAddr;
  uint                     _FirstParticleIndex;
  uint                     _Pad0;
  uint                     _Pad1;
  uint                     _Pad2;
};

[[vk::push_constant]]
ParticleDrawPushParams gPush;

// ----------------------------------------------------------------------------
// 1. Soft-Depth HDR Billboards & Velocity Streaks
// ----------------------------------------------------------------------------
struct BillboardVSOut
{
  float4               _ClipPos   : SV_Position;
  float3               _WorldPos  : TEXCOORD0;
  float2               _Uv        : TEXCOORD1;
  float4               _ColorHdr  : TEXCOORD2;
  float                _SoftInv   : TEXCOORD3;
  nointerpolation uint _TexIdx    : TEXCOORD4;
  nointerpolation uint _Flags     : TEXCOORD5;
};

[shader("vertex")]
BillboardVSOut BillboardVSMain( uint iVertexId : SV_VertexID )
{
  uint particleIdx = gPush._FirstParticleIndex + ( iVertexId / 6u );
  uint cornerIdx   = iVertexId % 6u;

  GpuBillboardParticle * particles = (GpuBillboardParticle *)gPush._ParticlesAddr;
  GpuBillboardParticle p = particles[particleIdx];
  ParticleFrameParamsGpu fp = gPush._Params[0];

  float2 quadSigns[6] = {
    float2(-1.0f, -1.0f),
    float2( 1.0f, -1.0f),
    float2( 1.0f,  1.0f),
    float2(-1.0f, -1.0f),
    float2( 1.0f,  1.0f),
    float2(-1.0f,  1.0f)
  };
  float2 uvs[6] = {
    float2(0.0f, 1.0f),
    float2(1.0f, 1.0f),
    float2(1.0f, 0.0f),
    float2(0.0f, 1.0f),
    float2(1.0f, 0.0f),
    float2(0.0f, 0.0f)
  };

  float2 s = quadSigns[cornerIdx];
  float3 worldPos = p._PosAndSize.xyz + p._AxisRight.xyz * s.x + p._AxisUp.xyz * s.y;
  float4 clipPos  = mul(fp._ViewProj, float4(worldPos, 1.0f));

  float2 uv = uvs[cornerIdx];
  uint cols = p._AtlasPacked & 0xFFu;
  uint rows = ( p._AtlasPacked >> 8u ) & 0xFFu;
  uint tile = p._AtlasPacked >> 16u;
  if ( ( cols > 1u ) || ( rows > 1u ) )
  {
    cols = max(cols, 1u);
    rows = max(rows, 1u);
    float2 cell = float2(float(tile % cols), float(tile / cols));
    uv = ( cell + clamp(uv, 0.004f, 0.996f) ) / float2(float(cols), float(rows));
  }

  BillboardVSOut o;
  o._ClipPos  = ClipPosToApi(clipPos);
  o._WorldPos = worldPos;
  o._Uv       = uv;
  o._ColorHdr = p._ColorHdr;
  o._SoftInv  = p._AxisRight.w;
  o._TexIdx   = p._TexIdx;
  o._Flags    = p._Flags;
  return o;
}

[shader("fragment")]
float4 BillboardFSMain( BillboardVSOut iIn ) : SV_Target0
{
  ParticleFrameParamsGpu fp = gPush._Params[0];

  float3 rgb   = iIn._ColorHdr.rgb;
  float  alpha = iIn._ColorHdr.a;

  if ( iIn._TexIdx != 0xFFFFFFFFu )
  {
    SamplerState linSamp = GetBindlessSampler(fp._LinearSamplerIdx);
    float4 texCol = GetBindlessTexture(iIn._TexIdx).SampleLevel(linSamp, iIn._Uv, 0.0f);
    rgb   *= SrgbToLinear(texCol.rgb);
    alpha *= texCol.a;
  }
  else
  {
    // Procedural smooth radial glow / smoke puff when no texture is bound
    float2 centered = iIn._Uv * 2.0f - 1.0f;
    float  rSq      = dot(centered, centered);
    if ( rSq >= 1.0f )
      discard;
    float radial = 1.0f - rSq;
    alpha *= ( radial * radial );
  }

  // Opaque depth occlusion + soft-particle intersection fade against GBufferDepth
  if ( fp._DepthTexIdx != 0xFFFFFFFFu )
  {
    float2 invRes   = 1.0f / float2(float(max(fp._Width, 1u)), float(max(fp._Height, 1u)));
    float2 screenUv = iIn._ClipPos.xy * invRes;
    SamplerState pointSamp = GetBindlessSampler(fp._PointSamplerIdx);
    float sceneDepth = GetBindlessTexture(fp._DepthTexIdx).SampleLevel(pointSamp, screenUv, 0.0f).r;

    if ( sceneDepth < 0.99999f )
    {
      float3 sceneWorld = ReconstructWorldPosFromDepth(screenUv, sceneDepth, fp._InvViewProj);
      float  signedDist = dot(sceneWorld - iIn._WorldPos, fp._CameraForward.xyz);
      if ( signedDist <= 0.0f )
        discard;
      if ( iIn._SoftInv > 0.0f )
        alpha *= saturate(signedDist * iIn._SoftInv);
    }
  }

  if ( alpha <= 1e-4f )
    discard;

  // Both Additive (SRC_ONE + DST_ONE) and PremultipliedAlpha (SRC_ONE + DST_ONE_MINUS_SRC_ALPHA)
  // expect RGB pre-multiplied by effective alpha.
  return float4(rgb * alpha, alpha);
}

// ----------------------------------------------------------------------------
// 2. Hardware-Instanced 3D Mesh Particles (Debris / Gibs / Shell Casings)
// ----------------------------------------------------------------------------
struct MeshVSOut
{
  float4               _ClipPos       : SV_Position;
  float3               _WorldPos      : TEXCOORD0;
  float3               _WorldNormal   : TEXCOORD1;
  float2               _Uv            : TEXCOORD2;
  float4               _ColorAndRough : TEXCOORD3;
  nointerpolation uint _TexIdx        : TEXCOORD4;
};

[shader("vertex")]
MeshVSOut MeshVSMain( uint iVertexId : SV_VertexID, uint iInstanceId : SV_InstanceID )
{
  ParticleFrameParamsGpu fp = gPush._Params[0];
  GpuMeshParticle * particles = (GpuMeshParticle *)gPush._ParticlesAddr;
  GpuMeshParticle mp = particles[gPush._FirstParticleIndex + iInstanceId];

  GpuVertex v = fp._Vertices[mp._VertexOffset + iVertexId];
  float4 worldPos = mul(mp._WorldMatrix, float4(v._Position, 1.0f));
  float3 worldNrm = mul((float3x3)mp._WorldMatrix, v._Normal);
  float  nLen     = length(worldNrm);
  worldNrm = ( nLen > 1e-6f ) ? ( worldNrm / nLen ) : float3(0.0f, 1.0f, 0.0f);

  MeshVSOut o;
  o._ClipPos       = ClipPosToApi(mul(fp._ViewProj, worldPos));
  o._WorldPos      = worldPos.xyz;
  o._WorldNormal   = worldNrm;
  o._Uv            = float2(v._U, v._V);
  o._ColorAndRough = mp._ColorAndRough;
  o._TexIdx        = mp._TexIdx;
  return o;
}

[shader("fragment")]
float4 MeshFSMain( MeshVSOut iIn, bool iFrontFace : SV_IsFrontFace ) : SV_Target0
{
  ParticleFrameParamsGpu fp = gPush._Params[0];

  float3 albedo    = iIn._ColorAndRough.rgb;
  float  roughness = clamp(iIn._ColorAndRough.w, 0.05f, 1.0f);

  if ( iIn._TexIdx != 0xFFFFFFFFu )
  {
    SamplerState linSamp = GetBindlessSampler(fp._LinearSamplerIdx);
    float4 texCol = GetBindlessTexture(iIn._TexIdx).Sample(linSamp, iIn._Uv);
    albedo *= SrgbToLinear(texCol.rgb);
  }

  float3 N = normalize(iIn._WorldNormal);
  if ( !iFrontFace )
    N = -N;
  float3 V = normalize(fp._CameraPos.xyz - iIn._WorldPos);

  // Subtle hemisphere ambient + direct scene lights so 3D debris & casings ground naturally
  float  hemi = N.y * 0.5f + 0.5f;
  float3 lit  = albedo * lerp(0.04f, 0.14f, hemi);

  uint maxLights = min(fp._LightCount, 8u);
  for ( uint li = 0u; li < maxLights; ++li )
  {
    float3 lightDir;
    float3 radiance;
    float  maxShadowT;
    EvaluateLightSample(fp._Lights[li], iIn._WorldPos, float2(0.5f, 0.5f), lightDir, radiance, maxShadowT, false);
    lit += EvaluateDirectPBR(albedo, 0.0f, roughness, N, V, lightDir, radiance);
  }

  return float4(max(lit, float3(0.0f)), 1.0f);
}
