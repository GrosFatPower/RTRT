#ifndef _RTRT_RenderLab_VulkanRenderLabApp_
#define _RTRT_RenderLab_VulkanRenderLabApp_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/App/AppHost.h>
#include <RTRT/Framework/Editor/EditorPanels.h>
#include <RTRT/Framework/Editor/EditorWorkspace.h>
#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/DlssUpscaler.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuAccelStruct.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/Render/PathTracerPipeline.h>
#include <RTRT/Render/SelectionOutlinePass.h>
#include <RTRT/Render/SkyAtmosphere.h>
#include <RTRT/Render/SoftwareBlitPass.h>
#include <RTRT/World/EntityWorld.h>

#include "Camera.h"
#include "RenderSettings.h"
#include "RenderStatsUI.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace RTRT
{

class Scene;
class SoftwareRasterizer;

// ----------------------------------------------------------------------------
// VulkanRenderLabApp
// Pure Vulkan 1.3 interactive rendering workbench sharing GpuScene + GpuAccelStruct
// across Hybrid RT Deferred, Dual-RT Compute PathTracer + OIDN 2.5, and
// decoupled CPU SoftwareRasterizer presented via SoftwareBlitPass.
// ----------------------------------------------------------------------------

class VulkanRenderLabApp final : public Framework::IApplication
{
public:

  enum class ActivePipeline : uint8_t
  {
    HybridDeferred = 0,
    PathTracer,
    SoftwareRasterizer
  };

  enum class MaterialPreviewLayout : uint8_t
  {
    HeroSphere = 0,
    GalleryGrid
  };

  struct PbrMaterialFolderEntry
  {
    std::string          _Name;
    std::string          _FolderPath;
    std::string          _AlbedoPath;
    std::string          _NormalPath;
    std::string          _OrmPath;
    Core::MaterialHandle _MatHandle;
  };

  VulkanRenderLabApp();
  ~VulkanRenderLabApp() override;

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
  bool LoadEnvMapByPath( const std::string & iPath );
  void DiscoverPbrMaterialFolders( const std::string & iRootDir );
  bool BuildPbrMaterialPreviewScene( MaterialPreviewLayout iLayout, int iHeroIndex );
  bool TryHandleDroppedPbrFolder( const std::string & iDroppedPath );
  void RefreshMaterialPreviewSphereMesh();
  void ApplyMaterialPreviewOrmSettings();
  void DrawMaterialPreviewPanel();
  void SyncLoadedCameraAndLights();
  void OpenSceneDialog();
  void ProcessCameraInput( Framework::AppContext & ioContext, float iDeltaTime );
  bool BuildPickingRay( const Vec2 & iScreenPos, const Vec2 & iViewportPos, const Vec2 & iViewportSize, Vec3 & oRayOrigin, Vec3 & oRayDir ) const;
  Core::EntityHandle PickEntityAtScreenPos( const Vec2 & iScreenPos, const Vec2 & iViewportPos, const Vec2 & iViewportSize ) const;
  void ProcessViewportPicking( Framework::AppContext & ioContext, const Vec2 & iViewportPos, const Vec2 & iViewportSize );
  void CollectSelectedGpuInstances( std::vector<uint32_t> & oInstances ) const;
  void EnsureSoftwareRasterizerSynced( uint32_t iRenderW, uint32_t iRenderH );
  void DrawRenderStatsPanel( const Framework::AppContext & iContext );
  void FinalizePendingScreenshot( Framework::AppContext & ioContext );
  bool SaveRgba8Screenshot( const uint8_t * iPixels, uint32_t iWidth, uint32_t iHeight, bool iSwapRB, bool iFlipY );

  static void DropCallback( GLFWwindow * iWindow, int iCount, const char ** iPaths );

  std::string                   _InitialScenePath;
  uint32_t                      _SmokeFrameLimit = 0u;
  uint32_t                      _PresentedFrames = 0u;
  float                         _LastDeltaTime   = 0.016f;

  // Smoothed / throttled stats display (~4 Hz) so numbers stay readable
  float                         _StatsAccumTime   = 0.0f;
  uint32_t                      _StatsAccumFrames = 0u;
  float                         _DisplayFps       = 0.0f;
  float                         _DisplayFrameMs   = 0.0f;
  std::vector<Gpu::PassTiming>  _StatsPassAccum;
  std::vector<Gpu::PassTiming>  _DisplayPassTimings;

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
  Render::SelectionOutlinePass  _SelectionOutline;
  Render::DebugDrawPass         _DebugDraw;
  Render::ParticleSystem        _Particles;
  Render::DlssUpscaler          _Dlss;
  Render::SkyAtmosphere         _SkyAtmosphere;
  uint64_t                      _LastSkyVersion    = 0u;
  bool                          _LastSkyAtmoActive = false;

  // Decoupled CPU SoftwareRasterizer + Vulkan SoftwareBlitPass
  std::unique_ptr<Scene>              _SoftScene;
  std::unique_ptr<SoftwareRasterizer> _SoftRasterizer;
  Render::Extractor                   _SoftExtractor;
  Render::SoftwareBlitPass            _SoftBlit;
  RenderSettings                      _SoftSettings;
  uint32_t                            _SoftNbThreads  = 1u;
  bool                                _SoftSceneDirty = true;

  // Active camera & pipeline settings
  Camera                        _Camera;
  Mat4x4                        _PrevViewProj      = Mat4x4(1.0f);
  bool                          _PrevViewProjValid = false;
  bool                          _MiddleLeftWasDown = false;
  bool                          _MiddleZoomLatch   = false;
  bool                          _LmbPickArmed        = false;
  Vec2                          _LmbPickPressPos     = Vec2(0.0f);
  bool                          _GizmoModifierActive = false;

  ActivePipeline                   _ActivePipeline     = ActivePipeline::HybridDeferred;
  Render::DeferredHybridSettings   _HybridSettings;
  Render::PathTracerSettings       _PtSettings;
  Render::SelectionOutlineSettings _OutlineSettings;
  uint32_t                       _PtMaxSamples       = 512u;
  bool                           _PtAutoOidn         = false;
  bool                           _OidnTriggeredAtCap = false;

  float                         _Exposure               = 1.0f;
  bool                          _ToneMapping            = true;
  bool                          _ShowLights             = false;
  float                         _RenderScale            = 1.0f;
  DlssMode                      _DlssMode               = DlssMode::Off;
  bool                          _DlssRayReconstruction  = true;
  DlssMode                      _LastDlssMode           = DlssMode::Off;
  bool                          _LastDlssRr             = true;
  uint32_t                      _DlssFrameCounter       = 0u;
  Mat4x4                        _PrevPtViewProj         = Mat4x4(1.0f);
  bool                          _PrevPtViewProjValid    = false;
  uint32_t                      _LastRenderWidth        = 0u;
  uint32_t                      _LastRenderHeight       = 0u;

  // Screenshot GPU readback state
  bool                          _ScreenshotRequested   = false;
  Gpu::TextureHandle            _PendingShotTex;
  Gpu::BufferHandle             _PendingShotBuf;
  uint32_t                      _PendingShotWidth      = 0u;
  uint32_t                      _PendingShotHeight     = 0u;
  Gpu::Format                   _PendingShotFormat     = Gpu::Format::RGBA8Unorm;

  // Reusable Framework Editor panels & UI state
  Framework::EditorWorkspace       _EditorWorkspace;
  Framework::EditorPanels          _EditorPanels;
  Framework::BackgroundPanelState  _BgState;
  Framework::CameraPanelState      _CamState;
  Framework::AnimationPanelState   _AnimState;
  RenderStatsUIState               _StatsUiState;

  // Panel visibility (Workbench + Rendering Stats open by default; others under Panels menu)
  bool                          _ShowWorkbenchPanel  = true;
  bool                          _ShowStatsPanel      = true;
  bool                          _ShowMaterialsPanel  = false;
  bool                          _ShowBackgroundPanel = false;
  bool                          _ShowLightsPanel     = false;
  bool                          _ShowCameraPanel          = false;
  bool                          _ShowAnimationPanel       = false;
  bool                          _ShowEditorPanels         = false;
  bool                          _ShowMaterialPreviewPanel = false;

  // PBR Material Preview (Sphere) state
  bool                                _MatPreviewActive     = false;
  std::string                         _MatPreviewRootDir;
  std::vector<PbrMaterialFolderEntry> _MatPreviewFolders;
  std::vector<Core::EntityHandle>     _MatPreviewEntities;
  MaterialPreviewLayout               _MatPreviewLayout     = MaterialPreviewLayout::HeroSphere;
  int                                 _MatPreviewHeroIdx    = 0;
  Vec2                                _MatPreviewUvScale    = Vec2(2.0f, 1.0f);
  float                               _MatPreviewRadius     = 0.85f;
  uint32_t                            _MatPreviewSlices     = 64u;
  uint32_t                            _MatPreviewStacks     = 32u;
  bool                                _MatPreviewUseOrmAo   = true;
  float                               _MatPreviewAoStrength = 1.0f;

  bool                          _NeedFullAccelBuild  = false;
  bool                          _NeedTlasUpdate      = false;
};

} // namespace RTRT

#endif // _RTRT_RenderLab_VulkanRenderLabApp_
