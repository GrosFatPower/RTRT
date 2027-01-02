// Vulkan 1.3 Deferred Ocean Water Pass (Displaced Grid + Beer-Lambert Refraction + Fresnel IBL + Foam)
// Also provides CopyVSMain / CopyFSMain to snapshot DeferredHDR for refraction sampling.

import Bindless;
import ClipSpace;
import GpuScene;
import PBR;
import SkyAtmosphereCommon;

struct DeferredCameraGpu
{
  float4x4 _ViewProj;
  float4x4 _InvViewProj;
  float4x4 _PrevViewProj;
  float3   _CameraPos;
  float    _Near;
  float3   _BackgroundColor;
  float    _Far;
  float    _Exposure;
  uint     _ToneMapping;
  uint     _Width;
  uint     _Height;
  uint     _EnvMapTexIdx;
  uint     _EnvMapSamplerIdx;
  float    _SkyRotationRad;
  uint     _ShowLights;
  float4x4 _UnjitteredViewProj;
  uint64_t _SkyParamsAddr;
  uint64_t _SkyPad;
};

struct OceanWaterParamsGpu
{
  uint64_t            _GridUvsAddr;
  uint64_t            _LightsAddr;
  uint64_t            _CameraAddr;
  uint                _LightCount;
  uint                _DispTexIdx0;

  uint                _DispTexIdx1;
  uint                _NormFoamTexIdx0;
  uint                _NormFoamTexIdx1;
  uint                _RepeatSamplerIdx;

  uint                _SceneColorTexIdx;
  uint                _DepthTexIdx;
  uint                _PointSamplerIdx;
  uint                _EnableRefraction;

  float3              _WaterCenter;
  float               _WaterLevel;

  float2              _WaterSize;
  float               _PatchSize0;
  float               _PatchSize1;

  float3              _ShallowColor;
  float               _Choppiness;

  float3              _DeepColor;
  float               _Time;

  float3              _Absorption;
  float               _Roughness;

  float3              _ScatterColor;
  float               _ScatterIntensity;

  float               _IOR;
  float               _FoamThreshold;
  float               _FoamShoreDepth;
  float               _DepthFade;

  float               _RefractionStrength;
  float               _Pad0;
  float               _Pad1;
  float               _Pad2;

  property float2 *            _GridUvs { get { return (float2 *)_GridUvsAddr; } }
  property GpuLightData *      _Lights  { get { return (GpuLightData *)_LightsAddr; } }
  property DeferredCameraGpu * _Camera  { get { return (DeferredCameraGpu *)_CameraAddr; } }
};

struct OceanWaterPush
{
  OceanWaterParamsGpu * _Params;
  uint                  _CopySrcTexIdx;
  uint                  _CopySamplerIdx;
};

[[vk::push_constant]]
OceanWaterPush gPush;

// ----------------------------------------------------------------------------
// Fullscreen HDR Copy Pass (snapshots DeferredHDR before water blending)
// ----------------------------------------------------------------------------

struct CopyVSOut
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

[shader("vertex")]
CopyVSOut CopyVSMain( uint iVertexId : SV_VertexID )
{
  CopyVSOut o;
  float2 uv = float2(float((iVertexId << 1u) & 2u), float(iVertexId & 2u));
  o._Uv       = uv;
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

[shader("fragment")]
float4 CopyFSMain( CopyVSOut iIn ) : SV_Target0
{
  SamplerState samp = GetBindlessSampler(gPush._CopySamplerIdx);
  return GetBindlessTexture(gPush._CopySrcTexIdx).SampleLevel(samp, iIn._Uv, 0.0f);
}

// ----------------------------------------------------------------------------
// Ocean Displaced Grid Vertex & Fragment Pass
// ----------------------------------------------------------------------------

struct VSOut
{
  float4 _ClipPos        : SV_Position;
  float3 _WorldPos       : TEXCOORD0;
  float3 _UndisplacedPos : TEXCOORD1;
  float2 _Uv0            : TEXCOORD2;
  float2 _Uv1            : TEXCOORD3;
  float  _WaveHeight     : TEXCOORD4;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  OceanWaterParamsGpu p = gPush._Params[0];
  DeferredCameraGpu cam = p._Camera[0];

  float2 gridUv  = p._GridUvs[iVertexId];
  float2 worldXZ = p._WaterCenter.xz + (gridUv - float2(0.5f, 0.5f)) * p._WaterSize;
  float  baseY   = p._WaterCenter.y + p._WaterLevel;
  float3 undisplaced = float3(worldXZ.x, baseY, worldXZ.y);

  float2 uv0 = worldXZ / max(p._PatchSize0, 1.0f);
  float2 uv1 = worldXZ / max(p._PatchSize1, 1.0f);

  float distToCam  = length(undisplaced - cam._CameraPos);
  float detailFade = 1.0f - smoothstep(45.0f, 280.0f, distToCam);
  float farFade    = 1.0f - smoothstep(250.0f, 900.0f, distToCam);

  SamplerState repSamp = GetBindlessSampler(p._RepeatSamplerIdx);
  float3 disp0 = GetBindlessTexture(p._DispTexIdx0).SampleLevel(repSamp, uv0, 0.0f).xyz;
  float3 disp1 = GetBindlessTexture(p._DispTexIdx1).SampleLevel(repSamp, uv1, 0.0f).xyz * detailFade;
  float3 totalDisp = (disp0 + disp1 * 0.45f) * lerp(0.25f, 1.0f, farFade);

  float3 displaced = float3(
    undisplaced.x + p._Choppiness * totalDisp.x,
    undisplaced.y + totalDisp.y,
    undisplaced.z + p._Choppiness * totalDisp.z
  );

  VSOut o;
  o._ClipPos        = ClipPosToApi(mul(cam._ViewProj, float4(displaced, 1.0f)));
  o._WorldPos       = displaced;
  o._UndisplacedPos = undisplaced;
  o._Uv0            = uv0;
  o._Uv1            = uv1;
  o._WaveHeight     = totalDisp.y;
  return o;
}

float Hash21( float2 p )
{
  p = frac(p * float2(123.34f, 456.21f));
  p += dot(p, p + 45.32f);
  return frac(p.x * p.y);
}

float ValueNoise( float2 p )
{
  float2 i = floor(p);
  float2 f = frac(p);
  float2 u = f * f * (3.0f - 2.0f * f);
  float a = Hash21(i + float2(0.0f, 0.0f));
  float b = Hash21(i + float2(1.0f, 0.0f));
  float c = Hash21(i + float2(0.0f, 1.0f));
  float d = Hash21(i + float2(1.0f, 1.0f));
  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float FoamNoise( float2 iWorldXZ, float iTime )
{
  float2 p1 = iWorldXZ * 0.45f + float2(iTime * 0.18f, -iTime * 0.12f);
  float2 p2 = iWorldXZ * 1.15f - float2(iTime * 0.25f,  iTime * 0.21f);
  return 0.65f * ValueNoise(p1) + 0.35f * ValueNoise(p2);
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  OceanWaterParamsGpu p = gPush._Params[0];
  DeferredCameraGpu cam = p._Camera[0];

  SamplerState pointSamp = GetBindlessSampler(p._PointSamplerIdx);
  SamplerState repSamp   = GetBindlessSampler(p._RepeatSamplerIdx);
  Texture2D    depthTex  = GetBindlessTexture(p._DepthTexIdx);
  Texture2D    sceneTex  = GetBindlessTexture(p._SceneColorTexIdx);

  float2 sceneUV = iIn._ClipPos.xy / max(float2(float(cam._Width), float(cam._Height)), float2(1.0f, 1.0f));
  float  sceneDepth = depthTex.SampleLevel(pointSamp, sceneUV, 0.0f).r;

  // Manual depth test against opaque scene depth (avoids read/write layout conflict on rtDepth)
  if ( iIn._ClipPos.z > sceneDepth )
    discard;

  // Reconstruct seabed world position & water depth
  float waterDepth = 18.0f;
  float rayDepth   = 18.0f;
  if ( sceneDepth < 0.999999f )
  {
    float3 scenePos = ReconstructWorldPosFromDepth(sceneUV, sceneDepth, cam._InvViewProj);
    waterDepth = max(0.0f, iIn._WorldPos.y - scenePos.y);
    rayDepth   = max(0.0f, length(scenePos - iIn._WorldPos));
  }

  // Distance fades & shoreline wave damping
  float distToCam     = length(iIn._WorldPos - cam._CameraPos);
  float detailFade    = 1.0f - smoothstep(35.0f, 260.0f, distToCam);
  float shoreWaveFade = smoothstep(0.0f, max(p._DepthFade, 0.05f), waterDepth);

  // Sample dual-cascade normal + Jacobian maps
  float4 nf0 = GetBindlessTexture(p._NormFoamTexIdx0).SampleLevel(repSamp, iIn._Uv0, 0.0f);
  float4 nf1 = GetBindlessTexture(p._NormFoamTexIdx1).SampleLevel(repSamp, iIn._Uv1, 0.0f);

  float3 n0 = ( length(nf0.xyz) > 0.001f ) ? normalize(nf0.xyz) : float3(0.0f, 1.0f, 0.0f);
  float3 n1 = ( length(nf1.xyz) > 0.001f ) ? normalize(nf1.xyz) : float3(0.0f, 1.0f, 0.0f);
  float3 combinedN = normalize(float3(
    n0.x + n1.x * 0.65f * detailFade,
    max(0.05f, n0.y * n1.y),
    n0.z + n1.z * 0.65f * detailFade
  ));
  float3 N = normalize(lerp(float3(0.0f, 1.0f, 0.0f), combinedN, lerp(0.18f, 1.0f, shoreWaveFade)));

  float3 V = normalize(cam._CameraPos - iIn._WorldPos);
  if ( dot(N, V) < 0.0f )
    N = normalize(N - V * (dot(N, V) - 0.02f));

  float NdotV = max(dot(N, V), 0.001f);
  float ior = max(p._IOR, 1.01f);
  float F0  = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
  float fresnel = F0 + (1.0f - F0) * pow(1.0f - NdotV, 5.0f);

  // Refracted scene sampling with above-water rejection
  float2 refractUV = sceneUV;
  if ( p._EnableRefraction != 0u )
  {
    float2 offset = N.xz * p._RefractionStrength * saturate(waterDepth / 2.5f) * 0.045f;
    float2 candidateUV = clamp(sceneUV + offset, float2(0.001f, 0.001f), float2(0.999f, 0.999f));
    float  candidateDepth = depthTex.SampleLevel(pointSamp, candidateUV, 0.0f).r;
    if ( candidateDepth >= 0.999999f )
    {
      refractUV = candidateUV;
    }
    else
    {
      float3 candidatePos = ReconstructWorldPosFromDepth(candidateUV, candidateDepth, cam._InvViewProj);
      if ( candidatePos.y <= iIn._WorldPos.y + 0.05f )
      {
        refractUV = candidateUV;
        rayDepth  = max(0.0f, length(candidatePos - iIn._WorldPos));
      }
    }
  }

  float3 underColor     = sceneTex.SampleLevel(pointSamp, refractUV, 0.0f).rgb;
  float3 transmittance  = exp(-max(p._Absorption, float3(0.001f)) * rayDepth);
  float3 waterBodyColor = lerp(p._DeepColor, p._ShallowColor, exp(-waterDepth * 0.22f));
  float3 refractedColor = lerp(waterBodyColor, underColor * lerp(float3(1.0f), p._ShallowColor + float3(0.5f), 0.25f), transmittance);

  // Sky / IBL reflection
  float  roughness = clamp(p._Roughness + (1.0f - detailFade) * 0.04f, 0.015f, 0.65f);
  float3 R = reflect(-V, N);
  R.y = max(R.y, 0.01f);
  R = normalize(R);

  float3 envReflection = lerp(p._DeepColor * 1.4f, float3(0.55f, 0.72f, 0.88f), saturate(R.y * 1.5f));
  float3 envAmbient    = float3(0.18f, 0.24f, 0.30f);
  if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    SamplerState envSamp = GetBindlessSampler(cam._EnvMapSamplerIdx);
    Texture2D    envTex  = GetBindlessTexture(cam._EnvMapTexIdx);
    uint envW, envH, envMips;
    envTex.GetDimensions(0, envW, envH, envMips);
    float maxMip = max(float(envMips) - 1.0f, 0.0f);
    float envLod = clamp(roughness * max(maxMip - 2.0f, 0.0f), 0.0f, maxMip);
    envReflection = min(envTex.SampleLevel(envSamp, DirectionToEquirectUv(R, cam._SkyRotationRad), envLod).rgb, float3(20.0f));
    envAmbient    = min(envTex.SampleLevel(envSamp, DirectionToEquirectUv(N, cam._SkyRotationRad), max(maxMip - 2.0f, 0.0f)).rgb, float3(10.0f));
  }

  // Direct light specular & wave-crest subsurface scattering
  float3 directSpecular = float3(0.0f);
  float3 subsurface     = float3(0.0f);
  float3 foamLight      = envAmbient * 0.85f;

  for ( uint i = 0u; i < p._LightCount; ++i )
  {
    GpuLightData light = p._Lights[i];
    float3 L;
    float3 radiance;
    float  maxShadowT;
    EvaluateLightSample(light, iIn._WorldPos, float2(0.5f, 0.5f), L, radiance, maxShadowT);
    if ( ( i == 0u ) && ( cam._SkyParamsAddr != 0u ) && ( light._Type == 2u ) )
      radiance *= EvaluateCloudShadow(((SkyAtmosphereGpuParams *)cam._SkyParamsAddr)[0], iIn._WorldPos, L);

    // Specular-only GGX contribution (waterBodyColor already handled via refraction)
    float3 directAll = EvaluateDirectPBR(float3(0.0f), 0.0f, roughness, N, V, L, radiance);
    directSpecular += directAll;

    float NdotL = max(dot(N, L), 0.0f);
    foamLight += radiance * NdotL * (1.0f / kPi);

    if ( p._ScatterIntensity > 0.001f )
    {
      float3 scatterDir  = normalize(L + N * 0.35f);
      float  viewScatter = pow(saturate(dot(V, -scatterDir)), 4.0f);
      float  crestMask   = saturate(iIn._WaveHeight * 0.85f + 0.30f) * shoreWaveFade;
      subsurface += p._ScatterColor * radiance * viewScatter * crestMask * p._ScatterIntensity * 0.45f;
    }
  }

  float3 waterColor = lerp(refractedColor + subsurface, envReflection, fresnel) + directSpecular;

  // Whitecap (Jacobian crest folding) + Shoreline foam
  float jacobian  = min(nf0.a, 0.65f * nf0.a + 0.35f * nf1.a);
  float fNoise    = FoamNoise(iIn._UndisplacedPos.xz, p._Time);
  float crestFoam = (1.0f - smoothstep(p._FoamThreshold - 0.38f, p._FoamThreshold, jacobian))
                  * smoothstep(0.25f, 0.75f, fNoise) * shoreWaveFade;

  float shoreBand   = 1.0f - smoothstep(0.0f, max(p._FoamShoreDepth, 0.05f), waterDepth);
  float shoreRipple = 0.5f + 0.5f * sin(waterDepth * 5.5f - p._Time * 2.4f + fNoise * 3.0f);
  float shoreFoam   = shoreBand * smoothstep(0.22f, 0.72f, fNoise * 0.75f + shoreRipple * 0.35f);

  float  foam      = saturate(max(crestFoam, shoreFoam));
  float3 foamColor = float3(0.92f, 0.95f, 0.98f) * max(foamLight, float3(0.15f));

  float3 finalColor = lerp(waterColor, foamColor, foam);

  if ( cam._SkyParamsAddr != 0u )
  {
    SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)cam._SkyParamsAddr)[0];
    float3 toWorld  = iIn._WorldPos - cam._CameraPos;
    float  viewDist = length(toWorld);
    float4 ap = EvaluateAerialPerspective(skyP, sceneUV, viewDist);
    finalColor = finalColor * ap.a + ap.rgb;
    float4 fog = EvaluateHeightFog(skyP, cam._CameraPos, iIn._WorldPos, toWorld, viewDist);
    finalColor = lerp(finalColor, fog.rgb, fog.a);
  }

  // Soft alpha feather at shoreline intersection (PremultipliedAlpha)
  float edgeAlpha = smoothstep(0.0f, 0.12f, waterDepth);
  return float4(finalColor * edgeAlpha, edgeAlpha);
}
