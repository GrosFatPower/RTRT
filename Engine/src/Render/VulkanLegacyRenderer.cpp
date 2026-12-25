#include "RTRT/Render/VulkanLegacyRenderer.h"

#include "Camera.h"
#include "Scene.h"
#include "stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace RTRT::Render
{

namespace
{

float ComputeVerticalFovRadians( const RTRT::Camera & iCamera, float iAspect )
{
  const float hFov = iCamera.GetFOV();
  if ( iAspect > 1.0f )
    return 2.0f * std::atan(std::tan(hFov * 0.5f) / iAspect);
  return 2.0f * std::atan(std::tan(hFov * 0.5f) * std::max(iAspect, 1e-3f));
}

} // namespace

// ----------------------------------------------------------------------------
// VulkanSceneBridge
// ----------------------------------------------------------------------------

VulkanSceneBridge::~VulkanSceneBridge()
{
  Shutdown();
}

bool VulkanSceneBridge::Initialize(
  Gpu::Device &                iDevice,
  Gpu::SlangCompiler *         iCompiler,
  Gpu::Format                  iSwapchainFormat,
  std::string *                oError,
  const InitProgressCallback & iProgress )
{
  auto report = [&]( float iPct, const char * iMsg ) {
    if ( iProgress )
      iProgress(iPct, iMsg);
  };

  Shutdown();

  _Device          = &iDevice;
  _Compiler        = iCompiler;
  _SwapchainFormat = iSwapchainFormat;

  report(0.0f, "Initializing GPU scene resources...");
  if ( !_GpuScene.Initialize(iDevice, iCompiler, oError) )
  {
    Shutdown();
    return false;
  }

  report(0.35f, "Initializing ray tracing acceleration...");
  if ( !_Accel.Initialize(iDevice, oError) )
  {
    Shutdown();
    return false;
  }

  report(0.65f, "Compiling ocean simulation shaders...");
  std::string oceanErr;
  if ( !_Ocean.Initialize(iDevice, iCompiler, &oceanErr) )
    std::cerr << "VulkanSceneBridge: OceanSimulation initialization failed (falling back to flat water): " << oceanErr << std::endl;

  std::string skyErr;
  if ( !_SkyAtmosphere.Initialize(iDevice, iCompiler, &skyErr) )
    std::cerr << "VulkanSceneBridge: SkyAtmosphere initialization failed: " << skyErr << std::endl;

  _Initialized       = true;
  _SceneBoundOnce    = false;
  _SkinnedDirtyForRt = false;
  _LastScenePtr      = nullptr;
  return true;
}

void VulkanSceneBridge::ResetScene()
{
  if ( _GpuScene.IsInitialized() )
    _GpuScene.ClearScene();
  _SceneBoundOnce    = false;
  _SkinnedDirtyForRt = false;
  _LastScenePtr      = nullptr;
}

void VulkanSceneBridge::Shutdown()
{
  _SkyAtmosphere.Shutdown();
  _Ocean.Shutdown();
  _Accel.Shutdown();
  _GpuScene.Shutdown();
  _Device            = nullptr;
  _Compiler          = nullptr;
  _Initialized       = false;
  _SceneBoundOnce    = false;
  _SkinnedDirtyForRt = false;
  _LastScenePtr      = nullptr;
}

bool VulkanSceneBridge::SyncScene(
  RTRT::Scene & iScene,
  unsigned long iDirtyStates,
  bool          iForceFullAccelForRayTracer )
{
  if ( !_Initialized )
    return false;

  if ( _LastScenePtr != &iScene )
  {
    if ( _LastScenePtr != nullptr )
      _GpuScene.ClearScene();
    _LastScenePtr      = &iScene;
    _SceneBoundOnce    = false;
    _SkinnedDirtyForRt = false;
  }

  unsigned long effectiveDirty = iDirtyStates;
  if ( !_SceneBoundOnce )
    effectiveDirty = 0xFFFFFFFFul;

  if ( ( effectiveDirty & static_cast<unsigned long>(DirtyState::SceneMeshData) ) != 0ul )
    _SkinnedDirtyForRt = true;

  bool needFullAccel = false;
  bool needTlas      = false;
  if ( !_GpuScene.SyncFromLegacyScene(iScene, effectiveDirty, needFullAccel, needTlas) )
    return false;

  if ( !_SceneBoundOnce || needFullAccel || ( iForceFullAccelForRayTracer && _SkinnedDirtyForRt ) )
  {
    _Accel.Build(_GpuScene, nullptr, true);
    _SkinnedDirtyForRt = false;
  }
  else if ( needTlas )
  {
    _Accel.UpdateTlas(_GpuScene);
  }

  _SceneBoundOnce = true;
  return true;
}

// ----------------------------------------------------------------------------
// VulkanDeferredRenderer
// ----------------------------------------------------------------------------

VulkanDeferredRenderer::VulkanDeferredRenderer(
  RTRT::Scene &          iScene,
  RTRT::RenderSettings & iSettings,
  VulkanSceneBridge &    ioBridge )
  : Renderer(iScene, iSettings)
  , _Bridge(ioBridge)
{
}

VulkanDeferredRenderer::~VulkanDeferredRenderer()
{
  _Dlss.Shutdown();
  _Pipeline.Shutdown();
}

int VulkanDeferredRenderer::Initialize()
{
  if ( !_Bridge.IsInitialized() || !_Bridge.GetDevice() )
    return 1;

  std::string err;
  auto pipeProgress = [this]( float iPct, const char * iMsg ) {
    if ( _InitProgress )
      _InitProgress(iPct * 0.90f, iMsg);
  };
  if ( !_Pipeline.Initialize(*_Bridge.GetDevice(), _Bridge.GetCompiler(), &err, _Bridge.GetSwapchainFormat(), pipeProgress) )
  {
    std::cerr << "VulkanDeferredRenderer::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( _InitProgress )
    _InitProgress(0.92f, "Initializing upscaler...");
  _Dlss.Initialize(*_Bridge.GetDevice(), 0u);
  _LastDlssMode = DlssMode::Off;
  _DirtyStates  = 0xFFFFFFFFul;
  _PrevValid    = false;
  return 0;
}

int VulkanDeferredRenderer::Update()
{
  if ( !_Bridge.IsInitialized() || !_Pipeline.IsInitialized() )
    return 1;

  if ( Dirty() )
  {
    _Bridge.SyncScene(_Scene, _DirtyStates, false);
    CleanStates();
  }
  return 0;
}

int VulkanDeferredRenderer::Done()
{
  ++_FrameCounter;
  return 0;
}

int VulkanDeferredRenderer::RenderToTexture()
{
  return 0;
}

int VulkanDeferredRenderer::RenderToScreen()
{
  return 0;
}

DeferredCameraData VulkanDeferredRenderer::BuildCameraData(
  uint32_t iRenderWidth,
  uint32_t iRenderHeight,
  uint32_t iDisplayWidth,
  uint32_t iDisplayHeight,
  bool     iApplyDlssJitter )
{
  RTRT::Camera & cam = _Scene.GetCamera();
  const float aspect = static_cast<float>(std::max(1u, iDisplayWidth)) / static_cast<float>(std::max(1u, iDisplayHeight));
  const float vFov   = ComputeVerticalFovRadians(cam, aspect);

  Mat4x4 view(1.0f);
  cam.ComputeLookAtMatrix(view);

  float zNear = 0.05f;
  float zFar  = 500.0f;
  cam.GetZNearFar(zNear, zFar);
  zNear = std::max(0.01f, zNear);
  zFar  = std::max(zNear + 1.0f, zFar);

  Mat4x4 proj(1.0f);
  if ( cam.IsOrthographic() )
  {
    const float halfH = cam.GetOrthographicHeight() * 0.5f;
    const float halfW = halfH * aspect;
    proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
  }
  else
  {
    proj = glm::perspectiveRH_ZO(vFov, aspect, zNear, zFar);
  }
  proj[1][1] *= -1.0f; // Vulkan NDC Y-down

  const Mat4x4 unjitViewProj = proj * view;

  Vec2 jitterPx(0.0f);
  Mat4x4 jitteredProj = proj;
  if ( iApplyDlssJitter && ( iRenderWidth > 0u ) && ( iRenderHeight > 0u ) )
  {
    jitterPx = DlssUpscaler::ComputeHaltonJitter(_FrameCounter, iRenderWidth, iDisplayWidth);
    const float jNdcX = ( 2.0f * jitterPx.x ) / static_cast<float>(iRenderWidth);
    const float jNdcY = ( 2.0f * jitterPx.y ) / static_cast<float>(iRenderHeight);
    // Streamline jitterOffset = (+jx, +jy) expects the projected image shifted right by +jx and down by +jy.
    // In RH Vulkan NDC (Y-down, clip.w = -view.z for perspective, clip.w = +1 for ortho):
    if ( cam.IsOrthographic() )
    {
      jitteredProj[3][0] += jNdcX;
      jitteredProj[3][1] += jNdcY;
    }
    else
    {
      jitteredProj[2][0] -= jNdcX;
      jitteredProj[2][1] -= jNdcY;
    }
  }

  const Mat4x4 viewProj = jitteredProj * view;

  DeferredCameraData out;
  out._ViewProj           = viewProj;
  out._InvViewProj        = glm::inverse(viewProj);
  out._PrevViewProj       = _PrevValid ? _PrevViewProj : unjitViewProj;
  out._UnjitteredViewProj = unjitViewProj;
  out._ViewMatrix         = view;
  out._ProjMatrix         = proj;
  out._CameraPos          = cam.GetPos();
  out._CameraRight        = glm::normalize(cam.GetRight());
  out._CameraUp           = glm::normalize(cam.GetUp());
  out._CameraForward      = glm::normalize(cam.GetForward());
  out._Near               = zNear;
  out._Far                = zFar;
  out._FovYRadians        = vFov;
  out._Orthographic       = cam.IsOrthographic();
  out._JitterOffsetPixels = jitterPx;
  out._BackgroundColor    = _Settings._EnableBackGround ? _Settings._BackgroundColor : Vec3(0.0f);
  out._Exposure           = ( _Settings._Exposure > 0.0f ) ? _Settings._Exposure : 1.0f;
  out._ToneMapping        = _Settings._ToneMapping;
  out._EnableSkybox       = _Settings._EnableSkybox && _Settings._EnableBackGround;
  out._SkyRotationRadians = MathUtil::ToRadians(_Settings._SkyBoxRotation);

  _PrevViewProj = unjitViewProj;
  _PrevValid    = true;
  return out;
}

void VulkanDeferredRenderer::RecordVulkanFrame(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iOutputTarget,
  uint32_t           iWidth,
  uint32_t           iHeight )
{
  if ( !_Pipeline.IsInitialized() || !iOutputTarget.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return;

  const bool wantRt    = _Settings._ShadowMapping || _Settings._SSR;
  const bool useDlssRr = ( _Settings._DlssMode != DlssMode::Off ) && _Dlss.IsDlssRrSupported() && wantRt;
  const bool useDlss   = ( _Settings._DlssMode != DlssMode::Off ) && ( useDlssRr || _Dlss.IsDlssSrSupported() );
  uint32_t renderW = iWidth;
  uint32_t renderH = iHeight;
  if ( useDlss )
  {
    const DlssOptimalSettings opt = _Dlss.QueryOptimalSettings(iWidth, iHeight, _Settings._DlssMode, useDlssRr);
    renderW = opt._RenderWidth;
    renderH = opt._RenderHeight;
  }

  const bool dlssReset = ( _LastDlssMode != _Settings._DlssMode );
  _LastDlssMode = _Settings._DlssMode;

  const DeferredCameraData camData = BuildCameraData(renderW, renderH, iWidth, iHeight, useDlss);

  DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = _Settings._ShadowMapping;
  hybrid._EnableRtGiReflections = _Settings._SSR;
  hybrid._EnableDenoiser        = true;
  hybrid._RtBackend             = _RtBackend;
  hybrid._FrameIndex            = _FrameCounter;

  _Bridge.GetGpuScene().SyncWaterSurfaces(_Scene);

  SkyAtmosphere * activeSky = nullptr;
  if ( _Settings._SkyAtmosphere.IsAtmosphereActive() && _Bridge.GetSkyAtmosphere().IsInitialized() )
  {
    _Bridge.GetSkyAtmosphere().RecordUpdate(ioGraph, _Settings._SkyAtmosphere, camData._InvViewProj, camData._CameraPos);
    activeSky = &_Bridge.GetSkyAtmosphere();
    if ( _Settings._SkyAtmosphere._DriveSunLight )
    {
      const RTRT::Light sunLight = RTRT::BuildAtmosphereSunLight(_Settings._SkyAtmosphere, camData._CameraPos.y);
      _Bridge.GetGpuScene().SetInjectedSunLight(&sunLight);
    }
    else
    {
      _Bridge.GetGpuScene().SetInjectedSunLight(nullptr);
    }
  }
  else
  {
    _Bridge.GetSkyAtmosphere().SetInactive();
    _Bridge.GetGpuScene().SetInjectedSunLight(nullptr);
  }

  _Pipeline.RecordFrame(
    ioGraph,
    _Bridge.GetGpuScene(),
    camData,
    renderW,
    renderH,
    iOutputTarget,
    &_Bridge.GetAccelStruct(),
    &hybrid,
    iWidth,
    iHeight,
    useDlss ? &_Dlss : nullptr,
    useDlss ? _Settings._DlssMode : DlssMode::Off,
    dlssReset,
    &_Bridge.GetOceanSimulation(),
    useDlssRr,
    activeSky);
}

int VulkanDeferredRenderer::ReadbackFinalColor( RenderImage & oImage )
{
  if ( !_Bridge.IsInitialized() || !_Bridge.GetDevice() )
    return 1;

  const uint32_t w = static_cast<uint32_t>(std::max(1, _Settings._WindowResolution.x));
  const uint32_t h = static_cast<uint32_t>(std::max(1, _Settings._WindowResolution.y));

  DeferredPipeline offscreenPipe;
  if ( !offscreenPipe.Initialize(*_Bridge.GetDevice(), _Bridge.GetCompiler(), nullptr, Gpu::Format::RGBA8Unorm) )
    return 1;

  const DeferredCameraData camData = BuildCameraData(w, h, w, h, false);
  DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = _Settings._ShadowMapping;
  hybrid._EnableRtGiReflections = _Settings._SSR;
  hybrid._EnableDenoiser        = true;
  hybrid._RtBackend             = _RtBackend;
  hybrid._FrameIndex            = _FrameCounter;

  _Bridge.GetGpuScene().SyncWaterSurfaces(_Scene);

  std::vector<uint8_t> rgba8;
  if ( !offscreenPipe.RenderToCpuImage(_Bridge.GetGpuScene(), camData, w, h, rgba8, &_Bridge.GetAccelStruct(), &hybrid, &_Bridge.GetOceanSimulation()) )
    return 1;

  oImage._Width  = static_cast<int>(w);
  oImage._Height = static_cast<int>(h);
  oImage._Pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
  for ( size_t i = 0u; i < rgba8.size(); ++i )
    oImage._Pixels[i] = static_cast<float>(rgba8[i]) / 255.0f;

  return 0;
}

int VulkanDeferredRenderer::RenderToFile( const std::filesystem::path & iFilePath )
{
  if ( !_Bridge.IsInitialized() || !_Bridge.GetDevice() || iFilePath.empty() )
    return 1;

  const uint32_t w = static_cast<uint32_t>(std::max(1, _Settings._WindowResolution.x));
  const uint32_t h = static_cast<uint32_t>(std::max(1, _Settings._WindowResolution.y));

  DeferredPipeline offscreenPipe;
  if ( !offscreenPipe.Initialize(*_Bridge.GetDevice(), _Bridge.GetCompiler(), nullptr, Gpu::Format::RGBA8Unorm) )
    return 1;

  const DeferredCameraData camData = BuildCameraData(w, h, w, h, false);
  DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = _Settings._ShadowMapping;
  hybrid._EnableRtGiReflections = _Settings._SSR;
  hybrid._EnableDenoiser        = true;
  hybrid._RtBackend             = _RtBackend;
  hybrid._FrameIndex            = _FrameCounter;

  _Bridge.GetGpuScene().SyncWaterSurfaces(_Scene);

  std::vector<uint8_t> rgba8;
  if ( !offscreenPipe.RenderToCpuImage(_Bridge.GetGpuScene(), camData, w, h, rgba8, &_Bridge.GetAccelStruct(), &hybrid, &_Bridge.GetOceanSimulation()) )
    return 1;

  stbi_flip_vertically_on_write(false);
  const int ok = stbi_write_png(iFilePath.string().c_str(), static_cast<int>(w), static_cast<int>(h), 4, rgba8.data(), static_cast<int>(w * 4u));
  return ( ok != 0 ) ? 0 : 1;
}

int VulkanDeferredRenderer::GetRenderPassTimings( std::vector<RenderPassTiming> & oTimings ) const
{
  oTimings.clear();
  const auto & gpuTimings = _Pipeline.GetLastPassTimings();
  _TimingNames.resize(gpuTimings.size());

  for ( size_t i = 0u; i < gpuTimings.size(); ++i )
  {
    _TimingNames[i] = gpuTimings[i]._Name;
    RenderPassTiming pt;
    pt._Name      = _TimingNames[i].c_str();
    pt._Seconds   = gpuTimings[i]._GpuMilliseconds * 0.001;
    pt._GPU       = true;
    pt._Enabled   = true;
    pt._Inclusive = false;
    oTimings.push_back(pt);
  }
  return 0;
}

// ----------------------------------------------------------------------------
// VulkanPathTracerRenderer
// ----------------------------------------------------------------------------

VulkanPathTracerRenderer::VulkanPathTracerRenderer(
  RTRT::Scene &          iScene,
  RTRT::RenderSettings & iSettings,
  VulkanSceneBridge &    ioBridge )
  : Renderer(iScene, iSettings)
  , _Bridge(ioBridge)
{
}

VulkanPathTracerRenderer::~VulkanPathTracerRenderer()
{
  _Dlss.Shutdown();
  _Pipeline.Shutdown();
}

int VulkanPathTracerRenderer::Initialize()
{
  if ( !_Bridge.IsInitialized() || !_Bridge.GetDevice() )
    return 1;

  std::string err;
  auto pipeProgress = [this]( float iPct, const char * iMsg ) {
    if ( _InitProgress )
      _InitProgress(iPct * 0.85f, iMsg);
  };
  if ( !_Pipeline.Initialize(*_Bridge.GetDevice(), _Bridge.GetCompiler(), &err, _Bridge.GetSwapchainFormat(), pipeProgress) )
  {
    std::cerr << "VulkanPathTracerRenderer::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( _InitProgress )
    _InitProgress(0.88f, "Initializing upscaler...");
  _Dlss.Initialize(*_Bridge.GetDevice(), 1u);
  _LastDlssMode            = DlssMode::Off;
  _LastDlssRr              = true;
  _DlssFrameCounter        = 0u;
  _PrevPtViewProjValid     = false;

  _Pipeline.ResetAccumulation();
  _LastBounces             = _Settings._Bounces;
  _LastSpp                 = _Settings._NbSamplesPerPixel;
  _LastSkyRot              = _Settings._SkyBoxRotation;
  _LastTemporalReproj      = _Settings._TemporalReprojection;
  _InstancesMovedThisFrame = false;
  _WantOidnAfterFrame      = false;
  _PauseAccumulation  = false;
  // Sync only any pending deltas without forcing a reload when switching from Deferred to Photo Mode
  _Bridge.SyncScene(_Scene, _DirtyStates, true);
  CleanStates();
  return 0;
}

void VulkanPathTracerRenderer::SetRtBackend( RayTraceBackend iBackend )
{
  if ( _RtBackend != iBackend )
  {
    _RtBackend = iBackend;
    _Pipeline.ResetAccumulation();
  }
}

int VulkanPathTracerRenderer::Update()
{
  if ( !_Bridge.IsInitialized() || !_Pipeline.IsInitialized() )
    return 1;

  bool resetAccum = !_Settings._Accumulate;
  if ( ( _Settings._Bounces != _LastBounces )
    || ( _Settings._NbSamplesPerPixel != _LastSpp )
    || ( std::abs(_Settings._SkyBoxRotation - _LastSkyRot) > 1e-4f )
    || ( _Settings._TemporalReprojection != _LastTemporalReproj ) )
  {
    _LastBounces        = _Settings._Bounces;
    _LastSpp            = _Settings._NbSamplesPerPixel;
    _LastSkyRot         = _Settings._SkyBoxRotation;
    _LastTemporalReproj = _Settings._TemporalReprojection;
    resetAccum          = true;
  }

  _InstancesMovedThisFrame = false;
  if ( Dirty() )
  {
    const bool useReproj = _Settings._TemporalReprojection && _Settings._Accumulate;
    _InstancesMovedThisFrame = ( ( _DirtyStates & static_cast<unsigned long>(DirtyState::SceneInstances) ) != 0ul );

    unsigned long accumResetMask =
      static_cast<unsigned long>(DirtyState::SceneLights) |
      static_cast<unsigned long>(DirtyState::SceneMaterials) |
      static_cast<unsigned long>(DirtyState::SceneEnvMap) |
      static_cast<unsigned long>(DirtyState::Textures) |
      static_cast<unsigned long>(DirtyState::SceneMeshData);
    if ( !useReproj )
    {
      accumResetMask |= static_cast<unsigned long>(DirtyState::SceneCamera) |
                        static_cast<unsigned long>(DirtyState::SceneInstances);
    }

    if ( ( _DirtyStates & accumResetMask ) != 0ul )
      resetAccum = true;

    _Bridge.SyncScene(_Scene, _DirtyStates, true);
    CleanStates();
  }

  if ( resetAccum && !_PauseAccumulation )
    _Pipeline.ResetAccumulation();

  if ( _Settings._Denoise && OidnDenoiser::IsAvailable() && !_Pipeline.HasDenoisedFilm() )
    _WantOidnAfterFrame = true;

  return 0;
}

int VulkanPathTracerRenderer::Done()
{
  return 0;
}

int VulkanPathTracerRenderer::RenderToTexture()
{
  return 0;
}

int VulkanPathTracerRenderer::RenderToScreen()
{
  return 0;
}

PathTracerCameraData VulkanPathTracerRenderer::BuildCameraData( uint32_t iWidth, uint32_t iHeight ) const
{
  RTRT::Camera & cam = _Scene.GetCamera();
  const float aspect = static_cast<float>(std::max(1u, iWidth)) / static_cast<float>(std::max(1u, iHeight));
  const float vFov   = ComputeVerticalFovRadians(cam, aspect);

  PathTracerCameraData ptCam;
  ptCam._CameraPos          = cam.GetPos();
  ptCam._CameraForward      = glm::normalize(cam.GetForward());
  ptCam._CameraRight        = glm::normalize(cam.GetRight());
  ptCam._CameraUp           = glm::normalize(cam.GetUp());
  ptCam._FovYDegrees        = MathUtil::ToDegrees(vFov);
  ptCam._BackgroundColor    = _Settings._EnableBackGround ? _Settings._BackgroundColor : Vec3(0.0f);
  ptCam._Exposure           = ( _Settings._Exposure > 0.0f ) ? _Settings._Exposure : 1.0f;
  ptCam._ToneMapping        = _Settings._ToneMapping;
  ptCam._EnableSkybox       = _Settings._EnableSkybox && _Settings._EnableBackGround;
  ptCam._SkyRotationRadians = MathUtil::ToRadians(_Settings._SkyBoxRotation);
  ptCam._Orthographic       = cam.IsOrthographic();
  ptCam._OrthoHeight        = cam.GetOrthographicHeight();
  return ptCam;
}

void VulkanPathTracerRenderer::RecordVulkanFrame(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iOutputTarget,
  uint32_t           iWidth,
  uint32_t           iHeight )
{
  if ( !_Pipeline.IsInitialized() || !iOutputTarget.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return;

  const bool dlssRequested = ( _Settings._DlssMode != DlssMode::Off ) && !_PauseAccumulation &&
                             ( _Dlss.IsDlssSrSupported() || _Dlss.IsDlssRrSupported() );
  const bool useRr         = dlssRequested && _Settings._DlssRayReconstruction && _Dlss.IsDlssRrSupported();
  const bool useDlss       = dlssRequested && ( useRr || _Dlss.IsDlssSrSupported() );

  uint32_t renderW = iWidth;
  uint32_t renderH = iHeight;
  Vec2 jitterPx(0.0f);
  if ( useDlss )
  {
    const DlssOptimalSettings opt = _Dlss.QueryOptimalSettings(iWidth, iHeight, _Settings._DlssMode, useRr);
    renderW  = opt._RenderWidth;
    renderH  = opt._RenderHeight;
    jitterPx = DlssUpscaler::ComputeHaltonJitter(_DlssFrameCounter, renderW, iWidth);
  }

  RTRT::Camera & cam = _Scene.GetCamera();
  float zNear = 0.05f;
  float zFar  = 500.0f;
  cam.GetZNearFar(zNear, zFar);
  zNear = std::max(0.01f, zNear);
  zFar  = std::max(zNear + 1.0f, zFar);

  const PathTracerCameraData camData = BuildCameraData(renderW, renderH);

  _Bridge.GetGpuScene().SyncWaterSurfaces(_Scene);

  SkyAtmosphere * activeSky = nullptr;
  const bool wantSkyAtmo = _Settings._SkyAtmosphere.IsAtmosphereActive() && _Bridge.GetSkyAtmosphere().IsInitialized();
  if ( wantSkyAtmo )
  {
    const float aspect = static_cast<float>(renderW) / static_cast<float>(std::max(1u, renderH));
    const Mat4x4 viewM = glm::lookAt(camData._CameraPos, camData._CameraPos + camData._CameraForward, camData._CameraUp);
    Mat4x4 projM = camData._Orthographic
      ? glm::orthoRH_ZO(-0.5f * camData._OrthoHeight * aspect, 0.5f * camData._OrthoHeight * aspect, -0.5f * camData._OrthoHeight, 0.5f * camData._OrthoHeight, zNear, zFar)
      : glm::perspectiveRH_ZO(glm::radians(camData._FovYDegrees), aspect, zNear, zFar);
    projM[1][1] *= -1.0f; // Vulkan NDC Y-down
    const Mat4x4 invViewProj = glm::inverse(projM * viewM);

    _Bridge.GetSkyAtmosphere().RecordUpdate(ioGraph, _Settings._SkyAtmosphere, invViewProj, camData._CameraPos);
    activeSky = &_Bridge.GetSkyAtmosphere();
    if ( _Settings._SkyAtmosphere._DriveSunLight )
    {
      const RTRT::Light sunLight = RTRT::BuildAtmosphereSunLight(_Settings._SkyAtmosphere, camData._CameraPos.y);
      _Bridge.GetGpuScene().SetInjectedSunLight(&sunLight);
    }
    else
    {
      _Bridge.GetGpuScene().SetInjectedSunLight(nullptr);
    }

    const uint64_t skyVer = _Bridge.GetSkyAtmosphere().GetVersion();
    if ( !_LastSkyAtmoActive || ( skyVer != _LastSkyVersion ) )
    {
      _Pipeline.ResetAccumulation();
      _LastSkyVersion    = skyVer;
      _LastSkyAtmoActive = true;
    }
  }
  else
  {
    _Bridge.GetSkyAtmosphere().SetInactive();
    _Bridge.GetGpuScene().SetInjectedSunLight(nullptr);
    if ( _LastSkyAtmoActive )
    {
      _Pipeline.ResetAccumulation();
      _LastSkyAtmoActive = false;
    }
  }

  if ( !_PauseAccumulation )
  {
    PathTracerSettings settings;
    settings._Backend              = _RtBackend;
    settings._MaxBounces           = static_cast<uint32_t>(std::clamp(_Settings._Bounces, 1, 16));
    settings._SamplesPerFrame      = static_cast<uint32_t>(std::clamp(_Settings._NbSamplesPerPixel, 1, 16));
    settings._TemporalReprojection = useDlss ? false : ( _Settings._TemporalReprojection && _Settings._Accumulate );
    settings._TemporalMaxHistory   = static_cast<uint32_t>(std::clamp(_Settings._TemporalMaxHistory, 2, 32));
    settings._InstancesMoved       = _InstancesMovedThisFrame;
    settings._DlssActive           = useDlss;
    settings._DlssJitterPixels     = jitterPx;
    settings._CameraNear           = zNear;
    settings._CameraFar            = zFar;
    _InstancesMovedThisFrame       = false;

    if ( useDlss )
      _Pipeline.ResetAccumulation();

    _Pipeline.RecordFrame(
      ioGraph,
      _Bridge.GetGpuScene(),
      _Bridge.GetAccelStruct(),
      camData,
      settings,
      renderW,
      renderH,
      &_Bridge.GetOceanSimulation(),
      activeSky);
  }

  if ( _Settings._Denoise && !useRr )
  {
    // When paused with an OIDN-denoised film already uploaded, keep displaying it; otherwise run live GPU denoiser
    if ( !( _PauseAccumulation && _Pipeline.HasDenoisedFilm() && ( _Settings._DenoisingMethod == 3u ) ) )
    {
      PathTracerDenoiseParams denoise;
      denoise._Enable       = true;
      denoise._Method       = _Settings._DenoisingMethod;
      denoise._SigmaSpatial = _Settings._DenoiserSigmaSpatial;
      denoise._SigmaRange   = _Settings._DenoiserSigmaRange;
      denoise._WaveletScale = _Settings._DenoisingWaveletScale;
      denoise._Threshold    = _Settings._DenoiserThreshold;
      denoise._ColorPhi     = _Settings._DenoiserColorPhi;
      denoise._NormalPhi    = _Settings._DenoiserNormalPhi;
      denoise._PositionPhi  = _Settings._DenoiserPositionPhi;
      _Pipeline.RecordDenoise(ioGraph, denoise);
    }
  }
  else
  {
    _Pipeline.ClearDenoisedFilm();
  }

  const float exposure = ( _Settings._Exposure > 0.0f ) ? _Settings._Exposure : 1.0f;

  if ( useDlss )
  {
    const float aspect = static_cast<float>(std::max(1u, renderW)) / static_cast<float>(std::max(1u, renderH));
    const float vFov   = ComputeVerticalFovRadians(cam, aspect);

    Mat4x4 view(1.0f);
    cam.ComputeLookAtMatrix(view);
    Mat4x4 proj(1.0f);
    if ( cam.IsOrthographic() )
    {
      const float halfH = cam.GetOrthographicHeight() * 0.5f;
      const float halfW = halfH * aspect;
      proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
    }
    else
    {
      proj = glm::perspectiveRH_ZO(vFov, aspect, zNear, zFar);
    }
    proj[1][1] *= -1.0f; // Vulkan NDC Y-down

    const Mat4x4 curViewProj  = proj * view;
    const Mat4x4 prevViewProj = _PrevPtViewProjValid ? _PrevUnjitViewProj : curViewProj;
    const bool dlssReset      = ( _LastDlssMode != _Settings._DlssMode ) || ( _LastDlssRr != useRr ) || !_PrevPtViewProjValid;

    _LastDlssMode        = _Settings._DlssMode;
    _LastDlssRr          = useRr;
    _PrevUnjitViewProj   = curViewProj;
    _PrevPtViewProjValid = true;

    const Gpu::TextureHandle dlssOut = _Pipeline.RecordDlssPass(
      ioGraph,
      _Dlss,
      camData,
      _Settings._DlssMode,
      useRr,
      dlssReset,
      _DlssFrameCounter++,
      jitterPx,
      iWidth,
      iHeight,
      view,
      proj,
      prevViewProj,
      zNear,
      zFar);

    if ( dlssOut.IsValid() )
    {
      _Pipeline.RecordPresentTexture(ioGraph, dlssOut, iOutputTarget, iWidth, iHeight, exposure, _Settings._ToneMapping);
      return;
    }
  }
  else
  {
    _LastDlssMode        = DlssMode::Off;
    _PrevPtViewProjValid = false;
  }

  _Pipeline.RecordPresent(ioGraph, iOutputTarget, iWidth, iHeight, exposure, _Settings._ToneMapping);
}

int VulkanPathTracerRenderer::ReadbackFinalColor( RenderImage & oImage )
{
  uint32_t w = 0u;
  uint32_t h = 0u;
  std::vector<uint8_t> rgba8;
  const float exposure = ( _Settings._Exposure > 0.0f ) ? _Settings._Exposure : 1.0f;
  if ( !_Pipeline.ReadbackPresentedRgba8(exposure, _Settings._ToneMapping, w, h, rgba8) )
    return 1;

  oImage._Width  = static_cast<int>(w);
  oImage._Height = static_cast<int>(h);
  oImage._Pixels.resize(rgba8.size());
  for ( size_t i = 0u; i < rgba8.size(); ++i )
    oImage._Pixels[i] = static_cast<float>(rgba8[i]) / 255.0f;

  return 0;
}

int VulkanPathTracerRenderer::RenderToFile( const std::filesystem::path & iFilePath )
{
  if ( iFilePath.empty() )
    return 1;

  if ( _Settings._Denoise && ( _Settings._DenoisingMethod == 3u ) && OidnDenoiser::IsAvailable() )
  {
    _Pipeline.RunOidnDenoiseOnGpuFilm();
    _WantOidnAfterFrame = false;
  }

  uint32_t w = 0u;
  uint32_t h = 0u;
  std::vector<uint8_t> rgba8;
  const float exposure = ( _Settings._Exposure > 0.0f ) ? _Settings._Exposure : 1.0f;
  if ( !_Pipeline.ReadbackPresentedRgba8(exposure, _Settings._ToneMapping, w, h, rgba8) )
    return 1;

  stbi_flip_vertically_on_write(false);
  const int ok = stbi_write_png(iFilePath.string().c_str(), static_cast<int>(w), static_cast<int>(h), 4, rgba8.data(), static_cast<int>(w * 4u));
  return ( ok != 0 ) ? 0 : 1;
}

} // namespace RTRT::Render
