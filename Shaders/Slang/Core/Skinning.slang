// GPU Compute Skinning Pass
// Reads immutable bind-pose GpuVertex + GpuSkinVertex and per-entity bone matrices via BDA,
// writing posed vertices directly into the entity's slice of the shared mega-vertex buffer.

import GpuScene;

struct SkinningPushParams
{
  GpuVertex *     _Vertices;
  GpuSkinVertex * _SkinVertices;
  float4x4 *      _BoneMatrices;
  uint            _SrcVertexOffset;
  uint            _SkinVertexOffset;
  uint            _DstVertexOffset;
  uint            _VertexCount;
  uint            _BoneMatrixOffset;
  uint            _BoneCount;
  float           _InversePoseSeconds;
  uint            _Compact;
  uint2 *         _Packed;
};

[[vk::push_constant]]
SkinningPushParams gPush;

[shader("compute")]
[numthreads(64, 1, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  uint localIdx = iTid.x;
  if ( localIdx >= gPush._VertexCount )
    return;

  GpuVertex     bindV = gPush._Vertices[gPush._SrcVertexOffset + localIdx];
  GpuSkinVertex skinV = gPush._SkinVertices[gPush._SkinVertexOffset + localIdx];

  float4x4 skinMat = float4x4(0.0f);
  float totalWeight = 0.0f;

  [unroll]
  for ( uint i = 0u; i < 4u; ++i )
  {
    float w = skinV._Weights[i];
    uint j = skinV._Joints[i];
    if ( ( w > 0.0f ) && ( j < gPush._BoneCount ) )
    {
      skinMat += w * gPush._BoneMatrices[gPush._BoneMatrixOffset + j];
      totalWeight += w;
    }
  }

  float3 posedPos = bindV._Position;
  float3 posedNrm = bindV._Normal;

  if ( totalWeight > 1e-6f )
  {
    float4 p = mul(skinMat, float4(bindV._Position, 1.0f));
    float3 n = mul((float3x3)skinMat, bindV._Normal);
    float nLen = length(n);
    posedPos = p.xyz;
    posedNrm = ( nLen > 1e-6f ) ? ( n / nLen ) : bindV._Normal;
  }

  GpuVertex outV;
  outV._Position = posedPos;
  outV._U        = bindV._U;
  outV._Normal   = posedNrm;
  outV._V        = bindV._V;

  uint dst = gPush._DstVertexOffset + localIdx;
  if ( gPush._InversePoseSeconds != 0.0f )
  {
    float3 velocity = float3(0.0f);
    if ( gPush._InversePoseSeconds > 0.0f )
      velocity = (posedPos - gPush._Vertices[dst]._Position) * gPush._InversePoseSeconds;
    if ( gPush._Compact != 0u )
    {
      uint3 bits = f32tof16(clamp(velocity, -65504.0f, 65504.0f));
      gPush._Packed[localIdx] = uint2(bits.x | (bits.y << 16u), bits.z);
    }
    else
      gPush._Vertices[dst + gPush._VertexCount]._Position = velocity;
  }
  gPush._Vertices[dst] = outV;
}
