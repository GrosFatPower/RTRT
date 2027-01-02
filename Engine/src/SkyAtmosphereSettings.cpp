#include "SkyAtmosphereSettings.h"

#include <algorithm>
#include <cmath>

namespace RTRT
{

namespace
{

constexpr float kPi     = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

float RaySphereIntersectPositive( const Vec3 & iOrigin, const Vec3 & iDir, float iRadius )
{
  const float b    = glm::dot(iOrigin, iDir);
  const float c    = glm::dot(iOrigin, iOrigin) - iRadius * iRadius;
  const float disc = b * b - c;
  if ( disc < 0.0f )
    return -1.0f;
  const float sqrtDisc = std::sqrt(disc);
  const float t0 = -b - sqrtDisc;
  const float t1 = -b + sqrtDisc;
  if ( t0 > 0.0f )
    return t0;
  return ( t1 > 0.0f ) ? t1 : -1.0f;
}

float CornetteShanksPhase( float iCosTheta, float iG )
{
  const float g  = std::clamp(iG, -0.99f, 0.99f);
  const float g2 = g * g;
  const float num = 3.0f * (1.0f - g2) * (1.0f + iCosTheta * iCosTheta);
  const float denom = 8.0f * kPi * (2.0f + g2) * std::pow(std::max(1.0f + g2 - 2.0f * g * iCosTheta, 1e-4f), 1.5f);
  return num / std::max(denom, 1e-6f);
}

float CpuSmoothstep( float iEdge0, float iEdge1, float iX )
{
  const float t = std::clamp(( iX - iEdge0 ) / std::max(iEdge1 - iEdge0, 1e-6f), 0.0f, 1.0f);
  return t * t * ( 3.0f - 2.0f * t );
}

float CpuGridHash21( int iX, int iY )
{
  uint32_t h = static_cast<uint32_t>(iX) * 374761393u + static_cast<uint32_t>(iY) * 668265263u;
  h = ( h ^ ( h >> 13u ) ) * 1274126177u;
  h ^= ( h >> 16u );
  return static_cast<float>(h & 0x00FFFFFFu) * ( 1.0f / 16777215.0f );
}

Vec3 CpuHash33( int iX, int iY, int iZ )
{
  uint32_t h = static_cast<uint32_t>(iX) * 374761393u
             + static_cast<uint32_t>(iY) * 668265263u
             + static_cast<uint32_t>(iZ) * 2147483647u;
  h = ( h ^ ( h >> 13u ) ) * 1274126177u;
  const uint32_t h1 = h ^ ( h >> 16u );
  const uint32_t h2 = ( h1 * 2246822519u ) ^ ( h1 >> 13u );
  const uint32_t h3 = ( h2 * 3266489917u ) ^ ( h2 >> 16u );
  constexpr float kNorm = 1.0f / 16777215.0f;
  return Vec3(
    static_cast<float>(h1 & 0x00FFFFFFu) * kNorm,
    static_cast<float>(h2 & 0x00FFFFFFu) * kNorm,
    static_cast<float>(h3 & 0x00FFFFFFu) * kNorm);
}

float CpuValueNoise2D( float iX, float iY )
{
  const float fx = std::floor(iX);
  const float fy = std::floor(iY);
  const int   ix = static_cast<int>(fx);
  const int   iy = static_cast<int>(fy);

  const float tx = iX - fx;
  const float ty = iY - fy;
  const float ux = tx * tx * ( 3.0f - 2.0f * tx );
  const float uy = ty * ty * ( 3.0f - 2.0f * ty );

  const float a = CpuGridHash21(ix,     iy);
  const float b = CpuGridHash21(ix + 1, iy);
  const float c = CpuGridHash21(ix,     iy + 1);
  const float d = CpuGridHash21(ix + 1, iy + 1);

  const float ab = a + ( b - a ) * ux;
  const float cd = c + ( d - c ) * ux;
  return ab + ( cd - ab ) * uy;
}

float CpuFbm2D_2( float iX, float iY )
{
  const float n0 = CpuValueNoise2D(iX, iY);
  const float rx = ( iX * 0.8f - iY * 0.6f ) * 2.03f;
  const float ry = ( iX * 0.6f + iY * 0.8f ) * 2.03f;
  return 0.6667f * n0 + 0.3333f * CpuValueNoise2D(rx, ry);
}

Vec3 EvaluateCpuStarLayer( const Vec3 & iDir, float iScale, float iThresh, float iTime, float iTwinkleSpeed )
{
  const Vec3  p  = iDir * iScale;
  const float fx = std::floor(p.x);
  const float fy = std::floor(p.y);
  const float fz = std::floor(p.z);
  const Vec3  local = p - Vec3(fx, fy, fz);

  const Vec3 h = CpuHash33(static_cast<int>(fx), static_cast<int>(fy), static_cast<int>(fz));
  if ( h.z <= iThresh )
    return Vec3(0.0f);

  const Vec3 starPos(
    0.25f + ( h.x * 13.7f - std::floor(h.x * 13.7f) ) * 0.5f,
    0.25f + ( h.y * 29.3f - std::floor(h.y * 29.3f) ) * 0.5f,
    0.25f + ( h.z * 47.1f - std::floor(h.z * 47.1f) ) * 0.5f);

  const float dist = glm::length(local - starPos);
  if ( dist >= 0.14f )
    return Vec3(0.0f);
  float spot = 1.0f - CpuSmoothstep(0.0f, 0.14f, dist);
  spot = spot * spot * spot;

  const float mag = std::pow(std::clamp(( h.z - iThresh ) / std::max(1.0f - iThresh, 1e-4f), 0.0f, 1.0f), 2.5f);
  const Vec3  tint = glm::mix(Vec3(1.0f, 0.76f, 0.55f), Vec3(0.72f, 0.84f, 1.0f), h.x);

  float twinkle = 1.0f;
  if ( iTwinkleSpeed > 1e-3f )
    twinkle = 0.78f + 0.22f * std::sin(iTime * iTwinkleSpeed + h.y * 62.83185f);

  return tint * ( spot * mag * twinkle );
}

} // namespace

// ----------------------------------------------------------------------------
// Sun Astronomy
// ----------------------------------------------------------------------------

Vec3 ComputeSunDirection( const SkyAtmosphereSettings & iSettings )
{
  if ( iSettings._UseDirectSunAngles )
  {
    const float elev = iSettings._DirectSunElevationDeg * kDeg2Rad;
    const float azim = iSettings._DirectSunAzimuthDeg * kDeg2Rad;
    const float cosE = std::cos(elev);
    const float sinE = std::sin(elev);
    return glm::normalize(Vec3(cosE * std::sin(azim), sinE, cosE * std::cos(azim)));
  }

  const float hourAngle = ( iSettings._TimeOfDayHours - 12.0f ) * 15.0f * kDeg2Rad;
  const float latRad    = std::clamp(iSettings._LatitudeDeg, -89.0f, 89.0f) * kDeg2Rad;
  const float azimRad   = iSettings._SunAzimuthDeg * kDeg2Rad;

  const float sinH = std::sin(hourAngle);
  const float cosH = std::cos(hourAngle);
  const float sinL = std::sin(latRad);
  const float cosL = std::cos(latRad);

  // Local arc: 6:00 -> (+1, 0, 0), 12:00 -> (0, cosL, sinL), 18:00 -> (-1, 0, 0), 0:00 -> (0, -cosL, -sinL)
  const Vec3 localDir(-sinH, cosH * cosL, cosH * sinL);

  const float cosA = std::cos(azimRad);
  const float sinA = std::sin(azimRad);
  const Vec3 worldDir(
    localDir.x * cosA + localDir.z * sinA,
    localDir.y,
    -localDir.x * sinA + localDir.z * cosA);

  return glm::normalize(worldDir);
}

Vec3 ComputeMoonDirection( const SkyAtmosphereSettings & iSettings )
{
  if ( iSettings._UseDirectSunAngles )
  {
    const Vec3 sunDir = ComputeSunDirection(iSettings);
    return glm::normalize(Vec3(-sunDir.x, -sunDir.y + 0.18f, -sunDir.z + 0.12f));
  }

  // Opposite sun arc with slight orbital inclination so the moon arcs high at midnight
  const float moonHourAngle = ( iSettings._TimeOfDayHours - 12.0f ) * 15.0f * kDeg2Rad + kPi;
  const float moonLatRad    = std::clamp(iSettings._LatitudeDeg - 12.0f, -89.0f, 89.0f) * kDeg2Rad;
  const float azimRad       = ( iSettings._SunAzimuthDeg + 15.0f ) * kDeg2Rad;

  const float sinH = std::sin(moonHourAngle);
  const float cosH = std::cos(moonHourAngle);
  const float sinL = std::sin(moonLatRad);
  const float cosL = std::cos(moonLatRad);

  const Vec3 localDir(-sinH, cosH * cosL, cosH * sinL);

  const float cosA = std::cos(azimRad);
  const float sinA = std::sin(azimRad);
  const Vec3 worldDir(
    localDir.x * cosA + localDir.z * sinA,
    localDir.y,
    -localDir.x * sinA + localDir.z * cosA);

  return glm::normalize(worldDir);
}

// ----------------------------------------------------------------------------
// CPU Optical-Depth Transmittance
// ----------------------------------------------------------------------------

Vec3 EvaluateCpuSunTransmittance(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iSunDir,
  float                         iAltitudeKm )
{
  const float planetR = std::max(iSettings._PlanetRadiusKm, 100.0f);
  const float atmoR   = planetR + std::max(iSettings._AtmosphereHeightKm, 1.0f);
  const float alt     = std::max(iAltitudeKm, 0.001f);

  const Vec3 origin(0.0f, planetR + alt, 0.0f);
  const Vec3 dir = glm::normalize(iSunDir);

  // Planet horizon shadow check (with smooth angular fade below horizon)
  const float tGround = RaySphereIntersectPositive(origin, dir, planetR);
  if ( tGround > 0.0f )
    return Vec3(0.0f);

  const float tAtmo = RaySphereIntersectPositive(origin, dir, atmoR);
  if ( tAtmo <= 0.0f )
    return Vec3(1.0f);

  const float rayleighH = std::max(iSettings._RayleighScaleHeightKm, 0.1f);
  const float mieH      = std::max(iSettings._MieScaleHeightKm, 0.05f);
  const float ozoneW    = std::max(iSettings._OzoneWidthKm, 0.1f);
  const Vec3  mieExt    = glm::max(iSettings._MieScattering + iSettings._MieAbsorption, Vec3(0.0f));
  const Vec3  rayExt    = glm::max(iSettings._RayleighScattering, Vec3(0.0f));
  const Vec3  ozExt     = glm::max(iSettings._OzoneAbsorption, Vec3(0.0f));

  constexpr int kSteps = 16;
  const float dt = tAtmo / static_cast<float>(kSteps);
  Vec3 opticalDepth(0.0f);

  for ( int i = 0; i < kSteps; ++i )
  {
    const float t = ( static_cast<float>(i) + 0.5f ) * dt;
    const Vec3  p = origin + dir * t;
    const float h = std::max(glm::length(p) - planetR, 0.0f);

    const float rhoR = std::exp(-h / rayleighH);
    const float rhoM = std::exp(-h / mieH);
    const float rhoO = std::max(0.0f, 1.0f - std::abs(h - iSettings._OzoneCenterAltitudeKm) / ozoneW);

    opticalDepth += ( rayExt * rhoR + mieExt * rhoM + ozExt * rhoO ) * dt;
  }

  return Vec3(
    std::exp(-opticalDepth.x),
    std::exp(-opticalDepth.y),
    std::exp(-opticalDepth.z));
}

// ----------------------------------------------------------------------------
// Auto-Driven Sun Light
// ----------------------------------------------------------------------------

Light BuildAtmosphereSunLight(
  const SkyAtmosphereSettings & iSettings,
  float                         iCameraWorldY )
{
  Light sun;
  sun._Type       = static_cast<float>(LightType::DistantLight);
  sun._CastShadow = true;

  const Vec3  sunDir = ComputeSunDirection(iSettings);
  const float altKm  = std::max(iSettings._CameraAltitudeOffsetKm + iCameraWorldY * iSettings._WorldUnitScaleKm, 0.001f);

  // Smooth horizon fade between -2 deg and +0.5 deg elevation
  const float horizonFade = std::clamp(( sunDir.y + 0.035f ) / 0.045f, 0.0f, 1.0f);
  const float smoothFade  = horizonFade * horizonFade * ( 3.0f - 2.0f * horizonFade );

  if ( iSettings._NightEnabled && iSettings._MoonLightEnabled && ( sunDir.y <= -0.035f ) )
  {
    const float twilightNight       = std::clamp(( -sunDir.y - 0.035f ) / 0.065f, 0.0f, 1.0f);
    const float smoothTwilightNight = twilightNight * twilightNight * ( 3.0f - 2.0f * twilightNight );

    const Vec3  moonDir           = ComputeMoonDirection(iSettings);
    const float moonHorizon       = std::clamp(( moonDir.y + 0.02f ) / 0.08f, 0.0f, 1.0f);
    const float smoothMoonHorizon = moonHorizon * moonHorizon * ( 3.0f - 2.0f * moonHorizon );
    const float phaseFactor       = 0.15f + 0.85f * std::sin(std::clamp(iSettings._MoonPhase, 0.0f, 1.0f) * kPi);

    Vec3 moonEvalDir = moonDir;
    if ( moonEvalDir.y < 0.01f )
      moonEvalDir = glm::normalize(Vec3(moonDir.x, 0.01f, moonDir.z));

    const Vec3 moonTrans = EvaluateCpuSunTransmittance(iSettings, moonEvalDir, altKm);

    sun._Pos          = moonDir;
    sun._Emission     = glm::max(iSettings._MoonTint * moonTrans * ( smoothTwilightNight * smoothMoonHorizon * phaseFactor ), Vec3(0.0f));
    sun._Intensity    = std::max(iSettings._MoonLightIntensity, 0.0f) * 0.25f;
    sun._Radius       = std::sin(std::clamp(iSettings._MoonAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad);
    sun._ShadowRadius = sun._Radius;
    sun._Area         = 1.0f;
    return sun;
  }

  Vec3 evalDir = sunDir;
  if ( evalDir.y < 0.005f )
    evalDir = glm::normalize(Vec3(sunDir.x, 0.005f, sunDir.z));

  const Vec3 transmittance = EvaluateCpuSunTransmittance(iSettings, evalDir, altKm);

  sun._Pos          = sunDir;
  sun._Emission     = glm::max(iSettings._SunTint * transmittance * smoothFade, Vec3(0.0f));
  sun._Intensity    = std::max(iSettings._SunIlluminance, 0.0f) * 0.25f;
  sun._Radius       = std::sin(std::clamp(iSettings._SunAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad);
  sun._ShadowRadius = sun._Radius;
  sun._Area         = 1.0f;

  return sun;
}

// ----------------------------------------------------------------------------
// Time Progression & Presets
// ----------------------------------------------------------------------------

bool AdvanceTimeOfDay( SkyAtmosphereSettings & ioSettings, float iDeltaSeconds )
{
  if ( !ioSettings.IsAtmosphereActive() || ( ioSettings._DayCycleSpeed == 0.0f ) || ( iDeltaSeconds <= 0.0f ) )
    return false;

  ioSettings._TimeOfDayHours = std::fmod(ioSettings._TimeOfDayHours + ioSettings._DayCycleSpeed * iDeltaSeconds, 24.0f);
  if ( ioSettings._TimeOfDayHours < 0.0f )
    ioSettings._TimeOfDayHours += 24.0f;
  return true;
}

void AdvanceSkyAnimation( SkyAtmosphereSettings & ioSettings, float iDeltaSeconds )
{
  if ( !ioSettings.IsAtmosphereActive() || ( iDeltaSeconds <= 0.0f ) )
    return;

  ioSettings._SkyTimeSeconds = std::fmod(ioSettings._SkyTimeSeconds + iDeltaSeconds, 86400.0f);
}

void ApplySkyAtmospherePreset(
  SkyAtmosphereSettings & ioSettings,
  SkyAtmospherePreset     iPreset )
{
  const SkyMode savedMode        = ioSettings._Mode;
  const bool    savedDriveSun    = ioSettings._DriveSunLight;
  const float   savedCycleSpeed  = ioSettings._DayCycleSpeed;
  const float   savedSkyTime     = ioSettings._SkyTimeSeconds;

  SkyAtmosphereSettings defaults;
  defaults._Mode           = savedMode;
  defaults._DriveSunLight  = savedDriveSun;
  defaults._DayCycleSpeed  = savedCycleSpeed;
  defaults._SkyTimeSeconds = savedSkyTime;

  switch ( iPreset )
  {
    case SkyAtmospherePreset::ClearEarth:
    {
      ioSettings = defaults;
      break;
    }
    case SkyAtmospherePreset::GoldenHour:
    {
      ioSettings = defaults;
      ioSettings._UseDirectSunAngles     = false;
      ioSettings._TimeOfDayHours         = 17.65f;
      ioSettings._SunAzimuthDeg          = 120.0f;
      ioSettings._MieScattering          = Vec3(0.0085f, 0.0085f, 0.0085f);
      ioSettings._MieAbsorption          = Vec3(0.0009f, 0.0009f, 0.0009f);
      ioSettings._MieAnisotropy          = 0.84f;
      ioSettings._AerialPerspectiveScale = 1.25f;
      break;
    }
    case SkyAtmospherePreset::HazyDusty:
    {
      ioSettings = defaults;
      ioSettings._TimeOfDayHours         = 14.5f;
      ioSettings._MieScattering          = Vec3(0.018f, 0.016f, 0.013f);
      ioSettings._MieAbsorption          = Vec3(0.003f, 0.004f, 0.006f);
      ioSettings._MieAnisotropy          = 0.72f;
      ioSettings._MieScaleHeightKm       = 2.2f;
      ioSettings._AerialPerspectiveScale = 1.8f;
      break;
    }
    case SkyAtmospherePreset::Mars:
    {
      ioSettings = defaults;
      ioSettings._TimeOfDayHours         = 15.0f;
      ioSettings._PlanetRadiusKm         = 3389.5f;
      ioSettings._AtmosphereHeightKm     = 80.0f;
      ioSettings._GroundAlbedo           = Vec3(0.32f, 0.14f, 0.08f);
      ioSettings._RayleighScattering     = Vec3(0.0199f, 0.0135f, 0.0058f);
      ioSettings._RayleighScaleHeightKm  = 11.1f;
      ioSettings._MieScattering          = Vec3(0.014f, 0.009f, 0.005f);
      ioSettings._MieAbsorption          = Vec3(0.002f, 0.004f, 0.007f);
      ioSettings._MieAnisotropy          = 0.76f;
      ioSettings._MieScaleHeightKm       = 3.5f;
      ioSettings._OzoneAbsorption        = Vec3(0.0f);
      ioSettings._SunIlluminance         = 12.0f;
      ioSettings._AerialPerspectiveScale = 1.5f;
      break;
    }
    case SkyAtmospherePreset::MoonlitNight:
    {
      ioSettings = defaults;
      ioSettings._UseDirectSunAngles = false;
      ioSettings._TimeOfDayHours     = 23.0f;
      ioSettings._NightEnabled       = true;
      ioSettings._MoonLightEnabled   = true;
      ioSettings._StarIntensity      = 1.25f;
      ioSettings._MilkyWayIntensity  = 0.45f;
      ioSettings._MoonPhase          = 0.5f;
      ioSettings._MoonLightIntensity = 1.0f;
      ioSettings._CloudsEnabled      = true;
      ioSettings._CloudCoverage      = 0.25f;
      ioSettings._CirrusCoverage     = 0.20f;
      break;
    }
    case SkyAtmospherePreset::MistyDawn:
    {
      ioSettings = defaults;
      ioSettings._UseDirectSunAngles     = false;
      ioSettings._TimeOfDayHours         = 6.35f;
      ioSettings._SunAzimuthDeg          = 115.0f;
      ioSettings._MieScattering          = Vec3(0.0095f, 0.0095f, 0.0095f);
      ioSettings._AerialPerspectiveScale = 1.35f;
      ioSettings._CloudsEnabled          = true;
      ioSettings._CloudCoverage          = 0.48f;
      ioSettings._FogEnabled             = true;
      ioSettings._FogDensity             = 0.018f;
      ioSettings._FogHeightFalloff       = 0.12f;
      ioSettings._FogStartDistance       = 5.0f;
      ioSettings._FogSunInscattering     = 0.55f;
      ioSettings._SunShaftsEnabled       = true;
      ioSettings._SunShaftIntensity      = 0.55f;
      break;
    }
    case SkyAtmospherePreset::Custom:
    default:
      break;
  }
}

// ----------------------------------------------------------------------------
// Lightweight Analytical CPU Sky (for SoftwareRasterizer)
// ----------------------------------------------------------------------------

Vec3 EvaluateCpuHorizonHazeColor( const SkyAtmosphereSettings & iSettings )
{
  const Vec3  sunDir = ComputeSunDirection(iSettings);
  const float sunUp  = std::clamp(sunDir.y, -0.2f, 1.0f);
  const float dayF   = std::clamp(( sunUp + 0.08f ) / 0.35f, 0.0f, 1.0f);
  const float sunsetF = std::clamp(1.0f - std::abs(sunUp - 0.06f) / 0.25f, 0.0f, 1.0f);

  // Normalize Rayleigh ratios so Mars/custom scattering tints work naturally
  const float maxR = std::max({ iSettings._RayleighScattering.x, iSettings._RayleighScattering.y, iSettings._RayleighScattering.z, 1e-5f });
  const Vec3  rayNorm = iSettings._RayleighScattering / maxR;

  const Vec3 noonHorizon   = glm::mix(Vec3(0.55f, 0.72f, 0.92f), rayNorm * 0.95f + Vec3(0.25f), 0.5f);
  const Vec3 sunsetHorizon = Vec3(0.95f, 0.42f, 0.16f);
  const Vec3 nightHorizon  = Vec3(0.0020f, 0.0035f, 0.0075f);

  const Vec3 dayHorizon = glm::mix(noonHorizon, sunsetHorizon, sunsetF * 0.75f);
  const float lumScale  = std::max(iSettings._SkyLuminanceFactor, 0.0f) * ( iSettings._SunIlluminance / 20.0f );
  return glm::mix(nightHorizon, dayHorizon, dayF) * lumScale;
}

Vec3 EvaluateCpuAnalyticalSky(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iRayDir,
  bool                          iIncludeSunDisk )
{
  const Vec3  dir    = glm::normalize(iRayDir);
  const Vec3  sunDir = ComputeSunDirection(iSettings);
  const float sunUp  = std::clamp(sunDir.y, -0.2f, 1.0f);
  const float dayF   = std::clamp(( sunUp + 0.08f ) / 0.35f, 0.0f, 1.0f);
  const float sunsetF = std::clamp(1.0f - std::abs(sunUp - 0.06f) / 0.25f, 0.0f, 1.0f);
  const float lumScale = std::max(iSettings._SkyLuminanceFactor, 0.0f) * ( iSettings._SunIlluminance / 20.0f );

  const float maxR = std::max({ iSettings._RayleighScattering.x, iSettings._RayleighScattering.y, iSettings._RayleighScattering.z, 1e-5f });
  const Vec3  rayNorm = iSettings._RayleighScattering / maxR;

  const Vec3 zenithDay    = rayNorm * Vec3(0.32f, 0.42f, 0.68f) * ( 1.0f - 0.35f * sunsetF );
  const Vec3 zenithNight  = Vec3(0.0007f, 0.0013f, 0.0035f);
  const Vec3 zenithColor  = glm::mix(zenithNight, zenithDay, dayF) * lumScale;
  const Vec3 horizonColor = EvaluateCpuHorizonHazeColor(iSettings);

  if ( dir.y < 0.0f )
  {
    // Ground hemisphere bounce
    const float groundT = std::clamp(-dir.y * 4.0f, 0.0f, 1.0f);
    const Vec3  groundCol = iSettings._GroundAlbedo * ( horizonColor * 0.55f + Vec3(0.0008f) );
    return glm::mix(horizonColor, groundCol, groundT);
  }

  const float horizonPow = std::pow(1.0f - std::clamp(dir.y, 0.0f, 1.0f), 4.0f);
  Vec3 sky = glm::mix(zenithColor, horizonColor, horizonPow);

  // Mie forward-scattering glow around sun
  const float cosTheta = glm::dot(dir, sunDir);
  const float miePhase = CornetteShanksPhase(cosTheta, iSettings._MieAnisotropy);
  const float mieStrength = std::clamp(glm::length(iSettings._MieScattering) * 80.0f, 0.05f, 2.5f);
  const Vec3  sunTrans = ( sunDir.y > -0.02f )
    ? EvaluateCpuSunTransmittance(iSettings, glm::normalize(Vec3(sunDir.x, std::max(sunDir.y, 0.01f), sunDir.z)), iSettings._CameraAltitudeOffsetKm)
    : Vec3(0.0f);
  const float sunAbove = std::clamp(( sunDir.y + 0.03f ) / 0.06f, 0.0f, 1.0f);

  sky += iSettings._SunTint * sunTrans * ( miePhase * 0.12f * mieStrength * sunAbove * lumScale );

  // Analytical sun disk
  if ( iIncludeSunDisk && ( sunAbove > 0.0f ) )
  {
    const float sunAngRad = std::clamp(iSettings._SunAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad;
    const float cosRadius = std::cos(sunAngRad);
    if ( cosTheta >= cosRadius )
    {
      const float edge = std::clamp(( cosTheta - cosRadius ) / std::max(1.0f - cosRadius, 1e-6f), 0.0f, 1.0f);
      const float limb = std::pow(edge, 0.25f);
      sky += iSettings._SunTint * sunTrans * ( iSettings._SunIlluminance * 2.5f * limb * sunAbove );
    }
  }

  // Night Sky (procedural stars, subtle Milky Way band, phased Moon disk)
  const Vec3 moonDir = ( iSettings._NightEnabled || iSettings._CloudsEnabled ) ? ComputeMoonDirection(iSettings) : Vec3(0.0f, -1.0f, 0.0f);
  if ( iSettings._NightEnabled )
  {
    const float nightVis      = 1.0f - CpuSmoothstep(-0.14f, 0.04f, sunDir.y);
    const float horizonExt    = CpuSmoothstep(0.0f, 0.22f, dir.y);
    const float moonAngRad    = std::clamp(iSettings._MoonAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad;
    const float cosMoonRadius = std::cos(moonAngRad);
    const bool  insideMoon    = ( glm::dot(dir, moonDir) >= cosMoonRadius ) && ( moonDir.y > -0.05f );
    const float skyLumFactor  = std::max(iSettings._SkyLuminanceFactor, 0.0f);

    if ( ( nightVis > 1e-3f ) && ( iSettings._StarIntensity > 1e-4f ) && !insideMoon )
    {
      const Vec3 brightStars = EvaluateCpuStarLayer(dir, 180.0f, 0.86f, iSettings._SkyTimeSeconds, iSettings._StarTwinkleSpeed) * 0.85f;
      const Vec3 faintStars  = EvaluateCpuStarLayer(dir, 340.0f, 0.82f, iSettings._SkyTimeSeconds, iSettings._StarTwinkleSpeed * 0.7f) * 0.30f;
      sky += ( brightStars + faintStars ) * ( iSettings._StarIntensity * nightVis * horizonExt * skyLumFactor );
    }

    if ( ( nightVis > 1e-3f ) && ( iSettings._MilkyWayIntensity > 1e-4f ) && !insideMoon )
    {
      const Vec3  galUp = glm::normalize(Vec3(0.48f, 0.62f, -0.62f));
      const float band  = std::exp(-std::abs(glm::dot(dir, galUp)) * 5.5f);
      if ( band > 0.02f )
      {
        const float noise = CpuFbm2D_2(dir.x * 5.5f + dir.z * 3.1f, dir.y * 5.5f - dir.x * 2.7f);
        sky += Vec3(0.010f, 0.014f, 0.024f) * ( band * noise * iSettings._MilkyWayIntensity * nightVis * horizonExt * skyLumFactor );
      }
    }

    if ( iIncludeSunDisk && insideMoon )
    {
      const Vec3  upRef     = ( std::abs(moonDir.y) < 0.99f ) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
      const Vec3  moonRight = glm::normalize(glm::cross(upRef, moonDir));
      const Vec3  moonUp    = glm::cross(moonDir, moonRight);

      const float sinRad  = std::sqrt(std::max(1.0f - cosMoonRadius * cosMoonRadius, 1e-6f));
      const Vec2  diskUv  = Vec2(glm::dot(dir, moonRight), glm::dot(dir, moonUp)) / sinRad;
      const float diskR2  = glm::dot(diskUv, diskUv);
      if ( diskR2 < 1.0f )
      {
        const float zSphere = std::sqrt(std::max(1.0f - diskR2, 0.0f));
        const Vec3  nLocal  = glm::normalize(Vec3(diskUv.x, diskUv.y, zSphere));

        const float phaseAngle = ( std::clamp(iSettings._MoonPhase, 0.0f, 1.0f) * 2.0f - 1.0f ) * kPi;
        const Vec3  lLocal     = glm::normalize(Vec3(std::sin(phaseAngle), 0.12f * std::sin(phaseAngle), std::cos(phaseAngle)));
        const float ndotl      = CpuSmoothstep(-0.06f, 0.12f, glm::dot(nLocal, lLocal));
        const float earthshine = 0.025f;
        const float maria      = glm::mix(0.68f, 1.05f, CpuFbm2D_2(diskUv.x * 2.6f + 4.2f, diskUv.y * 2.6f + 1.7f));
        const float limbAa     = 1.0f - CpuSmoothstep(0.92f, 1.0f, std::sqrt(diskR2));

        sky += iSettings._MoonTint * ( maria * ( earthshine + ndotl * std::max(iSettings._MoonLightIntensity, 0.1f) * 2.8f ) * limbAa * horizonExt * skyLumFactor );
      }
    }
  }

  // Lightweight 2-octave curved-dome procedural clouds (cirrus + cumulus)
  if ( iSettings._CloudsEnabled && ( dir.y > 0.005f )
    && ( ( ( iSettings._CloudCoverage > 1e-3f ) && ( iSettings._CloudDensity > 1e-3f ) ) || ( iSettings._CirrusCoverage > 1e-3f ) ) )
  {
    const float horizonFade  = CpuSmoothstep(0.005f, 0.085f, dir.y);
    const float planetR      = std::max(iSettings._PlanetRadiusKm, 100.0f);
    const Vec3  camOrigin    = Vec3(0.0f, planetR + std::max(iSettings._CameraAltitudeOffsetKm, 0.001f), 0.0f);
    const float windRad      = iSettings._CloudWindDirectionDeg * kDeg2Rad;
    const Vec2  windOff      = Vec2(std::cos(windRad), std::sin(windRad)) * ( iSettings._SkyTimeSeconds * iSettings._CloudWindSpeed );
    const float skyLumFactor = std::max(iSettings._SkyLuminanceFactor, 0.0f);

    const float sunWeight  = CpuSmoothstep(-0.035f, 0.01f, sunDir.y);
    const Vec3  domDir     = ( sunWeight >= 0.5f ) ? sunDir : moonDir;
    const float moonAbove  = CpuSmoothstep(-0.02f, 0.08f, moonDir.y);
    const float moonPhaseF = 0.15f + 0.85f * std::sin(std::clamp(iSettings._MoonPhase, 0.0f, 1.0f) * kPi);
    const Vec3  sunCol     = iSettings._SunTint * sunTrans * ( std::max(iSettings._SunIlluminance, 0.0f) * 0.22f * sunWeight );
    const Vec3  moonCol    = iSettings._MoonTint * ( std::max(iSettings._MoonLightIntensity, 0.0f) * 0.035f * moonPhaseF * moonAbove * ( 1.0f - sunWeight ) );
    const Vec3  lightCol   = sunCol + moonCol;
    const Vec3  ambientSky = glm::mix(horizonColor, zenithColor, 0.55f) * 0.85f;
    const float hgPhase    = glm::mix(CornetteShanksPhase(glm::dot(dir, domDir), 0.68f), 0.25f, 0.35f);

    Vec3  cloudScat(0.0f);
    float cloudTrans = 1.0f;

    if ( iSettings._CirrusCoverage > 1e-3f )
    {
      const float cirrusAltKm = std::max(iSettings._CloudAltitudeKm * 3.2f, 7.5f);
      const float tCirrus     = RaySphereIntersectPositive(camOrigin, dir, planetR + cirrusAltKm);
      if ( tCirrus > 0.0f )
      {
        const Vec3  hitPos  = camOrigin + dir * tCirrus;
        const float cu      = hitPos.x * ( iSettings._CloudScale * 0.55f ) + windOff.x * 0.45f;
        const float cv      = ( hitPos.z * ( iSettings._CloudScale * 0.55f ) + windOff.y * 0.45f ) * 2.2f;
        const float n       = CpuFbm2D_2(cu, cv);
        const float cThresh = 1.0f - std::clamp(iSettings._CirrusCoverage, 0.0f, 1.0f) * 0.75f;
        const float cAlpha  = CpuSmoothstep(cThresh, cThresh + 0.32f, n) * 0.42f * horizonFade * std::exp(-tCirrus * 0.004f);
        if ( cAlpha > 1e-4f )
        {
          const Vec3 cCol = ( ambientSky * 1.15f + lightCol * ( 0.55f + 0.45f * hgPhase ) ) * skyLumFactor;
          cloudScat  = cCol * cAlpha;
          cloudTrans = 1.0f - cAlpha;
        }
      }
    }

    if ( ( iSettings._CloudCoverage > 1e-3f ) && ( iSettings._CloudDensity > 1e-3f ) )
    {
      const float cumulusAltKm = std::max(iSettings._CloudAltitudeKm, 0.3f);
      const float tCumulus     = RaySphereIntersectPositive(camOrigin, dir, planetR + cumulusAltKm);
      if ( tCumulus > 0.0f )
      {
        const Vec3  hitPos  = camOrigin + dir * tCumulus;
        const float cu      = hitPos.x * iSettings._CloudScale + windOff.x;
        const float cv      = hitPos.z * iSettings._CloudScale + windOff.y;
        const float n       = CpuFbm2D_2(cu, cv);
        const float thresh  = 1.0f - std::clamp(iSettings._CloudCoverage, 0.0f, 1.0f) * 0.85f;
        const float rawCov  = CpuSmoothstep(thresh, thresh + 0.28f, n);
        if ( rawCov > 1e-4f )
        {
          const float density = rawCov * iSettings._CloudDensity;
          const float alpha   = std::clamp(1.0f - std::exp(-density * 2.2f), 0.0f, 1.0f) * horizonFade;

          const float nShadow   = CpuValueNoise2D(cu + domDir.x * 0.35f, cv + domDir.z * 0.35f);
          const float shadowCov = CpuSmoothstep(thresh, thresh + 0.28f, nShadow) * iSettings._CloudDensity;
          const float beer      = std::exp(-shadowCov * 2.4f);
          const float powder    = 1.0f - std::exp(-density * 2.0f);
          const float directT   = beer * ( 0.35f + 0.65f * powder ) * ( 0.55f + 0.85f * hgPhase );

          Vec3 cloudCol = ( ambientSky * ( 0.65f + 0.35f * ( 1.0f - density * 0.5f ) ) + lightCol * directT ) * skyLumFactor;
          const float distFade = std::exp(-tCumulus * 0.012f);
          cloudCol = glm::mix(horizonColor, cloudCol, distFade);

          cloudScat  = cloudCol * alpha + cloudScat * ( 1.0f - alpha );
          cloudTrans = cloudTrans * ( 1.0f - alpha );
        }
      }
    }

    sky = sky * cloudTrans + cloudScat;
  }

  return glm::max(sky, Vec3(0.0f));
}

void EvaluateCpuHeightFog(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iCameraPos,
  const Vec3 &                  iWorldPos,
  const Vec3 &                  iViewDir,
  float                         iViewDist,
  Vec3 &                        oFogColor,
  float &                       oFogFactor )
{
  if ( !iSettings.IsAtmosphereActive() || !iSettings._FogEnabled || ( iSettings._FogDensity <= 1e-6f ) )
  {
    oFogColor  = Vec3(0.0f);
    oFogFactor = 0.0f;
    return;
  }

  const float d = std::max(iViewDist - std::max(iSettings._FogStartDistance, 0.0f), 0.0f);
  if ( d <= 1e-4f )
  {
    oFogColor  = Vec3(0.0f);
    oFogFactor = 0.0f;
    return;
  }

  const float dirLen = glm::length(iViewDir);
  const Vec3  dir    = ( dirLen > 1e-5f ) ? ( iViewDir / dirLen ) : Vec3(0.0f, 0.0f, -1.0f);

  const float falloff      = std::max(iSettings._FogHeightFalloff, 1e-4f);
  const float relCamY      = iCameraPos.y - iSettings._FogBaseHeight;
  const float densityAtCam = iSettings._FogDensity * std::exp(std::clamp(-falloff * relCamY, -20.0f, 10.0f));
  const float deltaH       = dir.y * d * falloff;
  const float lineIntegral = ( std::abs(deltaH) > 1e-4f )
    ? ( densityAtCam * ( 1.0f - std::exp(std::clamp(-deltaH, -30.0f, 20.0f)) ) / deltaH )
    : densityAtCam;

  oFogFactor = std::clamp(
    1.0f - std::exp(-std::max(lineIntegral * d, 0.0f)),
    0.0f,
    std::clamp(iSettings._FogMaxOpacity, 0.0f, 1.0f));

  const Vec3  baseColor = EvaluateCpuHorizonHazeColor(iSettings);
  const Light domLight  = BuildAtmosphereSunLight(iSettings, iCameraPos.y);
  const float cosLight  = glm::dot(dir, glm::normalize(domLight._Pos));
  const float phase     = CornetteShanksPhase(cosLight, 0.65f);
  const Vec3  inScat    = domLight._Emission * ( domLight._Intensity * phase * std::max(iSettings._FogSunInscattering, 0.0f) );

  oFogColor = glm::max(( baseColor + inScat ) * glm::max(iSettings._FogTint, Vec3(0.0f)), Vec3(0.0f));
}

} // namespace RTRT
