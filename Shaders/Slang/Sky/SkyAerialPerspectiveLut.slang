// Sky Atmosphere Pass 4: Aerial Perspective Camera Volume LUT (32x32x32 packed as 256x128 RGBA16F)
// Each 32x32 tile in the 8x4 grid corresponds to a non-linear depth slice z in [0..31].
// Output: rgb = in-scattered radiance, a = mean scalar transmittance.

import ClipSpace;
import PBR;
import SkyAtmosphereCommon;

struct AerialPerspCameraGpu
{
  float4x4 _InvViewProj;
  float3   _CameraPos;
  float    _Pad0;
};

struct SkyAerialPush
{
  SkyAtmosphereGpuParams * _Params;
  AerialPerspCameraGpu *   _Camera;
};

[[vk::push_constant]]
SkyAerialPush gPush;

struct VSOut
{
  float4 _Position : SV_Position;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  VSOut o;
  float2 uv = float2(float((iVertexId << 1u) & 2u), float(iVertexId & 2u));
  o._Position = ClipPosToApi(float4(uv * 2.0f - 1.0f, 0.0f, 1.0f));
  return o;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  SkyAtmosphereGpuParams p   = gPush._Params[0];
  AerialPerspCameraGpu   cam = gPush._Camera[0];

  uint2 pix = uint2(iIn._Position.xy);
  uint  col = min(pix.x / 32u, 7u);
  uint  row = min(pix.y / 32u, 3u);
  uint  sliceIdx = row * 8u + col;

  float2 localUv = (float2(pix.x % 32u, pix.y % 32u) + 0.5f) / 32.0f;

  // Reconstruct world-space view ray direction for this froxel column
  float3 farPos  = ReconstructWorldPosFromDepth(localUv, 1.0f, cam._InvViewProj);
  float3 nearPos = ReconstructWorldPosFromDepth(localUv, 0.0f, cam._InvViewProj);
  float3 rayDir  = normalize(farPos - nearPos);

  float sliceFrac = float(sliceIdx) / 31.0f;
  float sliceDistKm = (sliceFrac * sliceFrac) * max(p._AerialPerspectiveMaxKm, 0.1f);
  if ( sliceDistKm <= 1e-5f )
    return float4(0.0f, 0.0f, 0.0f, 1.0f);

  float heightR = p._PlanetRadiusKm + max(p._CameraAltitudeKm, 0.001f);
  float3 origin = float3(0.0f, heightR, 0.0f);

  float tAtmo = RaySphereIntersectNearest(origin, rayDir, p._AtmosphereRadiusKm);
  float tMax  = ( tAtmo > 0.0f ) ? min(sliceDistKm, tAtmo) : sliceDistKm;

  float cosTheta = dot(rayDir, p._SunDir);
  float phaseR   = RayleighPhase(cosTheta);
  float phaseM   = CornetteShanksMiePhase(cosTheta, p._MieAnisotropy);

  uint steps = max(4u, min(16u, (sliceIdx + 1u) / 2u + 2u));
  float dt   = tMax / float(steps);

  float3 throughput = float3(1.0f);
  float3 inScat     = float3(0.0f);

  for ( uint i = 0u; i < steps; ++i )
  {
    float t = (float(i) + 0.5f) * dt;
    float3 pos = origin + rayDir * t;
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
    inScat     += throughput * intS;
    throughput *= sampleTrans;
  }

  float3 finalInScat = inScat * p._SunTint * p._SunIlluminance * p._SkyLuminanceFactor;
  float  meanTrans   = clamp((throughput.r + throughput.g + throughput.b) / 3.0f, 0.0f, 1.0f);
  return float4(max(finalInScat, float3(0.0f)), meanTrans);
}
