#ifndef _RTRT_Render_VulkanLegacyRenderer_
#define _RTRT_Render_VulkanLegacyRenderer_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/DlssUpscaler.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/OceanSimulation.h"
#include "RTRT/Render/PathTracerPipeline.h"
#include "RTRT/Render/SkyAtmosphere.h"

#include "Renderer.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// VulkanSceneBridge
// Owns the single shared GpuScene + GpuAccelStruct for an application so
// gameplay (Hybrid RT Deferred) and Photo Mode / PathTracer share GPU geometry,
// bindless textures, and BLAS/TLAS with zero reload.
// ----------------------------------------------------------------------------

class VulkanSceneBridge
{
public:

  VulkanSceneBridge() = default;
  ~VulkanSceneBridge();

  VulkanSceneBridge( const VulkanSceneBridge & ) = delete;
  VulkanSceneBridge & operator=( const VulkanSceneBridge & ) = delete;

  using InitProgressCallback = std::function<void( float, const char * )>;

  bool Initialize(
    Gpu::Device &                iDevice,
    Gpu::SlangCompiler *         iCompiler,
    Gpu::Format                  iSwapchainFormat,
    std::string *                oError    = nullptr,
    const InitProgressCallback & iProgress = {} );

  void ResetScene();
  void Shutdown();

  bool IsInitialized() const { return _Initialized; }

  bool SyncScene(
    RTRT::Scene & iScene,
    unsigned long iDirtyStates,
    bool          iForceFullAccelForRayTracer = false );

  Gpu::Device *        GetDevice()          const { return _Device; }
  Gpu::SlangCompiler * GetCompiler()        const { return _Compiler; }
  Gpu::Format          GetSwapchainFormat() const { return _SwapchainFormat; }

  GpuScene &           GetGpuScene()              { return _GpuScene; }
  const GpuScene &     GetGpuScene()        const { return _GpuScene; }
  GpuAccelStruct &     GetAccelStruct()           { return _Accel; }
  const GpuAccelStruct & GetAccelStruct()   const { return _Accel; }
  OceanSimulation &    GetOceanSimulation()       { return _Ocean; }
  const OceanSimulation & GetOceanSimulation() const { return _Ocean; }
  SkyAtmosphere &      GetSkyAtmosphere()         { return _SkyAtmosphere; }
  const SkyAtmosphere & GetSkyAtmosphere()   const { return _SkyAtmosphere; }

private:

  Gpu::Device *        _Device          = nullptr;
  Gpu::SlangCompiler * _Compiler        = nullptr;
  Gpu::Format          _SwapchainFormat = Gpu::Format::BGRA8Unorm;
  bool                 _Initialized     = false;
  bool                 _SceneBoundOnce  = false;
  bool                 _SkinnedDirtyForRt = false;
  const RTRT::Scene *  _LastScenePtr    = nullptr;

  GpuScene             _GpuScene;
  GpuAccelStruct       _Accel;
  OceanSimulation      _Ocean;
  SkyAtmosphere        _SkyAtmosphere;
};

// ----------------------------------------------------------------------------
// VulkanDeferredRenderer
// RTRT::Renderer adapter driving Vulkan 1.3 DeferredPipeline (MRT + Hybrid RT
// Shadows / GI / Reflections + NrdDenoiser).
// ----------------------------------------------------------------------------

class VulkanDeferredRenderer final : public RTRT::Renderer
{
public:

  VulkanDeferredRenderer(
    RTRT::Scene &          iScene,
    RTRT::RenderSettings & iSettings,
    VulkanSceneBridge &    ioBridge );
  ~VulkanDeferredRenderer() override;

  int Initialize() override;
  int Update() override;
  int Done() override;

  int RenderToTexture() override;
  int RenderToScreen() override;
  int RenderToFile( const std::filesystem::path & iFilePath ) override;
  int ReadbackFinalColor( RenderImage & oImage ) override;
  int GetRenderPassTimings( std::vector<RenderPassTiming> & oTimings ) const override;

  void RecordVulkanFrame(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iOutputTarget,
    uint32_t           iWidth,
    uint32_t           iHeight );

  bool IsDeferredRenderer() const override { return true; }
  bool SupportsDlssSr() const override     { return _Dlss.IsDlssSrSupported(); }

  void SetRtBackend( RayTraceBackend iBackend ) { _RtBackend = iBackend; }
  RayTraceBackend GetRtBackend() const { return _RtBackend; }

  using InitProgressCallback = std::function<void( float, const char * )>;
  void SetInitProgressCallback( InitProgressCallback iCallback ) { _InitProgress = std::move(iCallback); }

  DeferredPipeline & GetPipeline() { return _Pipeline; }

private:

  DeferredCameraData BuildCameraData( uint32_t iRenderWidth, uint32_t iRenderHeight, uint32_t iDisplayWidth, uint32_t iDisplayHeight, bool iApplyDlssJitter );

  VulkanSceneBridge &              _Bridge;
  DeferredPipeline                 _Pipeline;
  DlssUpscaler                     _Dlss;
  DlssMode                         _LastDlssMode   = DlssMode::Off;
  RayTraceBackend                  _RtBackend      = RayTraceBackend::Auto;
  Mat4x4                           _PrevViewProj   = Mat4x4(1.0f);
  bool                             _PrevValid      = false;
  uint32_t                         _FrameCounter   = 0u;
  mutable std::vector<std::string> _TimingNames;
  InitProgressCallback             _InitProgress;
};

// ----------------------------------------------------------------------------
// VulkanPathTracerRenderer
// RTRT::Renderer adapter driving Vulkan 1.3 Dual-RT Compute PathTracerPipeline
// + Intel OIDN 2.5 on the shared VulkanSceneBridge (zero-reload Photo Mode!).
// ----------------------------------------------------------------------------

class VulkanPathTracerRenderer final : public RTRT::Renderer
{
public:

  VulkanPathTracerRenderer(
    RTRT::Scene &          iScene,
    RTRT::RenderSettings & iSettings,
    VulkanSceneBridge &    ioBridge );
  ~VulkanPathTracerRenderer() override;

  int Initialize() override;
  int Update() override;
  int Done() override;

  int RenderToTexture() override;
  int RenderToScreen() override;
  int RenderToFile( const std::filesystem::path & iFilePath ) override;
  int ReadbackFinalColor( RenderImage & oImage ) override;

  void RecordVulkanFrame(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iOutputTarget,
    uint32_t           iWidth,
    uint32_t           iHeight );

  bool IsPathTracer() const override { return true; }
  bool SupportsDlssSr() const override { return _Dlss.IsDlssSrSupported(); }
  bool SupportsDlssRr() const override { return _Dlss.IsDlssRrSupported(); }
  int  GetPathTracerFrameNum() const override { return static_cast<int>(_Pipeline.GetAccumulatedFrames()); }
  int  GetPathTracerCompleteFrames() const override { return static_cast<int>(_Pipeline.GetAccumulatedFrames()); }

  unsigned int GetNbCompleteFrames() const { return _Pipeline.GetAccumulatedFrames(); }
  bool HasDenoisedFilm() const { return _Pipeline.HasDenoisedFilm(); }

  void SetPauseAccumulation( bool iPause ) { _PauseAccumulation = iPause; }
  bool IsAccumulationPaused() const { return _PauseAccumulation; }

  void SetRtBackend( RayTraceBackend iBackend );
  RayTraceBackend GetRtBackend() const { return _RtBackend; }

  using InitProgressCallback = std::function<void( float, const char * )>;
  void SetInitProgressCallback( InitProgressCallback iCallback ) { _InitProgress = std::move(iCallback); }

  PathTracerPipeline & GetPipeline() { return _Pipeline; }

private:

  PathTracerCameraData BuildCameraData( uint32_t iWidth, uint32_t iHeight ) const;

  VulkanSceneBridge & _Bridge;
  PathTracerPipeline  _Pipeline;
  DlssUpscaler        _Dlss;
  DlssMode            _LastDlssMode             = DlssMode::Off;
  bool                _LastDlssRr               = true;
  uint32_t            _DlssFrameCounter         = 0u;
  Mat4x4              _PrevUnjitViewProj        = Mat4x4(1.0f);
  bool                _PrevPtViewProjValid      = false;
  RayTraceBackend     _RtBackend          = RayTraceBackend::Auto;
  bool                _PauseAccumulation        = false;
  bool                _WantOidnAfterFrame       = false;
  int                 _LastBounces              = -1;
  int                 _LastSpp                  = -1;
  float               _LastSkyRot               = 0.0f;
  uint64_t            _LastSkyVersion           = 0u;
  bool                _LastSkyAtmoActive        = false;
  bool                _LastTemporalReproj       = false;
  bool                _InstancesMovedThisFrame  = false;
  InitProgressCallback _InitProgress;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_VulkanLegacyRenderer_
