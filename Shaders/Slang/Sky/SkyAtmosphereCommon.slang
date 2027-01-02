// Shared Hillaire 2020 Sky Atmosphere parameters, LUT UV mappings, scattering math,
// and evaluation helpers (consumed by Sky LUT passes, DeferredPipeline, and PathTracerPipeline).

module SkyAtmosphereCommon;

import Bindless;

static const float kSkyPi = 3.14159265358979323846f;

public static const uint kSkyFlagActive            = 1u << 0u;
public static const uint kSkyFlagAerialPerspective = 1u << 1u;
public static const uint kSkyFlagNight             = 1u << 2u;
public static const uint kSkyFlagClouds            = 1u << 3u;
public static const uint kSkyFlagCloudShadows      = 1u << 4u;
public static const uint kSkyFlagHeightFog         = 1u << 5u;
public static const uint kSkyFlagSunShafts         = 1u << 6u;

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
  public uint     _ActiveFlags; // bitmask of kSkyFlag*

  public float3   _MoonDir;
  public float    _MoonCosAngularRadius;

  public float3   _MoonTint;
  public float    _MoonPhase;

  public float    _MoonLightIntensity;
  public float    _StarIntensity;
  public float    _StarTwinkleSpeed;
  public float    _MilkyWayIntensity;

  public float    _SkyTimeSeconds;
  public float    _CloudCoverage;
  public float    _CloudDensity;
  public float    _CloudAltitudeKm;

  public float2   _CloudWindOffset;
  public float    _CloudScale;
  public float    _CirrusCoverage;

  public float    _CloudShadowStrength;
  public float    _FogDensity;
  public float    _FogHeightFalloff;
  public float    _FogBaseHeight;

  public float3   _FogTint;
  public float    _FogStartDistance;

  public float    _FogMaxOpacity;
  public float    _FogSunInscattering;
  public float    _SunShaftIntensity;
  public float    _Pad0;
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
// Fast Sin-Free Procedural Noise Helpers (SPIR-V & Metal MSL safe)
// ----------------------------------------------------------------------------

float SkyHash21( float2 iP )
{
  float3 p3 = frac(float3(iP.xyx) * 0.1031f);
  p3 += dot(p3, p3.yzx + 33.33f);
  return frac((p3.x + p3.y) * p3.z);
}

float3 SkyHash33( float3 iP )
{
  float3 p3 = frac(iP * float3(0.1031f, 0.1030f, 0.0973f));
  p3 += dot(p3, p3.yxz + 33.33f);
  return frac((p3.xxy + p3.yxx) * p3.zyx);
}

float SkyValueNoise2D( float2 iP )
{
  float2 i = floor(iP);
  float2 f = iP - i;
  float2 u = f * f * (3.0f - 2.0f * f);

  float a = SkyHash21(i);
  float b = SkyHash21(i + float2(1.0f, 0.0f));
  float c = SkyHash21(i + float2(0.0f, 1.0f));
  float d = SkyHash21(i + float2(1.0f, 1.0f));

  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float SkyValueNoise3D( float3 iP )
{
  float3 i = floor(iP);
  float3 f = iP - i;
  float3 u = f * f * (3.0f - 2.0f * f);

  float n000 = SkyHash33(i + float3(0.0f, 0.0f, 0.0f)).x;
  float n100 = SkyHash33(i + float3(1.0f, 0.0f, 0.0f)).x;
  float n010 = SkyHash33(i + float3(0.0f, 1.0f, 0.0f)).x;
  float n110 = SkyHash33(i + float3(1.0f, 1.0f, 0.0f)).x;
  float n001 = SkyHash33(i + float3(0.0f, 0.0f, 1.0f)).x;
  float n101 = SkyHash33(i + float3(1.0f, 0.0f, 1.0f)).x;
  float n011 = SkyHash33(i + float3(0.0f, 1.0f, 1.0f)).x;
  float n111 = SkyHash33(i + float3(1.0f, 1.0f, 1.0f)).x;

  float nx00 = lerp(n000, n100, u.x);
  float nx10 = lerp(n010, n110, u.x);
  float nx01 = lerp(n001, n101, u.x);
  float nx11 = lerp(n011, n111, u.x);

  float nxy0 = lerp(nx00, nx10, u.y);
  float nxy1 = lerp(nx01, nx11, u.y);

  return lerp(nxy0, nxy1, u.z);
}

float2 SkyRotateOctave( float2 iP )
{
  return float2(iP.x * 0.8f - iP.y * 0.6f, iP.x * 0.6f + iP.y * 0.8f) * 2.03f;
}

float SkyFbm2D_2( float2 iP )
{
  float n0 = SkyValueNoise2D(iP);
  float n1 = SkyValueNoise2D(SkyRotateOctave(iP));
  return 0.6667f * n0 + 0.3333f * n1;
}

float SkyFbm2D_4( float2 iP )
{
  float2 p = iP;
  float sum = 0.0f;
  float amp = 0.5f;
  float norm = 0.0f;
  for ( uint i = 0u; i < 4u; ++i )
  {
    float n = SkyValueNoise2D(p);
    sum += amp * n;
    norm += amp;
    p = SkyRotateOctave(p);
    amp *= 0.5f;
  }
  float fbm = sum / max(norm, 1e-4f);
  return lerp(fbm, 1.0f - abs(fbm * 2.0f - 1.0f), 0.30f);
}

// ----------------------------------------------------------------------------
// Night Sky (Procedural Stars, Milky Way Band, Phased Moon Disk)
// ----------------------------------------------------------------------------

float3 EvaluateStarLayer( float3 iD, float iScale, float iThresh, float iTime, float iTwinkleSpeed )
{
  float3 p     = iD * iScale;
  float3 cell  = floor(p);
  float3 local = p - cell;
  float3 h     = SkyHash33(cell);
  if ( h.z <= iThresh )
    return float3(0.0f);

  float3 starPos = float3(0.25f) + frac(h * float3(13.7f, 29.3f, 47.1f)) * 0.5f;
  float  dist    = length(local - starPos);
  if ( dist >= 0.14f )
    return float3(0.0f);
  float  spot    = 1.0f - smoothstep(0.0f, 0.14f, dist);
  spot = spot * spot * spot;

  float mag = pow(saturate((h.z - iThresh) / max(1.0f - iThresh, 1e-4f)), 2.5f);
  float3 tint = lerp(float3(1.0f, 0.76f, 0.55f), float3(0.72f, 0.84f, 1.0f), h.x);

  float twinkle = 1.0f;
  if ( iTwinkleSpeed > 1e-3f )
    twinkle = 0.78f + 0.22f * sin(iTime * iTwinkleSpeed + h.y * 62.83185f);

  return tint * (spot * mag * twinkle);
}

public float3 EvaluateNightSky( SkyAtmosphereGpuParams iP, float3 iDir, float iHeightR, bool iIncludeMoonDisk )
{
  if ( ( ( iP._ActiveFlags & kSkyFlagNight ) == 0u ) || ( iDir.y <= -0.02f ) )
    return float3(0.0f);

  float3 camOrigin = float3(0.0f, iHeightR, 0.0f);
  if ( RaySphereIntersectNearest(camOrigin, iDir, iP._PlanetRadiusKm) > 0.0f )
    return float3(0.0f);

  float nightVis = 1.0f - smoothstep(-0.14f, 0.04f, iP._SunDir.y);
  float cosMoon  = dot(iDir, iP._MoonDir);
  bool  insideMoon = ( cosMoon >= iP._MoonCosAngularRadius ) && ( iP._MoonDir.y > -0.05f );

  float3 nightCol = float3(0.0f);

  if ( ( nightVis > 1e-3f ) && ( iP._StarIntensity > 1e-4f ) && !insideMoon )
  {
    float3 brightStars = EvaluateStarLayer(iDir, 180.0f, 0.86f, iP._SkyTimeSeconds, iP._StarTwinkleSpeed) * 0.85f;
    float3 faintStars  = EvaluateStarLayer(iDir, 340.0f, 0.82f, iP._SkyTimeSeconds, iP._StarTwinkleSpeed * 0.7f) * 0.30f;
    nightCol += (brightStars + faintStars) * (iP._StarIntensity * nightVis);
  }

  if ( ( nightVis > 1e-3f ) && ( iP._MilkyWayIntensity > 1e-4f ) && !insideMoon )
  {
    float3 galUp = normalize(float3(0.48f, 0.62f, -0.62f));
    float  band  = exp(-abs(dot(iDir, galUp)) * 5.5f);
    if ( band > 0.01f )
    {
      float n1   = SkyValueNoise3D(iDir * 4.5f + float3(1.3f, 2.1f, 0.7f));
      float n2   = SkyValueNoise3D(iDir * 11.0f + float3(4.2f, 0.5f, 3.8f));
      float rift = SkyValueNoise3D(iDir * 6.5f + float3(-2.4f, 1.9f, 5.1f));
      float mw   = band * (0.45f * n1 + 0.55f * n2) * smoothstep(0.28f, 0.68f, rift + 0.25f);
      nightCol += float3(0.012f, 0.016f, 0.028f) * (mw * iP._MilkyWayIntensity * nightVis);
    }
  }

  if ( iIncludeMoonDisk && insideMoon )
  {
    float3 upRef     = ( abs(iP._MoonDir.y) < 0.99f ) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 moonRight = normalize(cross(upRef, iP._MoonDir));
    float3 moonUp    = cross(iP._MoonDir, moonRight);

    float  sinRad  = sqrt(max(1.0f - iP._MoonCosAngularRadius * iP._MoonCosAngularRadius, 1e-6f));
    float2 diskUv  = float2(dot(iDir, moonRight), dot(iDir, moonUp)) / sinRad;
    float  diskR2  = dot(diskUv, diskUv);
    float  zSphere = sqrt(max(1.0f - diskR2, 0.0f));
    float3 nLocal  = normalize(float3(diskUv.x, diskUv.y, zSphere));

    float  phaseAngle = (clamp(iP._MoonPhase, 0.0f, 1.0f) * 2.0f - 1.0f) * kSkyPi;
    float3 lLocal     = normalize(float3(sin(phaseAngle), 0.12f * sin(phaseAngle), cos(phaseAngle)));
    float  ndotl      = smoothstep(-0.06f, 0.12f, dot(nLocal, lLocal));
    float  earthshine = 0.025f;
    float  maria      = lerp(0.68f, 1.05f, SkyFbm2D_2(diskUv * 2.6f + float2(4.2f, 1.7f)));
    float  limbAa     = 1.0f - smoothstep(0.92f, 1.0f, sqrt(diskR2));

    nightCol += iP._MoonTint * maria * (earthshine + ndotl * max(iP._MoonLightIntensity, 0.1f) * 2.8f) * limbAa;
  }

  float3 trans = SampleTransmittanceLut(iP, iHeightR, max(iDir.y, 0.01f));
  return max(nightCol * trans * iP._SkyLuminanceFactor, float3(0.0f));
}

// ----------------------------------------------------------------------------
// Lightweight Dual Curved-Dome Procedural Clouds (Cumulus + High Cirrus)
// ----------------------------------------------------------------------------

public void EvaluateCloudLayers(
  SkyAtmosphereGpuParams iP,
  float3                 iDir,
  float                  iHeightR,
  out float3             oScat,
  out float              oTrans )
{
  oScat  = float3(0.0f);
  oTrans = 1.0f;

  if ( ( ( iP._ActiveFlags & kSkyFlagClouds ) == 0u ) || ( iDir.y <= 0.005f ) )
    return;
  if ( ( iP._CloudCoverage <= 1e-3f ) && ( iP._CirrusCoverage <= 1e-3f ) )
    return;

  float horizonFade = smoothstep(0.005f, 0.085f, iDir.y);
  float3 camOrigin  = float3(0.0f, iHeightR, 0.0f);

  float  sunWeight = smoothstep(-0.06f, 0.06f, iP._SunDir.y);
  float3 domDir    = ( sunWeight >= 0.5f ) ? iP._SunDir : iP._MoonDir;
  float  domAltKm  = max(iP._CloudAltitudeKm, 0.3f);
  float  domR      = iP._PlanetRadiusKm + domAltKm;

  float3 sunTrans   = SampleTransmittanceLut(iP, domR, max(iP._SunDir.y, 0.02f));
  float3 moonTrans  = SampleTransmittanceLut(iP, domR, max(iP._MoonDir.y, 0.02f));
  float  moonPhaseF = 0.15f + 0.85f * sin(clamp(iP._MoonPhase, 0.0f, 1.0f) * kSkyPi);
  float3 sunCol     = iP._SunTint * sunTrans * (iP._SunIlluminance * 0.22f * smoothstep(-0.04f, 0.05f, iP._SunDir.y));
  float3 moonCol    = iP._MoonTint * moonTrans * (iP._MoonLightIntensity * 0.055f * moonPhaseF * smoothstep(-0.02f, 0.08f, iP._MoonDir.y) * (1.0f - sunWeight));
  float3 lightCol   = sunCol + moonCol;

  float3 ambientSky = float3(0.02f, 0.03f, 0.05f);
  float3 horizonSky = ambientSky;
  if ( iP._SkyViewLutIdx != 0xFFFFFFFFu )
  {
    SamplerState samp = GetBindlessSampler(iP._ClampSamplerIdx);
    Texture2D    svTex = GetBindlessTexture(iP._SkyViewLutIdx);
    float3 zenithCol  = svTex.SampleLevel(samp, SkyViewDirToUv(float3(0.0f, 1.0f, 0.0f), iHeightR, iP._PlanetRadiusKm), 0.0f).rgb;
    float3 horizDir   = normalize(float3(iDir.x, 0.06f, iDir.z));
    horizonSky        = svTex.SampleLevel(samp, SkyViewDirToUv(horizDir, iHeightR, iP._PlanetRadiusKm), 0.0f).rgb;
    ambientSky        = lerp(horizonSky, zenithCol, 0.45f) * 0.72f;
  }

  float cosTheta = dot(iDir, domDir);
  float hgPhase  = lerp(CornetteShanksMiePhase(cosTheta, 0.72f), 0.25f, 0.35f);

  // 1. High Cirrus Layer (rendered behind cumulus)
  if ( iP._CirrusCoverage > 1e-3f )
  {
    float cirrusAltKm = max(iP._CloudAltitudeKm * 3.2f, 7.5f);
    float tCirrus = RaySphereIntersectNearest(camOrigin, iDir, iP._PlanetRadiusKm + cirrusAltKm);
    if ( tCirrus > 0.0f )
    {
      float3 hitPos  = camOrigin + iDir * tCirrus;
      float2 cUv     = (hitPos.xz * (iP._CloudScale * 0.55f) + iP._CloudWindOffset * 0.45f) * float2(1.0f, 2.2f);
      float  n       = SkyFbm2D_2(cUv);
      float  cThresh = 1.0f - clamp(iP._CirrusCoverage, 0.0f, 1.0f) * 0.75f;
      float  cAlpha  = smoothstep(cThresh, cThresh + 0.32f, n) * 0.42f * horizonFade * exp(-tCirrus * 0.004f);
      if ( cAlpha > 1e-4f )
      {
        float3 cCol = (ambientSky * 1.15f + lightCol * (0.55f + 0.45f * hgPhase)) * iP._SkyLuminanceFactor;
        oScat  = cCol * cAlpha;
        oTrans = 1.0f - cAlpha;
      }
    }
  }

  // 2. Main Cumulus Layer (1-tap directional self-shadowing + powder + silver lining)
  if ( ( iP._CloudCoverage > 1e-3f ) && ( iP._CloudDensity > 1e-3f ) )
  {
    float cumulusAltKm = max(iP._CloudAltitudeKm, 0.3f);
    float tCumulus = RaySphereIntersectNearest(camOrigin, iDir, iP._PlanetRadiusKm + cumulusAltKm);
    if ( tCumulus > 0.0f )
    {
      float3 hitPos  = camOrigin + iDir * tCumulus;
      float2 cloudUv = hitPos.xz * iP._CloudScale + iP._CloudWindOffset;
      float  n       = SkyFbm2D_4(cloudUv);
      float  thresh  = 1.0f - clamp(iP._CloudCoverage, 0.0f, 1.0f) * 0.85f;
      float  rawCov  = smoothstep(thresh, thresh + 0.28f, n);
      if ( rawCov > 1e-4f )
      {
        float density = rawCov * iP._CloudDensity;
        float optical = density * 2.2f;
        float alpha   = saturate(1.0f - exp(-optical)) * horizonFade;

        // 1-tap directional offset toward dominant light for Beer-Lambert self-shadowing
        float  nShadow       = SkyFbm2D_2(cloudUv + domDir.xz * 0.35f);
        float  shadowCov     = smoothstep(thresh, thresh + 0.28f, nShadow) * iP._CloudDensity;
        float  shadowOptical = shadowCov * 2.4f;
        float  beer          = exp(-shadowOptical);
        float  powder        = 1.0f - exp(-density * 2.0f);
        float  directTerm    = beer * (0.35f + 0.65f * powder) * (0.55f + 0.85f * hgPhase);

        float3 cloudCol = (ambientSky * (0.65f + 0.35f * (1.0f - density * 0.5f)) + lightCol * directTerm) * iP._SkyLuminanceFactor;
        float  distFade = exp(-tCumulus * 0.012f);
        cloudCol = lerp(horizonSky, cloudCol, distFade);

        oScat  = cloudCol * alpha + oScat * (1.0f - alpha);
        oTrans = oTrans * (1.0f - alpha);
      }
    }
  }
}

// ----------------------------------------------------------------------------
// Sky Radiance Evaluation (Sky-View LUT + Sun Disk + Night Sky + Clouds)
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

  sky += EvaluateNightSky(iP, dir, heightR, iIncludeSunDisk);

  float3 cloudScat;
  float  cloudTrans;
  EvaluateCloudLayers(iP, dir, heightR, cloudScat, cloudTrans);
  sky = sky * cloudTrans + cloudScat;

  return max(sky, float3(0.0f));
}

// ----------------------------------------------------------------------------
// Projected Cloud Ground Shadow & Atmosphere-Coupled Exponential Height Fog
// ----------------------------------------------------------------------------

public float EvaluateCloudShadow( SkyAtmosphereGpuParams iP, float3 iWorldPos, float3 iLightDir )
{
  const uint requiredFlags = kSkyFlagClouds | kSkyFlagCloudShadows;
  if ( ( ( iP._ActiveFlags & requiredFlags ) != requiredFlags ) || ( iP._CloudShadowStrength <= 1e-3f ) || ( iP._CloudCoverage <= 1e-3f ) || ( iLightDir.y <= 0.05f ) )
    return 1.0f;

  float  altKm   = max(iP._CloudAltitudeKm, 0.3f);
  float3 posKm   = iWorldPos * iP._WorldUnitScaleKm;
  float  tCloud  = max(altKm - posKm.y, 0.0f) / max(iLightDir.y, 0.05f);
  float2 projXZ  = posKm.xz + iLightDir.xz * tCloud;
  float2 cloudUv = projXZ * iP._CloudScale + iP._CloudWindOffset;

  float n      = SkyFbm2D_2(cloudUv);
  float thresh = 1.0f - clamp(iP._CloudCoverage, 0.0f, 1.0f) * 0.85f;
  float cov    = smoothstep(thresh, thresh + 0.28f, n);

  float elevFade = smoothstep(0.05f, 0.20f, iLightDir.y);
  return 1.0f - saturate(cov * iP._CloudShadowStrength * elevFade);
}

public float4 EvaluateHeightFog(
  SkyAtmosphereGpuParams iP,
  float3                 iCameraPos,
  float3                 iWorldPos,
  float3                 iViewDir,
  float                  iViewDistWorld )
{
  if ( ( ( iP._ActiveFlags & kSkyFlagHeightFog ) == 0u ) || ( iP._FogDensity <= 1e-6f ) )
    return float4(0.0f);

  float d = max(iViewDistWorld - max(iP._FogStartDistance, 0.0f), 0.0f);
  if ( d <= 1e-4f )
    return float4(0.0f);

  float  dirLen = length(iViewDir);
  float3 dir    = ( dirLen > 1e-5f ) ? (iViewDir / dirLen) : float3(0.0f, 0.0f, -1.0f);

  float falloff      = max(iP._FogHeightFalloff, 1e-4f);
  float relCamY      = iCameraPos.y - iP._FogBaseHeight;
  float densityAtCam = iP._FogDensity * exp(clamp(-falloff * relCamY, -20.0f, 10.0f));
  float deltaH       = dir.y * d * falloff;
  float lineIntegral = ( abs(deltaH) > 1e-4f )
    ? (densityAtCam * (1.0f - exp(clamp(-deltaH, -30.0f, 20.0f))) / deltaH)
    : densityAtCam;

  float fogFactor = clamp(1.0f - exp(-max(lineIntegral * d, 0.0f)), 0.0f, clamp(iP._FogMaxOpacity, 0.0f, 1.0f));
  if ( fogFactor <= 1e-5f )
    return float4(0.0f);

  float heightR = iP._PlanetRadiusKm + max(iP._CameraAltitudeKm, 0.001f);
  float3 baseColor = float3(0.012f, 0.018f, 0.032f);
  if ( iP._SkyViewLutIdx != 0xFFFFFFFFu )
  {
    float3 horizDir   = normalize(float3(dir.x, 0.05f, dir.z));
    float2 uv         = SkyViewDirToUv(horizDir, heightR, iP._PlanetRadiusKm);
    SamplerState samp = GetBindlessSampler(iP._ClampSamplerIdx);
    baseColor         = GetBindlessTexture(iP._SkyViewLutIdx).SampleLevel(samp, uv, 0.0f).rgb;
  }

  float  sunWeight  = smoothstep(-0.035f, 0.01f, iP._SunDir.y);
  float3 domDir     = ( sunWeight >= 0.5f ) ? iP._SunDir : iP._MoonDir;
  float  cosLight   = dot(dir, normalize(domDir));
  float  phase      = CornetteShanksMiePhase(cosLight, 0.65f);

  float3 sunTrans   = SampleTransmittanceLut(iP, heightR, max(iP._SunDir.y, 0.01f));
  float3 moonTrans  = SampleTransmittanceLut(iP, heightR, max(iP._MoonDir.y, 0.01f));
  float  moonPhaseF = 0.15f + 0.85f * sin(clamp(iP._MoonPhase, 0.0f, 1.0f) * kSkyPi);
  float3 sunLight   = iP._SunTint * sunTrans * (iP._SunIlluminance * 0.25f * sunWeight);
  float3 moonLight  = iP._MoonTint * moonTrans * (iP._MoonLightIntensity * 0.25f * moonPhaseF * (1.0f - sunWeight) * smoothstep(-0.02f, 0.06f, iP._MoonDir.y));
  float3 inScat     = (sunLight + moonLight) * (phase * max(iP._FogSunInscattering, 0.0f));

  float3 fogColor = max((baseColor + inScat) * max(iP._FogTint, float3(0.0f)), float3(0.0f));
  return float4(fogColor, fogFactor);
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
