// Hybrid RT Diffuse GI + Specular Reflections Compute Pass (Dual-Compiled)
// Traces 1-bounce cosine GI and specular reflection rays from G-Buffer primary hits.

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

  uint64_t          _VerticesAddr;
  uint64_t          _IndicesAddr;
  uint64_t          _InstancesAddr;
  uint64_t          _MaterialsAddr;
  uint64_t          _LightsAddr;
  uint64_t          _BvhAddr;
  uint64_t          _DiffuseGiOutAddr;
  uint64_t          _SpecularReflOutAddr;
  uint              _GiSamplesPerPixel;
  uint              _DisableReflections;
  uint              _Pad1;
  uint              _Pad2;

  property GpuVertex *       _Vertices        { get { return (GpuVertex *)_VerticesAddr; } }
  property uint *            _Indices         { get { return (uint *)_IndicesAddr; } }
  property GpuInstanceData * _Instances       { get { return (GpuInstanceData *)_InstancesAddr; } }
  property GpuMaterialData * _Materials       { get { return (GpuMaterialData *)_MaterialsAddr; } }
  property GpuLightData *    _Lights          { get { return (GpuLightData *)_LightsAddr; } }
  property float4 *          _DiffuseGiOut    { get { return (float4 *)_DiffuseGiOutAddr; } }
  property float4 *          _SpecularReflOut { get { return (float4 *)_SpecularReflOutAddr; } }
};

struct HybridGiReflPush
{
  HybridGiReflParamsGpu * _Params;
};

[[vk::push_constant]]
HybridGiReflPush gPush;

float3 ShadeSecondaryHit<T : IRayTracer>( T iTracer, HybridGiReflParamsGpu iP, Ray iRay, float iPrimaryRoughness, out float oHitDist )
{
  // Trace opaque geometry (0x01u) so reflections see through glass windows out to the skybox
  RayHit hit = iTracer.TraceClosest(iRay, 0x01u);
  if ( !hit._Hit )
  {
    oHitDist = 0.0f;
    if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
    {
      SamplerState envSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
      Texture2D    envTex  = GetBindlessTexture(iP._EnvMapTexIdx);
      uint envW, envH, envMips;
      envTex.GetDimensions(0, envW, envH, envMips);
      float maxMip = max(float(envMips) - 1.0f, 0.0f);
      float envLod = clamp(iPrimaryRoughness * max(maxMip - 2.0f, 0.0f), 0.0f, maxMip);
      float2 eqUv  = DirectionToEquirectUv(iRay._Direction, iP._SkyRotationRad);
      return min(envTex.SampleLevel(envSamp, eqUv, envLod).rgb, float3(64.0f));
    }
    return iP._BackgroundColor;
  }

  oHitDist = hit._T;
  HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
  GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
  float3 albedo = mat._Albedo;
  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
    albedo *= SrgbToLinear(GetBindlessTexture(mat._BaseColorTexIdx).SampleLevel(texSamp, surf._Uv, 2.0f).rgb);
  }

  float3 N = surf._WorldNormal;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
    float3 mapN = GetBindlessTexture(mat._NormalTexIdx).SampleLevel(texSamp, surf._Uv, 2.0f).rgb;
    N = PerturbNormalTBN(N, surf._WorldTangent, surf._WorldBitangent, mapN);
  }
  if ( dot(N, iRay._Direction) > 0.0f )
    N = -N;

  float3 ambient = float3(0.0f);
  if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    Ray skyRay;
    skyRay._Origin    = surf._WorldPos + N * 1e-2f;
    skyRay._TMin      = 1e-3f;
    skyRay._Direction = N;
    skyRay._TMax      = 500.0f;
    if ( !iTracer.TraceAnyHit(skyRay, 0x01u) )
    {
      SamplerState envSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
      Texture2D    envTex  = GetBindlessTexture(iP._EnvMapTexIdx);
      uint envW, envH, envMips;
      envTex.GetDimensions(0, envW, envH, envMips);
      float diffLod = max(float(envMips) - 3.5f, 0.0f);
      float2 ambUv  = DirectionToEquirectUv(N, iP._SkyRotationRad);
      float3 envIrr = min(envTex.SampleLevel(envSamp, ambUv, diffLod).rgb, float3(64.0f));
      ambient = albedo * (1.0f - mat._Metallic) * envIrr;
    }
  }

  float3 col = mat._Emission + ambient;
  float3 V = -iRay._Direction;

  for ( uint li = 0u; li < iP._LightCount; ++li )
  {
    GpuLightData light = iP._Lights[li];
    float3 L;
    float3 rad;
    float  maxShadowT;
    EvaluateLightSample(light, surf._WorldPos, float2(0.5f, 0.5f), L, rad, maxShadowT);
    if ( dot(N, L) > 0.0f )
      col += EvaluateDirectPBR(albedo, mat._Metallic, mat._Roughness, N, V, L, rad);
  }
  return col;
}

float3 ShadeDiffuseGiHit<T : IRayTracer>( T iTracer, HybridGiReflParamsGpu iP, Ray iRay, out float oSkyVis )
{
  // Trace opaque geometry (0x01u) so sky light passes through glass windows
  RayHit hit = iTracer.TraceClosest(iRay, 0x01u);
  if ( !hit._Hit )
  {
    oSkyVis = 1.0f;
    if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
    {
      SamplerState envSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
      Texture2D    envTex  = GetBindlessTexture(iP._EnvMapTexIdx);
      uint envW, envH, envMips;
      envTex.GetDimensions(0, envW, envH, envMips);
      float maxMip = max(float(envMips) - 1.0f, 0.0f);
      float envLod = min(2.0f, maxMip);
      float2 eqUv  = DirectionToEquirectUv(iRay._Direction, iP._SkyRotationRad);
      return min(envTex.SampleLevel(envSamp, eqUv, envLod).rgb, float3(64.0f));
    }
    return float3(0.0f);
  }

  oSkyVis = 0.0f;
  HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
  GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
  float3 albedo = mat._Albedo;
  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
    albedo *= SrgbToLinear(GetBindlessTexture(mat._BaseColorTexIdx).SampleLevel(texSamp, surf._Uv, 2.0f).rgb);
  }

  float3 N = surf._WorldNormal;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._EnvMapSamplerIdx);
    float3 mapN = GetBindlessTexture(mat._NormalTexIdx).SampleLevel(texSamp, surf._Uv, 2.0f).rgb;
    N = PerturbNormalTBN(N, surf._WorldTangent, surf._WorldBitangent, mapN);
  }
  if ( dot(N, iRay._Direction) > 0.0f )
    N = -N;

  float3 col = mat._Emission;
  float3 V   = -iRay._Direction;

  for ( uint li = 0u; li < iP._LightCount; ++li )
  {
    GpuLightData light = iP._Lights[li];
    float3 L;
    float3 rad;
    float  maxShadowT;
    EvaluateLightSample(light, surf._WorldPos, float2(0.5f, 0.5f), L, rad, maxShadowT);
    if ( dot(N, L) > 0.0f )
      col += EvaluateDirectPBR(albedo, mat._Metallic, mat._Roughness, N, V, L, rad);
  }
  return col;
}

void RunGiRefl<T : IRayTracer>( T iTracer, HybridGiReflParamsGpu iP, uint2 iPixel )
{
  uint pixelIdx = iPixel.y * iP._Width + iPixel.x;
  SamplerState samp = GetBindlessSampler(iP._SamplerIdx);
  float2 uv = (float2(iPixel) + 0.5f) / float2(iP._Width, iP._Height);

  float depth = GetBindlessTexture(iP._DepthTexIdx).SampleLevel(samp, uv, 0.0f).r;
  if ( depth >= 0.99999f )
  {
    iP._DiffuseGiOut[pixelIdx]    = float4(0.0f);
    iP._SpecularReflOut[pixelIdx] = float4(0.0f);
    return;
  }

  float4 nrmRough = GetBindlessTexture(iP._NormalRoughTexIdx).SampleLevel(samp, uv, 0.0f);
  float3 N        = normalize(nrmRough.xyz);
  float  rough    = clamp(nrmRough.w, 0.045f, 1.0f);
  float3 worldPos = ReconstructWorldPosFromDepth(uv, depth, iP._InvViewProj);
  float3 toCam    = iP._CameraPos - worldPos;
  float  viewDist = length(toCam);
  float3 V        = ( viewDist > 1e-5f ) ? ( toCam / viewDist ) : float3(0.0f, 0.0f, 1.0f);

  float normalBias = max(3e-3f, viewDist * 2.5e-3f);
  float rayTMin    = max(1e-3f, viewDist * 5e-4f);

  // 1-bounce cosine-weighted Diffuse GI + Occluded Sky IBL
  // Per-pixel decorrelated Cranley-Patterson shift + R2 quasirandom sequence:
  // gives uniform temporal coverage per pixel without coherent spatial bands that cause DLSS-RR blinking.
  uint giSamples = clamp(iP._GiSamplesPerPixel, 1u, 8u);
  uint pSeed = PcgHash(pixelIdx ^ 0x9E3779B9u);
  float2 cpShift = float2(RngNextFloat(pSeed), RngNextFloat(pSeed));
  uint baseSeq = (iP._FrameIndex & 0xFFFFu) * giSamples;
  float3 giSum     = float3(0.0f);
  float  skyVisSum = 0.0f;
  float  invSamples = 1.0f / float(giSamples);

  for ( uint s = 0u; s < giSamples; ++s )
  {
    float2 xi = frac(R2Sequence(baseSeq + s) + cpShift);
    Ray giRay;
    giRay._Origin    = worldPos + N * normalBias;
    giRay._TMin      = rayTMin;
    giRay._Direction = SampleCosineHemisphere(xi, N);
    giRay._TMax      = 500.0f;

    float sampleSkyVis = 0.0f;
    giSum     += ShadeDiffuseGiHit(iTracer, iP, giRay, sampleSkyVis);
    skyVisSum += sampleSkyVis;
  }

  // Real-time Hybrid Deferred traces crisp RT specular reflections for mirror/polished surfaces (rough < 0.18)
  // and crossfades smoothly into pre-filtered rough IBL so semi-rough walls (rough >= 0.20) never show mirror ghosts.
  float3 reflRad     = float3(0.0f);
  float  specHitDist = 0.0f;
  if ( iP._DisableReflections == 0u && rough < 0.18f )
  {
    Ray reflRay;
    reflRay._Origin    = worldPos + N * normalBias;
    reflRay._TMin      = rayTMin;
    reflRay._Direction = normalize(reflect(-V, N));
    reflRay._TMax      = 500.0f;

    float roughWeight = 1.0f - smoothstep(0.04f, 0.18f, rough);
    reflRad = ShadeSecondaryHit(iTracer, iP, reflRay, rough, specHitDist) * roughWeight;
  }

  iP._DiffuseGiOut[pixelIdx]    = float4(giSum * invSamples, skyVisSum * invSamples);
  iP._SpecularReflOut[pixelIdx] = float4(reflRad, specHitDist);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridGiReflParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

#if USE_HW_RAY_QUERY
  HwRayQueryTracer tracer = HwRayQueryTracer(GetSceneTlas());
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  RunGiRefl(tracer, p, iTid.xy);
}
