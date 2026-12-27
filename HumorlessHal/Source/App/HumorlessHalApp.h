#ifndef _Hal_HumorlessHalApp_
#define _Hal_HumorlessHalApp_

#include "Core/HalConfig.h"
#include "Player/HalPlayerController.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Framework/App/AppHost.h>
#include <RTRT/Framework/Audio/AudioEngine.h>
#include <RTRT/Framework/Editor/EditorWorkspace.h>
#include <RTRT/Framework/Input/InputActionMap.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/Render/SelectionOutlinePass.h>
#include <RTRT/Render/SkyAtmosphere.h>
#include <RTRT/World/EntityWorld.h>

#include "GamepadInput.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// HumorlessHalApp
// Standalone Humorless Hal application built on RTRT::Framework::AppHost.
// Phase 1 G1 boots directly into Greybox_01_MovementGym with Serious-style
// movement, procedural audio feedback, vector movement HUD, and toggleable
// F1 Dev Editor (Greybox palette, Undo/Redo, PIE, FlowField, Telemetry).
// ----------------------------------------------------------------------------
class HumorlessHalApp final : public RTRT::Framework::IApplication
{
public:
  HumorlessHalApp();
  ~HumorlessHalApp() override;

  void SetInitialWorldPath( const std::string & iPath ) { _InitialWorldPath = iPath; }
  void SetRebuildGym( bool iRebuild ) noexcept { _RebuildGym = iRebuild; }
  void SetSmokeFrameLimit( uint32_t iMaxFrames ) noexcept { _SmokeFrameLimit = iMaxFrames; }

  int  OnInit( RTRT::Framework::AppContext & ioContext ) override;
  void OnFixedUpdate( RTRT::Framework::AppContext & ioContext, float iFixedDt ) override;
  void OnUpdate( RTRT::Framework::AppContext & ioContext, float iDeltaTime ) override;
  void OnRenderUI( RTRT::Framework::AppContext & ioContext ) override;
  void OnRenderVulkan( RTRT::Framework::AppContext & ioContext, RTRT::Gpu::RenderGraph & ioGraph ) override;
  void OnShutdown( RTRT::Framework::AppContext & ioContext ) override;

private:
  void SetupDefaultInputBindings();
  void RegisterProceduralAudio();
  bool LoadOrBuildWorld( const std::string & iPath );
  void SyncPhysicsAndSpawnPlayer();
  void RespawnAtDefaultSpawn();
  void UpdateCursorCapture( RTRT::Framework::AppContext & ioContext );
  void PollInputOnce( RTRT::Framework::AppContext & ioContext, float iDeltaTime );
  void UpdateKitingTrackAndStations( float iFixedDt );
  void UpdateCheckpointVisuals();
  void UpdateEditorFreeCamera( RTRT::Framework::AppContext & ioContext, float iDeltaTime );
  void DrawMovementHud( const RTRT::Framework::AppContext & iContext );
  void DrawPauseMenu( RTRT::Framework::AppContext & ioContext );

  std::string _InitialWorldPath;
  std::string _CurrentWorldPath;
  bool        _RebuildGym      = false;
  uint32_t    _SmokeFrameLimit = 0u;
  uint32_t    _PresentedFrames = 0u;
  float       _LastDeltaTime   = 1.0f / 60.0f;

  // Gameplay config & simulation
  HalMovementConfig                _Config;
  HalPlayerController              _PlayerController;
  RTRT::Core::EntityHandle         _PlayerEntity;

  // Engine world, assets, physics, navigation & rendering
  RTRT::Assets::Registry           _Assets;
  RTRT::World::EntityWorld         _World;
  RTRT::Physics::PhysicsWorld      _Physics;
  RTRT::AI::FlowField2D            _FlowField;
  RTRT::Render::Extractor          _Extractor;

  RTRT::Render::GpuScene           _GpuScene;
  RTRT::Render::DeferredPipeline   _Deferred;
  RTRT::Render::SkyAtmosphere      _SkyAtmosphere;
  RTRT::Render::ParticleSystem     _Particles;
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  RTRT::Render::DebugDrawPass            _DebugDraw;
  RTRT::Render::SelectionOutlinePass     _SelectionOutline;
  RTRT::Render::SelectionOutlineSettings _OutlineSettings;
  bool                                   _EditorFreeCamDragging = false;
#endif

  // Framework services
  RTRT::AudioEngine                _Audio;
  RTRT::Framework::InputActionMap  _Input;
  RTRT::GamepadInput               _Gamepad;
  RTRT::Framework::EditorWorkspace _EditorWorkspace;

  // App mode flags
  bool _EditorMode             = false;
  bool _Paused                 = false;
  bool _CursorCaptured         = false;
  bool _SkipNextMouseDelta     = false;
  bool _InputPolledThisFrame   = false;
  bool _PrevPiePlaying         = false;
  bool _PrevViewProjValid      = false;
  Mat4x4 _PrevViewProj         = Mat4x4(1.0f);

  // Per-frame cached look delta consumed by OnFixedUpdate
  float _PendingLookYawRad     = 0.0f;
  float _PendingLookPitchRad   = 0.0f;

  // Editor free camera (active when _EditorMode && !_EditorWorkspace.History().IsPlaying())
  Vec3  _EditorCamPos          = Vec3(0.0f, 12.0f, 22.0f);
  float _EditorCamYawRad       = 0.0f;
  float _EditorCamPitchRad     = -0.35f;

  // Active station callout & timed figure-8 kiting track state
  std::string _ActiveStationTitle;
  std::string _ActiveStationHint;
  uint32_t    _NextCheckpointIdx = 0u;
  uint32_t    _TotalCheckpoints  = 0u;
  bool        _LapActive         = false;
  float       _CurrentLapSec     = 0.0f;
  float       _LastLapSec        = 0.0f;
  float       _BestLapSec        = 0.0f;
};

} // namespace Hal

#endif /* _Hal_HumorlessHalApp_ */
