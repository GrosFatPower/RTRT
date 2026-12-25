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

void ApplySkyAtmospherePreset(
  SkyAtmosphereSettings & ioSettings,
  SkyAtmospherePreset     iPreset )
{
  const SkyMode savedMode        = ioSettings._Mode;
  const bool    savedDriveSun    = ioSettings._DriveSunLight;
  const float   savedCycleSpeed  = ioSettings._DayCycleSpeed;

  SkyAtmosphereSettings defaults;
  defaults._Mode          = savedMode;
  defaults._DriveSunLight = savedDriveSun;
  defaults._DayCycleSpeed = savedCycleSpeed;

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
  const Vec3 nightHorizon  = Vec3(0.012f, 0.018f, 0.032f);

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
  const Vec3 zenithNight  = Vec3(0.005f, 0.008f, 0.018f);
  const Vec3 zenithColor  = glm::mix(zenithNight, zenithDay, dayF) * lumScale;
  const Vec3 horizonColor = EvaluateCpuHorizonHazeColor(iSettings);

  if ( dir.y < 0.0f )
  {
    // Ground hemisphere bounce
    const float groundT = std::clamp(-dir.y * 4.0f, 0.0f, 1.0f);
    const Vec3  groundCol = iSettings._GroundAlbedo * ( horizonColor * 0.55f + Vec3(0.01f) );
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

  return glm::max(sky, Vec3(0.0f));
}

} // namespace RTRT
