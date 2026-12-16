#include "RenderTestFramework.h"
#include "RenderTestOutputUtil.h"

#include "DeferredRenderer.h"
#include "FpsGame.h"
#include "FpsGameMap.h"
#include "Loader.h"
#include "PathUtils.h"
#include "RenderSettings.h"
#include "Scene.h"
#include "SoftwareRasterizer.h"

#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/ISoftwarePresenter.h>
#include <RTRT/Render/PathTracerPipeline.h>
#include <RTRT/Render/VulkanLegacyRenderer.h>

#if defined(_WIN32)
#include <windows.h>
#endif
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <chrono>
#include <cstdio>

namespace fs = std::filesystem;

namespace
{

static const int S_SkipReturnCode = 77;

FILE * OpenTraceFile( const fs::path & iPath )
{
#if defined(_WIN32)
  FILE * file = nullptr;
  fopen_s(&file, iPath.string().c_str(), "w");
  return file;
#else
  return fopen(iPath.string().c_str(), "w");
#endif
}

enum class RenderCaseStatus
{
  Passed,
  Failed,
  Skipped,
  Updated,
  Captured
};

struct RenderCaseOutcome
{
  RenderCaseStatus _Status = RenderCaseStatus::Failed;
  std::string _Reason;
};

class TraceCapture
{
public:
  explicit TraceCapture( const fs::path & iPath )
  {
    std::error_code error;
    fs::create_directories(iPath.parent_path(), error);
    _File = OpenTraceFile(iPath);
    if ( !_File )
      return;

    _Redirect = std::make_unique<RTRT::ScopedOutputRedirect>(RTRT::GetFileDescriptor(_File));
  }

  ~TraceCapture()
  {
    _Redirect.reset();
    if ( _File )
      fclose(_File);
  }

  bool IsActive() const { return _Redirect && _Redirect->IsActive(); }

private:
  FILE * _File = nullptr;
  std::unique_ptr<RTRT::ScopedOutputRedirect> _Redirect;
};

class GLTestContext
{
public:
  ~GLTestContext()
  {
    if ( _Window )
      glfwDestroyWindow(_Window);
    if ( _Initialized )
      glfwTerminate();
  }

  bool Initialize()
  {
    if ( !glfwInit() )
      return false;
    _Initialized = true;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    _Window = glfwCreateWindow(64, 64, "RenderRegression", nullptr, nullptr);
    if ( !_Window )
      return false;

    glfwMakeContextCurrent(_Window);
    glfwSwapInterval(0);
    glewExperimental = GL_TRUE;
    if ( GLEW_OK != glewInit() )
      return false;
    glGetError();
    return true;
  }

private:
  GLFWwindow * _Window = nullptr;
  bool _Initialized = false;
};

class VulkanTestContext
{
public:
  ~VulkanTestContext()
  {
    _PathTracer.Shutdown();
    _Deferred.Shutdown();
    _Bridge.Shutdown();
    _Compiler.Shutdown();
    _Device.Shutdown();
  }

  bool Initialize( std::string & oError )
  {
    RTRT::Gpu::DeviceCreateInfo ci;
    ci._AppName  = "RenderRegression";
    ci._Headless = true;
    if ( !_Device.Initialize(ci, &oError) )
      return false;

    if ( !_Compiler.Initialize(&oError) )
      return false;

    if ( !_Bridge.Initialize(_Device, &_Compiler, RTRT::Gpu::Format::RGBA32Float, &oError) )
      return false;

    if ( !_Deferred.Initialize(_Device, &_Compiler, &oError, RTRT::Gpu::Format::RGBA32Float) )
      return false;

    if ( !_PathTracer.Initialize(_Device, &_Compiler, &oError, RTRT::Gpu::Format::RGBA8Unorm) )
      return false;

    return true;
  }

  RTRT::Gpu::Device               _Device;
  RTRT::Gpu::SlangCompiler        _Compiler;
  RTRT::Render::VulkanSceneBridge _Bridge;
  RTRT::Render::DeferredPipeline  _Deferred;
  RTRT::Render::PathTracerPipeline _PathTracer;
};

void PrintUsage( const char * iExeName )
{
  std::cout << "Usage: " << iExeName << " [--list|--unit|--case <name>|--all] [--vulkan|--opengl] [--update-baselines] [--artifacts <directory>] [--manifest <file>]" << std::endl;
}

bool WriteMetrics( const fs::path & iPath, const RTRT::Tests::ImageMetrics & iMetrics )
{
  std::error_code error;
  fs::create_directories(iPath.parent_path(), error);
  std::ofstream output(iPath);
  if ( !output )
    return false;

  output << "Mean absolute error: " << iMetrics._MeanAbsoluteError << "\n";
  output << "Maximum absolute error: " << iMetrics._MaxAbsoluteError << "\n";
  output << "Mismatch count: " << iMetrics._MismatchCount << "\n";
  output << "Mismatch ratio: " << iMetrics._MismatchRatio << "\n";
  return output.good();
}

RenderCaseOutcome RunRenderCase(
  const RTRT::Tests::RenderTestCase & iTestCase,
  bool iUpdateBaselines,
  const fs::path & iArtifactsDir,
  VulkanTestContext * ioVulkanCtx )
{
  RenderCaseOutcome outcome;
  RTRT::Scene scene;
  RTRT::RenderSettings settings;
  const std::string scenePath = RTRT::PathUtils::GetAssetPath(iTestCase._ScenePath);
  const fs::path sceneFsPath(scenePath);
  if ( ".fpsmap" == sceneFsPath.extension().string() )
  {
    FPS::FpsGameMap map;
    if ( !FPS::FpsGameMapLoader::Load(scenePath, map) )
    {
      std::cerr << "Failed to load FPS map: " << scenePath << std::endl;
      outcome._Reason = "fpsmap load failed";
      return outcome;
    }

    FPS::FpsGameSettings fpsSettings;
    fpsSettings._ShowViewWeapon = false;
    fpsSettings._MaxProjectiles = 0;
    fpsSettings._MaxDecals = 0;

    FPS::FpsGameWorld world;
    if ( 0 != world.Initialize(fpsSettings, map) )
    {
      std::cerr << "Failed to initialize FPS world: " << scenePath << std::endl;
      outcome._Reason = "fpsmap world init failed";
      return outcome;
    }

    if ( !map._Environment.empty() )
    {
      const std::string envPath = RTRT::PathUtils::GetAssetPath(map._Environment);
      if ( scene.LoadEnvMap(envPath) )
      {
        settings._EnableSkybox = true;
        settings._EnableBackGround = true;
      }
    }

    FPS::FpsGameSceneBinding binding;
    if ( 0 != binding.Attach(scene, world, fpsSettings, map) )
    {
      std::cerr << "Failed to attach FPS map to scene: " << scenePath << std::endl;
      outcome._Reason = "fpsmap scene attach failed";
      return outcome;
    }

    // Freeze wave simulation at a deterministic snapshot so Deferred and PathTracer match
    for ( RTRT::WaterSurface & water : scene.GetWaterSurfaces() )
      water._SimulationTime = 4.2f;
  }
  else if ( !RTRT::Loader::LoadScene(scenePath, scene, settings) )
  {
    std::cerr << "Failed to load scene: " << scenePath << std::endl;
    outcome._Reason = "scene load failed";
    return outcome;
  }

  iTestCase.ApplySettings(settings);
  if ( !iTestCase.ApplyScene(scene) )
  {
    std::cerr << "Failed to load environment map for " << iTestCase._Name << std::endl;
    outcome._Reason = "environment map load failed";
    return outcome;
  }
  RTRT::RenderImage actual;
  int result = 0;

  const bool useVulkanGpu = ( ioVulkanCtx != nullptr )
    && ( ( RTRT::RendererBackend::DeferredRenderer == iTestCase._Backend )
      || ( RTRT::RendererBackend::PathTracer == iTestCase._Backend ) );

  if ( useVulkanGpu )
  {
    const uint32_t w = static_cast<uint32_t>(std::max(1, settings._WindowResolution.x));
    const uint32_t h = static_cast<uint32_t>(std::max(1, settings._WindowResolution.y));
    const float aspect = static_cast<float>(w) / static_cast<float>(h);

    const unsigned long allDirty =
      static_cast<unsigned long>(RTRT::DirtyState::SceneCamera) |
      static_cast<unsigned long>(RTRT::DirtyState::SceneLights) |
      static_cast<unsigned long>(RTRT::DirtyState::SceneMaterials) |
      static_cast<unsigned long>(RTRT::DirtyState::SceneInstances) |
      static_cast<unsigned long>(RTRT::DirtyState::SceneEnvMap) |
      static_cast<unsigned long>(RTRT::DirtyState::Textures) |
      static_cast<unsigned long>(RTRT::DirtyState::SceneMeshData);

    ioVulkanCtx->_Bridge.ResetScene();
    if ( !ioVulkanCtx->_Bridge.SyncScene(scene, allDirty, true) )
    {
      std::cerr << "Failed to sync Vulkan scene for " << iTestCase._Name << std::endl;
      outcome._Reason = "vulkan scene sync failed";
      return outcome;
    }

    RTRT::Camera & cam = scene.GetCamera();
    const float hFovRad = cam.GetFOV();
    const float vFovRad = ( aspect > 1.0f )
      ? ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) / aspect) )
      : ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) * aspect) );

    if ( RTRT::RendererBackend::DeferredRenderer == iTestCase._Backend )
    {
      Mat4x4 view(1.0f);
      cam.ComputeLookAtMatrix(view);
      float zNear = 0.1f;
      float zFar  = 200.0f;
      cam.GetZNearFar(zNear, zFar);

      Mat4x4 proj(1.0f);
      if ( cam.IsOrthographic() )
      {
        const float halfH = cam.GetOrthographicHeight() * 0.5f;
        const float halfW = halfH * aspect;
        proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, std::max(0.005f, zNear), std::max(1.0f, zFar));
      }
      else
      {
        proj = glm::perspectiveRH_ZO(vFovRad, aspect, std::max(0.005f, zNear), std::max(1.0f, zFar));
      }
      proj[1][1] *= -1.0f;
      const Mat4x4 viewProj = proj * view;

      RTRT::Render::DeferredCameraData dCam;
      dCam._ViewProj           = viewProj;
      dCam._InvViewProj        = glm::inverse(viewProj);
      dCam._PrevViewProj       = viewProj;
      dCam._CameraPos          = cam.GetPos();
      dCam._Near               = zNear;
      dCam._Far                = zFar;
      dCam._BackgroundColor    = settings._EnableBackGround ? settings._BackgroundColor : Vec3(0.0f);
      dCam._Exposure           = ( settings._Exposure > 0.0f ) ? settings._Exposure : 1.0f;
      dCam._ToneMapping        = settings._ToneMapping;
      dCam._EnableSkybox       = settings._EnableSkybox && settings._EnableBackGround;
      dCam._SkyRotationRadians = RTRT::MathUtil::ToRadians(settings._SkyBoxRotation);

      RTRT::Render::DeferredHybridSettings hybrid;
      hybrid._EnableRtShadows       = settings._ShadowMapping;
      hybrid._EnableRtGiReflections = settings._SSR;
      hybrid._EnableDenoiser        = true;
      hybrid._RtBackend             = RTRT::Render::RayTraceBackend::Auto;
      hybrid._FrameIndex            = 0u;

      std::vector<float> linearRgba;
      if ( !ioVulkanCtx->_Deferred.RenderToLinearCpuImage(
             ioVulkanCtx->_Bridge.GetGpuScene(),
             dCam,
             w,
             h,
             linearRgba,
             &ioVulkanCtx->_Bridge.GetAccelStruct(),
             &hybrid) )
      {
        std::cerr << "Vulkan Deferred render failed for " << iTestCase._Name << std::endl;
        outcome._Reason = "vulkan deferred render failed";
        return outcome;
      }

      actual._Width  = static_cast<int>(w);
      actual._Height = static_cast<int>(h);
      actual._Pixels = std::move(linearRgba);
    }
    else
    {
      RTRT::Render::PathTracerCameraData ptCam;
      ptCam._CameraPos          = cam.GetPos();
      ptCam._CameraForward      = glm::normalize(cam.GetForward());
      ptCam._CameraRight        = glm::normalize(cam.GetRight());
      ptCam._CameraUp           = glm::normalize(cam.GetUp());
      ptCam._FovYDegrees        = RTRT::MathUtil::ToDegrees(vFovRad);
      ptCam._BackgroundColor    = settings._EnableBackGround ? settings._BackgroundColor : Vec3(0.0f);
      ptCam._Exposure           = ( settings._Exposure > 0.0f ) ? settings._Exposure : 1.0f;
      ptCam._ToneMapping        = settings._ToneMapping;
      ptCam._EnableSkybox       = settings._EnableSkybox && settings._EnableBackGround;
      ptCam._SkyRotationRadians = RTRT::MathUtil::ToRadians(settings._SkyBoxRotation);
      ptCam._Orthographic       = cam.IsOrthographic();
      ptCam._OrthoHeight        = cam.GetOrthographicHeight();

      RTRT::Render::PathTracerSettings ptSettings;
      ptSettings._Backend         = RTRT::Render::RayTraceBackend::Auto;
      ptSettings._MaxBounces      = static_cast<uint32_t>(std::clamp(settings._Bounces, 1, 16));
      ptSettings._SamplesPerFrame = static_cast<uint32_t>(std::clamp(settings._NbSamplesPerPixel, 1, 16));
      ptSettings._EnableOidn      = settings._Denoise;

      std::vector<float> linearRgba;
      const uint32_t frameCount = static_cast<uint32_t>(std::max(1, iTestCase._FrameCount));
      ioVulkanCtx->_PathTracer.ResetAccumulation();
      if ( !ioVulkanCtx->_PathTracer.RenderToCpuImage(
             ioVulkanCtx->_Bridge.GetGpuScene(),
             ioVulkanCtx->_Bridge.GetAccelStruct(),
             ptCam,
             ptSettings,
             w,
             h,
             frameCount,
             linearRgba,
             nullptr) )
      {
        std::cerr << "Vulkan PathTracer render failed for " << iTestCase._Name << std::endl;
        outcome._Reason = "vulkan pathtracer render failed";
        return outcome;
      }

      actual._Width  = static_cast<int>(w);
      actual._Height = static_cast<int>(h);
      actual._Pixels = std::move(linearRgba);
    }
  }
  else
  {
    std::unique_ptr<RTRT::Renderer> renderer = RTRT::CreateRenderer(iTestCase._Backend, scene, settings);
    if ( !renderer )
    {
      std::cerr << "Failed to create renderer for " << iTestCase._Name << std::endl;
      outcome._Reason = "renderer creation failed";
      return outcome;
    }
    if ( iTestCase._SoftwareOptimized )
    {
      settings._TiledRendering = true;
      settings._TileResolution = Vec2i(64, 64);
      if ( RTRT::SoftwareRasterizer * software = renderer -> AsSoftwareRasterizer() )
      {
        software -> SetEnableSIMD(false);
        software -> SetEnableIncrementalRefresh(true);
        software -> SetEnableCompactHits(true);
        software -> SetEnableDirectColorWrites(true);
        software -> SetEnableFrustumCulling(true);
        software -> SetEnablePBOUpload(true);
      }
    }
    if ( RTRT::SoftwareRasterizer * software = renderer -> AsSoftwareRasterizer() )
    {
      if ( ioVulkanCtx != nullptr )
        software -> SetPresenter(std::make_unique<RTRT::Render::NullSoftwarePresenter>());
      software -> SetEnableSIMD(iTestCase._SoftwareSIMD);
      if ( iTestCase._SoftwareFallback )
      {
        settings._TiledRendering = true;
        settings._TileResolution = Vec2i(64, 64);
        software -> SetEnableCompactHits(false);
        software -> SetEnableDirectColorWrites(false);
      }
    }
    int debugMode = iTestCase._DebugMode;
    if ( iTestCase._DiagnosticOnly && ( RTRT::RendererBackend::DeferredRenderer == iTestCase._Backend ) )
      debugMode |= (int)RTRT::DeferredDebugModes::Diagnostic;
    renderer->SetDebugMode(debugMode);
    if ( 0 != renderer->Initialize() )
    {
      std::cerr << "Failed to initialize renderer for " << iTestCase._Name << std::endl;
      outcome._Reason = "renderer initialization failed";
      return outcome;
    }

    for ( int frame = 0; frame < iTestCase._FrameCount; ++frame )
    {
      if ( ( 0 != renderer->Update() ) || ( 0 != renderer->RenderToTexture() ) )
      {
        std::cerr << "Failed to render frame " << frame << " for " << iTestCase._Name << std::endl;
        outcome._Reason = "render failed at frame " + std::to_string(frame);
        result = 1;
        break;
      }

      if ( ioVulkanCtx == nullptr )
        glFlush();
      if ( 0 != renderer->Done() )
      {
        std::cerr << "Failed to finalize frame " << frame << " for " << iTestCase._Name << std::endl;
        outcome._Reason = "finalization failed at frame " + std::to_string(frame);
        result = 1;
        break;
      }
    }

    if ( ( 0 == result ) && ( 0 != renderer->ReadbackFinalColor(actual) ) )
    {
      std::cerr << "Failed to read back final color for " << iTestCase._Name << std::endl;
      outcome._Reason = "final color readback failed";
      result = 1;
    }
  }

  if ( 0 != result )
    return outcome;

  if ( iTestCase._WhiteFurnace._Enabled )
  {
    const fs::path artifactPath = iArtifactsDir / iTestCase._Name;
    RTRT::Tests::WritePFM(artifactPath / "actual.pfm", actual);
    RTRT::Tests::WriteDiagnosticPNG(artifactPath / "actual.png", actual);

    RTRT::Tests::WhiteFurnaceResult furnaceResult = RTRT::Tests::EvaluateWhiteFurnace(actual, iTestCase._WhiteFurnace);
    RTRT::Tests::WriteWhiteFurnaceMetrics(artifactPath / "furnace_metrics.txt", furnaceResult);

    if ( furnaceResult._Passed )
    {
      outcome._Status = RenderCaseStatus::Passed;
      outcome._Reason = "white furnace passed";
    }
    else
      outcome._Reason = "white furnace energy violation";
    return outcome;
  }

  if ( iTestCase._DiagnosticOnly )
  {
    const fs::path artifactPath = iArtifactsDir / iTestCase._Name;
    if ( !RTRT::Tests::WritePFM(artifactPath / "actual.pfm", actual) || !RTRT::Tests::WriteDiagnosticPNG(artifactPath / "actual.png", actual) )
    {
      std::cerr << "Failed to write diagnostic capture for " << iTestCase._Name << std::endl;
      outcome._Reason = "diagnostic write failed";
      return outcome;
    }
    outcome._Status = RenderCaseStatus::Captured;
    outcome._Reason = "diagnostic capture";
    return outcome;
  }

  const fs::path baselinePath = fs::path(RTRT::PathUtils::GetAssetPath("..")) / iTestCase._BaselinePath;
  if ( iUpdateBaselines )
  {
    if ( !RTRT::Tests::WritePFM(baselinePath, actual) )
    {
      std::cerr << "Failed to write baseline: " << baselinePath << std::endl;
      outcome._Reason = "baseline write failed";
      return outcome;
    }
    RTRT::Tests::WriteDiagnosticPNG(iArtifactsDir / iTestCase._Name / "actual.png", actual);
    outcome._Status = RenderCaseStatus::Updated;
    return outcome;
  }

  const fs::path expectedPath = iTestCase._ReferenceBaselinePath.empty()
    ? baselinePath
    : ( fs::path(RTRT::PathUtils::GetAssetPath("..")) / iTestCase._ReferenceBaselinePath );
  RTRT::RenderImage expected;
  if ( !RTRT::Tests::ReadPFM(expectedPath, expected) )
  {
    std::cerr << "Baseline is not initialized: " << expectedPath << std::endl;
    outcome._Status = RenderCaseStatus::Skipped;
    outcome._Reason = "baseline is not initialized";
    return outcome;
  }

  RTRT::RenderImage comparisonActual = actual;
  RTRT::RenderImage comparisonExpected = expected;
  if ( iTestCase._ClampComparison )
  {
    for ( float & value : comparisonActual._Pixels )
      value = std::clamp(value, 0.f, 1.f);
    for ( float & value : comparisonExpected._Pixels )
      value = std::clamp(value, 0.f, 1.f);
  }

  RTRT::Tests::ImageMetrics metrics;
  if ( !RTRT::Tests::CompareImages(comparisonActual, comparisonExpected, iTestCase._PixelErrorThreshold, metrics) )
  {
    std::cerr << "Image dimensions do not match for " << iTestCase._Name << std::endl;
    outcome._Reason = "image dimensions do not match";
    return outcome;
  }

  if ( RTRT::Tests::MatchesThresholds(metrics, iTestCase) )
  {
    outcome._Status = RenderCaseStatus::Passed;
    return outcome;
  }

  const fs::path artifactPath = iArtifactsDir / iTestCase._Name;
  RTRT::Tests::WritePFM(artifactPath / "actual.pfm", actual);
  RTRT::Tests::WritePFM(artifactPath / "expected.pfm", expected);
  RTRT::Tests::WriteDiagnosticPNG(artifactPath / "actual.png", actual);
  RTRT::Tests::WriteDiagnosticPNG(artifactPath / "expected.png", expected);
  RTRT::Tests::WriteDiffPNG(artifactPath / "diff.png", comparisonActual, comparisonExpected);
  WriteMetrics(artifactPath / "metrics.txt", metrics);
  outcome._Reason = "image mismatch";
  return outcome;
}

bool EnableConsoleColors()
{
#if defined(_WIN32)
  HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode = 0;
  if ( ( INVALID_HANDLE_VALUE == output ) || !GetConsoleMode(output, &mode) )
    return false;
  return SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else
  return isatty(RTRT::GetFileDescriptor(stdout)) != 0;
#endif
}

void PrintCaseStatus( const RTRT::Tests::RenderTestCase & iTestCase, const RenderCaseOutcome & iOutcome, double iSeconds, const fs::path & iArtifactsDir, bool iUseColor )
{
  const char * label = "FAIL";
  const char * color = "\x1b[31m";
  if ( RenderCaseStatus::Passed == iOutcome._Status ) { label = "PASS"; color = "\x1b[32m"; }
  if ( RenderCaseStatus::Skipped == iOutcome._Status ) { label = "SKIP"; color = "\x1b[33m"; }
  if ( RenderCaseStatus::Updated == iOutcome._Status ) { label = "UPDATED"; color = "\x1b[32m"; }
  if ( RenderCaseStatus::Captured == iOutcome._Status ) { label = "CAPTURED"; color = "\x1b[32m"; }
  if ( iUseColor ) std::cout << color;
  std::cout << "[" << label << "]";
  if ( iUseColor ) std::cout << "\x1b[0m";
  std::cout << " " << iTestCase._Name << " (" << iSeconds << " s)";
  if ( !iOutcome._Reason.empty() )
    std::cout << " - " << iOutcome._Reason;
  if ( RenderCaseStatus::Failed == iOutcome._Status )
    std::cout << "; see " << ( iArtifactsDir / iTestCase._Name ).generic_string();
  std::cout << std::endl;
}

}

int main( int iArgc, char ** iArgv )
{
  bool runUnitTests = false;
  bool runAll = false;
  bool updateBaselines = false;
  bool listCases = false;
  bool customManifest = false;
  bool useVulkan = true;
  std::string caseName;
  fs::path artifactsDir = "Tests/Artifacts";
  fs::path manifestPath;

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string argument = iArgv[i];
    if ( "--list" == argument )
      listCases = true;
    else if ( "--unit" == argument )
      runUnitTests = true;
    else if ( "--all" == argument )
      runAll = true;
    else if ( "--vulkan" == argument )
      useVulkan = true;
    else if ( "--opengl" == argument )
      useVulkan = false;
    else if ( "--update-baselines" == argument )
      updateBaselines = true;
    else if ( "--case" == argument && ( i + 1 < iArgc ) )
      caseName = iArgv[++i];
    else if ( "--artifacts" == argument && ( i + 1 < iArgc ) )
      artifactsDir = iArgv[++i];
    else if ( "--manifest" == argument && ( i + 1 < iArgc ) )
    {
      manifestPath = iArgv[++i];
      customManifest = true;
    }
    else
    {
      PrintUsage(iArgv[0]);
      return 1;
    }
  }

  if ( !listCases && !runUnitTests && !runAll && caseName.empty() )
  {
    PrintUsage(iArgv[0]);
    return 1;
  }

  RTRT::PathUtils::Initialize(iArgv[0]);
  const bool useColor = EnableConsoleColors();
  if ( !customManifest )
    manifestPath = fs::path(RTRT::PathUtils::GetAssetPath("..")) / "Tests/RenderTests.json";

  if ( runUnitTests || runAll )
  {
    const int result = RTRT::Tests::RunUnitTests(artifactsDir / "unit", useColor, runAll);
    if ( 0 != result )
      return result;
  }

  std::vector<RTRT::Tests::RenderTestCase> allTestCases;
  if ( listCases || runAll || !caseName.empty() )
  {
    std::string manifestError;
    if ( !RTRT::Tests::LoadRenderTestCases(manifestPath, allTestCases, manifestError) )
    {
      std::cerr << "Failed to load render-test manifest '" << manifestPath << "': " << manifestError << std::endl;
      return 1;
    }

    if ( !customManifest )
    {
      const fs::path furnaceManifestPath = fs::path(RTRT::PathUtils::GetAssetPath("..")) / "Tests/RenderTests.WhiteFurnace.json";
      std::vector<RTRT::Tests::RenderTestCase> furnaceCases;
      if ( fs::exists(furnaceManifestPath) )
      {
        if ( !RTRT::Tests::LoadRenderTestCases(furnaceManifestPath, furnaceCases, manifestError) )
        {
          std::cerr << "Failed to load white-furnace manifest '" << furnaceManifestPath << "': " << manifestError << std::endl;
          return 1;
        }
        allTestCases.insert(allTestCases.end(), furnaceCases.begin(), furnaceCases.end());
      }
    }
  }

  if ( listCases )
  {
    for ( const RTRT::Tests::RenderTestCase & testCase : allTestCases )
      std::cout << testCase._Name << std::endl;
    return 0;
  }

  std::vector<RTRT::Tests::RenderTestCase> selectedCases;
  for ( const RTRT::Tests::RenderTestCase & testCase : allTestCases )
  {
    if ( runAll || ( testCase._Name == caseName ) )
      selectedCases.push_back(testCase);
  }

  if ( !caseName.empty() && selectedCases.empty() )
  {
    std::cerr << "Unknown render case: " << caseName << std::endl;
    return 1;
  }

  if ( selectedCases.empty() )
    return 0;

  std::unique_ptr<VulkanTestContext> vkContext;
  std::unique_ptr<GLTestContext> glContext;
  if ( useVulkan )
  {
    vkContext = std::make_unique<VulkanTestContext>();
    std::string vkErr;
    if ( !vkContext->Initialize(vkErr) )
    {
      std::cerr << "Skipped render tests: Vulkan 1.3 headless init failed: " << vkErr << std::endl;
      return S_SkipReturnCode;
    }
  }
  else
  {
    glContext = std::make_unique<GLTestContext>();
    if ( !glContext->Initialize() )
    {
      std::cerr << "Skipped render tests: no compatible OpenGL context." << std::endl;
      return S_SkipReturnCode;
    }
  }

  int passed = 0;
  int failed = 0;
  int skipped = 0;
  int updated = 0;
  int captured = 0;
  for ( const RTRT::Tests::RenderTestCase & testCase : selectedCases )
  {
    const auto start = std::chrono::steady_clock::now();
    const fs::path caseArtifactsDir = artifactsDir / testCase._Name;
    RenderCaseOutcome outcome;
    {
      TraceCapture trace(caseArtifactsDir / "trace.log");
      if ( !trace.IsActive() )
      {
        outcome._Reason = "unable to create trace log";
      }
      else
        outcome = RunRenderCase(testCase, updateBaselines, artifactsDir, vkContext.get());
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    PrintCaseStatus(testCase, outcome, seconds, artifactsDir, useColor);
    if ( RenderCaseStatus::Passed == outcome._Status ) ++passed;
    else if ( RenderCaseStatus::Skipped == outcome._Status ) ++skipped;
    else if ( RenderCaseStatus::Updated == outcome._Status ) ++updated;
    else if ( RenderCaseStatus::Captured == outcome._Status ) ++captured;
    else ++failed;
  }

  std::cout << "Summary: " << passed << " passed, " << failed << " failed, " << skipped << " skipped, " << updated << " updated, " << captured << " captured." << std::endl;
  if ( failed > 0 )
    return 1;
  if ( ( 0 == passed ) && ( 0 == updated ) && ( 0 == captured ) && ( skipped > 0 ) )
    return S_SkipReturnCode;
  return 0;
}
