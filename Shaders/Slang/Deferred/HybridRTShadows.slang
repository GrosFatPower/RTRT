// Hybrid RT Shadows Compute Pass (Dual-Compiled for HwRayQueryTracer + ComputeBvhTracer)
// Reads G-Buffer Depth & Normal, traces shadow rays to primary key light, outputs [0, 1] visibility.

import Bindless;
import GpuScene;
import PBR;
import Sampling;
import RayTracing;
#if USE_HW_RAY_QUERY
import HwRayQueryTracer;
#else
import ComputeBvhTracer;
#endif

struct HybridShadowParamsGpu
{
  float4x4          _InvViewProj;
  uint              _Width;
  uint              _Height;
  uint              _DepthTexIdx;
  uint              _NormalRoughTexIdx;
  uint              _SamplerIdx;
  uint              _LightCount;
  uint              _FrameIndex;
  uint              _HalfRes;

  float3            _CameraPos;
  float             _Pad1;

  uint64_t          _VerticesAddr;
  uint64_t          _IndicesAddr;
  uint64_t          _LightsAddr;
  uint64_t          _BvhAddr;
  uint64_t          _ShadowOutAddr;

  property GpuVertex *    _Vertices  { get { return (GpuVertex *)_VerticesAddr; } }
  property uint *         _Indices   { get { return (uint *)_IndicesAddr; } }
  property GpuLightData * _Lights    { get { return (GpuLightData *)_LightsAddr; } }
  property float *        _ShadowOut { get { return (float *)_ShadowOutAddr; } }
};

struct HybridShadowPush
{
  HybridShadowParamsGpu * _Params;
};

[[vk::push_constant]]
HybridShadowPush gPush;

float RunShadowRay<T : IRayTracer>( T iTracer, HybridShadowParamsGpu iP, uint2 iPixel )
{
  SamplerState samp = GetBindlessSampler(iP._SamplerIdx);
  float2 uv = (float2(iPixel) + 0.5f) / float2(iP._Width, iP._Height);

  float depth = GetBindlessTexture(iP._DepthTexIdx).SampleLevel(samp, uv, 0.0f).r;
  if ( ( depth >= 0.99999f ) || ( iP._LightCount == 0u ) )
  {
    return 1.0f;
  }

  float3 N = normalize(GetBindlessTexture(iP._NormalRoughTexIdx).SampleLevel(samp, uv, 0.0f).xyz);
  float3 worldPos = ReconstructWorldPosFromDepth(uv, depth, iP._InvViewProj);

  GpuLightData light = iP._Lights[0];
  float3 L;
  float3 unusedRad;
  float  maxT;
  EvaluateLightSample(light, worldPos, float2(0.5f, 0.5f), L, unusedRad, maxT);

  if ( dot(N, L) <= 0.0f )
  {
    return 0.0f;
  }

  // Scale ray bias with camera distance so float32 depth reconstruction at 50-300m never self-shadows
  float viewDist   = length(worldPos - iP._CameraPos);
  float normalBias = max(3e-3f, viewDist * 2.5e-3f);
  float rayTMin    = max(1e-3f, viewDist * 5e-4f);
  if ( maxT <= rayTMin )
  {
    return 1.0f;
  }

  Ray shadowRay;
  shadowRay._Origin    = worldPos + N * normalBias;
  shadowRay._TMin      = rayTMin;
  shadowRay._Direction = L;
  shadowRay._TMax      = maxT;

  // Mask 0x01u hits opaque casters (0xFFu) while letting light pass through glass/transparent surfaces (0x02u)
  bool occluded = iTracer.TraceAnyHit(shadowRay, 0x01u);
  return occluded ? 0.0f : 1.0f;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridShadowParamsGpu p = gPush._Params[0];
  uint2 pixel = iTid.xy << p._HalfRes;
  if ( ( pixel.x >= p._Width ) || ( pixel.y >= p._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(GetSceneTlas());
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  // Keep the full-size mask layout for lighting, including odd-sized targets.
  float visibility = RunShadowRay(tracer, p, pixel);
  uint idx = pixel.y * p._Width + pixel.x;
  p._ShadowOut[idx] = visibility;
  if ( p._HalfRes != 0u )
  {
    if ( pixel.x + 1u < p._Width )
      p._ShadowOut[idx + 1u] = visibility;
    if ( pixel.y + 1u < p._Height )
    {
      p._ShadowOut[idx + p._Width] = visibility;
      if ( pixel.x + 1u < p._Width )
        p._ShadowOut[idx + p._Width + 1u] = visibility;
    }
  }
}
