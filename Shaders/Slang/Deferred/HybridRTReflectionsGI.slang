// Hybrid RT Diffuse GI + Specular Reflections Compute Pass (Dual-Compiled)
// Traces 1-bounce cosine GI and specular reflection rays from G-Buffer primary hits.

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

struct HybridGiReflParamsGpu
{
  float4x4          _InvViewProj;
  float3            _CameraPos;
  uint              _Width;
  float3            _BackgroundColor;
  uint              _Height;
  uint              _DepthTexIdx;
  uint              _NormalRoughTexIdx;
  uint              _SamplerIdx;
  uint              _LightCount;
  uint              _FrameIndex;
  uint              _EnvMapTexIdx;
  uint              _EnvMapSamplerIdx;
  float             _SkyRotationRad;

  GpuVertex *       _Vertices;
  uint *            _Indices;
  GpuInstanceData * _Instances;
  GpuMaterialData * _Materials;
  GpuLightData *    _Lights;
  uint64_t          _BvhAddr;
  float4 *          _DiffuseGiOut;
  float4 *          _SpecularReflOut;
};

struct HybridGiReflPush
{
  HybridGiReflParamsGpu * _Params;
};

[[vk::push_constant]]
HybridGiReflPush gPush;

float3 ShadeSecondaryHit<T : IRayTracer>( T iTracer, HybridGiReflParamsGpu iP, Ray iRay )
{
  RayHit hit = iTracer.TraceClosest(iRay, 0xFFu);
  if ( !hit._Hit )
  {
    if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
    {
      SamplerState envSamp = gBindlessSamplers[NonUniformResourceIndex(iP._EnvMapSamplerIdx)];
      float2 eqUv = DirectionToEquirectUv(iRay._Direction, iP._SkyRotationRad);
      return min(gBindlessTextures[NonUniformResourceIndex(iP._EnvMapTexIdx)].SampleLevel(envSamp, eqUv, 0.0f).rgb, float3(16.0f));
    }
    return iP._BackgroundColor;
  }

  HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
  GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
  float3 N = surf._WorldNormal;
  if ( dot(N, iRay._Direction) > 0.0f )
    N = -N;

  float3 col = mat._Emission + mat._Albedo * 0.04f;
  float3 V = -iRay._Direction;

  for ( uint li = 0u; li < iP._LightCount; ++li )
  {
    GpuLightData light = iP._Lights[li];
    float3 L;
    float3 rad;
    if ( light._Type == 2u )
    {
      float lenSq = dot(light._Position, light._Position);
      L   = ( lenSq > 1e-8f ) ? ( light._Position * rsqrt(lenSq) ) : float3(0.0f, 1.0f, 0.0f);
      rad = light._Emission * light._Intensity;
    }
    else
    {
      float3 toLight = light._Position - surf._WorldPos;
      float  distSq  = max(dot(toLight, toLight), 1e-4f);
      float  dist    = sqrt(distSq);
      L   = toLight / dist;
      rad = light._Emission * light._Intensity / distSq;
    }
    if ( dot(N, L) > 0.0f )
      col += EvaluateDirectPBR(mat._Albedo, mat._Metallic, mat._Roughness, N, V, L, rad);
  }
  return col;
}

void RunGiRefl<T : IRayTracer>( T iTracer, HybridGiReflParamsGpu iP, uint2 iPixel )
{
  uint pixelIdx = iPixel.y * iP._Width + iPixel.x;
  SamplerState samp = gBindlessSamplers[NonUniformResourceIndex(iP._SamplerIdx)];
  float2 uv = (float2(iPixel) + 0.5f) / float2(iP._Width, iP._Height);

  float depth = gBindlessTextures[NonUniformResourceIndex(iP._DepthTexIdx)].SampleLevel(samp, uv, 0.0f).r;
  if ( depth >= 0.99999f )
  {
    iP._DiffuseGiOut[pixelIdx]    = float4(0.0f);
    iP._SpecularReflOut[pixelIdx] = float4(0.0f);
    return;
  }

  float4 nrmRough = gBindlessTextures[NonUniformResourceIndex(iP._NormalRoughTexIdx)].SampleLevel(samp, uv, 0.0f);
  float3 N        = normalize(nrmRough.xyz);
  float  rough    = clamp(nrmRough.w, 0.045f, 1.0f);
  float3 worldPos = ReconstructWorldPosFromDepth(uv, depth, iP._InvViewProj);
  float3 V        = normalize(iP._CameraPos - worldPos);

  uint rng = PcgHash(pixelIdx ^ PcgHash(iP._FrameIndex * 2654435761u + 97u));
  float2 xi = float2(RngNextFloat(rng), RngNextFloat(rng));

  // 1-bounce cosine-weighted Diffuse GI
  Ray giRay;
  giRay._Origin    = worldPos + N * 2e-3f;
  giRay._TMin      = 1e-4f;
  giRay._Direction = SampleCosineHemisphere(xi, N);
  giRay._TMax      = 100.0f;
  float3 giRad = ShadeSecondaryHit(iTracer, iP, giRay);

  // 1-bounce Specular Reflection (smooth/metallic surfaces)
  float3 reflRad = float3(0.0f);
  if ( rough < 0.65f )
  {
    Ray reflRay;
    reflRay._Origin    = worldPos + N * 2e-3f;
    reflRay._TMin      = 1e-4f;
    reflRay._Direction = normalize(reflect(-V, N));
    reflRay._TMax      = 100.0f;
    reflRad = ShadeSecondaryHit(iTracer, iP, reflRay) * (1.0f - rough);
  }

  iP._DiffuseGiOut[pixelIdx]    = float4(giRad, 1.0f);
  iP._SpecularReflOut[pixelIdx] = float4(reflRad, 1.0f);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridGiReflParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(gSceneTlas);
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  RunGiRefl(tracer, p, iTid.xy);
}
