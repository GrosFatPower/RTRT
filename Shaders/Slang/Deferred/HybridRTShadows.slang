// Hybrid RT Shadows Compute Pass (Dual-Compiled for HwRayQueryTracer + ComputeBvhTracer)
// Reads G-Buffer Depth & Normal, traces shadow rays to primary key light, outputs [0, 1] visibility.

import GpuScene;
import PBR;
import Sampling;
import RayTracing;
#if USE_HW_RAY_QUERY
import HwRayQueryTracer;
#else
import ComputeBvhTracer;
#endif

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

#if USE_HW_RAY_QUERY
[[vk::binding(2, 0)]]
RaytracingAccelerationStructure gSceneTlas;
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
  uint              _Pad0;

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

void RunShadowRay<T : IRayTracer>( T iTracer, HybridShadowParamsGpu iP, uint2 iPixel )
{
  uint pixelIdx = iPixel.y * iP._Width + iPixel.x;
  SamplerState samp = gBindlessSamplers[NonUniformResourceIndex(iP._SamplerIdx)];
  float2 uv = (float2(iPixel) + 0.5f) / float2(iP._Width, iP._Height);

  float depth = gBindlessTextures[NonUniformResourceIndex(iP._DepthTexIdx)].SampleLevel(samp, uv, 0.0f).r;
  if ( ( depth >= 0.99999f ) || ( iP._LightCount == 0u ) )
  {
    iP._ShadowOut[pixelIdx] = 1.0f;
    return;
  }

  float3 N = normalize(gBindlessTextures[NonUniformResourceIndex(iP._NormalRoughTexIdx)].SampleLevel(samp, uv, 0.0f).xyz);
  float3 worldPos = ReconstructWorldPosFromDepth(uv, depth, iP._InvViewProj);

  GpuLightData light = iP._Lights[0];
  float3 L;
  float3 unusedRad;
  float  maxT;
  EvaluateLightSample(light, worldPos, float2(0.5f, 0.5f), L, unusedRad, maxT);

  if ( dot(N, L) <= 0.0f )
  {
    iP._ShadowOut[pixelIdx] = 0.0f;
    return;
  }

  // Scale ray bias with camera distance so float32 depth reconstruction at 50-300m never self-shadows
  float viewDist   = length(worldPos - iP._CameraPos);
  float normalBias = max(3e-3f, viewDist * 2.5e-3f);
  float rayTMin    = max(1e-3f, viewDist * 5e-4f);
  if ( maxT <= rayTMin )
  {
    iP._ShadowOut[pixelIdx] = 1.0f;
    return;
  }

  Ray shadowRay;
  shadowRay._Origin    = worldPos + N * normalBias;
  shadowRay._TMin      = rayTMin;
  shadowRay._Direction = L;
  shadowRay._TMax      = maxT;

  // Mask 0x01u hits opaque casters (0xFFu) while letting light pass through glass/transparent surfaces (0x02u)
  bool occluded = iTracer.TraceAnyHit(shadowRay, 0x01u);
  iP._ShadowOut[pixelIdx] = occluded ? 0.0f : 1.0f;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridShadowParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(gSceneTlas);
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  RunShadowRay(tracer, p, iTid.xy);
}
