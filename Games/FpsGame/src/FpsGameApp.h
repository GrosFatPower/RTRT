#ifndef _FpsGameApp_
#define _FpsGameApp_

#include "AudioEngine.h"
#include "Boids.h"
#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/App/AppHost.h>
#include <RTRT/Framework/Simulation/BoidWorldBinding.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/SelectionOutlinePass.h>
#include <RTRT/Render/SoftwareBlitPass.h>
#include <RTRT/Render/VulkanLegacyRenderer.h>
#include <RTRT/World/EntityWorld.h>
#include "FpsGame.h"
#include "FpsGameBenchmark.h"
#include "FpsGameEditor.h"
#include "FpsGameHud.h"
#include "FpsGameMap.h"
#include "GameMenuUI.h"
#include "GamepadInput.h"
#include "KeyInput.h"
#include "MouseInput.h"
#include "Renderer.h"
#include "RenderSettings.h"
#include "Scene.h"
#include "UserPreferences.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace FPS
{
using namespace RTRT;

class FpsGameApp
{
public:
  FpsGameApp( std::shared_ptr<GLFWwindow> iMainWindow, int iScreenWidth, int iScreenHeight );
  virtual ~FpsGameApp();

  void SetStartInGame( bool iStartInGame ) { _StartInGameRequested = iStartInGame; }
  void SetSmokeFrameLimit( uint32_t iMaxFrames ) { _SmokeFrameLimit = iMaxFrames; }
  void SetSmokePhotoMode( bool iEnable ) { _SmokePhotoMode = iEnable; }

  int  OnInitVulkan( Framework::AppContext & ioContext );
  void OnUpdateVulkan( Framework::AppContext & ioContext, float iDeltaTime );
  void OnRenderUIVulkan( Framework::AppContext & ioContext );
  void OnRenderVulkan( Framework::AppContext & ioContext, Gpu::RenderGraph & ioGraph );
  void OnShutdownVulkan( Framework::AppContext & ioContext );

  void EnableAutomaticSoftwareBenchmark( const std::string & iLabel,
                                         bool iSIMD,
                                         unsigned int iTileSize,
                                         const std::string & iOptimization = "none",
                                         const std::string & iPose = "fixed" );

  static const char * GetTestHeader();
  static const char * GetAppHeader();

protected:
  static void KeyCallback( GLFWwindow * iWindow, const int iKey, const int iScancode, const int iAction, const int iMods );
  static void MouseButtonCallback( GLFWwindow * iWindow, const int iButton, const int iAction, const int iMods );
  static void MouseScrollCallback( GLFWwindow * iWindow, const double iOffsetX, const double iOffsetY );
  static void FramebufferSizeCallback( GLFWwindow * iWindow, const int iWidth, const int iHeight );
  static void DropCallback( GLFWwindow * iWindow, int iCount, const char ** iPaths );

protected:
  int InitializeScene();
  int InitializeRenderer( const Framework::AppContext::InitProgressCallback & iProgress = {} );
  void InitializeSoundBank();
  int InitializeMapBoids( bool iResetSimulation );
  int RefreshMapBoids();
  void SyncWorldToLegacyScene( bool iNotifyRenderer = true );
  int RefreshPropCollisionColliders();

  int ProcessInput();
  int UpdateGame();
  int UpdateBoids();
  int UpdateCPUTime();

  int DrawUIContent();
  int DrawMainMenuBar();
  int DrawHelpUI();
  void DrawDebugPanel();
  int DrawGameSettingsUI();
  int DrawRenderSettingsUI();
  int DrawRenderStatsUI();
  int DrawBenchmarkUI();

  void SyncFramebufferResolution( bool iNotifyRenderer = false );

  bool SetEditorMode( bool iEnabled );
  void SetMouseCaptured( bool iCaptured );
  void SetRendererMode( FpsRendererMode iMode );
  void HandleDroppedFiles( int iCount, const char ** iPaths );
  void ApplyBenchmarkPose();
  void StartBenchmark();
  void UpdateBenchmark();
  void FinishBenchmark();

  void ApplyRendererDefaults();
  void InitializeCpuTimings();
  void ResetCpuTimings();
  void BeginCpuTiming( int iTimingID );
  void EndCpuTiming( int iTimingID );
  void SetCpuTimingEnabled( int iTimingID, bool iEnabled );

  FpsGameEditorContext MakeEditorContext();
  FpsGameHudContext MakeHudContext();
  void ApplyHudRequests( FpsGameHudContext & ioContext );
  void StartGame();
  void ResumeGame();
  void PauseGame();
  void ReturnToTitle( FpsMenuPage iPage );
  void RequestMap( const std::string & iMapPath );
  void SetDevPanelsVisible( bool iVisible );
  void UpdateGamepadMenuInput();
  void SyncPlayerView();

  void EnterPhotoMode();
  void ExitPhotoMode();
  void ResetPhotoCameraToPlayer();
  void StartPhotoCapture();
  void CancelPhotoCapture();
  void ReturnToPhotoSetup();
  int  UpdatePhotoCapture();

protected:
  std::shared_ptr<GLFWwindow> _MainWindow;
  int                         _ScreenWidth = 0;
  int                         _ScreenHeight = 0;

  std::unique_ptr<Scene>    _Scene;
  World::EntityWorld        _World;
  Assets::Registry          _Assets;
  Render::Extractor         _Extractor;
  Render::FramePacket       _FramePacket;
  RenderSettings            _Settings;
  UserPreferences           _Preferences;
  std::unique_ptr<Renderer> _Renderer;
  bool                      _ReloadScene = false;
  bool                      _ReloadBoids = false;
  bool                      _ReloadRenderer = false;

  FpsGameSettings           _GameSettings;
  FpsGameWorld              _GameWorld;
  FpsGameSceneBinding       _SceneBinding;
  FpsGameMap                _Map;
  std::string               _MapPath;
  bool                      _MapLoaded = false;
  FpsGameEditor             _Editor;
  FpsGameHud                _Hud;
  std::vector<BoidSettings>                 _BoidSettings;
  std::vector<BoidSimulation>               _BoidSimulations;
  std::vector<Framework::BoidWorldBinding>  _BoidBindings;

  KeyInput                  _KeyInput;
  MouseInput                _MouseInput;

  bool                      _MouseCaptured = false;
  FpsAppState               _AppState = FpsAppState::TitleScreen;
  bool                      _Paused = false;
  bool                      _PauseRequested = false;
  GamepadInput              _GamepadInput;
  GameMenuInput             _MenuInput;
  AudioEngine               _Audio;
  bool                      _PrevGrounded = false;
  float                     _FootstepTimer = 0.0f;
  float                     _GamepadLookSensitivity = 140.f;
  bool                      _ExitToTestSelection = false;
  bool                      _ShowMenuBar = false;
  bool                      _AltMenuToggleArmed = false;
  bool                      _ShowDebugPanel = false;
  bool                      _ShowRenderSettingsPanel = false;
  bool                      _ShowRenderStatsPanel = false;
  bool                      _ShowHelpDialog = false;
  bool                      _HasLastMousePos = false;
  double                    _LastMouseX = 0.;
  double                    _LastMouseY = 0.;
  float                     _EditorFreeLookSpeed = 5.0f;

  double                    _CPUTime = 0.;
  double                    _DeltaTime = 0.;
  double                    _FrameRate = 0.;
  double                    _FrameTime = 0.;
  unsigned int              _NbRenderedFrames = 0;
  int                       _DebugMode = 0;
  int                       _DeferredDebugView = 0;
  bool                      _DeferredShowWires = false;
  int                       _SoftwareDebugView = 0;
  bool                      _SoftwareShowWires = false;

  bool                      _RenderToFile = false;
  std::filesystem::path     _CaptureOutputPath;

  FpsPhotoModeState           _PhotoModeState = FpsPhotoModeState::Inactive;
  FpsPhotoModeSettings        _PhotoSettings;
  RenderSettings              _PhotoRenderSettings;
  bool                        _PhotoCaptureWarmupDone = false;
  FpsPlayer                   _SavedPlayerBeforePhoto;
  bool                        _SavedFreeLookBeforePhoto = false;
  bool                        _SavedShowViewWeaponBeforePhoto = true;
  float                       _SavedCameraFOVBeforePhoto = 85.f;
  bool                        _SavedToneMappingBeforePhoto = true;
  float                       _SavedExposureBeforePhoto = 1.f;
  float                       _SavedGammaBeforePhoto = 2.2f;
  std::filesystem::path       _LastPhotoOutputPath;

  enum CpuTimingID
  {
    CpuProcessInput = 0,
    CpuUpdateGame,
    CpuUpdateBoids,
    CpuBoidsSimulation,
    CpuBoidsSceneSync,
    CpuBoidsRendererNotify,
    CpuRendererUpdate,
    CpuRenderToTexture,
    CpuRenderToScreen,
    CpuRenderToFile,
    CpuDrawUI,
    CpuSwapBuffers,
    CpuTimingCount
  };

  std::vector<FpsCpuTiming> _CpuTimings;
  std::vector<FpsCpuTiming> _DisplayedCpuTimings;
  double                    _CpuTimingStart[CpuTimingCount] = {};

  FpsGameBenchmark _Benchmark;
  bool             _AutomaticBenchmark = false;
  bool             _AutomaticBenchmarkSIMD = false;
  unsigned int     _AutomaticBenchmarkTileSize = 64;
  std::string      _AutomaticBenchmarkOptimization = "none";

  bool                                              _UseVulkan            = false;
  bool                                              _StartInGameRequested = false;
  bool                                              _SmokePhotoMode       = false;
  uint32_t                                          _SmokeFrameLimit      = 0u;
  Render::VulkanSceneBridge                         _VkBridge;
  Render::SelectionOutlinePass                      _SelectionOutline;
  Render::SelectionOutlineSettings                  _OutlineSettings;
  Render::VulkanDeferredRenderer *                  _VkDeferredPtr        = nullptr;
  Render::VulkanPathTracerRenderer *                _VkPathTracerPtr      = nullptr;
  Render::SoftwareBlitPass *                        _VkSoftwareBlitPtr    = nullptr;
  std::unique_ptr<Render::VulkanPathTracerRenderer> _VkPhotoRenderer;
};

using Test6 = FpsGameApp;

}

#endif /* _FpsGameApp_ */
