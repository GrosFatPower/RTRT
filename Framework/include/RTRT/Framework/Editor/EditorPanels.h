#ifndef _RTRT_Framework_EditorPanels_
#define _RTRT_Framework_EditorPanels_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "Camera.h"
#include "MathUtil.h"
#include "SkyAtmosphereSettings.h"

#include <string>
#include <vector>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// EditorPanelFlags
// Change notifications returned by reusable ImGui editor panels.
// ----------------------------------------------------------------------------
struct EditorPanelFlags
{
  bool _WorldModified       = false;
  bool _AssetsModified      = false;
  bool _CameraModified      = false;
  bool _BackgroundModified  = false;
  bool _TransparencyChanged = false;

  void Merge( const EditorPanelFlags & iOther ) noexcept
  {
    _WorldModified       = _WorldModified       || iOther._WorldModified;
    _AssetsModified      = _AssetsModified      || iOther._AssetsModified;
    _CameraModified      = _CameraModified      || iOther._CameraModified;
    _BackgroundModified  = _BackgroundModified  || iOther._BackgroundModified;
    _TransparencyChanged = _TransparencyChanged || iOther._TransparencyChanged;
  }
};

// ----------------------------------------------------------------------------
// Panel States
// ----------------------------------------------------------------------------
struct BackgroundPanelState
{
  bool                     _EnableSkybox       = true;
  float                    _SkyRotationDeg     = 0.0f;
  Vec3                     _BackgroundColor    = Vec3(0.06f, 0.09f, 0.15f);
  std::vector<std::string> _EnvMapFiles;
  std::vector<std::string> _EnvMapNames;
  int                      _CurrentEnvMapIdx   = -1;
  std::string              _CurrentEnvMapPath;
  bool                     _LoadEnvMapRequested = false;
  std::string              _RequestedEnvMapPath;
  SkyAtmosphereSettings    _SkyAtmosphere;
};

struct CameraPanelState
{
  float _MoveSpeed        = 5.0f;
  bool  _InvertScrollZoom = false;
  Vec3  _DefaultPos       = Vec3(0.0f, 1.5f, 4.0f);
  Vec3  _DefaultTarget    = Vec3(0.0f, 0.5f, 0.0f);
  float _DefaultFovDeg    = 45.0f;
};

struct AnimationPanelState
{
  bool  _GlobalPlaying = true;
  float _GlobalSpeed   = 1.0f;
};

// ----------------------------------------------------------------------------
// EditorPanels
// Reusable ImGui panels (Materials, Background, Lights, Camera, Animation)
// operating on EntityWorld, Assets::Registry, and Camera.
// ----------------------------------------------------------------------------
class EditorPanels
{
public:
  EditorPanels() = default;
  ~EditorPanels() = default;

  static void DiscoverEnvMaps( BackgroundPanelState & ioState );
  static bool DrawSkyAtmosphereControls( SkyAtmosphereSettings & ioSky );

  EditorPanelFlags DrawMaterialsPanel(
    bool &               ioOpen,
    World::EntityWorld & ioWorld,
    Assets::Registry &   ioAssets,
    Core::EntityHandle   iSelectedEntity );

  EditorPanelFlags DrawBackgroundPanel(
    bool &                 ioOpen,
    BackgroundPanelState & ioState );

  EditorPanelFlags DrawLightsPanel(
    bool &               ioOpen,
    World::EntityWorld & ioWorld,
    Core::EntityHandle & ioSelectedEntity,
    bool *               ioShowLights = nullptr );

  EditorPanelFlags DrawCameraPanel(
    bool &             ioOpen,
    Camera &           ioCamera,
    CameraPanelState & ioState );

  EditorPanelFlags DrawAnimationPanel(
    bool &                   ioOpen,
    World::EntityWorld &     ioWorld,
    const Assets::Registry & iAssets,
    AnimationPanelState &    ioState );

private:
  Core::MaterialHandle _SelectedMaterial;
  Core::EntityHandle   _LastSyncedEntity;
  int                  _SelectedLightIndex = 0;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_EditorPanels_ */
