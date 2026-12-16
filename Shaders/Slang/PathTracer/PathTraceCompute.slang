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
  uint              _Orthographic;
  float             _OrthoHeight;
  uint              _Pad0;
  uint              _Pad1;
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
    ray._TMin = 1e-4f;
    ray._TMax = 1e30f;
    if ( iP._Orthographic != 0u )
    {
      float halfH = iP._OrthoHeight * 0.5f;
      float halfW = halfH * iP._Aspect;
      ray._Origin    = iP._CameraPos + iP._CameraRight * (ndc.x * halfW) + iP._CameraUp * (ndc.y * halfH);
      ray._Direction = normalize(iP._CameraForward);
    }
    else
    {
      ray._Origin    = iP._CameraPos;
      ray._Direction = normalize(iP._CameraForward
        + iP._CameraRight * (ndc.x * iP._Aspect * iP._TanHalfFovY)
        + iP._CameraUp    * (ndc.y * iP._TanHalfFovY));
    }

    float3 throughput          = float3(1.0f);
    float3 radiance            = float3(0.0f);
    float  prevBounceRoughness = 0.0f;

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
          // Primary rays and sharp mirror/glass bounces sample mip 0; rough/diffuse bounces sample pre-filtered
          // mip levels to eliminate single-pixel HDR sun fireflies and double-sun energy spikes under OIDN.
          float envLod = ( bounce == 0u ) ? 0.0f : clamp(prevBounceRoughness * 6.0f, 0.0f, 6.0f);
          envRad = gBindlessTextures[NonUniformResourceIndex(iP._EnvMapTexIdx)].SampleLevel(envSamp, eqUv, envLod).rgb;
        }

        float3 envContrib = throughput * envRad;
        if ( bounce > 0u )
        {
          float envLum = dot(envContrib, float3(0.2126f, 0.7152f, 0.0722f));
          const float kMaxIndirectLum = 10.0f;
          if ( envLum > kMaxIndirectLum )
            envContrib *= (kMaxIndirectLum / envLum);
        }
        radiance += envContrib;

        if ( ( bounce == 0u ) && ( s == 0u ) )
        {
          primaryAlbedo = float3(1.0f);
          primaryNormal = -ray._Direction;
        }
        break;
      }

      HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
      GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
      SamplerState defSamp = gBindlessSamplers[NonUniformResourceIndex(iP._DefaultSamplerIdx)];

      float3 albedo    = mat._Albedo;
      float  alpha     = saturate(mat._Opacity);
      float  metallic  = saturate(mat._Metallic);
      float  roughness = clamp(mat._Roughness, 0.03f, 1.0f);
      float3 emission  = mat._Emission;
      float  specTrans = saturate(mat._SpecTrans);

      if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
      {
        float4 tc = gBindlessTextures[NonUniformResourceIndex(mat._BaseColorTexIdx)]
          .SampleLevel(defSamp, surf._Uv, 0.0f);
        albedo *= SrgbToLinear(tc.rgb);
        alpha  *= saturate(tc.a);
      }

      // Alpha-masked cutout pass-through
      if ( ( mat._AlphaMode == 2u ) && ( alpha < max(mat._AlphaCutoff, 0.05f) ) )
      {
        ray._Origin = surf._WorldPos + ray._Direction * 2e-3f;
        ray._TMin   = 1e-4f;
        ray._TMax   = 1e30f;
        continue;
      }

      if ( mat._MetalRoughTexIdx != 0xFFFFFFFFu )
      {
        float4 mr = gBindlessTextures[NonUniformResourceIndex(mat._MetalRoughTexIdx)]
          .SampleLevel(defSamp, surf._Uv, 0.0f);
        roughness = clamp(roughness * mr.g, 0.03f, 1.0f);
        metallic  = saturate(metallic * mr.b);
      }

      if ( mat._EmissionTexIdx != 0xFFFFFFFFu )
      {
        emission *= SrgbToLinear(gBindlessTextures[NonUniformResourceIndex(mat._EmissionTexIdx)]
          .SampleLevel(defSamp, surf._Uv, 0.0f).rgb);
      }

      bool frontFace = ( dot(surf._WorldNormal, ray._Direction) < 0.0f );
      float3 N = surf._WorldNormal;
      if ( mat._NormalTexIdx != 0xFFFFFFFFu )
      {
        float3 mapN = gBindlessTextures[NonUniformResourceIndex(mat._NormalTexIdx)]
          .SampleLevel(defSamp, surf._Uv, 0.0f).xyz;
        N = PerturbNormalTBN(N, surf._WorldTangent, surf._WorldBitangent, mapN);
      }
      if ( !frontFace )
        N = -N;
      if ( dot(N, -ray._Direction) < 0.02f )
      {
        float3 geomN = frontFace ? surf._GeomNormal : -surf._GeomNormal;
        N = normalize(lerp(N, geomN, 0.5f));
      }

      if ( ( bounce == 0u ) && ( s == 0u ) )
      {
        // Guide albedo floor & glossy blend (matches legacy fragment_PathTracer.glsl so OIDN demodulation
        // never amplifies specular highlights on dark surfaces)
        float  nonDiffuse  = saturate(max(specTrans, (1.0f - roughness) * (1.0f - 0.5f * metallic)));
        float3 guideAlbedo = lerp(albedo, float3(1.0f), nonDiffuse * 0.5f);
        if ( dot(emission, emission) > 1e-6f )
          guideAlbedo = float3(1.0f);
        primaryAlbedo = max(guideAlbedo, float3(0.04f));
        primaryNormal = N;
      }

      radiance += throughput * emission;

      // Stochastic alpha-blend transparency pass-through (e.g. translucent board, decals, water)
      if ( ( specTrans <= 0.01f ) && ( alpha < 0.995f ) )
      {
        float ior    = max(mat._IOR, 1.0f);
        float dielF0 = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
        float fRefl  = dielF0 + (1.0f - dielF0) * pow(saturate(1.0f - max(dot(N, -ray._Direction), 0.0f)), 5.0f);
        float passThroughProb = saturate((1.0f - alpha) * (1.0f - fRefl));
        if ( RngNextFloat(rng) < passThroughProb )
        {
          ray._Origin = surf._WorldPos + ray._Direction * 2e-3f;
          ray._TMin   = 1e-4f;
          ray._TMax   = 1e30f;
          continue;
        }
      }

      // Next Event Estimation (direct lighting with opaque-mask 0x01u shadow ray + soft area light sampling)
      float3 V = -ray._Direction;
      if ( specTrans < 0.98f )
      {
        float directWeight = 1.0f - specTrans;
        for ( uint li = 0u; li < iP._LightCount; ++li )
        {
          GpuLightData light = iP._Lights[li];
          float2 lightXi = float2(RngNextFloat(rng), RngNextFloat(rng));
          float3 L;
          float3 lightRad;
          float  maxShadowT;
          EvaluateLightSample(light, surf._WorldPos, lightXi, L, lightRad, maxShadowT);

          float NdotL = dot(N, L);
          if ( NdotL > 0.0f )
          {
            Ray shadowRay;
            shadowRay._Origin    = surf._WorldPos + N * 2e-3f;
            shadowRay._TMin      = 1e-4f;
            shadowRay._Direction = L;
            shadowRay._TMax      = maxShadowT;

            // Mask 0x01u lets sunlight / window quad lights pass cleanly through glass panes (0x02u)
            if ( !iTracer.TraceAnyHit(shadowRay, 0x01u) )
            {
              float3 directContrib = throughput * EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, lightRad) * directWeight;
              if ( bounce > 0u )
              {
                float dirLum = dot(directContrib, float3(0.2126f, 0.7152f, 0.0722f));
                const float kMaxIndirectLum = 10.0f;
                if ( dirLum > kMaxIndirectLum )
                  directContrib *= (kMaxIndirectLum / dirLum);
              }
              radiance += directContrib;
            }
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

      float2 xi = float2(RngNextFloat(rng), RngNextFloat(rng));

      // 1. Dielectric Transmission / Glass BSDF (Fresnel reflection + Snell refraction)
      if ( specTrans > 0.01f )
      {
        float ior       = max(mat._IOR, 1.01f);
        float eta       = frontFace ? (1.0f / ior) : ior;
        float3 H        = normalize(N + (roughness * roughness) * SampleCosineHemisphere(xi, N));
        float cosTheta  = min(max(dot(-ray._Direction, H), 0.0f), 1.0f);
        float sinTheta2 = max(0.0f, 1.0f - cosTheta * cosTheta);
        bool  tir       = (eta * eta * sinTheta2) > 1.0f;

        float r0    = (1.0f - ior) / (1.0f + ior);
        r0          = r0 * r0;
        float fDiel = r0 + (1.0f - r0) * pow(1.0f - cosTheta, 5.0f);
        float pRefl = tir ? 1.0f : lerp(1.0f - specTrans, 1.0f, fDiel);

        if ( RngNextFloat(rng) < pRefl )
        {
          float3 reflDir = normalize(reflect(ray._Direction, H));
          if ( dot(reflDir, N) <= 1e-4f )
            reflDir = normalize(reflect(ray._Direction, N));
          ray._Origin    = surf._WorldPos + N * 2e-3f;
          ray._Direction = reflDir;
        }
        else
        {
          float3 refrDir = refract(ray._Direction, H, eta);
          if ( dot(refrDir, refrDir) < 1e-6f )
            refrDir = ray._Direction;
          ray._Origin    = surf._WorldPos - N * 2e-3f;
          ray._Direction = normalize(refrDir);
          throughput    *= lerp(float3(1.0f), albedo, 0.9f);
        }
        prevBounceRoughness = roughness;
        ray._TMin           = 1e-4f;
        ray._TMax           = 1e30f;
        continue;
      }

      // 2. Opaque / Translucent Conductor + Dielectric Glossy Specular vs. Cosine Diffuse BSDF
      float  ior    = max(mat._IOR, 1.0f);
      float  dielF0 = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
      float3 F0     = lerp(float3(dielF0), albedo, metallic);
      float3 F90    = saturate(50.0f * F0);
      float3 F      = F0 + (F90 - F0) * pow(saturate(1.0f - max(dot(N, V), 0.0f)), 5.0f);

      float3 diffAlbedo = albedo * (1.0f - metallic) * (float3(1.0f) - F);
      float  specW      = max(F.x, max(F.y, F.z));
      float  diffW      = max(diffAlbedo.x, max(diffAlbedo.y, diffAlbedo.z));
      float  totalW     = specW + diffW;
      if ( totalW <= 1e-6f )
        break;

      float specProb = specW / totalW;

      if ( RngNextFloat(rng) < specProb )
      {
        float3 reflDir = normalize(reflect(ray._Direction, N));
        float3 nextDir = normalize(reflDir + (roughness * roughness) * SampleCosineHemisphere(xi, reflDir));
        if ( dot(nextDir, N) <= 1e-4f )
          nextDir = reflDir;

        throughput          *= F / max(specProb, 1e-6f);
        prevBounceRoughness  = roughness;
        ray._Origin          = surf._WorldPos + N * 2e-3f;
        ray._Direction       = nextDir;
      }
      else
      {
        float3 nextDir       = SampleCosineHemisphere(xi, N);
        throughput          *= diffAlbedo / max(1.0f - specProb, 1e-6f);
        prevBounceRoughness  = 1.0f;
        ray._Origin          = surf._WorldPos + N * 2e-3f;
        ray._Direction       = nextDir;
      }
      ray._TMin = 1e-4f;
      ray._TMax = 1e30f;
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
