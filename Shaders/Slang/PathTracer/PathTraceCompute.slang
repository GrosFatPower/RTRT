// Unified Compute Path Tracer (Dual-Compiled for HwRayQueryTracer AND ComputeBvhTracer)
// Reads shared GpuScene + GpuAccelStruct, writes progressive HDR Radiance + Albedo + Normal AOVs.

import Bindless;
import GpuScene;
import PBR;
import Sampling;
import RayTracing;
import SkyAtmosphereCommon;
#if USE_HW_RAY_QUERY
import HwRayQueryTracer;
#else
import ComputeBvhTracer;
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

  uint64_t          _VerticesAddr;
  uint64_t          _IndicesAddr;
  uint64_t          _InstancesAddr;
  uint64_t          _MaterialsAddr;
  uint64_t          _LightsAddr;
  uint64_t          _BvhAddr;

  uint64_t          _AccumRadianceAddr;
  uint64_t          _AlbedoAovAddr;
  uint64_t          _NormalAovAddr;
  uint              _EnvMapTexIdx;
  float             _SkyRotationRad;
  uint              _Orthographic;
  float             _OrthoHeight;
  uint              _EnvMapCdfTexIdx;
  uint              _ShowLights;

  float3            _PrevCameraPos;
  float             _PrevTanHalfFovY;
  float3            _PrevCameraForward;
  float             _PrevAspect;
  float3            _PrevCameraRight;
  uint              _PrevOrthographic;
  float3            _PrevCameraUp;
  float             _PrevOrthoHeight;

  uint64_t          _PrevAccumRadianceAddr;
  uint64_t          _PrevNormalAovAddr;
  uint64_t          _PrevWorldPosAovAddr;
  uint64_t          _WorldPosAovAddr;

  uint              _TemporalReprojection;
  uint              _TemporalMaxHistory;
  uint              _HasValidHistory;
  uint              _SceneStatic;

  uint              _RngFrameIndex;
  uint              _DlssActive;
  float             _DlssJitterX;
  float             _DlssJitterY;

  uint64_t          _DlssGuide0Addr;
  uint64_t          _DlssGuide1Addr;

  float             _CameraNear;
  float             _CameraFar;
  uint64_t          _SkyParamsAddr;

  uint              _OceanHasWater;
  uint              _OceanNormFoamTexIdx0;
  uint              _OceanNormFoamTexIdx1;
  uint              _OceanRepeatSamplerIdx;

  float             _OceanPatchSize0;
  float             _OceanPatchSize1;
  float             _OceanTime;
  float             _OceanRoughness;

  float3            _OceanShallowColor;
  float             _OceanIOR;

  float3            _OceanDeepColor;
  float             _OceanFoamThreshold;

  float3            _OceanAbsorption;
  float             _OceanFoamShoreDepth;

  float             _OceanDepthFade;
  float             _OceanPad0;
  float             _OceanPad1;
  float             _OceanPad2;

  property GpuVertex *       _Vertices          { get { return (GpuVertex *)_VerticesAddr; } }
  property uint *            _Indices           { get { return (uint *)_IndicesAddr; } }
  property GpuInstanceData * _Instances         { get { return (GpuInstanceData *)_InstancesAddr; } }
  property GpuMaterialData * _Materials         { get { return (GpuMaterialData *)_MaterialsAddr; } }
  property GpuLightData *    _Lights            { get { return (GpuLightData *)_LightsAddr; } }
  property float4 *          _AccumRadiance     { get { return (float4 *)_AccumRadianceAddr; } }
  property float4 *          _AlbedoAov         { get { return (float4 *)_AlbedoAovAddr; } }
  property float4 *          _NormalAov         { get { return (float4 *)_NormalAovAddr; } }
  property float4 *          _PrevAccumRadiance { get { return (float4 *)_PrevAccumRadianceAddr; } }
  property float4 *          _PrevNormalAov     { get { return (float4 *)_PrevNormalAovAddr; } }
  property float4 *          _PrevWorldPosAov   { get { return (float4 *)_PrevWorldPosAovAddr; } }
  property float4 *          _WorldPosAov       { get { return (float4 *)_WorldPosAovAddr; } }
  property float4 *          _DlssGuide0        { get { return (float4 *)_DlssGuide0Addr; } }
  property float4 *          _DlssGuide1        { get { return (float4 *)_DlssGuide1Addr; } }
};

struct PathTracerPush
{
  PathTracerParamsGpu * _Params;
};

[[vk::push_constant]]
PathTracerPush gPush;

float PowerHeuristic( float iPdfA, float iPdfB )
{
  float a2 = iPdfA * iPdfA;
  return a2 / max(a2 + iPdfB * iPdfB, 1e-8f);
}

float OceanHash21( float2 p )
{
  p = frac(p * float2(123.34f, 456.21f));
  p += dot(p, p + 45.32f);
  return frac(p.x * p.y);
}

float OceanValueNoise( float2 p )
{
  float2 i = floor(p);
  float2 f = frac(p);
  float2 u = f * f * (3.0f - 2.0f * f);
  float a = OceanHash21(i + float2(0.0f, 0.0f));
  float b = OceanHash21(i + float2(1.0f, 0.0f));
  float c = OceanHash21(i + float2(0.0f, 1.0f));
  float d = OceanHash21(i + float2(1.0f, 1.0f));
  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float OceanFoamNoise( float2 iWorldXZ, float iTime )
{
  float2 p1 = iWorldXZ * 0.45f + float2(iTime * 0.18f, -iTime * 0.12f);
  float2 p2 = iWorldXZ * 1.15f - float2(iTime * 0.25f,  iTime * 0.21f);
  return 0.65f * OceanValueNoise(p1) + 0.35f * OceanValueNoise(p2);
}

float EnvMapTexelPdf( float2 iUv, Texture2D iEnvTex, uint iEnvW, uint iEnvH, float iTotalWeight )
{
  if ( ( iTotalWeight <= 0.0f ) || ( iEnvW == 0u ) || ( iEnvH == 0u ) )
    return 0.0f;
  int tx = clamp(int(floor(frac(iUv.x) * float(iEnvW))), 0, int(iEnvW) - 1);
  int ty = clamp(int(floor(clamp(iUv.y, 0.0f, 0.999999f) * float(iEnvH))), 0, int(iEnvH) - 1);
  float3 c = iEnvTex.Load(int3(tx, ty, 0)).rgb;
  float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
  float halfRowAngle = kPi / (2.0f * float(iEnvH));
  return (lum / iTotalWeight) * float(iEnvW) / max(4.0f * kPi * sin(halfRowAngle), 1e-8f);
}

float4 SampleEnvMapCdf(
  Texture2D iEnvTex,
  Texture2D iCdfTex,
  uint      iEnvW,
  uint      iEnvH,
  float     iTotalWeight,
  float     iRotationRad,
  float2    iXi,
  out float3 oDir )
{
  float targetY = iXi.x * iTotalWeight;
  int lower = 0;
  int upper = int(iEnvH) - 1;
  while ( lower < upper )
  {
    int mid = (lower + upper) >> 1;
    if ( targetY < iCdfTex.Load(int3(int(iEnvW) - 1, mid, 0)).r )
      upper = mid;
    else
      lower = mid + 1;
  }
  int y = clamp(lower, 0, int(iEnvH) - 1);

  float rowStart = ( y > 0 ) ? iCdfTex.Load(int3(int(iEnvW) - 1, y - 1, 0)).r : 0.0f;
  float rowEnd   = iCdfTex.Load(int3(int(iEnvW) - 1, y, 0)).r;
  float targetX  = lerp(rowStart, rowEnd, iXi.y);

  lower = 0;
  upper = int(iEnvW) - 1;
  while ( lower < upper )
  {
    int mid = (lower + upper) >> 1;
    if ( targetX < iCdfTex.Load(int3(mid, y, 0)).r )
      upper = mid;
    else
      lower = mid + 1;
  }
  int x = clamp(lower, 0, int(iEnvW) - 1);

  float cellStart = ( x > 0 ) ? iCdfTex.Load(int3(x - 1, y, 0)).r : rowStart;
  float cellEnd   = iCdfTex.Load(int3(x, y, 0)).r;
  float subX      = ( cellEnd > cellStart ) ? clamp((targetX - cellStart) / (cellEnd - cellStart), 0.0f, 0.999999f) : 0.5f;
  float subY      = ( rowEnd  > rowStart  ) ? clamp((targetY - rowStart)  / (rowEnd  - rowStart),  0.0f, 0.999999f) : 0.5f;

  float u = (float(x) + subX) / float(iEnvW);
  float theta0   = (float(y) / float(iEnvH)) * kPi;
  float theta1   = (float(y + 1) / float(iEnvH)) * kPi;
  float cosTheta = lerp(cos(theta0), cos(theta1), subY);
  float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
  float phi      = u * (2.0f * kPi) - iRotationRad;
  oDir = normalize(float3(-sinTheta * cos(phi), cosTheta, -sinTheta * sin(phi)));

  float3 col = iEnvTex.Load(int3(x, y, 0)).rgb;
  float lum  = dot(col, float3(0.2126f, 0.7152f, 0.0722f));
  float halfRowAngle = kPi / (2.0f * float(iEnvH));
  float pdf  = (lum / max(iTotalWeight, 1e-8f)) * float(iEnvW) / max(4.0f * kPi * sin(halfRowAngle), 1e-8f);
  return float4(col, pdf);
}

float TraceShadowTransmittance<T : IRayTracer>( T iTracer, PathTracerParamsGpu iP, Ray iShadowRay )
{
  Ray          shadowRay     = iShadowRay;
  float        transmittance = 1.0f;
  SamplerState defSamp       = GetBindlessSampler(iP._DefaultSamplerIdx);

  const uint kMaxShadowSteps = 16u;
  for ( uint step = 0u; step < kMaxShadowSteps; ++step )
  {
    RayHit hit = iTracer.TraceClosest(shadowRay, 0xFFu);
    if ( !hit._Hit )
      return transmittance;

    GpuInstanceData inst = iP._Instances[hit._InstanceIndex];
    if ( ( inst._Flags & 1u ) == 0u )
    {
      shadowRay._TMin = hit._T + max(1e-4f, hit._T * 1e-5f);
      if ( shadowRay._TMin >= shadowRay._TMax )
        return transmittance;
      continue;
    }

    GpuMaterialData mat = iP._Materials[inst._MaterialIndex];
    float specTrans     = saturate(mat._SpecTrans);

    // Fast path: opaque non-transmissive geometry blocks shadow completely
    if ( ( mat._AlphaMode == 0u ) && ( mat._Opacity >= 0.995f ) && ( specTrans <= 0.01f ) )
      return 0.0f;

    float alpha = saturate(mat._Opacity);
    if ( ( mat._AlphaMode != 0u ) && ( mat._BaseColorTexIdx != 0xFFFFFFFFu ) )
    {
      HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
      alpha *= saturate(GetBindlessTexture(mat._BaseColorTexIdx)
        .SampleLevel(defSamp, surf._Uv, 0.0f).a);
    }

    if ( mat._AlphaMode == 2u )
    {
      // Alpha-masked cutout shadow
      if ( alpha >= max(mat._AlphaCutoff, 0.05f) )
        return 0.0f;
    }
    else if ( specTrans > 0.01f )
    {
      // Dielectric glass / water: let direct lighting pass through cleanly
      transmittance *= saturate(lerp(1.0f - alpha, 1.0f, specTrans));
    }
    else
    {
      // Alpha-blended surface (e.g. foliage, decals, translucent panels)
      transmittance *= (1.0f - alpha);
    }

    if ( transmittance <= 1e-3f )
      return 0.0f;

    shadowRay._TMin = hit._T + max(1e-4f, hit._T * 1e-5f);
    if ( shadowRay._TMin >= shadowRay._TMax )
      return transmittance;
  }

  return transmittance;
}

void TracePixel<T : IRayTracer>( T iTracer, PathTracerParamsGpu iP, uint2 iPixel )
{
  uint pixelIdx    = iPixel.y * iP._Width + iPixel.x;
  uint sampleFrame = ( ( iP._TemporalReprojection != 0u ) || ( iP._DlssActive != 0u ) ) ? iP._RngFrameIndex : iP._FrameIndex;
  uint rng         = PcgHash(pixelIdx ^ PcgHash(sampleFrame * 1664525u + 1013904223u));

  float3 totalRadiance      = float3(0.0f);
  float3 primaryAlbedo      = float3(0.0f);
  float3 primaryNormal      = float3(0.0f, 0.0f, 1.0f);
  float  primaryDepth       = 0.0f;
  float3 primaryWorldPos     = float3(0.0f);
  float3 primaryPrevWorldPos = float3(0.0f);
  uint   primaryInstanceId   = 0xFFFFFFFFu;
  float3 primaryRayDir      = float3(0.0f, 0.0f, -1.0f);
  float3 primaryDiffAlbedo  = float3(0.0f);
  float3 primarySpecAlbedo  = float3(0.0f);
  float  primaryRoughness   = 1.0f;
  float  primarySpecHitDist = 0.0f;

  for ( uint s = 0u; s < iP._SamplesPerFrame; ++s )
  {
    float jx = RngNextFloat(rng);
    float jy = RngNextFloat(rng);
    if ( iP._DlssActive != 0u )
    {
      // All primary samples share the exact DLSS sub-pixel offset (0.5 - jitter shifts rendered image by +jitter)
      jx = 0.5f - iP._DlssJitterX;
      jy = 0.5f - iP._DlssJitterY;
    }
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

    if ( s == 0u )
      primaryRayDir = ray._Direction;

    float3 throughput          = float3(1.0f);
    float3 radiance            = float3(0.0f);
    float  prevBounceRoughness = 0.0f;
    float  prevDiffusePdf      = 0.0f;
    bool   prevWasDiffuse      = false;

    uint bounce       = 0u;
    uint passThroughs = 0u;
    const uint kMaxPassThroughs = 16u;
    while ( bounce <= iP._MaxBounces )
    {
      RayHit hit = iTracer.TraceClosest(ray, 0xFFu);

      if ( ( bounce == 0u ) && ( iP._ShowLights != 0u ) && ( iP._LightCount > 0u ) )
      {
        float  maxLightDist = hit._Hit ? hit._T : 1e30f;
        float3 lightCol;
        float  lightDist;
        if ( TraceVisibleLight(iP._Lights, iP._LightCount, ray._Origin, ray._Direction, maxLightDist, lightCol, lightDist) )
        {
          radiance += throughput * lightCol;
          if ( s == 0u )
          {
            primaryAlbedo     = float3(1.0f);
            primaryNormal     = -ray._Direction;
            primaryDepth      = lightDist;
            primaryWorldPos     = ray._Origin + ray._Direction * lightDist;
            primaryPrevWorldPos = primaryWorldPos;
            primaryInstanceId   = 0xFFFFFFFEu;
          }
          break;
        }
      }

      if ( !hit._Hit )
      {
        float3 envRad = iP._BackgroundColor;
        float  misWeight = 1.0f;
        if ( ( bounce == 0u ) && ( iP._SkyParamsAddr != 0u ) )
        {
          SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)iP._SkyParamsAddr)[0];
          envRad = EvaluateSkyRadiance(skyP, ray._Direction, true);
        }
        else if ( iP._EnvMapTexIdx != 0xFFFFFFFFu )
        {
          SamplerState envSamp = GetBindlessSampler(iP._DefaultSamplerIdx);
          Texture2D    envTex  = GetBindlessTexture(iP._EnvMapTexIdx);
          float2 eqUv = DirectionToEquirectUv(ray._Direction, iP._SkyRotationRad);

          bool hasCdf = ( iP._EnvMapCdfTexIdx != 0xFFFFFFFFu );
          if ( ( bounce > 0u ) && prevWasDiffuse && hasCdf )
          {
            Texture2D cdfTex = GetBindlessTexture(iP._EnvMapCdfTexIdx);
            uint envW, envH, envMips;
            envTex.GetDimensions(0, envW, envH, envMips);
            float totalWeight = cdfTex.Load(int3(int(envW) - 1, int(envH) - 1, 0)).r;
            envRad = envTex.SampleLevel(envSamp, eqUv, 0.0f).rgb;
            float envPdf = EnvMapTexelPdf(eqUv, envTex, envW, envH, totalWeight);
            misWeight = PowerHeuristic(prevDiffusePdf, envPdf);
          }
          else
          {
            float envLod = ( bounce == 0u ) ? 0.0f : clamp(prevBounceRoughness * 4.0f, 0.0f, 4.0f);
            envRad = envTex.SampleLevel(envSamp, eqUv, envLod).rgb;
          }
        }

        float3 envContrib = throughput * envRad * misWeight;
        if ( bounce > 0u )
        {
          float envLum = dot(envContrib, float3(0.2126f, 0.7152f, 0.0722f));
          const float kMaxIndirectLum = 35.0f;
          if ( envLum > kMaxIndirectLum )
            envContrib *= (kMaxIndirectLum / envLum);
        }
        radiance += envContrib;

        if ( ( bounce == 0u ) && ( s == 0u ) )
        {
          primaryAlbedo     = float3(1.0f);
          primaryNormal     = -ray._Direction;
          primaryDepth      = 0.0f;
          primaryWorldPos     = float3(0.0f);
          primaryPrevWorldPos = float3(0.0f);
          primaryInstanceId   = 0xFFFFFFFFu;
        }
        break;
      }

      HitSurface surf = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
      GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
      SamplerState defSamp = GetBindlessSampler(iP._DefaultSamplerIdx);

      float3 albedo    = mat._Albedo;
      float  alpha     = saturate(mat._Opacity);
      float  metallic  = saturate(mat._Metallic);
      float  roughness = clamp(mat._Roughness, 0.03f, 1.0f);
      float3 emission  = mat._Emission;
      float  specTrans = saturate(mat._SpecTrans);

      if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
      {
        float4 tc = GetBindlessTexture(mat._BaseColorTexIdx)
          .SampleLevel(defSamp, surf._Uv, 0.0f);
        albedo *= SrgbToLinear(tc.rgb);
        if ( mat._AlphaMode != 0u )
          alpha *= saturate(tc.a);
      }

      // Alpha-masked cutout pass-through (does not consume a bounce or overwrite primary AOVs)
      if ( ( mat._AlphaMode == 2u ) && ( alpha < max(mat._AlphaCutoff, 0.05f) ) )
      {
        if ( passThroughs < kMaxPassThroughs )
        {
          ++passThroughs;
          ray._TMin = hit._T + max(1e-4f, hit._T * 1e-5f);
          continue;
        }
        break;
      }

      if ( mat._MetalRoughTexIdx != 0xFFFFFFFFu )
      {
        float4 mr = GetBindlessTexture(mat._MetalRoughTexIdx)
          .SampleLevel(defSamp, surf._Uv, 0.0f);
        roughness = clamp(roughness * mr.g, 0.03f, 1.0f);
        metallic  = saturate(metallic * mr.b);
      }

      if ( mat._EmissionTexIdx != 0xFFFFFFFFu )
      {
        emission *= SrgbToLinear(GetBindlessTexture(mat._EmissionTexIdx)
          .SampleLevel(defSamp, surf._Uv, 0.0f).rgb);
      }

      bool frontFace = ( dot(surf._WorldNormal, ray._Direction) < 0.0f );
      float3 N = surf._WorldNormal;
      if ( mat._NormalTexIdx != 0xFFFFFFFFu )
      {
        float3 mapN = GetBindlessTexture(mat._NormalTexIdx)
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

      // Tessendorf FFT Ocean Water shading on fallback quad (zero BVH rebuilds)
      bool isOceanWater = ( iP._OceanHasWater != 0u )
        && ( ( iP._Instances[hit._InstanceIndex]._Flags & 8u ) != 0u );
      if ( isOceanWater )
      {
        SamplerState oceanSamp = GetBindlessSampler(iP._OceanRepeatSamplerIdx);
        float2 uv0 = surf._WorldPos.xz / max(iP._OceanPatchSize0, 1.0f);
        float2 uv1 = surf._WorldPos.xz / max(iP._OceanPatchSize1, 1.0f);
        float4 nf0 = GetBindlessTexture(iP._OceanNormFoamTexIdx0).SampleLevel(oceanSamp, uv0, 0.0f);
        float4 nf1 = GetBindlessTexture(iP._OceanNormFoamTexIdx1).SampleLevel(oceanSamp, uv1, 0.0f);

        float  waterDepth   = 12.0f;
        float3 seabedAlbedo = iP._OceanDeepColor;
        if ( bounce == 0u )
        {
          Ray depthRay;
          depthRay._Origin    = surf._WorldPos - float3(0.0f, 0.005f, 0.0f);
          depthRay._Direction = float3(0.0f, -1.0f, 0.0f);
          depthRay._TMin      = 1e-4f;
          depthRay._TMax      = 500.0f;
          RayHit bedHit = iTracer.TraceClosest(depthRay, 0xFFu);
          if ( bedHit._Hit )
          {
            waterDepth = max(0.0f, bedHit._T);
            HitSurface bedSurf = EvaluateHitSurface(bedHit, iP._Vertices, iP._Indices, iP._Instances);
            GpuMaterialData bedMat = iP._Materials[bedSurf._MaterialIndex];
            seabedAlbedo = bedMat._Albedo;
            if ( bedMat._BaseColorTexIdx != 0xFFFFFFFFu )
            {
              float3 bedTex = GetBindlessTexture(bedMat._BaseColorTexIdx)
                .SampleLevel(defSamp, bedSurf._Uv, 0.0f).rgb;
              seabedAlbedo *= SrgbToLinear(bedTex);
            }
          }
        }

        float detailFade    = 1.0f - smoothstep(35.0f, 260.0f, hit._T);
        float shoreWaveFade = smoothstep(0.0f, max(iP._OceanDepthFade, 0.05f), waterDepth);

        float3 n0 = ( length(nf0.xyz) > 0.001f ) ? normalize(nf0.xyz) : float3(0.0f, 1.0f, 0.0f);
        float3 n1 = ( length(nf1.xyz) > 0.001f ) ? normalize(nf1.xyz) : float3(0.0f, 1.0f, 0.0f);
        // Slightly amplify XZ wave slope in PathTracer to compensate for flat quad (no vertex displacement)
        const float ptNormalScale = 1.45f;
        float3 combinedN = normalize(float3(
          (n0.x + n1.x * 0.65f * detailFade) * ptNormalScale,
          max(0.05f, n0.y * n1.y),
          (n0.z + n1.z * 0.65f * detailFade) * ptNormalScale
        ));
        N = normalize(lerp(float3(0.0f, 1.0f, 0.0f), combinedN, lerp(0.18f, 1.0f, shoreWaveFade)));
        if ( dot(N, -ray._Direction) < 0.02f )
          N = normalize(N - (-ray._Direction) * (dot(N, -ray._Direction) - 0.02f));

        float jacobian  = ( length(nf0.xyz) > 0.001f ) ? min(nf0.a, 0.65f * nf0.a + 0.35f * nf1.a) : 1.0f;
        float fNoise    = OceanFoamNoise(surf._WorldPos.xz, iP._OceanTime);
        float crestFoam = (1.0f - smoothstep(iP._OceanFoamThreshold - 0.38f, iP._OceanFoamThreshold, jacobian))
                        * smoothstep(0.25f, 0.75f, fNoise) * shoreWaveFade;
        float shoreBand   = 1.0f - smoothstep(0.0f, max(iP._OceanFoamShoreDepth, 0.05f), waterDepth);
        float shoreRipple = 0.5f + 0.5f * sin(waterDepth * 5.5f - iP._OceanTime * 2.4f + fNoise * 3.0f);
        float shoreFoam   = shoreBand * smoothstep(0.22f, 0.72f, fNoise * 0.75f + shoreRipple * 0.35f);
        float foam        = saturate(max(crestFoam, shoreFoam));

        float3 transmittance  = exp(-max(iP._OceanAbsorption, float3(0.001f)) * waterDepth);
        float3 waterBodyColor = lerp(iP._OceanDeepColor, iP._OceanShallowColor, exp(-waterDepth * 0.22f));
        float3 waterBase      = lerp(waterBodyColor, seabedAlbedo * lerp(float3(1.0f), iP._OceanShallowColor + float3(0.5f), 0.25f), transmittance);

        albedo    = lerp(waterBase, float3(0.92f, 0.95f, 0.98f), foam);
        roughness = lerp(clamp(iP._OceanRoughness, 0.02f, 0.5f), 0.80f, foam);
        metallic  = 0.0f;
        alpha     = 1.0f;
        specTrans = 0.0f;
      }

      // Stochastic alpha-blend transparency pass-through (e.g. decals, translucent board)
      // Runs before primary AOV capture and without consuming a bounce so fully transparent
      // texels (alpha == 0) never leave quad boundaries in radiance, denoiser guides, or history.
      if ( ( specTrans <= 0.01f ) && ( alpha < 0.995f ) )
      {
        bool passThrough = ( alpha <= 1e-3f );
        if ( !passThrough )
        {
          float ior             = max(mat._IOR, 1.0f);
          float dielF0          = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
          float fRefl           = dielF0 + (1.0f - dielF0) * pow(saturate(1.0f - max(dot(N, -ray._Direction), 0.0f)), 5.0f);
          float effectiveAlpha  = saturate(lerp(alpha, 1.0f, fRefl * alpha));
          float passThroughProb = 1.0f - effectiveAlpha;
          passThrough = ( RngNextFloat(rng) < passThroughProb );
        }
        if ( passThrough )
        {
          if ( passThroughs < kMaxPassThroughs )
          {
            ++passThroughs;
            ray._TMin = hit._T + max(1e-4f, hit._T * 1e-5f);
            continue;
          }
          break;
        }
      }

      if ( ( bounce == 1u ) && ( s == 0u ) && !prevWasDiffuse && hit._Hit )
        primarySpecHitDist = hit._T;

      if ( ( bounce == 0u ) && ( s == 0u ) )
      {
        // Guide albedo floor & glossy blend (matches legacy fragment_PathTracer.glsl so OIDN demodulation
        // never amplifies specular highlights on dark surfaces)
        float  nonDiffuse  = saturate(max(specTrans, (1.0f - roughness) * (1.0f - 0.5f * metallic)));
        float3 guideAlbedo = lerp(albedo, float3(1.0f), nonDiffuse * 0.5f);
        if ( dot(emission, emission) > 1e-6f )
          guideAlbedo = float3(1.0f);
        primaryAlbedo     = max(guideAlbedo, float3(0.04f));
        primaryNormal     = N;
        primaryDepth      = hit._T;
        primaryWorldPos     = surf._WorldPos;
        primaryPrevWorldPos = surf._PrevWorldPos;
        primaryInstanceId   = hit._InstanceIndex;
        primaryDiffAlbedo = albedo * (1.0f - metallic);
        primarySpecAlbedo = lerp(float3(0.04f), albedo, metallic);
        primaryRoughness  = roughness;
      }

      radiance += throughput * emission;

      // Next Event Estimation (direct lighting with alpha-aware shadow transmittance + soft area light sampling)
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
          EvaluateLightSample(light, surf._WorldPos, lightXi, L, lightRad, maxShadowT, true);

          float NdotL = dot(N, L);
          if ( NdotL > 0.0f )
          {
            float cloudVis = 1.0f;
            if ( ( li == 0u ) && ( iP._SkyParamsAddr != 0u ) && ( light._Type == 2u ) )
            {
              SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)iP._SkyParamsAddr)[0];
              cloudVis = EvaluateCloudShadow(skyP, surf._WorldPos, L);
            }

            if ( cloudVis > 1e-3f )
            {
              Ray shadowRay;
              shadowRay._Origin    = surf._WorldPos + N * 2e-3f;
              shadowRay._TMin      = 1e-4f;
              shadowRay._Direction = L;
              shadowRay._TMax      = maxShadowT;

              float shadowTrans = cloudVis * TraceShadowTransmittance(iTracer, iP, shadowRay);
              if ( shadowTrans > 1e-3f )
              {
                float3 directContrib = throughput * EvaluateDirectPBR(albedo, metallic, roughness, N, V, L, lightRad) * (directWeight * shadowTrans);
                if ( bounce > 0u )
                {
                  float dirLum = dot(directContrib, float3(0.2126f, 0.7152f, 0.0722f));
                  const float kMaxIndirectLum = 35.0f;
                  if ( dirLum > kMaxIndirectLum )
                    directContrib *= (kMaxIndirectLum / dirLum);
                }
                radiance += directContrib;
              }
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
        prevWasDiffuse      = false;
        prevDiffusePdf      = 0.0f;
        ray._TMin           = 1e-4f;
        ray._TMax           = 1e30f;
        ++bounce;
        passThroughs        = 0u;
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

      // Environment Map CDF Importance Sampling (NEE + MIS for diffuse lobe)
      if ( ( iP._EnvMapTexIdx != 0xFFFFFFFFu ) && ( iP._EnvMapCdfTexIdx != 0xFFFFFFFFu ) && ( diffW > 1e-6f ) )
      {
        Texture2D envTex = GetBindlessTexture(iP._EnvMapTexIdx);
        Texture2D cdfTex = GetBindlessTexture(iP._EnvMapCdfTexIdx);
        uint envW, envH, envMips;
        envTex.GetDimensions(0, envW, envH, envMips);
        float totalWeight = cdfTex.Load(int3(int(envW) - 1, int(envH) - 1, 0)).r;
        if ( totalWeight > 0.0f )
        {
          float2 envXi = float2(RngNextFloat(rng), RngNextFloat(rng));
          if ( bounce == 0u )
          {
            // Stratified R2 quasi-Monte Carlo sequence with per-pixel Cranley-Patterson shift
            // for fast, low-variance EnvMap CDF convergence across progressive frames.
            uint pSeed = PcgHash(pixelIdx ^ 0x9E3779B9u);
            float2 cpShift = float2(RngNextFloat(pSeed), RngNextFloat(pSeed));
            float  sampleIdx = float(sampleFrame * max(iP._SamplesPerFrame, 1u) + s);
            envXi = frac(cpShift + sampleIdx * float2(0.7548776662f, 0.5698402910f));
          }
          float3 envDir;
          float4 envColPdf = SampleEnvMapCdf(envTex, cdfTex, envW, envH, totalWeight, iP._SkyRotationRad, envXi, envDir);
          float  NdotL     = dot(N, envDir);
          if ( ( NdotL > 0.0f ) && ( envColPdf.w > 1e-6f ) )
          {
            Ray envShadowRay;
            envShadowRay._Origin    = surf._WorldPos + N * 2e-3f;
            envShadowRay._TMin      = 1e-4f;
            envShadowRay._Direction = envDir;
            envShadowRay._TMax      = 1e30f;

            float envShadowTrans = TraceShadowTransmittance(iTracer, iP, envShadowRay);
            if ( envShadowTrans > 1e-3f )
            {
              float diffPdf   = max((1.0f - specProb) * (NdotL / kPi), 1e-6f);
              float misWeight = PowerHeuristic(envColPdf.w, diffPdf);
              float3 envContrib = throughput * (diffAlbedo / kPi) * NdotL * envColPdf.rgb * ((misWeight * envShadowTrans) / envColPdf.w);
              if ( bounce > 0u )
              {
                float lum = dot(envContrib, float3(0.2126f, 0.7152f, 0.0722f));
                const float kMaxIndirectLum = 35.0f;
                if ( lum > kMaxIndirectLum )
                  envContrib *= (kMaxIndirectLum / lum);
              }
              radiance += envContrib;
            }
          }
        }
      }

      float lobeXi = RngNextFloat(rng);
      if ( bounce == 0u )
      {
        uint lobeSeed  = PcgHash(pixelIdx ^ 0x85EBCA6Bu);
        float sampleIdx = float(sampleFrame * max(iP._SamplesPerFrame, 1u) + s);
        lobeXi = frac(RngNextFloat(lobeSeed) + sampleIdx * 0.61803398875f);
      }

      if ( lobeXi < specProb )
      {
        float3 reflDir = normalize(reflect(ray._Direction, N));
        float3 nextDir = normalize(reflDir + (roughness * roughness) * SampleCosineHemisphere(xi, reflDir));
        if ( dot(nextDir, N) <= 1e-4f )
          nextDir = reflDir;

        throughput          *= F / max(specProb, 1e-6f);
        prevBounceRoughness  = roughness;
        prevWasDiffuse       = false;
        prevDiffusePdf       = 0.0f;
        ray._Origin          = surf._WorldPos + N * 2e-3f;
        ray._Direction       = nextDir;
      }
      else
      {
        float3 nextDir       = SampleCosineHemisphere(xi, N);
        throughput          *= diffAlbedo / max(1.0f - specProb, 1e-6f);
        prevBounceRoughness  = 1.0f;
        prevWasDiffuse       = true;
        prevDiffusePdf       = max((1.0f - specProb) * (dot(N, nextDir) / kPi), 1e-6f);
        ray._Origin          = surf._WorldPos + N * 2e-3f;
        ray._Direction       = nextDir;
      }
      ray._TMin = 1e-4f;
      ray._TMax = 1e30f;
      ++bounce;
      passThroughs = 0u;
    }

    totalRadiance += radiance;
  }

  float3 sampleRad = totalRadiance / float(max(iP._SamplesPerFrame, 1u));

  if ( ( iP._SkyParamsAddr != 0u ) && ( primaryDepth > 0.0f ) && ( primaryDepth < 1e20f ) )
  {
    SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)iP._SkyParamsAddr)[0];
    float2 screenUv = (float2(iPixel) + 0.5f) / float2(float(iP._Width), float(iP._Height));
    float4 ap = EvaluateAerialPerspective(skyP, screenUv, primaryDepth);
    sampleRad = sampleRad * ap.a + ap.rgb;
    float3 toPrimary = primaryWorldPos - iP._CameraPos;
    float4 fog = EvaluateHeightFog(skyP, iP._CameraPos, primaryWorldPos, toPrimary, primaryDepth);
    sampleRad = lerp(sampleRad, fog.rgb, fog.a);
  }

  if ( iP._DlssActive != 0u )
  {
    // Compute unjittered screen-space motion vector (prevUV - curUV) and NDC depth [0, 1] for DLSS.
    // Because primaryWorldPos / primaryRayDir were traced at rayUv = (iPixel + 0.5 - jitter) / size,
    // rayUv is their exact unjittered current-frame UV (so static pixels produce exact 0.0 motion).
    float2 curUv    = (float2(iPixel) + float2(0.5f - iP._DlssJitterX, 0.5f - iP._DlssJitterY))
                    / float2(float(iP._Width), float(iP._Height));
    float2 motionUv = float2(0.0f, 0.0f);
    float  ndcDepth = 1.0f;

    if ( primaryDepth <= 0.0f )
    {
      if ( iP._PrevOrthographic == 0u )
      {
        float zPrev = dot(primaryRayDir, iP._PrevCameraForward);
        if ( zPrev > 1e-4f )
        {
          float ndcX  = dot(primaryRayDir, iP._PrevCameraRight) / (zPrev * iP._PrevAspect * iP._PrevTanHalfFovY);
          float ndcY  = dot(primaryRayDir, iP._PrevCameraUp)    / (zPrev * iP._PrevTanHalfFovY);
          float2 pUv  = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
          motionUv    = pUv - curUv;
        }
      }
    }
    else
    {
      float zCur = max(dot(primaryWorldPos - iP._CameraPos, iP._CameraForward), iP._CameraNear);
      float zN   = max(iP._CameraNear, 1e-3f);
      float zF   = max(iP._CameraFar, zN + 1.0f);
      ndcDepth   = ( iP._Orthographic != 0u )
        ? saturate((zCur - zN) / (zF - zN))
        : saturate((zF * (zCur - zN)) / (zCur * (zF - zN)));

      float3 rel = primaryPrevWorldPos - iP._PrevCameraPos;
      if ( iP._PrevOrthographic != 0u )
      {
        float halfH = max(iP._PrevOrthoHeight * 0.5f, 1e-5f);
        float halfW = max(halfH * iP._PrevAspect, 1e-5f);
        float ndcX  = dot(rel, iP._PrevCameraRight) / halfW;
        float ndcY  = dot(rel, iP._PrevCameraUp)    / halfH;
        float2 pUv  = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
        motionUv    = pUv - curUv;
      }
      else
      {
        float zPrev = dot(rel, iP._PrevCameraForward);
        if ( zPrev > 1e-4f )
        {
          float ndcX = dot(rel, iP._PrevCameraRight) / (zPrev * iP._PrevAspect * iP._PrevTanHalfFovY);
          float ndcY = dot(rel, iP._PrevCameraUp)    / (zPrev * iP._PrevTanHalfFovY);
          float2 pUv = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
          motionUv   = pUv - curUv;
        }
      }
    }

    iP._AccumRadiance[pixelIdx] = float4(sampleRad, 1.0f);
    iP._AlbedoAov[pixelIdx]     = float4(primaryAlbedo, 1.0f);
    iP._NormalAov[pixelIdx]     = float4(primaryNormal, primaryRoughness);
    iP._WorldPosAov[pixelIdx]   = float4(motionUv.x, motionUv.y, ndcDepth, primarySpecHitDist);
    iP._DlssGuide0[pixelIdx]    = float4(primaryDiffAlbedo, 1.0f);
    iP._DlssGuide1[pixelIdx]    = float4(primarySpecAlbedo, 1.0f);
    return;
  }

  if ( iP._TemporalReprojection != 0u )
  {
    iP._AlbedoAov[pixelIdx]   = float4(primaryAlbedo, 1.0f);
    iP._NormalAov[pixelIdx]   = float4(primaryNormal, primaryDepth);
    iP._WorldPosAov[pixelIdx] = float4(primaryWorldPos, asfloat(primaryInstanceId));

    if ( iP._HasValidHistory == 0u )
    {
      iP._AccumRadiance[pixelIdx] = float4(sampleRad, 1.0f);
      return;
    }

    if ( iP._SceneStatic != 0u )
    {
      float4 prevAccum  = iP._PrevAccumRadiance[pixelIdx];
      float  historyLen = prevAccum.w + 1.0f;
      float  weight     = 1.0f / max(historyLen, 1.0f);
      iP._AccumRadiance[pixelIdx] = float4(lerp(prevAccum.rgb, sampleRad, weight), historyLen);
      return;
    }

    // Reproject into previous frame camera
    bool   validProj = false;
    float2 prevUv    = float2(-1.0f, -1.0f);
    if ( primaryDepth <= 0.0f )
    {
      // Skybox: reproject direction at infinity
      if ( iP._PrevOrthographic == 0u )
      {
        float z = dot(primaryRayDir, iP._PrevCameraForward);
        if ( z > 1e-4f )
        {
          float ndcX = dot(primaryRayDir, iP._PrevCameraRight) / (z * iP._PrevAspect * iP._PrevTanHalfFovY);
          float ndcY = dot(primaryRayDir, iP._PrevCameraUp)    / (z * iP._PrevTanHalfFovY);
          prevUv    = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
          validProj = true;
        }
      }
    }
    else
    {
      float3 rel = primaryPrevWorldPos - iP._PrevCameraPos;
      if ( iP._PrevOrthographic != 0u )
      {
        float halfH = max(iP._PrevOrthoHeight * 0.5f, 1e-5f);
        float halfW = max(halfH * iP._PrevAspect, 1e-5f);
        float ndcX  = dot(rel, iP._PrevCameraRight) / halfW;
        float ndcY  = dot(rel, iP._PrevCameraUp)    / halfH;
        prevUv      = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
        validProj   = true;
      }
      else
      {
        float z = dot(rel, iP._PrevCameraForward);
        if ( z > 1e-4f )
        {
          float ndcX = dot(rel, iP._PrevCameraRight) / (z * iP._PrevAspect * iP._PrevTanHalfFovY);
          float ndcY = dot(rel, iP._PrevCameraUp)    / (z * iP._PrevTanHalfFovY);
          prevUv    = float2(ndcX * 0.5f + 0.5f, 0.5f - ndcY * 0.5f);
          validProj = true;
        }
      }
    }

    float3 accumColor = float3(0.0f);
    float  accumLen   = 0.0f;
    float  totalW     = 0.0f;

    if ( validProj && ( prevUv.x >= 0.0f ) && ( prevUv.x <= 1.0f ) && ( prevUv.y >= 0.0f ) && ( prevUv.y <= 1.0f ) )
    {
      float2 prevPx = prevUv * float2(float(iP._Width), float(iP._Height)) - 0.5f;
      int2   basePx = int2(floor(prevPx));
      float2 f      = frac(prevPx);

      const float maxPlaneDist = 0.02f * max(primaryDepth, 0.5f);
      const float maxWorldDist = 0.06f * max(primaryDepth, 0.5f);

      for ( int dy = 0; dy <= 1; ++dy )
      {
        int ty = basePx.y + dy;
        if ( ( ty < 0 ) || ( ty >= int(iP._Height) ) )
          continue;
        float wy = ( dy == 0 ) ? ( 1.0f - f.y ) : f.y;

        for ( int dx = 0; dx <= 1; ++dx )
        {
          int tx = basePx.x + dx;
          if ( ( tx < 0 ) || ( tx >= int(iP._Width) ) )
            continue;
          float wx = ( dx == 0 ) ? ( 1.0f - f.x ) : f.x;

          uint   tIdx      = uint(ty) * iP._Width + uint(tx);
          float4 prevAccum = iP._PrevAccumRadiance[tIdx];
          if ( prevAccum.w <= 0.0f )
            continue;

          float4 prevNrmD = iP._PrevNormalAov[tIdx];
          bool   consistent = false;
          if ( primaryDepth <= 0.0f )
          {
            consistent = ( prevNrmD.w <= 0.0f );
          }
          else if ( prevNrmD.w > 0.0f )
          {
            float4 prevPosId = iP._PrevWorldPosAov[tIdx];
            uint   prevInst  = asuint(prevPosId.w);
            if ( prevInst == primaryInstanceId )
            {
              float3 posDiff   = primaryWorldPos - prevPosId.xyz;
              float  planeDist = abs(dot(posDiff, primaryNormal));
              float  worldDist = length(posDiff);
              if ( ( dot(prevNrmD.xyz, primaryNormal) >= 0.90f )
                && ( planeDist <= maxPlaneDist )
                && ( worldDist <= maxWorldDist ) )
              {
                consistent = true;
              }
            }
          }

          if ( consistent )
          {
            float w = wx * wy;
            accumColor += prevAccum.rgb * w;
            accumLen   += prevAccum.w   * w;
            totalW     += w;
          }
        }
      }
    }

    if ( totalW > 1e-4f )
    {
      float3 histColor  = accumColor / totalW;
      float  maxHist    = float(max(iP._TemporalMaxHistory, 2u));
      float  historyLen = min(accumLen / totalW + 1.0f, maxHist);
      float  alpha      = max(1.0f / historyLen, 1.0f / maxHist);
      iP._AccumRadiance[pixelIdx] = float4(lerp(histColor, sampleRad, alpha), historyLen);
    }
    else
    {
      iP._AccumRadiance[pixelIdx] = float4(sampleRad, 1.0f);
    }
  }
  else
  {
    if ( iP._FrameIndex == 0u )
    {
      iP._AccumRadiance[pixelIdx] = float4(sampleRad, 1.0f);
      iP._AlbedoAov[pixelIdx]     = float4(primaryAlbedo, 1.0f);
      iP._NormalAov[pixelIdx]     = float4(primaryNormal, primaryDepth);
      iP._WorldPosAov[pixelIdx]   = float4(primaryWorldPos, asfloat(primaryInstanceId));
    }
    else
    {
      float weight = 1.0f / float(iP._FrameIndex + 1u);
      float3 prev = iP._AccumRadiance[pixelIdx].rgb;
      iP._AccumRadiance[pixelIdx] = float4(lerp(prev, sampleRad, weight), 1.0f);
    }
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
  HwRayQueryTracer tracer = HwRayQueryTracer(GetSceneTlas());
#else
  GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
  ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif

  TracePixel(tracer, p, iTid.xy);
}
