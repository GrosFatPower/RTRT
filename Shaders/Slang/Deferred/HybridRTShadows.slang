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

  GpuVertex *       _Vertices;
  uint *            _Indices;
  GpuLightData *    _Lights;
  uint64_t          _BvhAddr;
  float *           _ShadowOut;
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
  float  maxT;
  if ( light._Type == 2u ) // DistantLight
  {
    float lenSq = dot(light._Position, light._Position);
    L    = ( lenSq > 1e-8f ) ? ( light._Position * rsqrt(lenSq) ) : float3(0.0f, 1.0f, 0.0f);
    maxT = 1e20f;
  }
  else
  {
    float3 toLight = light._Position - worldPos;
    float  dist    = length(toLight);
    if ( dist < 1e-4f )
    {
      iP._ShadowOut[pixelIdx] = 1.0f;
      return;
    }
    L    = toLight / dist;
    maxT = max(dist - 3e-3f, 1e-4f);
  }

  if ( dot(N, L) <= 0.0f )
  {
    iP._ShadowOut[pixelIdx] = 0.0f;
    return;
  }

  Ray shadowRay;
  shadowRay._Origin    = worldPos + N * 2e-3f;
  shadowRay._TMin      = 1e-4f;
  shadowRay._Direction = L;
  shadowRay._TMax      = maxT;

  bool occluded = iTracer.TraceAnyHit(shadowRay, 0xFFu);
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
