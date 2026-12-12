// Dual-RT Parity Compute Shader: compiles identically against HwRayQueryTracer OR ComputeBvhTracer

import GpuScene;
import RayTracing;
#if USE_HW_RAY_QUERY
import HwRayQueryTracer;
#else
import ComputeBvhTracer;
#endif

#if USE_HW_RAY_QUERY
[[vk::binding(2, 0)]]
RaytracingAccelerationStructure gSceneTlas;
#endif

struct RayParityOut
{
  uint  _Hit;
  uint  _AnyHit;
  uint  _InstanceIndex;
  uint  _PrimitiveIndex;
  float _T;
  float _BaryU;
  float _BaryV;
  uint  _Pad;
};

struct ParityPushParams
{
  GpuVertex *    _Vertices;
  uint *         _Indices;
  uint64_t       _BvhAddr; // Pointer to GpuComputeBvhAddresses (Compute path)
  RayParityOut * _Output;
  uint           _Width;
  uint           _Height;
};

[[vk::push_constant]]
ParityPushParams gPush;

void RunParityRay<T : IRayTracer>( T iTracer, uint2 iPixel )
{
  float2 uv = (float2(iPixel) + 0.5f) / float2(gPush._Width, gPush._Height);
  float2 ndc = uv * 2.0f - 1.0f;

  Ray ray;
  ray._Origin    = float3(ndc.x * 4.0f, ndc.y * 4.0f, 5.0f);
  ray._TMin      = 0.001f;
  ray._Direction = float3(0.0f, 0.0f, -1.0f);
  ray._TMax      = 50.0f;

  RayHit hit   = iTracer.TraceClosest(ray, 0xFFu);
  bool   anyOk = iTracer.TraceAnyHit(ray, 0xFFu);

  RayParityOut o;
  o._Hit            = hit._Hit ? 1u : 0u;
  o._AnyHit         = anyOk ? 1u : 0u;
  o._InstanceIndex  = hit._InstanceIndex;
  o._PrimitiveIndex = hit._PrimitiveIndex;
  o._T              = hit._Hit ? hit._T : 0.0f;
  o._BaryU          = hit._Barycentrics.x;
  o._BaryV          = hit._Barycentrics.y;
  o._Pad            = 0u;

  gPush._Output[iPixel.y * gPush._Width + iPixel.x] = o;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  if ( ( iTid.x >= gPush._Width ) || ( iTid.y >= gPush._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(gSceneTlas);
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)gPush._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], gPush._Vertices, gPush._Indices);
#endif

  RunParityRay(tracer, iTid.xy);
}
