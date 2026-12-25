// Sky Atmosphere Pass 2: Multi-Scattering LUT (32x32 RGBA16F)
// Hillaire 2020 isotropic multiple-scattering approximation over (sunCosZenith, altitude).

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

static const float kMsPi = 3.14159265358979323846f;

float3 FibonacciSphereDir( uint iIdx, uint iCount )
{
  float goldenRatio = 1.61803398875f;
  float y = 1.0f - (2.0f * (float(iIdx) + 0.5f)) / float(iCount);
  float r = sqrt(max(1.0f - y * y, 0.0f));
  float phi = 2.0f * kMsPi * frac(float(iIdx) / goldenRatio);
  return float3(r * cos(phi), y, r * sin(phi));
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SkyAtmosphereGpuParams p = gPush._Params[0];

  float sunCosZenith = iIn._Uv.x * 2.0f - 1.0f;
  float sunSinZenith = sqrt(max(1.0f - sunCosZenith * sunCosZenith, 0.0f));
  float3 sunDir      = float3(sunSinZenith, sunCosZenith, 0.0f);

  float atmoHeight = max(p._AtmosphereRadiusKm - p._PlanetRadiusKm, 1.0f);
  float altKm      = clamp(iIn._Uv.y, 0.0f, 1.0f) * atmoHeight;
  float heightR    = p._PlanetRadiusKm + max(altKm, 0.01f);
  float3 origin    = float3(0.0f, heightR, 0.0f);

  static const uint  kDirCount   = 64u;
  static const uint  kRaySteps   = 20u;
  static const float kIsoPhase   = 1.0f / (4.0f * kMsPi);
  float sphereSampleWeight       = 1.0f / float(kDirCount);

  float3 lumTotal  = float3(0.0f);
  float3 fmsTotal  = float3(0.0f);

  for ( uint d = 0u; d < kDirCount; ++d )
  {
    float3 rayDir = FibonacciSphereDir(d, kDirCount);

    float tAtmo   = RaySphereIntersectNearest(origin, rayDir, p._AtmosphereRadiusKm);
    float tGround = RaySphereIntersectNearest(origin, rayDir, p._PlanetRadiusKm);
    float tMax    = ( tGround > 0.0f ) ? min(tAtmo, tGround) : tAtmo;
    if ( tMax <= 0.0f )
      continue;

    float dt = tMax / float(kRaySteps);
    float3 throughput = float3(1.0f);
    float3 lum        = float3(0.0f);
    float3 fms        = float3(0.0f);

    for ( uint s = 0u; s < kRaySteps; ++s )
    {
      float t = (float(s) + 0.3f) * dt;
      float3 pos = origin + rayDir * t;
      float r    = length(pos);
      float h    = max(r - p._PlanetRadiusKm, 0.0f);

      MediumSample med = SampleAtmosphereMedium(h, p);
      float3 sampleTrans = exp(-med._Extinction * dt);

      float3 up = pos / max(r, 1e-4f);
      float sunZen = dot(up, sunDir);
      float3 transToSun = SampleTransmittanceLut(p, r, sunZen);

      // Planet shadow check along sun direction
      float planetHit = RaySphereIntersectNearest(pos, sunDir, p._PlanetRadiusKm);
      float sunVis = ( planetHit < 0.0f ) ? 1.0f : 0.0f;

      float3 scatS = med._Scattering * kIsoPhase * transToSun * sunVis;
      float3 intS  = (scatS - scatS * sampleTrans) / max(med._Extinction, float3(1e-7f));
      lum += throughput * intS;

      float3 msInt = (med._Scattering - med._Scattering * sampleTrans) / max(med._Extinction, float3(1e-7f));
      fms += throughput * msInt;

      throughput *= sampleTrans;
    }

    // Ground bounce contribution
    if ( tGround > 0.0f )
    {
      float3 hitPos = origin + rayDir * tGround;
      float  hitR   = length(hitPos);
      float3 hitN   = hitPos / max(hitR, 1e-4f);
      float  NdotL  = max(dot(hitN, sunDir), 0.0f);
      float3 transToSun = SampleTransmittanceLut(p, hitR, dot(hitN, sunDir));
      lum += throughput * transToSun * NdotL * (p._GroundAlbedo / kMsPi);
    }

    lumTotal += lum * sphereSampleWeight;
    fmsTotal += fms * sphereSampleWeight;
  }

  float3 psi = lumTotal / max(float3(1.0f) - fmsTotal, float3(0.05f));
  return float4(max(psi, float3(0.0f)), 1.0f);
}
