#ifndef _SkyAtmosphereSettings_
#define _SkyAtmosphereSettings_

#include "Light.h"
#include "MathUtil.h"

#include <cstdint>

namespace RTRT
{

enum class SkyMode : uint8_t
{
  EnvMap = 0,
  Atmosphere
};

enum class SkyAtmospherePreset : uint8_t
{
  ClearEarth = 0,
  GoldenHour,
  HazyDusty,
  Mars,
  MoonlitNight,
  MistyDawn,
  Custom
};

// ----------------------------------------------------------------------------
// SkyAtmosphereSettings
// Unreal Engine / Hillaire 2020 physically-based sky atmosphere parameters.
// All distances are in kilometers; scattering/absorption coefficients in 1/km.
// ----------------------------------------------------------------------------
struct SkyAtmosphereSettings
{
  SkyMode _Mode                    = SkyMode::EnvMap;
  bool    _DriveSunLight           = true;

  // Time-of-Day & Sun positioning
  bool    _UseDirectSunAngles      = false;
  float   _TimeOfDayHours          = 10.5f;   // 0..24 (6=sunrise, 12=noon, 18=sunset)
  float   _SunAzimuthDeg           = 135.0f;  // Compass rotation of sun arc (degrees)
  float   _LatitudeDeg             = 35.0f;   // Controls noon peak elevation (90 - |lat|)
  float   _DayCycleSpeed           = 0.0f;    // Game-hours per real second (0 = paused)
  float   _DirectSunElevationDeg   = 35.0f;   // Used when _UseDirectSunAngles == true
  float   _DirectSunAzimuthDeg     = 135.0f;

  // Sun disk & illuminance
  float   _SunIlluminance          = 20.0f;   // Outer-space solar radiance scale
  Vec3    _SunTint                 = Vec3(1.0f, 0.98f, 0.95f);
  float   _SunAngularRadiusDeg     = 0.545f;  // Physical Earth sun angular radius

  // Planet & atmosphere geometry (km)
  float   _PlanetRadiusKm          = 6360.0f;
  float   _AtmosphereHeightKm      = 100.0f;
  float   _CameraAltitudeOffsetKm  = 0.05f;   // Base elevation above ground (km)
  float   _WorldUnitScaleKm        = 0.001f;  // 1 world meter = 0.001 km
  Vec3    _GroundAlbedo            = Vec3(0.18f, 0.16f, 0.14f);

  // Rayleigh scattering (1/km) & exponential scale height (km)
  Vec3    _RayleighScattering      = Vec3(0.005802f, 0.013558f, 0.033100f);
  float   _RayleighScaleHeightKm   = 8.0f;

  // Mie scattering / absorption (1/km), anisotropy g, scale height (km)
  Vec3    _MieScattering           = Vec3(0.003996f, 0.003996f, 0.003996f);
  Vec3    _MieAbsorption           = Vec3(0.000440f, 0.000440f, 0.000440f);
  float   _MieAnisotropy           = 0.8f;
  float   _MieScaleHeightKm        = 1.2f;

  // Ozone absorption (1/km) tent distribution (peak altitude & half-width in km)
  Vec3    _OzoneAbsorption         = Vec3(0.000650f, 0.001881f, 0.000085f);
  float   _OzoneCenterAltitudeKm   = 25.0f;
  float   _OzoneWidthKm            = 15.0f;

  // Artistic & Aerial Perspective controls
  float   _MultiScatteringFactor   = 1.0f;
  float   _SkyLuminanceFactor      = 1.0f;
  float   _AerialPerspectiveScale  = 1.0f;
  float   _AerialPerspectiveMaxKm  = 32.0f;   // Far distance of 32-slice AP volume

  // Runtime animation clock (seconds; not serialized)
  float   _SkyTimeSeconds          = 0.0f;

  // Night Sky & Moon
  bool    _NightEnabled            = true;
  bool    _MoonLightEnabled        = true;
  float   _StarIntensity           = 1.0f;
  float   _StarTwinkleSpeed        = 1.5f;
  float   _MilkyWayIntensity       = 0.35f;
  float   _MoonPhase               = 0.55f;   // 0=new moon, 0.5=full moon, 1=new moon
  float   _MoonAngularRadiusDeg    = 0.9f;
  float   _MoonLightIntensity      = 0.85f;
  Vec3    _MoonTint                = Vec3(0.68f, 0.78f, 1.0f);

  // Lightweight Procedural Clouds
  bool    _CloudsEnabled           = true;
  float   _CloudCoverage           = 0.38f;
  float   _CloudDensity            = 0.85f;
  float   _CloudAltitudeKm         = 2.2f;
  float   _CloudScale              = 0.14f;
  float   _CloudWindSpeed          = 0.04f;
  float   _CloudWindDirectionDeg   = 45.0f;
  float   _CirrusCoverage          = 0.25f;
  float   _CloudShadowStrength     = 0.55f;

  // Exponential Height Fog
  bool    _FogEnabled              = false;
  float   _FogDensity              = 0.012f;
  float   _FogHeightFalloff        = 0.08f;
  float   _FogBaseHeight           = 0.0f;
  float   _FogStartDistance        = 8.0f;
  float   _FogMaxOpacity           = 0.85f;
  Vec3    _FogTint                 = Vec3(1.0f, 1.0f, 1.0f);
  float   _FogSunInscattering      = 0.35f;

  // Screen-Space Sun Shafts (Deferred only)
  bool    _SunShaftsEnabled        = true;
  float   _SunShaftIntensity       = 0.35f;
  float   _SunShaftDecay           = 0.94f;
  float   _SunShaftDensity         = 0.85f;

  bool IsAtmosphereActive() const noexcept { return _Mode == SkyMode::Atmosphere; }
};

// ----------------------------------------------------------------------------
// Utility Functions (Sun Astronomy, CPU Transmittance, Presets, CPU Sky)
// ----------------------------------------------------------------------------

// Unit vector pointing TOWARD the sun (Y-up coordinate system).
Vec3 ComputeSunDirection( const SkyAtmosphereSettings & iSettings );

// Unit vector pointing TOWARD the moon (Y-up coordinate system).
Vec3 ComputeMoonDirection( const SkyAtmosphereSettings & iSettings );

// 16-step CPU optical depth transmittance matching GPU Transmittance LUT.
Vec3 EvaluateCpuSunTransmittance(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iSunDir,
  float                         iAltitudeKm = 0.05f );

// Builds the auto-driven LightType::DistantLight from atmosphere settings.
Light BuildAtmosphereSunLight(
  const SkyAtmosphereSettings & iSettings,
  float                         iCameraWorldY = 0.0f );

// Advances _TimeOfDayHours by iDeltaSeconds * _DayCycleSpeed (wrapped to [0, 24)).
bool AdvanceTimeOfDay( SkyAtmosphereSettings & ioSettings, float iDeltaSeconds );

// Advances runtime _SkyTimeSeconds for cloud wind and star twinkling.
void AdvanceSkyAnimation( SkyAtmosphereSettings & ioSettings, float iDeltaSeconds );

// Applies a named physical preset while preserving _Mode and _DriveSunLight.
void ApplySkyAtmospherePreset(
  SkyAtmosphereSettings & ioSettings,
  SkyAtmospherePreset     iPreset );

// Lightweight analytical CPU sky for SoftwareRasterizer.
Vec3 EvaluateCpuAnalyticalSky(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iRayDir,
  bool                          iIncludeSunDisk );

// Horizon haze color for SoftwareRasterizer exponential distance fog.
Vec3 EvaluateCpuHorizonHazeColor( const SkyAtmosphereSettings & iSettings );

// Analytical exponential height fog for CPU SoftwareRasterizer (and CPU parity).
void EvaluateCpuHeightFog(
  const SkyAtmosphereSettings & iSettings,
  const Vec3 &                  iCameraPos,
  const Vec3 &                  iWorldPos,
  const Vec3 &                  iViewDir,
  float                         iViewDist,
  Vec3 &                        oFogColor,
  float &                       oFogFactor );

} // namespace RTRT

#endif /* _SkyAtmosphereSettings_ */
