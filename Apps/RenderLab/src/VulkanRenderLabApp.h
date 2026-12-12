#ifndef _RTRT_RenderLab_VulkanRenderLabApp_
#define _RTRT_RenderLab_VulkanRenderLabApp_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/App/AppHost.h>
#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuAccelStruct.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/PathTracerPipeline.h>
#include <RTRT/World/EntityWorld.h>

#include "Camera.h"
#include "RenderSettings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT
{

// ----------------------------------------------------------------------------
// VulkanRenderLabApp
// Pure Vulkan 1.3 interactive rendering workbench sharing GpuScene + GpuAccelStruct
// across Hybrid RT Deferred and Dual-RT Compute PathTracer + OIDN 2.5.
// ----------------------------------------------------------------------------

class VulkanRenderLabApp final : public Framework::IApplication
{
public:

  enum class ActivePipeline : uint8_t
  {
    HybridDeferred = 0,
    PathTracer
  };

  VulkanRenderLabApp() = default;
  ~VulkanRenderLabApp() override = default;

  void SetInitialScenePath( const std::string & iScenePath ) { _InitialScenePath = iScenePath; }
  void SetSmokeFrameLimit( uint32_t iMaxFrames ) { _SmokeFrameLimit = iMaxFrames; }

  int  OnInit( Framework::AppContext & ioContext ) override;
  void OnUpdate( Framework::AppContext & ioContext, float iDeltaTime ) override;
  void OnRenderUI( Framework::AppContext & ioContext ) override;
  void OnRenderVulkan( Framework::AppContext & ioContext, Gpu::RenderGraph & ioGraph ) override;
  void OnShutdown( Framework::AppContext & ioContext ) override;

  uint32_t GetPresentedFrames() const { return _PresentedFrames; }

private:

  void DiscoverScenes();
  bool LoadSceneByPath( const std::string & iPath );
  void SyncLoadedCameraAndLights();
  void OpenSceneDialog();
  void ProcessCameraInput( Framework::AppContext & ioContext, float iDeltaTime );

  static void DropCallback( GLFWwindow * iWindow, int iCount, const char ** iPaths );

  std::string                   _InitialScenePath;
  uint32_t                      _SmokeFrameLimit = 0u;
  uint32_t                      _PresentedFrames = 0u;

  std::vector<std::string>      _SceneFiles;
  std::vector<std::string>      _SceneNames;
  int                           _CurrentSceneIdx = -1;
  std::string                   _CurrentScenePath;
  std::string                   _StatusMessage;
  std::vector<std::string>      _PendingDroppedFiles;

  // Engine world & assets
  Assets::Registry              _Assets;
  World::EntityWorld            _World;
  Render::Extractor             _Extractor;
  RenderSettings                _LegacyLoadSettings;

  // Shared Vulkan 1.3 GPU scene & dual acceleration structures
  Render::GpuScene              _GpuScene;
  Render::GpuAccelStruct        _Accel;
  Render::DeferredPipeline      _Deferred;
  Render::PathTracerPipeline    _PathTracer;

  // Active camera & pipeline settings
  Camera                        _Camera;
  Mat4x4                        _PrevViewProj      = Mat4x4(1.0f);
  bool                          _PrevViewProjValid = false;
  float                         _MoveSpeed         = 5.0f;
  bool                          _MiddleLeftWasDown = false;
  bool                          _MiddleZoomLatch   = false;
  bool                          _InvertScrollZoom  = false;

  ActivePipeline                _ActivePipeline    = ActivePipeline::HybridDeferred;
  Render::DeferredHybridSettings _HybridSettings;
  Render::PathTracerSettings    _PtSettings;
  uint32_t                      _PtMaxSamples      = 512u;
  bool                          _PtAutoOidn        = false;
  bool                          _OidnTriggeredAtCap = false;

  float                         _Exposure          = 1.0f;
  bool                          _ToneMapping       = true;
  Vec3                          _BackgroundColor   = Vec3(0.06f, 0.09f, 0.15f);

  // Reusable ImGui + ImGuizmo SceneEditor
  Framework::SceneEditor        _SceneEditor;
  bool                          _ShowWorkbenchPanel = true;
  bool                          _ShowEditorPanels   = true;
  bool                          _NeedFullAccelBuild = false;
  bool                          _NeedTlasUpdate     = false;
};

} // namespace RTRT

#endif // _RTRT_RenderLab_VulkanRenderLabApp_
