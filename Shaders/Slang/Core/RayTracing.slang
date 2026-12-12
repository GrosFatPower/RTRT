// Shared Ray Tracing Interface & Surface Evaluation (Dual HW RayQuery + Compute BVH)

module RayTracing;

import GpuScene;

public struct Ray
{
  public float3 _Origin;
  public float  _TMin;
  public float3 _Direction;
  public float  _TMax;
};

public struct RayHit
{
  public bool   _Hit;
  public float  _T;
  public uint   _InstanceIndex;
  public uint   _PrimitiveIndex;
  public float2 _Barycentrics; // (u, v), w = 1 - u - v

  public static RayHit Miss()
  {
    RayHit h;
    h._Hit            = false;
    h._T              = 1e30f;
    h._InstanceIndex  = 0xFFFFFFFFu;
    h._PrimitiveIndex = 0xFFFFFFFFu;
    h._Barycentrics   = float2(0.0f, 0.0f);
    return h;
  }
};

public interface IRayTracer
{
  RayHit TraceClosest( Ray iRay, uint iMask );
  bool   TraceAnyHit( Ray iRay, uint iMask );
};

public struct HitSurface
{
  public float3 _WorldPos;
  public float3 _WorldNormal;
  public float3 _GeomNormal;
  public float2 _Uv;
  public uint   _MaterialIndex;
};

public HitSurface EvaluateHitSurface(
  RayHit            iHit,
  GpuVertex *       iVertices,
  uint *            iIndices,
  GpuInstanceData * iInstances )
{
  GpuInstanceData inst = iInstances[iHit._InstanceIndex];

  uint i0 = iIndices[inst._IndexOffset + iHit._PrimitiveIndex * 3u + 0u];
  uint i1 = iIndices[inst._IndexOffset + iHit._PrimitiveIndex * 3u + 1u];
  uint i2 = iIndices[inst._IndexOffset + iHit._PrimitiveIndex * 3u + 2u];

  GpuVertex v0 = iVertices[inst._VertexOffset + i0];
  GpuVertex v1 = iVertices[inst._VertexOffset + i1];
  GpuVertex v2 = iVertices[inst._VertexOffset + i2];

  float u = iHit._Barycentrics.x;
  float v = iHit._Barycentrics.y;
  float w = 1.0f - u - v;

  float3 localPos = w * v0._Position + u * v1._Position + v * v2._Position;
  float3 localNrm = w * v0._Normal   + u * v1._Normal   + v * v2._Normal;
  float2 uv       = w * float2(v0._U, v0._V) + u * float2(v1._U, v1._V) + v * float2(v2._U, v2._V);

  float3 localGeomN = cross(v1._Position - v0._Position, v2._Position - v0._Position);

  float3 worldPos   = mul(inst._WorldMatrix, float4(localPos, 1.0f)).xyz;
  float3 worldNrm   = mul((float3x3)inst._WorldMatrix, localNrm);
  float3 worldGeomN = mul((float3x3)inst._WorldMatrix, localGeomN);

  float nLen = length(worldNrm);
  float gLen = length(worldGeomN);

  HitSurface s;
  s._WorldPos      = worldPos;
  s._GeomNormal    = ( gLen > 1e-6f ) ? ( worldGeomN / gLen ) : float3(0.0f, 1.0f, 0.0f);
  s._WorldNormal   = ( nLen > 1e-6f ) ? ( worldNrm / nLen ) : s._GeomNormal;
  s._Uv            = uv;
  s._MaterialIndex = inst._MaterialIndex;
  return s;
}
