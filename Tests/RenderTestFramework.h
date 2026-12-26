#ifndef _RenderTestFramework_
#define _RenderTestFramework_

#include "Renderer.h"
#include "RendererFactory.h"

#include <filesystem>
#include <string>
#include <vector>

namespace RTRT
{

struct RenderSettings;
class Scene;

namespace Tests
{

struct ImageMetrics
{
  float  _MeanAbsoluteError = 0.f;
  float  _MaxAbsoluteError = 0.f;
  float  _MismatchRatio = 0.f;
  size_t _MismatchCount = 0;
};

struct WhiteFurnaceProbe
{
  std::string _Name;
  float _RectX = 0.f;
  float _RectY = 0.f;
  float _RectW = 0.f;
  float _RectH = 0.f;
  bool  _HasExpected = false;
  Vec3  _Expected = Vec3(0.f);
  float _Tolerance = 0.f;
};

struct WhiteFurnaceConfig
{
  bool  _Enabled = false;
  float _MaxChannel = 1.05f;
  float _MinChannel = -0.001f;
  std::vector<WhiteFurnaceProbe> _Probes;
};

struct WhiteFurnaceProbeResult
{
  std::string _Name;
  Vec3  _MeanRGB = Vec3(0.f);
  float _MeanLuminance = 0.f;
  bool  _Passed = true;
  std::string _Violation;
};

struct WhiteFurnaceResult
{
  float _GlobalMinChannel = 0.f;
  float _GlobalMaxChannel = 0.f;
  bool  _GlobalBoundsPassed = true;
  std::vector<WhiteFurnaceProbeResult> _ProbeResults;
  bool  _Passed = true;
};

struct MaterialOverride
{
  bool        _Enabled = false;
  std::string _Name;
  bool        _HasAlbedo = false;
  Vec3        _Albedo = Vec3(1.f);
  bool        _HasEmission = false;
  Vec3        _Emission = Vec3(0.f);
  bool        _HasMetallic = false;
  float       _Metallic = 0.f;
  bool        _HasRoughness = false;
  float       _Roughness = 0.5f;
  bool        _HasReflectance = false;
  float       _Reflectance = 0.5f;
  bool        _HasSubsurface = false;
  float       _Subsurface = 0.f;
  bool        _HasSpecTint = false;
  float       _SpecTint = 0.f;
  bool        _HasAnisotropic = false;
  float       _Anisotropic = 0.f;
  bool        _HasSheen = false;
  float       _Sheen = 0.f;
  bool        _HasSheenTint = false;
  float       _SheenTint = 0.f;
  bool        _HasClearcoat = false;
  float       _Clearcoat = 0.f;
  bool        _HasClearcoatGloss = false;
  float       _ClearcoatGloss = 0.f;
  bool        _HasSpecTrans = false;
  float       _SpecTrans = 0.f;
  bool        _HasIOR = false;
  float       _IOR = 1.5f;
  bool        _HasOpacity = false;
  float       _Opacity = 1.f;
};

struct RenderTestCase
{
  std::string     _Name;
  std::string     _ScenePath;
  RendererBackend _Backend = RendererBackend::DeferredRenderer;
  int             _Width = 320;
  int             _Height = 180;
  int             _FrameCount = 1;
  float           _MeanAbsoluteErrorThreshold = 0.f;
  float           _MaxAbsoluteErrorThreshold = 0.f;
  float           _PixelErrorThreshold = 0.f;
  float           _MismatchRatioThreshold = 0.f;
  std::filesystem::path _BaselinePath;
  std::filesystem::path _ReferenceBaselinePath;
  bool            _OverrideCamera = false;
  Vec3            _CameraPosition = Vec3(0.f);
  Vec3            _CameraPivot = Vec3(0.f);
  float           _CameraFOV = 80.f;
  float           _CameraNear = 1.f;
  float           _CameraFar = 1000.f;
  std::string     _EnvironmentMapPath;
  bool            _SpecularIBL = true;
  bool            _SSR = true;
  int             _SSRMaxSteps = 48;
  float           _SSRPixelStride = 1.f;
  float           _SSRStartBias = 1.f;
  float           _SSRMaxDistance = 35.f;
  float           _SSRThickness = 0.25f;
  bool            _SSAO = true;
  bool            _Background = true;
  bool            _UniformLight = true;
  bool            _Accumulate = true;
  bool            _AutoScale = true;
  bool            _TiledRendering = false;
  bool            _Denoise = false;
  int             _DenoisingMethod = 0;
  int             _DebugMode = 0;
  bool            _DiagnosticOnly = false;
  bool            _ClampComparison = false;
  int             _SamplesPerPixel = 1;
  int             _Bounces = 4;
  bool            _SoftwareOptimized = false;
  bool            _WBuffer = true;
  bool            _SoftwareSIMD = false;
  bool            _SoftwareFallback = false;
  bool            _Transparency = true;
  bool            _Refraction = false;
  int             _RefractionMaxSteps = 48;
  float           _RefractionPixelStride = 1.f;
  float           _RefractionStartBias = 1.f;
  float           _RefractionMaxDistance = 35.f;
  float           _RefractionThickness = 0.25f;
  float           _RefractionEdgeFade = 0.18f;
  float           _SpecularIBLIntensity = 0.5f;
  float           _SpecularIBLMaxRoughness = 0.5f;
  bool            _Shadows = true;
  bool            _PBRDirectLighting = true;
  MaterialOverride   _Material;
  WhiteFurnaceConfig _WhiteFurnace;

  void ApplySettings( RenderSettings & ioSettings ) const;
  bool ApplyScene( Scene & ioScene ) const;
};

bool WritePFM( const std::filesystem::path & iPath, const RenderImage & iImage );
bool ReadPFM( const std::filesystem::path & iPath, RenderImage & oImage );
bool WriteDiagnosticPNG( const std::filesystem::path & iPath, const RenderImage & iImage, float iScale = 1.f );
bool WriteDiffPNG( const std::filesystem::path & iPath, const RenderImage & iActual, const RenderImage & iExpected );
bool CompareImages( const RenderImage & iActual, const RenderImage & iExpected, float iPixelErrorThreshold, ImageMetrics & oMetrics );
bool MatchesThresholds( const ImageMetrics & iMetrics, const RenderTestCase & iTestCase );
WhiteFurnaceResult EvaluateWhiteFurnace( const RenderImage & iImage, const WhiteFurnaceConfig & iConfig );
bool WriteWhiteFurnaceMetrics( const std::filesystem::path & iPath, const WhiteFurnaceResult & iResult );

bool LoadRenderTestCases( const std::filesystem::path & iPath, std::vector<RenderTestCase> & oTestCases, std::string & oError );
bool ParseRenderTestCases( const std::string & iContents, std::vector<RenderTestCase> & oTestCases, std::string & oError );
int RunUnitTests( const std::filesystem::path & iArtifactsDir,
                  bool iUseColor = false,
                  bool iQuiet = false,
                  const std::string & iFilter = "" );

}

}

#endif /* _RenderTestFramework_ */
