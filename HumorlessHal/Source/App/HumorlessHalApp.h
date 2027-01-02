#ifndef _Hal_HumorlessHalApp_
#define _Hal_HumorlessHalApp_

#include "Audio/HalAudioDirector.h"
#include "App/HalGraphics.h"
#include <map>
#include "Combat/HalCombatConfig.h"
#include "Combat/HalCombatEvents.h"
#include "Combat/HalDamageSystem.h"
#include "Combat/HalPickupSystem.h"
#include "Combat/HalProjectileSystem.h"
#include "Combat/HalWeaponSystem.h"
#include "Core/HalConfig.h"
#include "Encounters/HalArenaGateSystem.h"
#include "Encounters/HalWaveDirector.h"
#include "Enemies/HalEnemyConfig.h"
#include "Enemies/HalEnemySystem.h"
#include "Player/HalPlayerController.h"
#include "Player/HalViewWeaponRig.h"
#include "Levels/HalColonnade.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Framework/App/AppHost.h>
#include <RTRT/Framework/Audio/AudioEngine.h>
#include <RTRT/Framework/Editor/EditorWorkspace.h>
#include <RTRT/Framework/Input/InputActionMap.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/DecalSystem.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/GpuAccelStruct.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/Render/SelectionOutlinePass.h>
#include <RTRT/Render/SkyAtmosphere.h>
#include <RTRT/World/EntityWorld.h>

#include "GamepadInput.h"

#include <cstdint>
#include <string>
#include <vector>

struct ImFont;

namespace Hal
{

// ----------------------------------------------------------------------------
// HumorlessHalApp
// Standalone Humorless Hal application built on RTRT::Framework::AppHost.
// Phase 1 G2 supports both Greybox_01_MovementGym (--map gym) and
// Greybox_02_FiringRange (--map range) with all 6 weapons, 66% armor/overcharge,
// overkill gibs, decals, .vfx.json particles, synth SFX, and vector combat HUD.
// ----------------------------------------------------------------------------
class HumorlessHalApp final : public RTRT::Framework::IApplication
{
public:
  HumorlessHalApp();
  ~HumorlessHalApp() override;

  void SetInitialWorldPath( const std::string & iPath ) { _InitialWorldPath = iPath; }
  void SetInitialMapPreset( const std::string & iPreset ) { _MapPreset = iPreset; }
  void SetRebuildGym( bool iRebuild ) noexcept { _RebuildGym = iRebuild; }
  void SetSmokeFrameLimit( uint32_t iMaxFrames ) noexcept { _SmokeFrameLimit = iMaxFrames; }
  void SetStressSeconds( uint32_t iSeconds ) noexcept { _StressSeconds = iSeconds; }
  bool StressComplete() const noexcept { return _StressComplete; }
  void SetHordeBenchCount( uint32_t iCount ) noexcept { _HordeBenchCount = iCount; }
  void SetGraphics( const GraphicsOptions & iGraphics ) { _Graphics = iGraphics; }

  int  OnInit( RTRT::Framework::AppContext & ioContext ) override;
  void OnFixedUpdate( RTRT::Framework::AppContext & ioContext, float iFixedDt ) override;
  void OnUpdate( RTRT::Framework::AppContext & ioContext, float iDeltaTime ) override;
  void OnRenderUI( RTRT::Framework::AppContext & ioContext ) override;
  void OnRenderVulkan( RTRT::Framework::AppContext & ioContext, RTRT::Gpu::RenderGraph & ioGraph ) override;
  void OnShutdown( RTRT::Framework::AppContext & ioContext ) override;

private:
  void SetupDefaultInputBindings();
  void RegisterProceduralAudio();
  void LoadUiFonts();
  void LoadVfxPresets();
  void FlushCombatFeedback( float iFixedDt );
  bool LoadOrBuildWorld( const std::string & iPath );
  void SwitchMapPreset( const std::string & iPreset );
  void SyncPhysicsAndSpawnPlayer();
  void RespawnAtDefaultSpawn();
  void UpdateCursorCapture( RTRT::Framework::AppContext & ioContext );
  void PollInputOnce( RTRT::Framework::AppContext & ioContext, float iDeltaTime );
  void UpdateKitingTrackAndStations( float iFixedDt );
  void UpdateCheckpointVisuals();
  void UpdateEditorFreeCamera( RTRT::Framework::AppContext & ioContext, float iDeltaTime );
  void DrawCombatHud( const RTRT::Framework::AppContext & iContext, const Mat4x4 & iViewProj );
  void DrawPauseMenu( RTRT::Framework::AppContext & ioContext );
  bool IsGameOver() const;
  void DrawGameOver( RTRT::Framework::AppContext & ioContext );

  std::string _InitialWorldPath;
  std::string _CurrentWorldPath;
  std::string _MapPreset       = "gym";
  HalColonnade _Colonnade;
  bool        _RebuildGym      = false;
  uint32_t    _SmokeFrameLimit = 0u;
  uint32_t    _HordeBenchCount = 0u;
  uint32_t    _GiSamples = 2u;
  uint32_t    _PresentedFrames = 0u;
  float       _LastDeltaTime   = 1.0f / 60.0f;

  // Gameplay config & combat simulation
  HalMovementConfig                _Config;
  HalCombatDatabase                _CombatDb;
  HalEnemyDatabase                 _EnemyDb;
  HalPlayerController              _PlayerController;
  HalViewWeaponRig                 _ViewWeapons;
  HalDamageSystem                  _DamageSys;
  HalWeaponSystem                  _WeaponSys;
  HalProjectileSystem              _ProjectileSys;
  HalPickupSystem                  _PickupSys;
  HalEnemySystem                   _EnemySys;
  HalArenaGateSystem               _GateSys;
  HalWaveDirector                  _WaveDirector;
  HalCombatFeedbackBuffer          _Feedback;
  RTRT::Core::EntityHandle         _PlayerEntity;

  // Engine world, assets, physics, navigation & rendering
  RTRT::Assets::Registry           _Assets;
  RTRT::World::EntityWorld         _World;
  RTRT::Physics::PhysicsWorld      _Physics;
  RTRT::AI::FlowField2D            _FlowField;
  RTRT::Render::Extractor          _Extractor;

  RTRT::Render::GpuScene           _GpuScene;
  RTRT::Render::GpuAccelStruct     _RtAccel;
  bool                             _RtSceneReady = false;
  RTRT::Render::DeferredPipeline   _Deferred;
  RTRT::Render::DlssUpscaler       _Dlss;
  void ApplyGraphics();
  void DrawGraphicsSettings();
  GraphicsOptions _Graphics;
  GraphicsSettings _SavedGraphics;
  Preset _EffectivePreset = Preset::Auto;
  bool _Metal = false;
  bool _NativeRt = false;
  bool _AutoRt = false;
  bool _InvalidateSunCache = true;
  Resolution _LastRenderSize;
  std::string _RayPath;
  struct PassStats { double _TotalMs = 0.0; uint32_t _Frames = 0u; };
  std::map<std::string, PassStats> _PassTotals;
  bool _MeasurePrevious = false;
  AntiAliasing _AntiAliasing = AntiAliasing::FXAA;
  RTRT::DlssMode _LastDlssMode = RTRT::DlssMode::Off;
  uint32_t _LastOutputWidth = 0u;
  uint32_t _LastOutputHeight = 0u;
  RTRT::Render::SkyAtmosphere      _SkyAtmosphere;
  RTRT::Render::ParticleSystem     _Particles;
  RTRT::Render::DecalSystem        _Decals;
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  RTRT::Render::DebugDrawPass            _DebugDraw;
  RTRT::Render::SelectionOutlinePass     _SelectionOutline;
  RTRT::Render::SelectionOutlineSettings _OutlineSettings;
  bool                                   _EditorFreeCamDragging = false;
#endif

  // Framework services
  RTRT::AudioEngine                _Audio;
  HalAudioDirector                 _AudioDirector;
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
  Mat4x4 _LastViewProj         = Mat4x4(1.0f);

  // Per-frame cached input consumed by OnFixedUpdate
  float   _PendingLookYawRad     = 0.0f;
  float   _PendingLookPitchRad   = 0.0f;
  int32_t _PendingWeaponSlot     = -1;
  int32_t _PendingWeaponCycle    = 0;

  // Editor free camera
  Vec3  _EditorCamPos          = Vec3(0.0f, 12.0f, 22.0f);
  float _EditorCamYawRad       = 0.0f;
  float _EditorCamPitchRad     = -0.35f;

  // HUD feedback timers & encounter telemetry
  float               _HitmarkerTimer    = 0.0f;
  bool                _HitmarkerKill     = false;
  float               _DamagePulse       = 0.0f;
  float               _DamageStrength    = 0.0f;
  float               _DamageChevronAng  = 0.0f;
  bool                _HasDamageChevron  = false;
  std::string         _PickupToastText;
  float               _PickupToastTimer  = 0.0f;
  uint32_t            _TotalKills        = 0u;
  uint32_t            _TotalScore        = 0u;
  uint32_t            _FlowSolveCounter  = 0u;
  HalMusicState       _ActiveMusicState  = HalMusicState::Peace;
  std::string         _PrevStationTitle;
  float               _PrevPlayerHealth  = 100.0f;
  bool                _PrevPlayerDead    = false;
  bool                _LowHealthCalloutArmed    = true;
  bool                _RangeHeavyCalloutPlayed  = false;
  bool                _ColonnadeLockCalloutPlayed = false;
  bool                _MinotaurCalloutPlayed    = false;
  bool                _FlyersCalloutPlayed      = false;
  ImFont *            _HudBodyFont              = nullptr;
  ImFont *            _HudDisplayFont           = nullptr;
  int32_t             _HudFontPreset            = 1; // 0 = Small (1.0x), 1 = Standard (1.20x), 2 = Large (1.35x)
  RTRT::Core::TextureHandle        _BulletHoleDecalTex;
  RTRT::Core::TextureHandle        _ScorchCraterDecalTex;
  uint32_t _StressSeconds = 0u;
  bool _StressComplete = false;
  double _StressStart = 0.0;
  double _StressLast = 0.0;
  double _StressReport = 60.0;
  size_t _StressOffset = 0u;
  uint32_t                         _BenchWarmupFrames = 0u;
  std::vector<float>               _BenchFrameMs;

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
