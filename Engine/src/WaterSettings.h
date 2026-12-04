#ifndef _WaterSettings_
#define _WaterSettings_

#include "MathUtil.h"

namespace RTRT
{

enum class WaterPreset
{
  CalmLake = 0,
  CoastalSwell,
  StormyOcean
};

struct WaterSettings
{
  // FFT & Grid
  int   _FftResolution      = 128;   // Power of 2: 64, 128, 256
  int   _MeshResolution     = 192;   // Subdivided grid resolution
  float _PatchSize          = 64.0f; // Primary world-space tile size (meters)
  float _DetailPatchScale   = 0.27f; // Secondary cascade ratio to break tiling
  int   _Seed               = 1337;

  // Wind & Waves (Phillips spectrum)
  float _WindSpeed          = 12.0f; // m/s
  float _WindDirection      = 35.0f; // degrees
  float _Amplitude          = 0.35f; // Spectrum scale
  float _Choppiness         = 1.10f; // Horizontal displacement factor (lambda)
  float _SmallWaveDamping   = 0.05f; // High-frequency cutoff (l)
  float _TimeScale          = 1.00f;
  bool  _Paused             = false;

  // Optics & Shoreline
  Vec3  _ShallowColor       = Vec3(0.14f, 0.48f, 0.52f);
  Vec3  _DeepColor          = Vec3(0.02f, 0.10f, 0.18f);
  Vec3  _Absorption         = Vec3(0.45f, 0.12f, 0.08f); // Beer-Lambert RGB extinction
  Vec3  _ScatterColor       = Vec3(0.04f, 0.34f, 0.36f); // Wave-crest subsurface scattering
  float _ScatterIntensity   = 0.35f;
  float _Roughness          = 0.06f;
  float _IOR                = 1.333f;
  float _FoamThreshold      = 0.25f; // Jacobian crest folding threshold
  float _FoamShoreDepth     = 1.20f; // Shoreline foam depth (meters)
  float _DepthFade          = 1.50f; // Shallow-water wave damping depth (meters)
  float _RefractionStrength = 0.35f;

  void ApplyPreset( WaterPreset iPreset )
  {
    switch ( iPreset )
    {
    case WaterPreset::CalmLake:
      _PatchSize          = 40.0f;
      _DetailPatchScale   = 0.29f;
      _WindSpeed          = 4.5f;
      _WindDirection      = 25.0f;
      _Amplitude          = 0.14f;
      _Choppiness         = 0.45f;
      _SmallWaveDamping   = 0.08f;
      _TimeScale          = 0.85f;
      _ShallowColor       = Vec3(0.16f, 0.50f, 0.48f);
      _DeepColor          = Vec3(0.03f, 0.14f, 0.20f);
      _Absorption         = Vec3(0.55f, 0.18f, 0.12f);
      _ScatterColor       = Vec3(0.05f, 0.32f, 0.30f);
      _ScatterIntensity   = 0.20f;
      _Roughness          = 0.035f;
      _FoamThreshold      = 0.12f;
      _FoamShoreDepth     = 0.50f;
      _DepthFade          = 0.80f;
      _RefractionStrength = 0.25f;
      break;

    case WaterPreset::StormyOcean:
      _PatchSize          = 96.0f;
      _DetailPatchScale   = 0.23f;
      _WindSpeed          = 24.0f;
      _WindDirection      = 45.0f;
      _Amplitude          = 0.65f;
      _Choppiness         = 1.55f;
      _SmallWaveDamping   = 0.03f;
      _TimeScale          = 1.15f;
      _ShallowColor       = Vec3(0.10f, 0.32f, 0.36f);
      _DeepColor          = Vec3(0.01f, 0.06f, 0.12f);
      _Absorption         = Vec3(0.50f, 0.16f, 0.10f);
      _ScatterColor       = Vec3(0.06f, 0.36f, 0.38f);
      _ScatterIntensity   = 0.55f;
      _Roughness          = 0.10f;
      _FoamThreshold      = 0.42f;
      _FoamShoreDepth     = 2.20f;
      _DepthFade          = 2.40f;
      _RefractionStrength = 0.45f;
      break;

    case WaterPreset::CoastalSwell:
    default:
      _PatchSize          = 64.0f;
      _DetailPatchScale   = 0.27f;
      _WindSpeed          = 12.0f;
      _WindDirection      = 35.0f;
      _Amplitude          = 0.35f;
      _Choppiness         = 1.10f;
      _SmallWaveDamping   = 0.05f;
      _TimeScale          = 1.00f;
      _ShallowColor       = Vec3(0.14f, 0.48f, 0.52f);
      _DeepColor          = Vec3(0.02f, 0.10f, 0.18f);
      _Absorption         = Vec3(0.45f, 0.12f, 0.08f);
      _ScatterColor       = Vec3(0.04f, 0.34f, 0.36f);
      _ScatterIntensity   = 0.35f;
      _Roughness          = 0.06f;
      _FoamThreshold      = 0.25f;
      _FoamShoreDepth     = 1.20f;
      _DepthFade          = 1.50f;
      _RefractionStrength = 0.35f;
      break;
    }
  }
};

struct WaterSurface
{
  bool          _Enabled            = true;
  Vec3          _Center             = Vec3(0.f);
  Vec2          _Size               = Vec2(64.f, 64.f);
  float         _WaterLevel         = 0.f;
  int           _FallbackInstanceID = -1;
  float         _SimulationTime     = 0.f;
  WaterSettings _Settings;
};

}

#endif /* _WaterSettings_ */
