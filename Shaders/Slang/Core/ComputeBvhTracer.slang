// Compute-Shader 2-Level BVH implementation of IRayTracer (Permanent Vulkan 1.3 Fallback)

module ComputeBvhTracer;

import GpuScene;
import RayTracing;

public struct GpuBvhNode
{
  public float3 _Min;
  public uint   _LeftFirst;

  public float3 _Max;
  public uint   _Count;
};

public struct GpuBvhInstance
{
  public float4x4 _InvWorldMatrix;

  public uint     _BlasNodeOffset;
  public uint     _BlasTriOffset;
  public uint     _VertexOffset;
  public uint     _IndexOffset;

  public uint     _InstanceIndex;
  public uint     _Mask;
  public uint     _Pad0;
  public uint     _Pad1;
};

public struct GpuComputeBvhAddresses
{
  public uint64_t _TlasNodesAddr;
  public uint64_t _TlasInstIndicesAddr;
  public uint64_t _BvhInstancesAddr;
  public uint64_t _BlasNodesAddr;
  public uint64_t _BlasTriIndicesAddr;
  public uint     _TlasNodeCount;
  public uint     _BvhInstanceCount;

  public property GpuBvhNode *     _TlasNodes       { get { return (GpuBvhNode *)_TlasNodesAddr; } }
  public property uint *           _TlasInstIndices { get { return (uint *)_TlasInstIndicesAddr; } }
  public property GpuBvhInstance * _BvhInstances    { get { return (GpuBvhInstance *)_BvhInstancesAddr; } }
  public property GpuBvhNode *     _BlasNodes       { get { return (GpuBvhNode *)_BlasNodesAddr; } }
  public property uint *           _BlasTriIndices  { get { return (uint *)_BlasTriIndicesAddr; } }
};

float3 SafeInvDir( float3 iDir )
{
  return float3(
    abs(iDir.x) > 1e-8f ? (1.0f / iDir.x) : (iDir.x >= 0.0f ? 1e8f : -1e8f),
    abs(iDir.y) > 1e-8f ? (1.0f / iDir.y) : (iDir.y >= 0.0f ? 1e8f : -1e8f),
    abs(iDir.z) > 1e-8f ? (1.0f / iDir.z) : (iDir.z >= 0.0f ? 1e8f : -1e8f));
}

float IntersectAabb( float3 iOrig, float3 iInvDir, float iTMin, float iTMax, float3 iMin, float3 iMax )
{
  float3 t0 = (iMin - iOrig) * iInvDir;
  float3 t1 = (iMax - iOrig) * iInvDir;
  float3 tSmall = min(t0, t1);
  float3 tBig   = max(t0, t1);
  float tEnter  = max(max(tSmall.x, tSmall.y), max(tSmall.z, iTMin));
  float tExit   = min(min(tBig.x,   tBig.y),   min(tBig.z,   iTMax));
  return ( tExit >= tEnter ) ? tEnter : 1e30f;
}

bool IntersectTriangle(
  float3 iOrig,
  float3 iDir,
  float  iTMin,
  float  iTMax,
  float3 iV0,
  float3 iV1,
  float3 iV2,
  out float  oT,
  out float2 oBary )
{
  oT    = 1e30f;
  oBary = float2(0.0f, 0.0f);

  float3 e1 = iV1 - iV0;
  float3 e2 = iV2 - iV0;
  float3 p  = cross(iDir, e2);
  float det = dot(e1, p);
  if ( abs(det) < 1e-8f )
    return false;

  float invDet = 1.0f / det;
  float3 s = iOrig - iV0;
  float u = dot(s, p) * invDet;
  if ( ( u < 0.0f ) || ( u > 1.0f ) )
    return false;

  float3 q = cross(s, e1);
  float v = dot(iDir, q) * invDet;
  if ( ( v < 0.0f ) || ( ( u + v ) > 1.0f ) )
    return false;

  float t = dot(e2, q) * invDet;
  if ( ( t < iTMin ) || ( t > iTMax ) )
    return false;

  oT    = t;
  oBary = float2(u, v);
  return true;
}

public struct ComputeBvhTracer : IRayTracer
{
  public GpuComputeBvhAddresses _Bvh;
  public GpuVertex *            _Vertices;
  public uint *                 _Indices;

  public __init( GpuComputeBvhAddresses iBvh, GpuVertex * iVertices, uint * iIndices )
  {
    _Bvh      = iBvh;
    _Vertices = iVertices;
    _Indices  = iIndices;
  }

  void TraceBlasClosest(
    GpuBvhInstance iInst,
    float3         iLocalOrig,
    float3         iLocalDir,
    float          iTMin,
    inout RayHit   ioBest )
  {
    float3 invDir = SafeInvDir(iLocalDir);
    uint stack[32];
    int stackPtr = 0;
    stack[stackPtr++] = iInst._BlasNodeOffset;

    while ( stackPtr > 0 )
    {
      uint nodeIdx = stack[--stackPtr];
      GpuBvhNode node = _Bvh._BlasNodes[nodeIdx];
      if ( IntersectAabb(iLocalOrig, invDir, iTMin, ioBest._T, node._Min, node._Max) >= ioBest._T )
        continue;

      if ( node._Count > 0u )
      {
        for ( uint k = 0u; k < node._Count; ++k )
        {
          uint primIdx = _Bvh._BlasTriIndices[node._LeftFirst + k];
          uint i0 = _Indices[iInst._IndexOffset + primIdx * 3u + 0u];
          uint i1 = _Indices[iInst._IndexOffset + primIdx * 3u + 1u];
          uint i2 = _Indices[iInst._IndexOffset + primIdx * 3u + 2u];

          float3 v0 = _Vertices[iInst._VertexOffset + i0]._Position;
          float3 v1 = _Vertices[iInst._VertexOffset + i1]._Position;
          float3 v2 = _Vertices[iInst._VertexOffset + i2]._Position;

          float  t;
          float2 bary;
          if ( IntersectTriangle(iLocalOrig, iLocalDir, iTMin, ioBest._T, v0, v1, v2, t, bary) )
          {
            ioBest._Hit            = true;
            ioBest._T              = t;
            ioBest._InstanceIndex  = iInst._InstanceIndex;
            ioBest._PrimitiveIndex = primIdx;
            ioBest._Barycentrics   = bary;
          }
        }
      }
      else
      {
        uint leftIdx  = node._LeftFirst;
        uint rightIdx = leftIdx + 1u;
        float dLeft   = IntersectAabb(iLocalOrig, invDir, iTMin, ioBest._T, _Bvh._BlasNodes[leftIdx]._Min,  _Bvh._BlasNodes[leftIdx]._Max);
        float dRight  = IntersectAabb(iLocalOrig, invDir, iTMin, ioBest._T, _Bvh._BlasNodes[rightIdx]._Min, _Bvh._BlasNodes[rightIdx]._Max);

        if ( dLeft > dRight )
        {
          if ( ( dLeft  < ioBest._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = leftIdx;
          if ( ( dRight < ioBest._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = rightIdx;
        }
        else
        {
          if ( ( dRight < ioBest._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = rightIdx;
          if ( ( dLeft  < ioBest._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = leftIdx;
        }
      }
    }
  }

  bool TraceBlasAnyHit(
    GpuBvhInstance iInst,
    float3         iLocalOrig,
    float3         iLocalDir,
    float          iTMin,
    float          iTMax )
  {
    float3 invDir = SafeInvDir(iLocalDir);
    uint stack[32];
    int stackPtr = 0;
    stack[stackPtr++] = iInst._BlasNodeOffset;

    while ( stackPtr > 0 )
    {
      uint nodeIdx = stack[--stackPtr];
      GpuBvhNode node = _Bvh._BlasNodes[nodeIdx];
      if ( IntersectAabb(iLocalOrig, invDir, iTMin, iTMax, node._Min, node._Max) >= iTMax )
        continue;

      if ( node._Count > 0u )
      {
        for ( uint k = 0u; k < node._Count; ++k )
        {
          uint primIdx = _Bvh._BlasTriIndices[node._LeftFirst + k];
          uint i0 = _Indices[iInst._IndexOffset + primIdx * 3u + 0u];
          uint i1 = _Indices[iInst._IndexOffset + primIdx * 3u + 1u];
          uint i2 = _Indices[iInst._IndexOffset + primIdx * 3u + 2u];

          float3 v0 = _Vertices[iInst._VertexOffset + i0]._Position;
          float3 v1 = _Vertices[iInst._VertexOffset + i1]._Position;
          float3 v2 = _Vertices[iInst._VertexOffset + i2]._Position;

          float  t;
          float2 bary;
          if ( IntersectTriangle(iLocalOrig, iLocalDir, iTMin, iTMax, v0, v1, v2, t, bary) )
            return true;
        }
      }
      else
      {
        if ( stackPtr < 31 )
        {
          stack[stackPtr++] = node._LeftFirst;
          stack[stackPtr++] = node._LeftFirst + 1u;
        }
      }
    }
    return false;
  }

  public RayHit TraceClosest( Ray iRay, uint iMask )
  {
    RayHit best = RayHit.Miss();
    best._T = iRay._TMax;

    if ( _Bvh._TlasNodeCount == 0u )
      return best;

    float3 invDir = SafeInvDir(iRay._Direction);
    uint stack[32];
    int stackPtr = 0;
    stack[stackPtr++] = 0u;

    while ( stackPtr > 0 )
    {
      uint nodeIdx = stack[--stackPtr];
      GpuBvhNode node = _Bvh._TlasNodes[nodeIdx];
      if ( IntersectAabb(iRay._Origin, invDir, iRay._TMin, best._T, node._Min, node._Max) >= best._T )
        continue;

      if ( node._Count > 0u )
      {
        for ( uint k = 0u; k < node._Count; ++k )
        {
          uint instSlot = _Bvh._TlasInstIndices[node._LeftFirst + k];
          GpuBvhInstance inst = _Bvh._BvhInstances[instSlot];
          if ( ( inst._Mask & iMask ) == 0u )
            continue;

          float3 localOrig = mul(inst._InvWorldMatrix, float4(iRay._Origin, 1.0f)).xyz;
          float3 localDir  = mul((float3x3)inst._InvWorldMatrix, iRay._Direction);
          TraceBlasClosest(inst, localOrig, localDir, iRay._TMin, best);
        }
      }
      else
      {
        uint leftIdx  = node._LeftFirst;
        uint rightIdx = leftIdx + 1u;
        float dLeft   = IntersectAabb(iRay._Origin, invDir, iRay._TMin, best._T, _Bvh._TlasNodes[leftIdx]._Min,  _Bvh._TlasNodes[leftIdx]._Max);
        float dRight  = IntersectAabb(iRay._Origin, invDir, iRay._TMin, best._T, _Bvh._TlasNodes[rightIdx]._Min, _Bvh._TlasNodes[rightIdx]._Max);

        if ( dLeft > dRight )
        {
          if ( ( dLeft  < best._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = leftIdx;
          if ( ( dRight < best._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = rightIdx;
        }
        else
        {
          if ( ( dRight < best._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = rightIdx;
          if ( ( dLeft  < best._T ) && ( stackPtr < 32 ) ) stack[stackPtr++] = leftIdx;
        }
      }
    }

    return best;
  }

  public bool TraceAnyHit( Ray iRay, uint iMask )
  {
    if ( _Bvh._TlasNodeCount == 0u )
      return false;

    float3 invDir = SafeInvDir(iRay._Direction);
    uint stack[32];
    int stackPtr = 0;
    stack[stackPtr++] = 0u;

    while ( stackPtr > 0 )
    {
      uint nodeIdx = stack[--stackPtr];
      GpuBvhNode node = _Bvh._TlasNodes[nodeIdx];
      if ( IntersectAabb(iRay._Origin, invDir, iRay._TMin, iRay._TMax, node._Min, node._Max) >= iRay._TMax )
        continue;

      if ( node._Count > 0u )
      {
        for ( uint k = 0u; k < node._Count; ++k )
        {
          uint instSlot = _Bvh._TlasInstIndices[node._LeftFirst + k];
          GpuBvhInstance inst = _Bvh._BvhInstances[instSlot];
          if ( ( inst._Mask & iMask ) == 0u )
            continue;

          float3 localOrig = mul(inst._InvWorldMatrix, float4(iRay._Origin, 1.0f)).xyz;
          float3 localDir  = mul((float3x3)inst._InvWorldMatrix, iRay._Direction);
          if ( TraceBlasAnyHit(inst, localOrig, localDir, iRay._TMin, iRay._TMax) )
            return true;
        }
      }
      else
      {
        if ( stackPtr < 31 )
        {
          stack[stackPtr++] = node._LeftFirst;
          stack[stackPtr++] = node._LeftFirst + 1u;
        }
      }
    }

    return false;
  }
};
