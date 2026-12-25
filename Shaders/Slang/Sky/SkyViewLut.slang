// Sky Atmosphere Pass 3: Sky-View LUT (192x108 RGBA16F)
// Non-linear horizon-dense sky radiance from the current camera altitude & sun direction.

import ClipSpace;
import SkyAtmosphereCommon;

struct SkyLutPush
{
  SkyAtmosphereGpuParams * _Params;
};

[[vk::push_constant]]
SkyLutPush gPush;

struct VSOut
{
  float4 _Position : SV_Position;
  float2 _Uv       : TEXCOORD0;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  VSOut o;
  float2 uv = float2(float((iVertexId << 1u) & 2u), float(iVertexId & 2u));
  o._Uv       = uv;
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

static const float kSvPi = 3.14159265358979323846f;

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SkyAtmosphereGpuParams p = gPush._Params[0];

  float heightR = p._PlanetRadiusKm + max(p._CameraAltitudeKm, 0.001f);
  float3 origin = float3(0.0f, heightR, 0.0f);
  float3 rayDir = UvToSkyViewDir(iIn._Uv, heightR, p._PlanetRadiusKm);

  float tAtmo   = RaySphereIntersectNearest(origin, rayDir, p._AtmosphereRadiusKm);
  float tGround = RaySphereIntersectNearest(origin, rayDir, p._PlanetRadiusKm);
  float tMax    = ( tGround > 0.0f ) ? min(tAtmo, tGround) : tAtmo;
  if ( tMax <= 0.0f )
    return float4(0.0f, 0.0f, 0.0f, 1.0f);

  float cosTheta = dot(rayDir, p._SunDir);
  float phaseR   = RayleighPhase(cosTheta);
  float phaseM   = CornetteShanksMiePhase(cosTheta, p._MieAnisotropy);

  static const uint kSteps = 32u;
  float3 throughput = float3(1.0f);
  float3 radiance   = float3(0.0f);

  float tPrev = 0.0f;
  for ( uint i = 0u; i < kSteps; ++i )
  {
    // Quadratic step distribution concentrates samples near the camera/horizon
    float fNext = float(i + 1u) / float(kSteps);
    float tNext = (fNext * fNext) * tMax;
    float dt    = max(tNext - tPrev, 1e-5f);
    float tMid  = tPrev + 0.5f * dt;
    tPrev       = tNext;

    float3 pos = origin + rayDir * tMid;
    float  r   = length(pos);
    float  h   = max(r - p._PlanetRadiusKm, 0.0f);

    MediumSample med = SampleAtmosphereMedium(h, p);
    float3 sampleTrans = exp(-med._Extinction * dt);

    float3 up     = pos / max(r, 1e-4f);
    float  sunZen = dot(up, p._SunDir);
    float3 transToSun = SampleTransmittanceLut(p, r, sunZen);

    float planetHit = RaySphereIntersectNearest(pos, p._SunDir, p._PlanetRadiusKm);
    float sunVis    = ( planetHit < 0.0f ) ? 1.0f : 0.0f;

    float3 singleScat = (med._ScatteringRayleigh * phaseR + med._ScatteringMie * phaseM) * transToSun * sunVis;
    float3 multiScat  = med._Scattering * SampleMultiScatLut(p, h, sunZen);
    float3 totalScat  = singleScat + multiScat;

    float3 intS = (totalScat - totalScat * sampleTrans) / max(med._Extinction, float3(1e-7f));
    radiance   += throughput * intS;
    throughput *= sampleTrans;
  }

  // Subtle ground bounce when looking below horizon
  if ( tGround > 0.0f )
  {
    float3 hitPos = origin + rayDir * tGround;
    float  hitR   = length(hitPos);
    float3 hitN   = hitPos / max(hitR, 1e-4f);
    float  NdotL  = max(dot(hitN, p._SunDir), 0.0f);
    float3 transToSun = SampleTransmittanceLut(p, hitR, dot(hitN, p._SunDir));
    radiance += throughput * transToSun * NdotL * (p._GroundAlbedo / kSvPi);
  }

  float3 finalCol = radiance * p._SunTint * p._SunIlluminance * p._SkyLuminanceFactor;
  return float4(max(finalCol, float3(0.0f)), 1.0f);
}
