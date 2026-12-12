#ifndef _Test5_
#define _Test5_

#include "Scene.h"
#include "Camera.h"
#include "RenderSettings.h"
#include "Renderer.h"
#include "Boids.h"
#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/Simulation/BoidWorldBinding.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/World/EntityWorld.h>
#include "KeyInput.h"
#include "MouseInput.h"
#include "GLUtil.h"
#include "RenderStatsUI.h"
#include "GL/glew.h"

#include <memory>
#include <filesystem> // C++17

struct GLFWwindow;

namespace RTRT
{

class Test5
{
public:

  Test5( std::shared_ptr<GLFWwindow> iMainWindow, int iScreenWidth, int iScreenHeight );
  virtual ~Test5();

  int Run();

  static const char * GetTestHeader();

public:

  enum class RendererType
  {
    PathTracer = 0,
    SoftwareRasterizer,
    OpenGLRasterizer
  };

protected:

  // Callbacks

  static void KeyCallback( GLFWwindow * iWindow, const int iKey, const int iScancode, const int iAction, const int iMods );
  static void MouseButtonCallback( GLFWwindow * iWindow, const int iButton, const int iAction, const int iMods );
  static void MouseScrollCallback( GLFWwindow * iWindow, const double iOffsetX, const double iOffsetY );
  static void FramebufferSizeCallback( GLFWwindow* iWindow, const int iWidth, const int iHeight );
  static void DropCallback( GLFWwindow * iWindow, int iCount, const char ** iPaths );

protected:

  int InitializeUI();
  int DrawUI();
  int DrawMainMenuBar();
  bool AreAnyPanelsVisible() const;
  void SetAllPanelsVisibility( const bool iVisible );
  int DrawSceneUI();
  int DrawHelpUI();
  int DrawRenderStatsUI();
  int DrawSettingsUI();
  int DrawCameraUI();
  int DrawMeshInstanceUI();
  int DrawBoidsUI();
  int DrawAnimationUI();
  int DrawBackgroundUI();
  int DrawMaterialsUI();
  int DrawLightsUI();
  int DrawSelectedMeshInstanceBBox();
  int DrawSkeleton();
  bool ComputeCameraViewProj( Mat4x4 & oViewProj ) const;
  bool ProjectWorldPoint( const Mat4x4 & iViewProj, const Vec3 & iWorldPos, const Vec2 & iDisplaySize, Vec2 & oScreenPos ) const;
  bool ProjectWorldSegment( const Mat4x4 & iViewProj, const Vec3 & iP0, const Vec3 & iP1, const Vec2 & iDisplaySize, Vec2 & oS0, Vec2 & oS1 ) const;

  int ProcessInput();

  int InitializeScene();
  int InitializeRenderer();
  int UpdateScene();
  int UpdateBoids();
  int UpdateAnimations();
  int InitializeBoidsForScene( bool iResetSimulation );

  int InitializeSceneFiles();
  int InitializeBackgroundFiles();

  int UpdateCPUTime();
  void SyncFramebufferResolution( bool iNotifyRenderer = false );
  void HandleDroppedFiles( int iCount, const char ** iPaths );
  void LoadSceneFromDialog();
  int AddExternalSceneFile( const std::filesystem::path & iFilepath );

  int DrawMeshInstanceGizmo();
  int DrawLightGizmo();
  void NotifyMeshInstanceEdited();
  void NotifyLightEdited();
  void NotifyBoidsInstancesEdited();
  void SyncWorldToLegacyScene( bool iNotifyRenderer = true );
  bool IsBoidLegacyInstanceID( int iInstanceID ) const;
  bool ComputeSceneBounds( Vec3 & oLow, Vec3 & oHigh, bool iExcludeBoids = false ) const;
  void ComputeBoidsBoundsFromScene();
  void FrameDefaultCameraToScene();

  bool PickMeshInstance( double iMouseX, double iMouseY, int & oMeshInstanceID ) const;
  bool BuildPickingRay( double iMouseX, double iMouseY, Vec3 & oRayOrigin, Vec3 & oRayDir ) const;

protected:

  std::shared_ptr<GLFWwindow> _MainWindow;
  int                         _ScreenWidth  = 0;
  int                         _ScreenHeight = 0;

  std::unique_ptr<Scene>    _Scene;
  World::EntityWorld        _World;
  Assets::Registry          _Assets;
  Render::Extractor         _Extractor;
  Render::FramePacket       _FramePacket;
  RenderSettings            _Settings;
  Camera                    _DefaultCam;

  RendererType              _RendererType = RendererType::PathTracer;
  std::unique_ptr<Renderer> _Renderer;
  bool                      _ReloadRenderer = false;

  KeyInput                  _KeyInput;
  MouseInput                _MouseInput;

  // Frame rate
  double                     _CPUTime   = 0.;
  double                     _DeltaTime = 0.;
  double                     _FrameRate = 0.;
  double                     _FrameTime = 0.;
  unsigned int               _NbRenderedFrames = 0;

  // Scene selection
  std::vector<std::string>   _SceneFiles;
  std::vector<const char*>   _SceneNames;
  std::vector<std::string>   _BackgroundFiles;
  std::vector<const char*>   _BackgroundNames;
  std::vector<std::string>   _MaterialNames;
  std::filesystem::path      _LastExternalSceneDirectory;
  std::string                _SceneLoadError;
  int                        _CurSceneId       = -1;
  int                        _CurBackgroundId  = -1;
  bool                       _ReloadScene      = false;
  bool                       _ReloadBackground = false;
  bool                       _ExitToTestSelection = false;
  bool                       _ShowMenuBar          = true;
  bool                       _AltMenuToggleArmed   = false;
  bool                       _ShowScenePanel       = true;
  bool                       _ShowSettingsPanel    = true;
  bool                       _ShowCameraPanel      = true;
  bool                       _ShowMeshPanel        = true;
  bool                       _ShowBoidsPanel       = true;
  bool                       _ShowAnimationPanel   = true;
  bool                       _ShowBackgroundPanel  = true;
  bool                       _ShowMaterialsPanel   = true;
  bool                       _ShowLightsPanel      = true;
  bool                       _ShowRenderStatsPanel = true;
  bool                       _ShowHelpDialog       = false;
  RenderStatsUIState         _RenderStatsState;
  GLTexture                  _AlbedoTEX        = { 0, GL_TEXTURE_2D, 31, GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture                  _MetalRoughTEX    = { 0, GL_TEXTURE_2D, 31, GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture                  _NormalMapTEX     = { 0, GL_TEXTURE_2D, 31, GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture                  _EmissionMapTEX   = { 0, GL_TEXTURE_2D, 31, GL_RGBA32F, GL_RGBA, GL_FLOAT };

  bool                       _RenderToFile = false;
  std::filesystem::path      _CaptureOutputPath;

  // Mesh instance editor
  int                        _SelectedMeshInstanceID = -1;
  bool                       _MeshGizmoEnabled       = true;
  bool                       _ShowSelectedMeshBBox   = true;
  int                        _MeshGizmoOperation     = 0;
  int                        _MeshGizmoMode          = 0;
  bool                       _MeshGizmoSnap          = false;
  float                      _MeshGizmoTranslateSnap = 0.25f;
  float                      _MeshGizmoRotateSnap    = 15.f;

  // Light editor
  int                        _SelectedLightID        = -1;
  bool                       _LightGizmoEnabled      = true;
  bool                       _LightGizmoSnap         = false;
  float                      _LightGizmoTranslateSnap = 0.25f;

  // Boids dynamic instance test
  bool                        _BoidsEnabled           = false;
  BoidSettings                _BoidsSettings;
  BoidSimulation              _BoidsSimulation;
  Framework::BoidWorldBinding _BoidsBinding;

  // Animations
  bool                       _RunAnimations          = true;
  bool                       _ShowSkeleton           = false;
  bool                       _ShowSkeletonBones      = true;
  bool                       _ShowSkeletonJoints     = true;
  bool                       _ShowSkeletonLabels     = false;
  float                      _SkeletonBoneWidth      = 2.5f;
  float                      _SkeletonJointRadius    = 4.5f;
};

}

#endif /* _Test5_ */
