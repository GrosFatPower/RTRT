// Sky Atmosphere Pass 1: Transmittance LUT (256x64 RGBA16F)
// Computes optical-depth transmittance from (heightR, cosZenith) to atmosphere top.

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

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SkyAtmosphereGpuParams p = gPush._Params[0];

  float heightR;
  float cosZenith;
  UvToTransmittanceParams(iIn._Uv, p._PlanetRadiusKm, p._AtmosphereRadiusKm, heightR, cosZenith);

  float sinZenith = sqrt(max(1.0f - cosZenith * cosZenith, 0.0f));
  float3 origin = float3(0.0f, heightR, 0.0f);
  float3 dir    = float3(sinZenith, cosZenith, 0.0f);

  float tAtmo = RaySphereIntersectNearest(origin, dir, p._AtmosphereRadiusKm);
  if ( tAtmo <= 0.0f )
    return float4(1.0f, 1.0f, 1.0f, 1.0f);

  static const uint kSteps = 40u;
  float dt = tAtmo / float(kSteps);
  float3 opticalDepth = float3(0.0f);

  for ( uint i = 0u; i < kSteps; ++i )
  {
    float t = (float(i) + 0.5f) * dt;
    float3 pos = origin + dir * t;
    float altKm = length(pos) - p._PlanetRadiusKm;
    MediumSample med = SampleAtmosphereMedium(altKm, p);
    opticalDepth += med._Extinction * dt;
  }

  float3 transmittance = exp(-opticalDepth);
  return float4(transmittance, 1.0f);
}
