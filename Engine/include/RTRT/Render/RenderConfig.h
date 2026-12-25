#ifndef _RTRT_Render_RenderConfig_
#define _RTRT_Render_RenderConfig_

#include "MathUtil.h"
#include "RenderSettings.h"

#include <cstdint>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Enums
// ----------------------------------------------------------------------------
enum class RayTraceBackend : uint8_t
{
  Auto = 0,
  HardwareRayQuery,
  ComputeBVH
};

enum class NrdPreset : uint8_t
{
  Off = 0,
  Reblur,
  Relax
};

enum class PathTracerDenoiser : uint8_t
{
  Bilateral = 0,
  Wavelet,
  EdgeAware,
  Oidn,
  Nrd
};

// ----------------------------------------------------------------------------
// Modular Render Settings Sub-Structs
// ----------------------------------------------------------------------------
struct DisplaySettings
{
  Vec2i _RenderResolution       = { 0, 0 };
  Vec2i _WindowResolution       = { 1920, 1080 };
  Vec2i _CustomRenderResolution = { 0, 0 };
  Vec2i _TileResolution         = { -1, -1 };
  int   _RenderScale            = 100;
  float _TargetFPS              = 60.0f;
  bool  _VSync                  = true;
  bool  _FullScreen             = false;
  bool  _TiledRendering         = false;
};

struct EnvironmentSettings
{
  Vec3                  _BackgroundColor    = { 0.0f, 0.0f, 0.0f };
  Vec3                  _UniformLightCol    = { 0.3f, 0.3f, 0.3f };
  bool                  _EnableBackground   = true;
  bool                  _EnableSkybox       = true;
  bool                  _EnableUniformLight = true;
  float                 _SkyBoxRotation     = 0.0f;
  SkyAtmosphereSettings _SkyAtmosphere;
};

struct PostProcessSettings
{
  bool  _ToneMapping = true;
  bool  _FXAA        = false;
  float _Gamma       = 2.0f;
  float _Exposure    = 1.5f;
};

struct DeferredSettings
{
  Vec2i _TextureSize             = { 4096, 4096 };
  bool  _ShadowMapping           = true;
  bool  _ShowShadowMap           = false;
  int   _ShadowMapResolution     = 1024;
  int   _MaxShadowCastingLights  = 4;
  float _ShadowBias              = 0.02f;
  float _ShadowFar               = 0.0f;
  bool  _SSAO                    = true;
  bool  _SSAOBlur                = true;
  int   _SSAOKernelSize          = 16;
  float _SSAORadius              = 0.5f;
  float _SSAOBias                = 0.025f;
  float _SSAOIntensity           = 1.0f;
  float _SSAOMaxDistance         = 80.0f;
  float _SSAOFadeDistance        = 20.0f;
  bool  _SSR                     = true;
  int   _SSRMaxSteps             = 48;
  float _SSRPixelStride          = 1.0f;
  float _SSRStartBias            = 1.0f;
  float _SSRMaxDistance          = 35.0f;
  float _SSRThickness            = 0.25f;
  float _SSRIntensity            = 0.6f;
  float _SSRMaxRoughness         = 0.55f;
  float _SSRFade                 = 0.18f;
  bool  _SpecularIBL             = true;
  float _SpecularIBLIntensity    = 0.5f;
  float _SpecularIBLMaxRoughness = 0.5f;
  bool  _PBRDirectLighting       = true;
  float _DirectLightIntensity    = 1.0f;
  bool  _Transparency            = true;
  bool  _Refraction              = true;
  int   _RefractionMaxSteps      = 48;
  float _RefractionPixelStride   = 1.0f;
  float _RefractionStartBias     = 1.0f;
  float _RefractionMaxDistance   = 35.0f;
  float _RefractionThickness     = 0.25f;
  float _RefractionEdgeFade      = 0.18f;
  bool  _GenerateMipMaps         = true;
  int   _AnisotropicLevel        = 16;
};

struct HybridRTSettings
{
  RayTraceBackend _Backend             = RayTraceBackend::Auto;
  bool            _EnableRTShadows     = false;
  bool            _EnableRTReflections = false;
  bool            _EnableRTGI          = false;
  int             _RaysPerPixel        = 1;
  bool            _HalfRes             = true;
  NrdPreset       _NrdPreset           = NrdPreset::Reblur;
};

struct PathTracerSettings
{
  RayTraceBackend    _Backend               = RayTraceBackend::Auto;
  bool               _ShowLights            = false;
  bool               _AutoScale             = false;
  bool               _RussianRoulette       = true;
  bool               _Accumulate            = true;
  bool               _TemporalReprojection  = false;
  bool               _Denoise               = false;
  DlssMode           _DlssMode              = DlssMode::Off;
  bool               _DlssRayReconstruction = true;
  int                _Bounces               = 1;
  int                _NbSamplesPerPixel     = 1;
  int                _TemporalMaxHistory    = 8;
  float              _LowResRatio           = 0.1f;
  PathTracerDenoiser _Denoiser              = PathTracerDenoiser::Bilateral;
  float              _DenoiserThreshold     = 0.05f;
  float              _DenoiserSigmaSpatial  = 2.0f;
  float              _DenoiserSigmaRange    = 0.1f;
  float              _DenoiserColorPhi      = 0.9f;
  float              _DenoiserNormalPhi     = 0.3f;
  float              _DenoiserPositionPhi   = 0.6f;
  unsigned int       _DenoisingWaveletScale = 1u;
};

struct SoftwareRasterizerSettings
{
  SamplingMode _Sampling    = SamplingMode::Bilinear;
  bool         _WBuffer     = true;
  ShadingType  _ShadingType = ShadingType::PBR;
  unsigned int _NbThreads   = 1u;
};

// ----------------------------------------------------------------------------
// RenderConfig
// Unified modular configuration with bidirectional legacy RenderSettings bridge.
// ----------------------------------------------------------------------------
struct RenderConfig
{
  DisplaySettings            _Display;
  EnvironmentSettings        _Environment;
  PostProcessSettings        _PostProcess;
  DeferredSettings           _Deferred;
  HybridRTSettings           _HybridRT;
  PathTracerSettings         _PathTracer;
  SoftwareRasterizerSettings _Software;

  static RenderConfig FromLegacy( const RenderSettings & iLegacy )
  {
    RenderConfig cfg;

    cfg._Display._RenderResolution       = iLegacy._RenderResolution;
    cfg._Display._WindowResolution       = iLegacy._WindowResolution;
    cfg._Display._CustomRenderResolution = iLegacy._CustomRenderResolution;
    cfg._Display._TileResolution         = iLegacy._TileResolution;
    cfg._Display._RenderScale            = iLegacy._RenderScale;
    cfg._Display._TargetFPS              = iLegacy._TargetFPS;
    cfg._Display._VSync                  = iLegacy._VSync;
    cfg._Display._FullScreen             = iLegacy._FullScreen;
    cfg._Display._TiledRendering         = iLegacy._TiledRendering;

    cfg._Environment._BackgroundColor    = iLegacy._BackgroundColor;
    cfg._Environment._UniformLightCol    = iLegacy._UniformLightCol;
    cfg._Environment._EnableBackground   = iLegacy._EnableBackGround;
    cfg._Environment._EnableSkybox       = iLegacy._EnableSkybox;
    cfg._Environment._EnableUniformLight = iLegacy._EnableUniformLight;
    cfg._Environment._SkyBoxRotation     = iLegacy._SkyBoxRotation;
    cfg._Environment._SkyAtmosphere      = iLegacy._SkyAtmosphere;

    cfg._PostProcess._ToneMapping = iLegacy._ToneMapping;
    cfg._PostProcess._FXAA        = iLegacy._FXAA;
    cfg._PostProcess._Gamma       = iLegacy._Gamma;
    cfg._PostProcess._Exposure    = iLegacy._Exposure;

    cfg._Deferred._TextureSize             = iLegacy._TextureSize;
    cfg._Deferred._ShadowMapping           = iLegacy._ShadowMapping;
    cfg._Deferred._ShowShadowMap           = iLegacy._ShowShadowMap;
    cfg._Deferred._ShadowMapResolution     = iLegacy._ShadowMapResolution;
    cfg._Deferred._MaxShadowCastingLights  = iLegacy._MaxShadowCastingLights;
    cfg._Deferred._ShadowBias              = iLegacy._ShadowBias;
    cfg._Deferred._ShadowFar               = iLegacy._ShadowFar;
    cfg._Deferred._SSAO                    = iLegacy._SSAO;
    cfg._Deferred._SSAOBlur                = iLegacy._SSAOBlur;
    cfg._Deferred._SSAOKernelSize          = iLegacy._SSAOKernelSize;
    cfg._Deferred._SSAORadius              = iLegacy._SSAORadius;
    cfg._Deferred._SSAOBias                = iLegacy._SSAOBias;
    cfg._Deferred._SSAOIntensity           = iLegacy._SSAOIntensity;
    cfg._Deferred._SSAOMaxDistance         = iLegacy._SSAOMaxDistance;
    cfg._Deferred._SSAOFadeDistance        = iLegacy._SSAOFadeDistance;
    cfg._Deferred._SSR                     = iLegacy._SSR;
    cfg._Deferred._SSRMaxSteps             = iLegacy._SSRMaxSteps;
    cfg._Deferred._SSRPixelStride          = iLegacy._SSRPixelStride;
    cfg._Deferred._SSRStartBias            = iLegacy._SSRStartBias;
    cfg._Deferred._SSRMaxDistance          = iLegacy._SSRMaxDistance;
    cfg._Deferred._SSRThickness            = iLegacy._SSRThickness;
    cfg._Deferred._SSRIntensity            = iLegacy._SSRIntensity;
    cfg._Deferred._SSRMaxRoughness         = iLegacy._SSRMaxRoughness;
    cfg._Deferred._SSRFade                 = iLegacy._SSRFade;
    cfg._Deferred._SpecularIBL             = iLegacy._SpecularIBL;
    cfg._Deferred._SpecularIBLIntensity    = iLegacy._SpecularIBLIntensity;
    cfg._Deferred._SpecularIBLMaxRoughness = iLegacy._SpecularIBLMaxRoughness;
    cfg._Deferred._PBRDirectLighting       = iLegacy._PBRDirectLighting;
    cfg._Deferred._DirectLightIntensity    = iLegacy._DirectLightIntensity;
    cfg._Deferred._Transparency            = iLegacy._Transparency;
    cfg._Deferred._Refraction              = iLegacy._Refraction;
    cfg._Deferred._RefractionMaxSteps      = iLegacy._RefractionMaxSteps;
    cfg._Deferred._RefractionPixelStride   = iLegacy._RefractionPixelStride;
    cfg._Deferred._RefractionStartBias     = iLegacy._RefractionStartBias;
    cfg._Deferred._RefractionMaxDistance   = iLegacy._RefractionMaxDistance;
    cfg._Deferred._RefractionThickness     = iLegacy._RefractionThickness;
    cfg._Deferred._RefractionEdgeFade      = iLegacy._RefractionEdgeFade;
    cfg._Deferred._GenerateMipMaps         = iLegacy._GenerateMipMaps;
    cfg._Deferred._AnisotropicLevel        = iLegacy._AnisotropicLevel;

    cfg._PathTracer._ShowLights            = iLegacy._ShowLights;
    cfg._PathTracer._AutoScale             = iLegacy._AutoScale;
    cfg._PathTracer._RussianRoulette       = iLegacy._RussianRoulette;
    cfg._PathTracer._Accumulate            = iLegacy._Accumulate;
    cfg._PathTracer._TemporalReprojection  = iLegacy._TemporalReprojection;
    cfg._PathTracer._Denoise               = iLegacy._Denoise;
    cfg._PathTracer._DlssMode              = iLegacy._DlssMode;
    cfg._PathTracer._DlssRayReconstruction = iLegacy._DlssRayReconstruction;
    cfg._PathTracer._Bounces               = iLegacy._Bounces;
    cfg._PathTracer._NbSamplesPerPixel     = iLegacy._NbSamplesPerPixel;
    cfg._PathTracer._TemporalMaxHistory    = iLegacy._TemporalMaxHistory;
    cfg._PathTracer._LowResRatio           = iLegacy._LowResRatio;
    cfg._PathTracer._Denoiser              = static_cast<PathTracerDenoiser>(iLegacy._DenoisingMethod);
    cfg._PathTracer._DenoiserThreshold     = iLegacy._DenoiserThreshold;
    cfg._PathTracer._DenoiserSigmaSpatial  = iLegacy._DenoiserSigmaSpatial;
    cfg._PathTracer._DenoiserSigmaRange    = iLegacy._DenoiserSigmaRange;
    cfg._PathTracer._DenoiserColorPhi      = iLegacy._DenoiserColorPhi;
    cfg._PathTracer._DenoiserNormalPhi     = iLegacy._DenoiserNormalPhi;
    cfg._PathTracer._DenoiserPositionPhi   = iLegacy._DenoiserPositionPhi;
    cfg._PathTracer._DenoisingWaveletScale = iLegacy._DenoisingWaveletScale;

    cfg._Software._Sampling    = iLegacy._Sampling;
    cfg._Software._WBuffer     = iLegacy._WBuffer;
    cfg._Software._ShadingType = iLegacy._ShadingType;
    cfg._Software._NbThreads   = iLegacy._NbThreads;

    return cfg;
  }

  void ToLegacy( RenderSettings & oLegacy ) const
  {
    oLegacy._RenderResolution       = _Display._RenderResolution;
    oLegacy._WindowResolution       = _Display._WindowResolution;
    oLegacy._CustomRenderResolution = _Display._CustomRenderResolution;
    oLegacy._TileResolution         = _Display._TileResolution;
    oLegacy._RenderScale            = _Display._RenderScale;
    oLegacy._TargetFPS              = _Display._TargetFPS;
    oLegacy._VSync                  = _Display._VSync;
    oLegacy._FullScreen             = _Display._FullScreen;
    oLegacy._TiledRendering         = _Display._TiledRendering;

    oLegacy._BackgroundColor        = _Environment._BackgroundColor;
    oLegacy._UniformLightCol        = _Environment._UniformLightCol;
    oLegacy._EnableBackGround       = _Environment._EnableBackground;
    oLegacy._EnableSkybox           = _Environment._EnableSkybox;
    oLegacy._EnableUniformLight     = _Environment._EnableUniformLight;
    oLegacy._SkyBoxRotation         = _Environment._SkyBoxRotation;
    oLegacy._SkyAtmosphere          = _Environment._SkyAtmosphere;

    oLegacy._ToneMapping            = _PostProcess._ToneMapping;
    oLegacy._FXAA                   = _PostProcess._FXAA;
    oLegacy._Gamma                  = _PostProcess._Gamma;
    oLegacy._Exposure               = _PostProcess._Exposure;

    oLegacy._TextureSize             = _Deferred._TextureSize;
    oLegacy._ShadowMapping           = _Deferred._ShadowMapping;
    oLegacy._ShowShadowMap           = _Deferred._ShowShadowMap;
    oLegacy._ShadowMapResolution     = _Deferred._ShadowMapResolution;
    oLegacy._MaxShadowCastingLights  = _Deferred._MaxShadowCastingLights;
    oLegacy._ShadowBias              = _Deferred._ShadowBias;
    oLegacy._ShadowFar               = _Deferred._ShadowFar;
    oLegacy._SSAO                    = _Deferred._SSAO;
    oLegacy._SSAOBlur                = _Deferred._SSAOBlur;
    oLegacy._SSAOKernelSize          = _Deferred._SSAOKernelSize;
    oLegacy._SSAORadius              = _Deferred._SSAORadius;
    oLegacy._SSAOBias                = _Deferred._SSAOBias;
    oLegacy._SSAOIntensity           = _Deferred._SSAOIntensity;
    oLegacy._SSAOMaxDistance         = _Deferred._SSAOMaxDistance;
    oLegacy._SSAOFadeDistance        = _Deferred._SSAOFadeDistance;
    oLegacy._SSR                     = _Deferred._SSR;
    oLegacy._SSRMaxSteps             = _Deferred._SSRMaxSteps;
    oLegacy._SSRPixelStride          = _Deferred._SSRPixelStride;
    oLegacy._SSRStartBias            = _Deferred._SSRStartBias;
    oLegacy._SSRMaxDistance          = _Deferred._SSRMaxDistance;
    oLegacy._SSRThickness            = _Deferred._SSRThickness;
    oLegacy._SSRIntensity            = _Deferred._SSRIntensity;
    oLegacy._SSRMaxRoughness         = _Deferred._SSRMaxRoughness;
    oLegacy._SSRFade                 = _Deferred._SSRFade;
    oLegacy._SpecularIBL             = _Deferred._SpecularIBL;
    oLegacy._SpecularIBLIntensity    = _Deferred._SpecularIBLIntensity;
    oLegacy._SpecularIBLMaxRoughness = _Deferred._SpecularIBLMaxRoughness;
    oLegacy._PBRDirectLighting       = _Deferred._PBRDirectLighting;
    oLegacy._DirectLightIntensity    = _Deferred._DirectLightIntensity;
    oLegacy._Transparency            = _Deferred._Transparency;
    oLegacy._Refraction              = _Deferred._Refraction;
    oLegacy._RefractionMaxSteps      = _Deferred._RefractionMaxSteps;
    oLegacy._RefractionPixelStride   = _Deferred._RefractionPixelStride;
    oLegacy._RefractionStartBias     = _Deferred._RefractionStartBias;
    oLegacy._RefractionMaxDistance   = _Deferred._RefractionMaxDistance;
    oLegacy._RefractionThickness     = _Deferred._RefractionThickness;
    oLegacy._RefractionEdgeFade      = _Deferred._RefractionEdgeFade;
    oLegacy._GenerateMipMaps         = _Deferred._GenerateMipMaps;
    oLegacy._AnisotropicLevel        = _Deferred._AnisotropicLevel;

    oLegacy._ShowLights              = _PathTracer._ShowLights;
    oLegacy._AutoScale               = _PathTracer._AutoScale;
    oLegacy._RussianRoulette         = _PathTracer._RussianRoulette;
    oLegacy._Accumulate              = _PathTracer._Accumulate;
    oLegacy._TemporalReprojection    = _PathTracer._TemporalReprojection;
    oLegacy._Denoise                 = _PathTracer._Denoise;
    oLegacy._DlssMode                = _PathTracer._DlssMode;
    oLegacy._DlssRayReconstruction   = _PathTracer._DlssRayReconstruction;
    oLegacy._Bounces                 = _PathTracer._Bounces;
    oLegacy._NbSamplesPerPixel       = _PathTracer._NbSamplesPerPixel;
    oLegacy._TemporalMaxHistory      = _PathTracer._TemporalMaxHistory;
    oLegacy._LowResRatio             = _PathTracer._LowResRatio;
    oLegacy._DenoisingMethod         = static_cast<unsigned int>(_PathTracer._Denoiser);
    oLegacy._DenoiserThreshold       = _PathTracer._DenoiserThreshold;
    oLegacy._DenoiserSigmaSpatial    = _PathTracer._DenoiserSigmaSpatial;
    oLegacy._DenoiserSigmaRange      = _PathTracer._DenoiserSigmaRange;
    oLegacy._DenoiserColorPhi        = _PathTracer._DenoiserColorPhi;
    oLegacy._DenoiserNormalPhi       = _PathTracer._DenoiserNormalPhi;
    oLegacy._DenoiserPositionPhi     = _PathTracer._DenoiserPositionPhi;
    oLegacy._DenoisingWaveletScale   = _PathTracer._DenoisingWaveletScale;

    oLegacy._Sampling                = _Software._Sampling;
    oLegacy._WBuffer                 = _Software._WBuffer;
    oLegacy._ShadingType             = _Software._ShadingType;
    oLegacy._NbThreads               = _Software._NbThreads;
  }
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_RenderConfig_ */
