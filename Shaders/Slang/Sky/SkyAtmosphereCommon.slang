// Shared Hillaire 2020 Sky Atmosphere parameters, LUT UV mappings, scattering math,
// and evaluation helpers (consumed by Sky LUT passes, DeferredPipeline, and PathTracerPipeline).

module SkyAtmosphereCommon;

import Bindless;

static const float kSkyPi = 3.14159265358979323846f;

public struct SkyAtmosphereGpuParams
{
  public float3   _SunDir;
  public float    _SunIlluminance;

  public float3   _SunTint;
  public float    _SunCosAngularRadius;

  public float3   _RayleighScattering;
  public float    _RayleighScaleHeightKm;

  public float3   _MieScattering;
  public float    _MieScaleHeightKm;

  public float3   _MieAbsorption;
  public float    _MieAnisotropy;

  public float3   _OzoneAbsorption;
  public float    _OzoneCenterAltitudeKm;

  public float3   _GroundAlbedo;
  public float    _OzoneWidthKm;

  public float    _PlanetRadiusKm;
  public float    _AtmosphereRadiusKm;
  public float    _CameraAltitudeKm;
  public float    _WorldUnitScaleKm;

  public float    _MultiScatteringFactor;
  public float    _SkyLuminanceFactor;
  public float    _AerialPerspectiveScale;
  public float    _AerialPerspectiveMaxKm;

  public uint     _TransmittanceLutIdx;
  public uint     _MultiScatLutIdx;
  public uint     _SkyViewLutIdx;
  public uint     _AerialPerspLutIdx;

  public uint     _SkyLightEnvIdx;
  public uint     _SkyLightCdfIdx;
  public uint     _ClampSamplerIdx;
  public uint     _ActiveFlags; // bit 0: active, bit 1: aerial perspective enabled
};

public struct MediumSample
{
  public float3 _ScatteringRayleigh;
  public float3 _ScatteringMie;
  public float3 _Scattering;
  public float3 _Extinction;
};

// ----------------------------------------------------------------------------
// Geometry & Phase Functions
// ----------------------------------------------------------------------------

public float RaySphereIntersectNearest( float3 iOrigin, float3 iDir, float iRadius )
{
  float b    = dot(iOrigin, iDir);
  float c    = dot(iOrigin, iOrigin) - iRadius * iRadius;
  float disc = b * b - c;
  if ( disc < 0.0f )
    return -1.0f;
  float s  = sqrt(disc);
  float t0 = -b - s;
  float t1 = -b + s;
  if ( t0 > 0.0f )
    return t0;
  return ( t1 > 0.0f ) ? t1 : -1.0f;
}

public float2 RaySphereIntersectBoth( float3 iOrigin, float3 iDir, float iRadius )
{
  float b    = dot(iOrigin, iDir);
  float c    = dot(iOrigin, iOrigin) - iRadius * iRadius;
  float disc = b * b - c;
  if ( disc < 0.0f )
    return float2(-1.0f, -1.0f);
  float s = sqrt(disc);
  return float2(-b - s, -b + s);
}

public MediumSample SampleAtmosphereMedium( float iAltitudeKm, SkyAtmosphereGpuParams iP )
{
  float h = max(iAltitudeKm, 0.0f);
  float rhoR = exp(-h / max(iP._RayleighScaleHeightKm, 0.1f));
  float rhoM = exp(-h / max(iP._MieScaleHeightKm, 0.05f));
  float rhoO = max(0.0f, 1.0f - abs(h - iP._OzoneCenterAltitudeKm) / max(iP._OzoneWidthKm, 0.1f));

  MediumSample m;
  m._ScatteringRayleigh = iP._RayleighScattering * rhoR;
  m._ScatteringMie      = iP._MieScattering * rhoM;
  m._Scattering         = m._ScatteringRayleigh + m._ScatteringMie;

  float3 extM = (iP._MieScattering + iP._MieAbsorption) * rhoM;
  float3 extO = iP._OzoneAbsorption * rhoO;
  m._Extinction = m._ScatteringRayleigh + extM + extO;
  return m;
}

public float RayleighPhase( float iCosTheta )
{
  return (3.0f / (16.0f * kSkyPi)) * (1.0f + iCosTheta * iCosTheta);
}

public float CornetteShanksMiePhase( float iCosTheta, float iG )
{
  float g  = clamp(iG, -0.99f, 0.99f);
  float g2 = g * g;
  float num   = 3.0f * (1.0f - g2) * (1.0f + iCosTheta * iCosTheta);
  float denom = 8.0f * kSkyPi * (2.0f + g2) * pow(max(1.0f + g2 - 2.0f * g * iCosTheta, 1e-4f), 1.5f);
  return num / max(denom, 1e-6f);
}

// ----------------------------------------------------------------------------
// Transmittance LUT UV Mapping (Bruneton / Hillaire 2020)
// ----------------------------------------------------------------------------

public float2 TransmittanceParamsToUv( float iHeightR, float iCosZenith, float iPlanetR, float iAtmoR )
{
  float H   = sqrt(max(iAtmoR * iAtmoR - iPlanetR * iPlanetR, 1e-4f));
  float rho = sqrt(max(iHeightR * iHeightR - iPlanetR * iPlanetR, 0.0f));

  float disc = iHeightR * iHeightR * (iCosZenith * iCosZenith - 1.0f) + iAtmoR * iAtmoR;
  float d    = max(0.0f, -iHeightR * iCosZenith + sqrt(max(disc, 0.0f)));

  float dMin = iAtmoR - iHeightR;
  float dMax = rho + H;
  float u    = clamp((d - dMin) / max(dMax - dMin, 1e-5f), 0.0f, 1.0f);
  float v    = clamp(rho / max(H, 1e-5f), 0.0f, 1.0f);
  return float2(u, v);
}

public void UvToTransmittanceParams( float2 iUv, float iPlanetR, float iAtmoR, out float oHeightR, out float oCosZenith )
{
  float H   = sqrt(max(iAtmoR * iAtmoR - iPlanetR * iPlanetR, 1e-4f));
  float rho = H * clamp(iUv.y, 0.0f, 1.0f);
  oHeightR  = sqrt(rho * rho + iPlanetR * iPlanetR);

  float dMin = iAtmoR - oHeightR;
  float dMax = rho + H;
  float d    = dMin + clamp(iUv.x, 0.0f, 1.0f) * (dMax - dMin);
  oCosZenith = ( d <= 1e-5f ) ? 1.0f : clamp((H * H - rho * rho - d * d) / max(2.0f * oHeightR * d, 1e-5f), -1.0f, 1.0f);
}

public float3 SampleTransmittanceLut( SkyAtmosphereGpuParams iP, float iHeightR, float iCosZenith )
{
  if ( iP._TransmittanceLutIdx == 0xFFFFFFFFu )
    return float3(1.0f);
  float2 uv = TransmittanceParamsToUv(iHeightR, iCosZenith, iP._PlanetRadiusKm, iP._AtmosphereRadiusKm);
  SamplerState samp = GetBindlessSampler(iP._ClampSamplerIdx);
  return GetBindlessTexture(iP._TransmittanceLutIdx).SampleLevel(samp, uv, 0.0f).rgb;
}

public float3 SampleMultiScatLut( SkyAtmosphereGpuParams iP, float iAltitudeKm, float iSunCosZenith )
{
  if ( iP._MultiScatLutIdx == 0xFFFFFFFFu )
    return float3(0.0f);
  float u = clamp(iSunCosZenith * 0.5f + 0.5f, 0.0f, 1.0f);
  float v = clamp(iAltitudeKm / max(iP._AtmosphereRadiusKm - iP._PlanetRadiusKm, 1e-3f), 0.0f, 1.0f);
  SamplerState samp = GetBindlessSampler(iP._ClampSamplerIdx);
  return GetBindlessTexture(iP._MultiScatLutIdx).SampleLevel(samp, float2(u, v), 0.0f).rgb * iP._MultiScatteringFactor;
}

// ----------------------------------------------------------------------------
// Sky-View LUT Non-Linear Horizon-Dense UV Mapping (Hillaire 2020)
// ----------------------------------------------------------------------------

public float2 SkyViewDirToUv( float3 iDir, float iHeightR, float iPlanetR )
{
  float3 d = normalize(iDir);
  float viewLat = asin(clamp(d.y, -1.0f, 1.0f)); // [-pi/2, +pi/2]
  float horizonAngle = acos(clamp(iPlanetR / max(iHeightR, iPlanetR), -1.0f, 1.0f));
  float beta = viewLat + horizonAngle;

  float v = 0.0f;
  if ( beta < 0.0f )
  {
    float coord = -beta / max(kSkyPi * 0.5f - horizonAngle, 1e-4f);
    v = 0.5f - 0.5f * sqrt(clamp(coord, 0.0f, 1.0f));
  }
  else
  {
    float coord = beta / max(kSkyPi * 0.5f + horizonAngle, 1e-4f);
    v = 0.5f + 0.5f * sqrt(clamp(coord, 0.0f, 1.0f));
  }

  float azim = atan2(d.z, d.x); // [-pi, +pi]
  float u = frac(azim / (2.0f * kSkyPi) + 0.5f);
  return float2(u, clamp(v, 0.0f, 1.0f));
}

public float3 UvToSkyViewDir( float2 iUv, float iHeightR, float iPlanetR )
{
  float horizonAngle = acos(clamp(iPlanetR / max(iHeightR, iPlanetR), -1.0f, 1.0f));
  float beta = 0.0f;
  if ( iUv.y < 0.5f )
  {
    float t = 1.0f - 2.0f * iUv.y;
    beta = -(t * t) * max(kSkyPi * 0.5f - horizonAngle, 1e-4f);
  }
  else
  {
    float t = 2.0f * iUv.y - 1.0f;
    beta = (t * t) * max(kSkyPi * 0.5f + horizonAngle, 1e-4f);
  }

  float viewLat = clamp(beta - horizonAngle, -kSkyPi * 0.5f + 1e-4f, kSkyPi * 0.5f - 1e-4f);
  float azim    = (iUv.x - 0.5f) * (2.0f * kSkyPi);
  float cosLat  = cos(viewLat);
  return normalize(float3(cosLat * cos(azim), sin(viewLat), cosLat * sin(azim)));
}

// ----------------------------------------------------------------------------
// Sky Radiance Evaluation (Sky-View LUT + Analytical Limb-Darkened Sun Disk)
// ----------------------------------------------------------------------------

public float3 EvaluateSkyRadiance( SkyAtmosphereGpuParams iP, float3 iViewDir, bool iIncludeSunDisk )
{
  float3 dir = normalize(iViewDir);
  float heightR = iP._PlanetRadiusKm + max(iP._CameraAltitudeKm, 0.001f);

  float3 sky = float3(0.0f);
  if ( iP._SkyViewLutIdx != 0xFFFFFFFFu )
  {
    float2 uv = SkyViewDirToUv(dir, heightR, iP._PlanetRadiusKm);
    SamplerState samp = GetBindlessSampler(iP._ClampSamplerIdx);
    sky = GetBindlessTexture(iP._SkyViewLutIdx).SampleLevel(samp, uv, 0.0f).rgb;
  }

  if ( iIncludeSunDisk )
  {
    float cosTheta = dot(dir, iP._SunDir);
    if ( cosTheta >= iP._SunCosAngularRadius )
    {
      // Planet occlusion check
      float3 camOrigin = float3(0.0f, heightR, 0.0f);
      float tGround = RaySphereIntersectNearest(camOrigin, dir, iP._PlanetRadiusKm);
      if ( tGround < 0.0f )
      {
        float3 trans = SampleTransmittanceLut(iP, heightR, dir.y);
        float edge   = saturate((cosTheta - iP._SunCosAngularRadius) / max(1.0f - iP._SunCosAngularRadius, 1e-6f));
        float limb   = pow(edge, 0.25f);
        // Physical sun disk radiance scaled to match atmospheric scattering
        sky += iP._SunTint * trans * (iP._SunIlluminance * 12.0f * limb);
      }
    }
  }

  return max(sky, float3(0.0f));
}

// ----------------------------------------------------------------------------
// 3D Aerial Perspective Volume Atlas (32x32x32 packed in 256x128 = 8x4 slices)
// ----------------------------------------------------------------------------

static const uint kApSliceRes  = 32u;
static const uint kApGridCols  = 8u;
static const uint kApGridRows  = 4u;
static const uint kApNumSlices = 32u;

public float4 SampleAerialPerspectiveSlice( Texture2D iAtlas, SamplerState iSamp, float2 iScreenUv, uint iSlice )
{
  uint s    = min(iSlice, kApNumSlices - 1u);
  uint col  = s % kApGridCols;
  uint row  = s / kApGridCols;
  // Clamp UV inside the 32x32 tile by half-texel to avoid neighbor-slice bleed
  float2 clampedUv = clamp(iScreenUv, float2(0.5f / float(kApSliceRes)), float2(1.0f - 0.5f / float(kApSliceRes)));
  float2 atlasUv   = (float2(float(col), float(row)) + clampedUv) / float2(float(kApGridCols), float(kApGridRows));
  return iAtlas.SampleLevel(iSamp, atlasUv, 0.0f);
}

public float4 EvaluateAerialPerspective( SkyAtmosphereGpuParams iP, float2 iScreenUv, float iViewDistWorld )
{
  if ( ( ( iP._ActiveFlags & 2u ) == 0u ) || ( iP._AerialPerspLutIdx == 0xFFFFFFFFu ) || ( iP._AerialPerspectiveScale <= 1e-4f ) )
    return float4(0.0f, 0.0f, 0.0f, 1.0f);

  float distKm = max(iViewDistWorld * iP._WorldUnitScaleKm, 0.0f);
  float maxKm  = max(iP._AerialPerspectiveMaxKm, 0.1f);
  float sliceF = sqrt(saturate(distKm / maxKm)) * float(kApNumSlices - 1u);

  uint  s0   = min(uint(floor(sliceF)), kApNumSlices - 1u);
  uint  s1   = min(s0 + 1u, kApNumSlices - 1u);
  float frac = saturate(sliceF - float(s0));

  Texture2D    apTex = GetBindlessTexture(iP._AerialPerspLutIdx);
  SamplerState samp  = GetBindlessSampler(iP._ClampSamplerIdx);

  float4 ap0 = SampleAerialPerspectiveSlice(apTex, samp, iScreenUv, s0);
  float4 ap1 = SampleAerialPerspectiveSlice(apTex, samp, iScreenUv, s1);
  float4 ap  = lerp(ap0, ap1, frac);

  // Fade out gracefully at very near distances (< 1m)
  float nearFade = saturate(distKm / (maxKm * 0.0005f));
  float3 inScat  = ap.rgb * nearFade * iP._AerialPerspectiveScale;
  float  trans   = lerp(1.0f, saturate(ap.a), nearFade * saturate(iP._AerialPerspectiveScale));
  return float4(inScat, trans);
}
