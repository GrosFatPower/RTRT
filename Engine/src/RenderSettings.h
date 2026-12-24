#ifndef _RenderSettings_
#define _RenderSettings_

#include "MathUtil.h"
#include "SkyAtmosphereSettings.h"

namespace RTRT
{

enum class ShadingType
{
  Flat = 0,
  Phong,
  PBR
};

enum class SamplingMode
{
  Nearest = 0,
  Bilinear,
  Trilinear
};

enum class DlssMode : uint8_t
{
  Off = 0,
  DLAA,
  Quality,
  Balanced,
  Performance,
  UltraPerformance
};

struct RenderSettings
{
  Vec2i        _RenderResolution       = { 0, 0 };
  Vec2i        _WindowResolution       = { 1920, 1080 };
  Vec2i        _CustomRenderResolution = { 0, 0 };
  Vec2i        _TileResolution         = { -1, -1 };
  Vec3         _BackgroundColor        = { 0.f, 0.f, 0.f };
  Vec3         _UniformLightCol        = { .3f, .3f, .3f };
  Vec2i        _TextureSize            = { 4096, 4096 };
  bool         _ShowLights             = false;                  // PathTracer
  bool         _EnableBackGround       = true;
  bool         _EnableSkybox           = true;
  bool         _EnableUniformLight     = true;
  bool         _AutoScale              = false;                  // PathTracer
  bool         _RussianRoulette        = true;                   // PathTracer
  bool         _ToneMapping            = true;
  bool         _FXAA                   = false;
  bool         _VSync                  = true;
  bool         _FullScreen             = false;
  bool         _Accumulate            = true;                   // PathTracer
  bool         _TemporalReprojection  = false;                  // PathTracer: SVGF-style camera-reprojected accumulation
  bool         _Denoise               = false;                  // PathTracer
  DlssMode     _DlssMode              = DlssMode::Off;          // NVIDIA DLSS (Deferred + PathTracer)
  bool         _DlssRayReconstruction = true;                   // NVIDIA DLSS-RR (PathTracer AI denoiser + upscaler)
  bool         _TiledRendering        = false;
  bool         _ShadowMapping         = true;                   // Deferred renderer
  bool         _ShowShadowMap         = false;                  // Deferred renderer debug
  bool         _SSAO                  = true;                   // Deferred renderer
  bool         _SSAOBlur              = true;                   // Deferred renderer
  bool         _SSR                   = true;                   // Deferred renderer
  bool         _SpecularIBL           = true;                   // Deferred renderer
  bool         _PBRDirectLighting     = true;                   // Deferred renderer
  bool         _Transparency          = true;                   // Deferred and software renderers
  bool         _Refraction            = true;                   // Deferred renderer
  bool         _GenerateMipMaps       = true;                   // Deferred and software renderers
  SamplingMode _Sampling              = SamplingMode::Bilinear; // Raster
  bool         _WBuffer               = true;                   // Raster
  ShadingType  _ShadingType           = ShadingType::PBR;       // Raster
  int          _Bounces               = 1;                      // PathTracer
  int          _NbSamplesPerPixel     = 1;                      // PathTracer
  int          _TemporalMaxHistory    = 8;                      // PathTracer: max reprojected history frames (2..32)
  int          _RenderScale           = 100;
  int          _ShadowMapResolution   = 1024;                   // Deferred renderer
  int          _MaxShadowCastingLights = 4;                     // Deferred renderer
  int          _SSAOKernelSize        = 16;                     // Deferred renderer
  int          _SSRMaxSteps           = 48;                     // Deferred renderer
  int          _RefractionMaxSteps    = 48;                     // Deferred renderer
  int          _AnisotropicLevel      = 16;                     // Deferred renderer texture filtering
  float        _LowResRatio           = 0.1f;                   // PathTracer
  float        _TargetFPS             = 60.f;
  float        _Gamma                 = 2.f;
  float        _Exposure              = 1.5f;
  float        _SkyBoxRotation        = 0.f;
  float        _ShadowBias            = 0.02f;                  // Deferred renderer
  float        _ShadowFar             = 0.f;                    // Deferred renderer. Auto-fit when <= 0.
  float        _SSAORadius            = 0.5f;                   // Deferred renderer
  float        _SSAOBias              = 0.025f;                 // Deferred renderer
  float        _SSAOIntensity         = 1.0f;                   // Deferred renderer
  float        _SSAOMaxDistance       = 80.0f;                  // Deferred renderer
  float        _SSAOFadeDistance      = 20.0f;                  // Deferred renderer
  float        _SSRPixelStride        = 1.f;                    // Deferred renderer
  float        _SSRStartBias          = 1.f;                    // Deferred renderer, pixels
  float        _SSRMaxDistance        = 35.f;                   // Deferred renderer
  float        _SSRThickness          = 0.25f;                  // Deferred renderer
  float        _SSRIntensity          = 0.6f;                   // Deferred renderer
  float        _SSRMaxRoughness       = 0.55f;                  // Deferred renderer
  float        _SSRFade               = 0.18f;                  // Deferred renderer
  float        _RefractionPixelStride = 1.f;                    // Deferred renderer
  float        _RefractionStartBias   = 1.f;                    // Deferred renderer, pixels
  float        _RefractionMaxDistance = 35.f;                   // Deferred renderer
  float        _RefractionThickness   = 0.25f;                  // Deferred renderer
  float        _RefractionEdgeFade    = 0.18f;                  // Deferred renderer
  float        _SpecularIBLIntensity  = 0.5f;                   // Deferred renderer
  float        _SpecularIBLMaxRoughness = 0.5f;                 // Deferred renderer
  float        _DirectLightIntensity  = 1.0f;                   // Deferred renderer
  float        _DenoiserThreshold     = 0.05f;                  // PathTracer
  float        _DenoiserSigmaSpatial  = 2.0f;                   // PathTracer
  float        _DenoiserSigmaRange    = 0.1f;                   // PathTracer
  float        _DenoiserColorPhi      = 0.9f;                   // PathTracer
  float        _DenoiserNormalPhi     = 0.3f;                   // PathTracer
  float        _DenoiserPositionPhi   = 0.6f;                   // PathTracer
  unsigned int _DenoisingWaveletScale = 1;                      // PathTracer
  unsigned int _DenoisingMethod       = 0;                      // PathTracer. 0: Bilateral, 1: Wavelet, 2: Edge-aware, 3: OIDN (AI)
  unsigned int          _NbThreads             = 1;                      // Raster
  SkyAtmosphereSettings _SkyAtmosphere;

};

}

#endif /* _RenderSettings_ */
