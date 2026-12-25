// Ocean Combine & Pack MRT Pass
// Applies (-1)^(x+y) sign flip & 1/N unitary normalization, computes surface normals
// and Jacobian determinant via wrapped central differences, and writes directly to
// RGBA16F Displacement (SV_Target0) and NormalFoam (SV_Target1) sampled textures.

import ClipSpace;

struct OceanCombinePush
{
  float4 * _SpatialDyDxBuf;
  float4 * _SpatialDzBuf;
  int      _N;
  float    _PatchSize;
  float    _Choppiness;
  uint     _Pad0;
};

[[vk::push_constant]]
OceanCombinePush gPush;

struct VSOut
{
  float4 _Position : SV_Position;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  VSOut o;
  float2 uv = float2(float((iVertexId << 1u) & 2u), float(iVertexId & 2u));
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

float3 LoadDisplacement( int2 iCoord )
{
  int mask = gPush._N - 1;
  int2 wrapped = int2(iCoord.x & mask, iCoord.y & mask);
  float signFlip = ( ((wrapped.x + wrapped.y) & 1) == 0 ) ? 1.0f : -1.0f;
  float invN = 1.0f / float(gPush._N);

  uint idx = uint(wrapped.y * gPush._N + wrapped.x);
  float4 dyDx = gPush._SpatialDyDxBuf[idx];
  float4 dz   = gPush._SpatialDzBuf[idx];

  float dispY = dyDx.x * signFlip * invN;
  float dispX = dyDx.z * signFlip * invN;
  float dispZ = dz.x   * signFlip * invN;
  return float3(dispX, dispY, dispZ);
}

struct CombineOut
{
  float4 _Displacement : SV_Target0; // xyz = (dispX, dispY, dispZ), w = jacobian
  float4 _NormalFoam   : SV_Target1; // xyz = normal, w = jacobian
};

[shader("fragment")]
CombineOut FSMain( VSOut iIn )
{
  int2 coord = clamp(int2(iIn._Position.xy), int2(0, 0), int2(gPush._N - 1, gPush._N - 1));

  float3 dC = LoadDisplacement(coord);
  float3 dL = LoadDisplacement(coord + int2(-1,  0));
  float3 dR = LoadDisplacement(coord + int2( 1,  0));
  float3 dD = LoadDisplacement(coord + int2( 0, -1));
  float3 dU = LoadDisplacement(coord + int2( 0,  1));

  float cellSize   = max(gPush._PatchSize / float(gPush._N), 1e-4f);
  float invTwoCell = 1.0f / (2.0f * cellSize);

  float3 d_dx = (dR - dL) * invTwoCell;
  float3 d_dz = (dU - dD) * invTwoCell;

  float3 tangentX = float3(1.0f + gPush._Choppiness * d_dx.x, d_dx.y, gPush._Choppiness * d_dx.z);
  float3 tangentZ = float3(gPush._Choppiness * d_dz.x, d_dz.y, 1.0f + gPush._Choppiness * d_dz.z);
  float3 normal = normalize(cross(tangentZ, tangentX));
  if ( normal.y < 0.0f )
    normal = -normal;

  float jxx = 1.0f + gPush._Choppiness * d_dx.x;
  float jzz = 1.0f + gPush._Choppiness * d_dz.z;
  float jxz = gPush._Choppiness * d_dz.x;
  float jzx = gPush._Choppiness * d_dx.z;
  float jacobian = jxx * jzz - jxz * jzx;

  CombineOut o;
  o._Displacement = float4(dC, jacobian);
  o._NormalFoam   = float4(normal, jacobian);
  return o;
}
