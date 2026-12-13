// Unified Compute Path Tracer (Dual-Compiled for HwRayQueryTracer AND ComputeBvhTracer)
// Reads shared GpuScene + GpuAccelStruct, writes progressive HDR Radiance + Albedo + Normal AOVs.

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

struct PathTracerParamsGpu
{
  float3 _CameraPos;
  float  _TanHalfFovY;
  float3 _CameraForward;
  float  _Aspect;
  float3 _CameraRight;
  uint   _Width;
  float3 _CameraUp;
  uint   _Height;
  float3 _BackgroundColor;
  uint   _FrameIndex;
  uint   _MaxBounces;
  uint   _SamplesPerFrame;
  uint   _LightCount;
  uint   _DefaultSamplerIdx;

  GpuVertex *       _Vertices;
  uint *            _Indices;
  GpuInstanceData * _Instances;
  GpuMaterialData * _Materials;
  GpuLightData *    _Lights;
  uint64_t          _BvhAddr;

  float4 *          _AccumRadiance;
  float4 *          _AlbedoAov;
  float4 *          _NormalAov;
  uint              _EnvMapTexIdx;
  float             _SkyRotationRad;
};

struct PathTracerPush
{
  PathTracerParamsGpu * _Params;
};

[[vk::push_constant]]
PathTracerPush gPush;

void TracePixel<T : IRayTracer>( T iTracer, PathTracerParamsGpu iP, uint2 iPixel )
{
  uint pixelIdx = iPixel.y * iP._Width + iPixel.x;
  uint rng = PcgHash(pixelIdx ^ PcgHash(iP._FrameIndex * 1664525u + 1013904223u));

  float3 totalRadiance = float3(0.0f);
  float3 primaryAlbedo = float3(0.0f);
  float3 primaryNormal = float3(0.0f, 0.0f, 1.0f);

  for ( uint s = 0u; s < iP._SamplesPerFrame; ++s )
  {
    float jx = RngNextFloat(rng);
    float jy = RngNextFloat(rng);
    float2 uv = (float2(iPixel) + float2(jx, jy)) / float2(iP._Width, iP._Height);
    float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);

    Ray ray;
    ray._Origin    = iP._CameraPos;
    ray._TMin      = 1e-4f;
    ray._Direction = normalize(iP._CameraForward
      + iP._CameraRight * (ndc.x * iP._Aspect * iP._TanHalfFovY)
      + iP._CameraUp    * (ndc.y * iP._TanHalfFovY));
    ray._TMax      = 1e30f;

    float3 throughput = float3(1.0f);
    float3 radiance   = float3(0.0f);

    for ( uint bounce = 0u; bounce <= iP._MaxBounces; ++bounce )
    {
      RayHit hit = iTracer.TraceClosest(ray, 0xFFu);
      if ( !hit._Hit )
      {
        float3 envRad = iP._BackgroundColor;
        if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
        {
          SamplerState envSamp = gBindlessSamplers[NonUniformResourceIndex(iP._DefaultSamplerIdx)];
          float2 eqUv = DirectionToEquirectUv(ray._Direction, iP._SkyRotationRad);
          envRad = gBindlessTextures[NonUniformResourceIndex(iP._EnvMapTexIdx)].SampleLevel(envSamp, eqUv, 0.0f).rgb;
        }
        radiance += throughput * envRad;
        if ( ( bounce == 0u ) && ( s == 0u ) )
        {
          primaryAlbedo = clamp(envRad, float3(0.0f), float3(1.0f));
          primaryNormal = -ray._Direction;
        }
        break;
      }

      HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
      GpuMaterialData mat = iP._Materials[surf._MaterialIndex];

      float3 albedo    = mat._Albedo;
      float  metallic  = mat._Metallic;
      float  roughness = clamp(mat._Roughness, 0.045f, 1.0f);
      float3 emission  = mat._Emission;

      if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
      {
        albedo *= gBindlessTextures[NonUniformResourceIndex(mat._BaseColorTexIdx)]
          .SampleLevel(gBindlessSamplers[NonUniformResourceIndex(iP._DefaultSamplerIdx)], surf._Uv, 0.0f).rgb;
      }

      float3 N = surf._WorldNormal;
      if ( dot(N, ray._Direction) > 0.0f )
        N = -N;

      if ( ( bounce == 0u ) && ( s == 0u ) )
      {
        primaryAlbedo = albedo;
        primaryNormal = N;
      }

      radiance += throughput * emission;

      // Next Event Estimation (direct lighting with shadow ray)
      float3 V = -ray._Direction;
      for ( uint li = 0u; li < iP._LightCount; ++li )
      {
        GpuLightData light = iP._Lights[li];
        float3 L;
        float3 lightRad;
        float  maxShadowT;
        if ( light._Type == 2u ) // DistantLight
        {
          float lenSq = dot(light._Position, light._Position);
          L          = ( lenSq > 1e-8f ) ? ( light._Position * rsqrt(lenSq) ) : float3(0.0f, 1.0f, 0.0f);
          lightRad   = light._Emission * light._Intensity;
          maxShadowT = 1e20f;
        }
        else
        {
          float3 toLight = light._Position - surf._WorldPos;
          float  distSq  = max(dot(toLight, toLight), 1e-4f);
          float  dist    = sqrt(distSq);
          L          = toLight / dist;
          lightRad   = light._Emission * light._Intensity / distSq;
          maxShadowT = max(dist - 2e-3f, 1e-4f);
        }

        float NdotL = dot(N, L);
        if ( NdotL > 0.0f )
        {
          Ray shadowRay;
          shadowRay._Origin    = surf._WorldPos + N * 1e-3f;
          shadowRay._TMin      = 1e-4f;
          shadowRay._Direction = L;
          shadowRay._TMax      = maxShadowT;

          if ( !iTracer.TraceAnyHit(shadowRay, 0xFFu) )
          {
            radiance += throughput * EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, lightRad);
          }
        }
      }

      if ( bounce == iP._MaxBounces )
        break;

      // Russian roulette after bounce 2
      if ( bounce >= 2u )
      {
        float pSurvive = clamp(max(throughput.x, max(throughput.y, throughput.z)), 0.05f, 0.95f);
        if ( RngNextFloat(rng) > pSurvive )
          break;
        throughput /= pSurvive;
      }

      // Cosine-weighted diffuse / metallic reflection bounce
      float2 xi = float2(RngNextFloat(rng), RngNextFloat(rng));
      float3 nextDir = SampleCosineHemisphere(xi, N);
      throughput *= albedo * (1.0f - metallic * 0.5f);

      ray._Origin    = surf._WorldPos + N * 1e-3f;
      ray._TMin      = 1e-4f;
      ray._Direction = nextDir;
      ray._TMax      = 1e30f;
    }

    totalRadiance += radiance;
  }

  float3 sampleRad = totalRadiance / float(max(iP._SamplesPerFrame, 1u));

  if ( iP._FrameIndex == 0u )
  {
    iP._AccumRadiance[pixelIdx] = float4(sampleRad, 1.0f);
    iP._AlbedoAov[pixelIdx]     = float4(primaryAlbedo, 1.0f);
    iP._NormalAov[pixelIdx]     = float4(primaryNormal, 1.0f);
  }
  else
  {
    float weight = 1.0f / float(iP._FrameIndex + 1u);
    float3 prev = iP._AccumRadiance[pixelIdx].rgb;
    iP._AccumRadiance[pixelIdx] = float4(lerp(prev, sampleRad, weight), 1.0f);
  }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  PathTracerParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(gSceneTlas);
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  TracePixel(tracer, p, iTid.xy);
}
