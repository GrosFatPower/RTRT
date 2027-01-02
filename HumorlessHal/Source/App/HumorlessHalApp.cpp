#include "App/HumorlessHalApp.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"
#include "Editor/HalEditorInspectors.h"
#include "Levels/HalArenaCrucibleBuilder.h"
#include "Levels/HalFiringRangeBuilder.h"
#include "Levels/HalMovementGymBuilder.h"
#include "UI/HalHudIcons.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Gpu/Swapchain.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Render/FramePacket.h>
#include <RTRT/World/Serializer.h>

#include "SkyAtmosphereSettings.h"

#include "imgui.h"
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>

namespace Hal
{

namespace
{

constexpr float kPi       = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

float ComputeVerticalFovRadians( float iHorizontalFovDeg, float iAspect ) noexcept
{
  const float hRad = std::clamp(iHorizontalFovDeg, 50.0f, 130.0f) * kDegToRad;
  const float safeAspect = std::max(0.25f, iAspect);
  return 2.0f * std::atan(std::tan(0.5f * hRad) / safeAspect);
}

void BuildEditorFreeCamBasis( float iYawRad, float iPitchRad, Vec3 & oFwd, Vec3 & oRight, Vec3 & oUp ) noexcept
{
  const float cp = std::cos(iPitchRad);
  oFwd   = glm::normalize(Vec3(std::sin(iYawRad) * cp, std::sin(iPitchRad), -std::cos(iYawRad) * cp));
  oRight = glm::normalize(Vec3(std::cos(iYawRad), 0.0f, std::sin(iYawRad)));
  oUp    = glm::normalize(glm::cross(oRight, oFwd));
}

float GetHudFontScaleFactor( int32_t iPreset ) noexcept
{
  switch ( iPreset )
  {
    case 0:  return 1.00f; // Small
    case 2:  return 1.35f; // Large
    default: return 1.20f; // Standard (default)
  }
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
HumorlessHalApp::HumorlessHalApp() = default;
HumorlessHalApp::~HumorlessHalApp() = default;

// ----------------------------------------------------------------------------
// Input, Procedural Audio & VFX Preset Setup
// ----------------------------------------------------------------------------
void HumorlessHalApp::SetupDefaultInputBindings()
{
  using RTRT::Framework::AxisBinding;
  using RTRT::Framework::InputBinding;
  using RTRT::Framework::InputDeviceType;

  _Input.ClearAll();
  _Input.SetBufferDuration(_Config._JumpBufferSec);
  _Input.SetMouseSensitivity(_Config._MouseSensitivity);
  _Input.SetRawMouseMotionEnabled(true);

  _Input.BindAxis("MoveForward", AxisBinding{ InputDeviceType::Keyboard, GLFW_KEY_W, GLFW_KEY_S, 1.0f, 0.0f, 1.0f });
  _Input.BindAxis("MoveForward", AxisBinding{ InputDeviceType::Keyboard, GLFW_KEY_UP, GLFW_KEY_DOWN, 1.0f, 0.0f, 1.0f });
  _Input.BindAxis("MoveForward", AxisBinding{ InputDeviceType::GamepadAxis, GLFW_GAMEPAD_AXIS_LEFT_Y, -1, -1.0f, 0.15f, 1.0f });

  _Input.BindAxis("MoveRight", AxisBinding{ InputDeviceType::Keyboard, GLFW_KEY_D, GLFW_KEY_A, 1.0f, 0.0f, 1.0f });
  _Input.BindAxis("MoveRight", AxisBinding{ InputDeviceType::Keyboard, GLFW_KEY_RIGHT, GLFW_KEY_LEFT, 1.0f, 0.0f, 1.0f });
  _Input.BindAxis("MoveRight", AxisBinding{ InputDeviceType::GamepadAxis, GLFW_GAMEPAD_AXIS_LEFT_X, -1, 1.0f, 0.15f, 1.0f });

  _Input.BindAction("Jump", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_SPACE, 1.0f, 0.5f });
  _Input.BindAction("Jump", InputBinding{ InputDeviceType::GamepadButton, GLFW_GAMEPAD_BUTTON_A, 1.0f, 0.5f });

  _Input.BindAction("Crouch", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_LEFT_CONTROL, 1.0f, 0.5f });
  _Input.BindAction("Crouch", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_C, 1.0f, 0.5f });
  _Input.BindAction("Crouch", InputBinding{ InputDeviceType::GamepadButton, GLFW_GAMEPAD_BUTTON_B, 1.0f, 0.5f });

  _Input.BindAction("Walk", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_LEFT_SHIFT, 1.0f, 0.5f });

  _Input.BindAction("Fire", InputBinding{ InputDeviceType::MouseButton, GLFW_MOUSE_BUTTON_LEFT, 1.0f, 0.5f });
  _Input.BindAction("Fire", InputBinding{ InputDeviceType::GamepadAxis, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f, 0.35f });

  _Input.BindAction("QuickSwitch", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_Q, 1.0f, 0.5f });
  _Input.BindAction("TestRocketJump", InputBinding{ InputDeviceType::MouseButton, GLFW_MOUSE_BUTTON_RIGHT, 1.0f, 0.5f });
  _Input.BindAction("Respawn", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_R, 1.0f, 0.5f });
}

void HumorlessHalApp::RegisterProceduralAudio()
{
  _AudioDirector.RegisterSoundBank(_Audio);
}

void HumorlessHalApp::LoadUiFonts()
{
  _HudBodyFont    = nullptr;
  _HudDisplayFont = nullptr;

  if ( !ImGui::GetCurrentContext() )
    return;

  ImGuiIO & io = ImGui::GetIO();
  if ( !io.Fonts )
    return;

  // Extended Latin + French accents (oe/OE, guillemets, general punctuation)
  ImFontGlyphRangesBuilder builder;
  builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
  static const ImWchar kExtraRanges[] =
  {
    0x0100, 0x017F, // Latin Extended-A (oe, OE, etc.)
    0x2010, 0x2026, // General punctuation (dashes, quotes, ellipsis)
    0x00AB, 0x00BB, // French guillemets
    0
  };
  builder.AddRanges(kExtraRanges);

  static ImVector<ImWchar> s_HalGlyphRanges;
  s_HalGlyphRanges.clear();
  builder.BuildRanges(&s_HalGlyphRanges);

  const std::string bodyPath    = ResolveHalPath("Assets/UI/HalBodyFont.ttf");
  const std::string displayPath = ResolveHalPath("Assets/UI/HalDisplayFont.ttf");

  if ( std::filesystem::exists(bodyPath) )
    _HudBodyFont = io.Fonts->AddFontFromFileTTF(bodyPath.c_str(), 18.0f, nullptr, s_HalGlyphRanges.Data);

  if ( std::filesystem::exists(displayPath) )
    _HudDisplayFont = io.Fonts->AddFontFromFileTTF(displayPath.c_str(), 32.0f, nullptr, s_HalGlyphRanges.Data);

  if ( !_HudBodyFont && _HudDisplayFont )
    _HudBodyFont = _HudDisplayFont;
  if ( !_HudDisplayFont && _HudBodyFont )
    _HudDisplayFont = _HudBodyFont;

  if ( _HudBodyFont )
    io.FontDefault = _HudBodyFont;
}

void HumorlessHalApp::LoadVfxPresets()
{
  const char * spriteAtlasKey = "Assets/Vfx/Sprites_SmokeSparkRing.png";
  RTRT::Assets::Loader::LoadTextureFromFile(ResolveHalPath(spriteAtlasKey), _Assets, spriteAtlasKey);

  _BulletHoleDecalTex = RTRT::Assets::Loader::LoadTextureFromFile(
    ResolveHalPath("Assets/Vfx/Decal_BulletHole.png"), _Assets, "Assets/Vfx/Decal_BulletHole.png");
  _ScorchCraterDecalTex = RTRT::Assets::Loader::LoadTextureFromFile(
    ResolveHalPath("Assets/Vfx/Decal_ScorchCrater.png"), _Assets, "Assets/Vfx/Decal_ScorchCrater.png");

  const char * files[4] = {
    "Assets/Vfx/MuzzleFlash.vfx.json",
    "Assets/Vfx/ImpactSparks.vfx.json",
    "Assets/Vfx/Explosion.vfx.json",
    "Assets/Vfx/GibBurst.vfx.json"
  };

  const RTRT::Core::MeshHandle gibMesh =
    RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(_Assets, Vec3(0.22f, 0.22f, 0.22f));

  for ( const char * rel : files )
  {
    RTRT::Render::ParticlePresetDesc preset;
    std::string err;
    if ( RTRT::Render::ParticlePresetDesc::LoadFromFile(ResolveHalPath(rel), preset, &err) )
    {
      if ( preset._Name == "GibBurst" )
        preset._MeshHandle = gibMesh;
      _Particles.RegisterPreset(preset);
    }
    else
    {
      std::cerr << "HumorlessHalApp: VFX preset load warning (" << rel << "): " << err << std::endl;
    }
  }

  // Runtime secondary shockwave ring preset using Tile 2 (Bottom-Left) of the 2x2 VFX atlas
  RTRT::Render::ParticlePresetDesc ring;
  ring._Name                  = "ExplosionRing";
  ring._RenderMode            = RTRT::Render::ParticleRenderMode::Billboard;
  ring._BlendMode             = RTRT::Render::ParticleBlendMode::Additive;
  ring._EmitRate              = 0.0f;
  ring._BurstCount            = 4u;
  ring._ScalableBurst         = true;
  ring._LifetimeRange         = Vec2(0.18f, 0.28f);
  ring._SpeedRange            = Vec2(0.2f, 1.0f);
  ring._SpreadConeDegrees     = 180.0f;
  ring._Gravity               = Vec3(0.0f);
  ring._LinearDrag            = 2.0f;
  ring._StartSizeRange        = Vec2(0.8f, 1.2f);
  ring._EndSizeScale          = 4.5f;
  ring._StartColorHdr         = Vec4(6.0f, 3.0f, 0.8f, 0.95f);
  ring._EndColorHdr           = Vec4(2.5f, 0.6f, 0.05f, 0.0f);
  ring._SoftDepthFadeDistance = 0.50f;
  ring._SpinSpeedRange        = Vec2(-2.0f, 2.0f);
  ring._AtlasCols             = 2u;
  ring._AtlasRows             = 2u;
  ring._AtlasTileIndex        = 2;
  ring._TextureAssetKey       = spriteAtlasKey;
  _Particles.RegisterPreset(ring);
}

void HumorlessHalApp::FlushCombatFeedback( float iFixedDt )
{
  for ( const HalSfxEvent & ev : _Feedback._Sfx )
    _AudioDirector.PlaySfxEvent(_Audio, ev);

  for ( const HalVfxEvent & ev : _Feedback._Vfx )
    _Particles.SpawnBurstByName(ev._PresetName, ev._Origin, ev._Direction, ev._Count, &_Assets);

  if ( _Decals.IsInitialized() )
  {
    for ( const HalDecalEvent & ev : _Feedback._Decals )
    {
      RTRT::Render::DecalDesc dd;
      dd._Center          = ev._Center;
      dd._Normal          = ev._Normal;
      const bool isScorch = ( ev._Kind == HalDecalKind::ScorchCrater );
      const float radius  = isScorch ? ev._Radius : std::max(ev._Radius, 0.13f);
      dd._HalfExtents     = Vec3(radius, radius, 0.25f);
      dd._AlbedoTexture   = isScorch ? _ScorchCraterDecalTex : _BulletHoleDecalTex;
      if ( dd._AlbedoTexture.IsValid() )
      {
        const bool isTinted = ( std::fabs(ev._Color.b - ev._Color.r) > 0.04f );
        dd._AlbedoColor = isTinted
          ? glm::max(ev._Color * 6.0f, Vec3(0.55f))
          : Vec3(0.90f, 0.88f, 0.85f);
      }
      else
      {
        dd._AlbedoColor = ev._Color;
      }
      dd._Opacity         = ev._Opacity;
      dd._LifetimeSeconds = 20.0f;
      dd._FadeOutSeconds  = 4.0f;
      _Decals.SpawnDecal(dd);
    }
  }

  if ( _Feedback._KillConfirmed || _Feedback._GibConfirmed )
  {
    _HitmarkerTimer = 0.14f;
    _HitmarkerKill  = true;
    _AudioDirector.PlaySfx2D(_Audio, "sfx_kill", 0.56f, _Feedback._GibConfirmed ? 0.90f : 1.05f);
  }
  else if ( _Feedback._HitConfirmed )
  {
    _HitmarkerTimer = 0.08f;
    _HitmarkerKill  = false;
    _AudioDirector.PlaySfx2D(_Audio, "sfx_hit", 0.46f, 1.0f);
  }

  const auto * pl  = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
  const auto * vit = _World.GetComponent<HalVitalityComponent>(_PlayerEntity);

  if ( _Feedback._PlayerDamageTaken > 0.0f )
  {
    _DamageStrength = std::min(0.82f, 0.46f + _Feedback._PlayerDamageTaken * 0.012f);
    _DamagePulse = 1.0f;
    _HasDamageChevron = false;
    if ( _Feedback._HasDamageOrigin && pl )
    {
      const Vec3 toSrc = _Feedback._LastDamageOrigin - pl->_Position;
      _DamageChevronAng = std::atan2(toSrc.x, -toSrc.z);
      _HasDamageChevron = toSrc.x * toSrc.x + toSrc.z * toSrc.z > 0.001f;
    }
    else if ( pl && !pl->_Grounded && ( pl->_Velocity.y > 9.0f ) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_rocket_jump", 0.85f, 1.0f);
    }
  }

  if ( vit )
  {
    if ( vit->_Health >= 40.0f )
      _LowHealthCalloutArmed = true;

    if ( vit->_Dead && !_PrevPlayerDead )
    {
      _AudioDirector.StopActiveVoice(_Audio);
      _AudioDirector.PlaySfx2D(_Audio, "sfx_player_death", 0.95f, 1.0f);
    }
    else if ( ( _Feedback._PlayerDamageTaken > 0.0f ) && !vit->_Dead )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_player_hurt", 1.0f, 1.0f);
      if ( _LowHealthCalloutArmed && ( vit->_Health > 0.0f ) && ( vit->_Health <= 25.0f ) )
      {
        _LowHealthCalloutArmed = false;
        _AudioDirector.TriggerVoiceLine(_Audio, "vox_low_health");
      }
    }

    _PrevPlayerHealth = vit->_Health;
    _PrevPlayerDead   = vit->_Dead;
  }

  _TotalKills += _Feedback._EnemiesKilled;
  _TotalScore += _Feedback._ScoreEarned;

  if ( _Feedback._EncounterLockedIn && !_ColonnadeLockCalloutPlayed )
  {
    if ( _AudioDirector.TriggerVoiceLine(_Audio, "vox_arena_lock") && _MapPreset == "colonnade" )
      _ColonnadeLockCalloutPlayed = true;
  }

  if ( !_StressSeconds && !_Feedback._TriggeredBaitId.empty() )
  {
    _WaveDirector.TriggerBaitAmbush(6u);
    _AudioDirector.PlaySfx2D(_Audio, "sfx_gate_slam", 0.82f, 1.15f);
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_bait_trap");
    _PickupToastText  = "TRAP! 6 Overload Zealots inbound!";
    _PickupToastTimer = 2.6f;
  }

  if ( _Feedback._MinotaurSpawned && !_MinotaurCalloutPlayed )
  {
    _MinotaurCalloutPlayed = true;
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_minotaur_spotted");
  }

  if ( _Feedback._FlyerSpawned && !_FlyersCalloutPlayed )
  {
    _FlyersCalloutPlayed = true;
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_flyers_spotted");
  }

  if ( _Feedback._EncounterVictory )
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_wave_cleared", 0.85f);

  if ( _Feedback._HeavyWeaponAcquired )
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_heavy_weapon");

  if ( _Feedback._PlayerOvercharged )
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_overcharged");

  if ( _Feedback._SecretFound )
  {
    _AudioDirector.PlaySfx2D(_Audio, "sfx_secret_found", 0.85f, 1.0f);
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_secret_found", 0.35f);
  }

  if ( !_Feedback._LastPickupToast.empty() )
  {
    _PickupToastText  = _Feedback._LastPickupToast;
    _PickupToastTimer = 2.0f;
  }

  _Feedback.ClearFrameEvents();
  _Feedback.TickTracers(iFixedDt);
}

// ----------------------------------------------------------------------------
// World Loading, Map Switching & Physics Spawn
// ----------------------------------------------------------------------------
bool HumorlessHalApp::LoadOrBuildWorld( const std::string & iPath )
{
  std::string defaultRel = "Assets/Greybox/Greybox_01_MovementGym.world.json";
  const bool campaign = _MapPreset == "colonnade";
  if ( campaign && !iPath.empty() )
  {
    std::cerr << "The built-in colonnade map cannot be combined with --world." << std::endl;
    return false;
  }
  std::string flowRel    = "Assets/Greybox/Greybox_03_ArenaCrucible.rtrt_flow";
  if ( _MapPreset == "range" )
    defaultRel = "Assets/Greybox/Greybox_02_FiringRange.world.json";
  else if ( _MapPreset == "crucible" )
    defaultRel = "Assets/Greybox/Greybox_03_ArenaCrucible.world.json";

  const std::string resolvedPath = iPath.empty()
    ? ResolveHalPath(defaultRel)
    : ResolveHalPath(iPath);
  const std::string resolvedFlow = ResolveHalPath(flowRel);
  _CurrentWorldPath = campaign ? "" : resolvedPath;

  std::error_code ec;
  const bool fileExists = std::filesystem::exists(resolvedPath, ec);
  const bool flowExists = std::filesystem::exists(resolvedFlow, ec);

  if ( !campaign && ( _RebuildGym || ( iPath.empty() && !fileExists ) || ( ( _MapPreset == "crucible" ) && !flowExists ) ) )
  {
    bool saved = false;
    if ( _MapPreset == "range" )
      saved = SaveFiringRangeAsset(resolvedPath);
    else if ( _MapPreset == "crucible" )
      saved = BakeAndSaveArenaCrucible(resolvedPath, resolvedFlow);
    else
      saved = SaveMovementGymAsset(resolvedPath);

    if ( !saved )
      std::cerr << "HumorlessHalApp: Warning — failed to save " << resolvedPath << std::endl;
  }

  _EnemySys.ResetCaches();
  _PickupSys.ResetCaches();
  _WaveDirector.Reset();
  _FlowField.Clear();
  _TotalKills       = 0u;
  _TotalScore       = 0u;
  _BenchWarmupFrames = 0u;
  _ActiveMusicState = HalMusicState::Peace;
  _ViewWeapons.Clear(_World);
  _World.Clear();
  _Assets.Clear();
  RegisterHalComponentPools(_World);
  LoadVfxPresets();

  if ( _Decals.IsInitialized() )
    _Decals.Clear();
  _Particles.ClearParticles();
  _Feedback._Tracers.clear();

  if ( campaign )
  {
    if ( !_Colonnade.Build(_World, _Assets) )
      return false;
  }
  else if ( !RTRT::World::Serializer::LoadWorld(resolvedPath, _World, _Assets) )
  {
    std::cerr << "HumorlessHalApp: Failed to load '" << resolvedPath << "', building map in memory." << std::endl;
    bool built = false;
    if ( _MapPreset == "range" )
      built = BuildFiringRangeWorld(_World, _Assets);
    else if ( _MapPreset == "crucible" )
      built = BuildArenaCrucibleWorld(_World, _Assets);
    else
      built = BuildMovementGymWorld(_World, _Assets);
    if ( !built )
      return false;
  }

  _AudioDirector.ResetEncounterState(_Audio);
  if ( campaign )
    _AudioDirector.TriggerVoiceLine(_Audio, "vox_level_start", 0.45f);
  _PrevStationTitle.clear();
  _PrevPlayerHealth       = 100.0f;
  _PrevPlayerDead         = false;
  _DamagePulse            = 0.0f;
  _LowHealthCalloutArmed  = true;
  _RangeHeavyCalloutPlayed = false;
  _ColonnadeLockCalloutPlayed = false;
  _MinotaurCalloutPlayed  = false;
  _FlyersCalloutPlayed    = false;

  if ( _MapPreset == "crucible" )
  {
    if ( !_FlowField.LoadFromFile(resolvedFlow) )
    {
      RTRT::Physics::PhysicsWorld tmpPhys;
      if ( tmpPhys.Initialize(Vec3(0.0f, -_Config._Gravity, 0.0f)) )
      {
        _World.UpdateTransformHierarchy();
        tmpPhys.SyncCollidersFromWorld(_World, _Assets);
        RTRT::AABB<Vec3> b;
        b.Insert(Vec3(-58.0f, -1.0f, -58.0f));
        b.Insert(Vec3( 58.0f, 12.0f,  58.0f));
        _FlowField.BakeFromPhysics(tmpPhys, b, RTRT::AI::FlowBakeSettings{});
      }
    }
    if ( _HordeBenchCount > 0u )
      _WaveDirector.StartBenchmarkHorde(_HordeBenchCount, _StressSeconds != 0u);
    else
      _AudioDirector.TriggerVoiceLine(_Audio, "vox_level_start", 0.45f);
  }

  if ( ( _SmokeFrameLimit == 0u ) || ( _HordeBenchCount == 0u ) )
    _AudioDirector.StartAmbientLoop(_Audio, "ambience_desert_wind", 0.16f);
  _AudioDirector.SyncMusic(_Audio, _MapPreset, _WaveDirector.GetMusicState(), _Paused, _EditorMode && !_EditorWorkspace.History().IsPlaying());

  _World.UpdateTransformHierarchy();
  _GpuScene.ClearScene();
  _RtSceneReady = false;
  _PrevViewProjValid = false;

  SyncPhysicsAndSpawnPlayer();
  if ( campaign && !_Colonnade.BakeNavigation(_Physics, _FlowField) )
    return false;
  _PickupSys.BindPickupVisuals(_World, _Assets);
  _World.UpdateTransformHierarchy();

  _NextCheckpointIdx = 0u;
  _TotalCheckpoints  = 0u;
  _LapActive         = false;
  _CurrentLapSec     = 0.0f;
  if ( const auto * cps = _World.TryGetPool<HalKitingCheckpointComponent>() )
    _TotalCheckpoints = cps->Size();
  UpdateCheckpointVisuals();

  _EditorWorkspace.SceneEd().SetWorldFilePath(_CurrentWorldPath);
  _EditorWorkspace.CaptureBaseline(_World, _Assets);
  return true;
}

void HumorlessHalApp::SwitchMapPreset( const std::string & iPreset )
{
  _MapPreset        = iPreset;
  _InitialWorldPath.clear();
  _RebuildGym       = false;
  LoadOrBuildWorld("");
}

void HumorlessHalApp::SyncPhysicsAndSpawnPlayer()
{
  // Queue shared meshes and textures for the level's initial GPU upload and BLAS build.
  const auto * triggers = _World.TryGetPool<HalEncounterTriggerComponent>();
  const auto * pickups = _World.TryGetPool<HalPickupComponent>();
  const bool hasBait = pickups && std::any_of(pickups->Data().begin(), pickups->Data().end(),
    []( const HalPickupComponent & iPickup ) { return !iPickup._BaitTriggerId.empty(); });
  if ( _MapPreset == "colonnade" || _MapPreset == "crucible" || ( triggers && !triggers->Empty() ) || hasBait )
    _EnemySys.PreloadAssets(_EnemyDb, _Assets);

  _Physics.Shutdown();
  _Physics.Initialize(Vec3(0.0f, -_Config._Gravity, 0.0f));
  _World.UpdateTransformHierarchy();
  _Physics.SyncCollidersFromWorld(_World, _Assets);

  Vec3 spawnPos(0.0f, 0.05f, 0.0f);
  float spawnYawDeg = 0.0f;
  const RTRT::Core::EntityHandle spawnEnt = FindPlayerSpawnEntity(_World);
  if ( spawnEnt.IsValid() )
  {
    if ( const auto * tr = _World.GetTransform(spawnEnt) )
      spawnPos = Vec3(tr->_WorldMatrix[3]);
    if ( const auto * sp = _World.GetComponent<HalPlayerSpawnComponent>(spawnEnt) )
      spawnYawDeg = sp->_SpawnYawDeg;
  }

  _PlayerEntity = RTRT::Core::EntityHandle::Invalid();
  _PlayerController.SpawnPlayer(spawnPos, spawnYawDeg, _Config, _World, _Physics, _PlayerEntity);

  // Attach Vitality (100/200 overcharge) & Weapon Inventory to Hal
  HalVitalityComponent & vit = _World.AddComponent<HalVitalityComponent>(_PlayerEntity);
  vit = HalVitalityComponent{};
  vit._Health = 100.0f;
  vit._Armor  = ( ( _MapPreset == "range" ) || ( _MapPreset == "crucible" ) ) ? 100.0f : 0.0f;
  vit._Team   = HalTeam::Player;

  HalWeaponInventoryComponent & inv = _World.AddComponent<HalWeaponInventoryComponent>(_PlayerEntity);
  inv = HalWeaponInventoryComponent{};
  if ( ( _MapPreset == "range" ) || ( _MapPreset == "crucible" ) )
    _WeaponSys.GrantAllWeaponsAndAmmo(inv, _CombatDb);
  else if ( _MapPreset == "colonnade" )
    _Colonnade.Restore(_World, inv, _TotalKills, _TotalScore);
  else
    _WeaponSys.GrantWeaponWithAmmo(inv, HalWeaponId::RocketLauncher, 30, _CombatDb);

  _ViewWeapons.EnsureCreated(_World, _Assets);
  _WeaponSys.PrepareRocketVisual(_World.GetRenderable(_ViewWeapons.GetLoadedRocket()), _Assets);
}

void HumorlessHalApp::RespawnAtDefaultSpawn()
{
  Vec3 spawnPos(0.0f, 0.05f, 0.0f);
  float spawnYawDeg = 0.0f;
  const RTRT::Core::EntityHandle spawnEnt = FindPlayerSpawnEntity(_World);
  if ( spawnEnt.IsValid() )
  {
    if ( const auto * tr = _World.GetTransform(spawnEnt) )
      spawnPos = Vec3(tr->_WorldMatrix[3]);
    if ( const auto * sp = _World.GetComponent<HalPlayerSpawnComponent>(spawnEnt) )
      spawnYawDeg = sp->_SpawnYawDeg;
  }
  if ( _MapPreset == "colonnade" )
  {
    spawnPos = _Colonnade.SpawnPosition();
    _EnemySys.ClearAllEnemies(_World, _Physics);
    _WaveDirector.Reset();
    if ( auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
      _Colonnade.Restore(_World, *inv, _TotalKills, _TotalScore);
    _GateSys.FixedTick(1.0f, _World, _Physics);
    _Particles.ClearParticles();
    _Feedback.ClearFrameEvents();
    _Feedback._Tracers.clear();
  }
  _PlayerController.RespawnPlayer(spawnPos, spawnYawDeg, _Config, _World, _Physics, _PlayerEntity);
  _PrevViewProjValid = false;

  if ( auto * vit = _World.GetComponent<HalVitalityComponent>(_PlayerEntity) )
  {
    if ( _MapPreset == "colonnade" )
    {
      *vit = HalVitalityComponent{};
      vit->_Team = HalTeam::Player;
    }
    vit->_Health = 100.0f;
    vit->_Armor  = ( ( _MapPreset == "range" ) || ( _MapPreset == "crucible" ) ) ? 100.0f : 0.0f;
    vit->_Dead   = false;
    vit->_Gibbed = false;
  }

  if ( _MapPreset == "crucible" )
  {
    _EnemySys.ClearAllEnemies(_World, _Physics);
    _WaveDirector.Reset();
    _GateSys.SetAllGatesLocked(_World, false);
    _TotalKills = 0u;
    _TotalScore = 0u;
    _BenchWarmupFrames = 0u;
    if ( auto * trigPool = _World.TryGetPool<HalEncounterTriggerComponent>() )
    {
      for ( auto & t : trigPool->Data() )
        t._Triggered = false;
    }
    if ( auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
      _WeaponSys.GrantAllWeaponsAndAmmo(*inv, _CombatDb);
    if ( _HordeBenchCount > 0u )
      _WaveDirector.StartBenchmarkHorde(_HordeBenchCount, _StressSeconds != 0u);
  }

  _AudioDirector.ResetEncounterState(_Audio);
  _PrevStationTitle.clear();
  _PrevPlayerHealth        = 100.0f;
  _PrevPlayerDead          = false;
  _DamagePulse             = 0.0f;
  _LowHealthCalloutArmed   = true;
  _RangeHeavyCalloutPlayed = false;
  _MinotaurCalloutPlayed   = false;
  _FlyersCalloutPlayed     = false;

  _NextCheckpointIdx = 0u;
  _LapActive         = false;
  _CurrentLapSec     = 0.0f;
  UpdateCheckpointVisuals();
}

// ----------------------------------------------------------------------------
// Lifecycle: OnInit / OnShutdown
// ----------------------------------------------------------------------------
int HumorlessHalApp::OnInit( RTRT::Framework::AppContext & ioContext )
{
  if ( !ioContext._GpuDevice || !ioContext._GpuSwapchain )
  {
    std::cerr << "HumorlessHalApp::OnInit failed: missing GPU device/swapchain." << std::endl;
    return 1;
  }

  const RTRT::Gpu::Format scFmt = ioContext._GpuSwapchain->GetFormat();
  std::string err;

  ioContext.ReportInitProgress(0.10f, "Loading Humorless Hal configuration...");
  HalMovementConfig::LoadFromJsonFile(ResolveHalPath("Config/GameplayConfig.json"), _Config);
  _CombatDb.LoadWeaponsJson(ResolveHalPath("Config/Weapons.json"));
  _CombatDb.LoadPickupsJson(ResolveHalPath("Config/Pickups.json"));
  _EnemyDb.LoadEnemiesJson(ResolveHalPath("Config/Enemies.json"));

  ioContext.ReportInitProgress(0.20f, "Initializing GPU scene & deferred pipeline...");
  if ( !_GpuScene.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err) )
  {
    std::cerr << "HumorlessHalApp: GpuScene::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_RtAccel.Initialize(*ioContext._GpuDevice, &err) )
    std::cerr << "HumorlessHalApp: ray tracing unavailable: " << err << std::endl;

  if ( !_Deferred.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, scFmt, {}, true) )
  {
    std::cerr << "HumorlessHalApp: DeferredPipeline::Initialize failed: " << err << std::endl;
    return 1;
  }

  _Dlss.Initialize(*ioContext._GpuDevice);
  const auto & features = ioContext._GpuDevice->GetFeatures();
  _Metal = features._BackendApi == RTRT::Gpu::GpuBackendApi::Metal;
  _NativeRt = features._HasAccelerationStructure && _Deferred.HasHardwareRayPipelines();
  // Metal ray-query support alone does not establish a playable frame rate.
  _AutoRt = _NativeRt && ( !_Metal || features._DeviceName == "Apple M4" );
  _SavedGraphics = LoadGraphics(GraphicsPath());
  ApplyGraphics();
  if ( _Graphics._OutputSize._Width )
  {
    GLFWwindow * window = ioContext._Window.get();
    int width, height, fbWidth, fbHeight;
    glfwGetWindowSize(window, &width, &height);
    glfwGetFramebufferSize(window, &fbWidth, &fbHeight);
    if ( fbWidth > 0 && fbHeight > 0 )
      glfwSetWindowSize(window, int(std::lround(double(width) * _Graphics._OutputSize._Width / fbWidth)),
                                int(std::lround(double(height) * _Graphics._OutputSize._Height / fbHeight)));
  }
  {
    std::string skyErr;
    if ( !_SkyAtmosphere.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &skyErr) )
      std::cerr << "HumorlessHalApp: SkyAtmosphere::Initialize warning: " << skyErr << std::endl;
  }

  {
    std::string partErr;
    if ( !_Particles.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, RTRT::Render::ParticleSystem::kDefaultMaxParticles, &partErr) )
      std::cerr << "HumorlessHalApp: ParticleSystem::Initialize warning: " << partErr << std::endl;
  }

  {
    std::string decErr;
    if ( !_Decals.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, RTRT::Render::DecalSystem::kDefaultMaxDecals, &decErr) )
      std::cerr << "HumorlessHalApp: DecalSystem::Initialize warning: " << decErr << std::endl;
  }

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  {
    std::string ddErr;
    if ( !_DebugDraw.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, scFmt, &ddErr) )
      std::cerr << "HumorlessHalApp: DebugDrawPass::Initialize warning: " << ddErr << std::endl;
  }
  {
    std::string soErr;
    if ( !_SelectionOutline.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, scFmt, &soErr) )
      std::cerr << "HumorlessHalApp: SelectionOutlinePass::Initialize warning: " << soErr << std::endl;
  }
#endif

  ioContext.ReportInitProgress(0.75f, "Initializing audio, fonts & input...");
  _Audio.Initialize();
  RegisterProceduralAudio();
  LoadUiFonts();
  SetupDefaultInputBindings();

  if ( ioContext._Window )
    _Gamepad.SetDeviceSlot(0);

  RegisterHalSceneEditorInspectors(_EditorWorkspace.SceneEd());
  _EditorWorkspace.SceneEd().BindPhysicsWorld(&_Physics);
  _EditorWorkspace.SceneEd().BindFlowField(&_FlowField);
  _EditorWorkspace._ShowDockspace = false;

  ioContext.ReportInitProgress(0.85f, "Loading level...");
  if ( !LoadOrBuildWorld(_InitialWorldPath) )
    return 1;

  _EditorMode = false;
  _Paused     = false;
  UpdateCursorCapture(ioContext);
  return 0;
}

void HumorlessHalApp::OnShutdown( RTRT::Framework::AppContext & ioContext )
{
  if ( ioContext._GpuDevice && ioContext._GpuDevice->IsInitialized() )
    ioContext._GpuDevice->WaitIdle();

  if ( _SmokeFrameLimit && _BenchFrameMs.empty() )
    std::cerr << "BENCH: no eligible frames after warmup, target=" << _HordeBenchCount << std::endl;
  if ( !_BenchFrameMs.empty() )
  {
    std::sort(_BenchFrameMs.begin(), _BenchFrameMs.end());
    auto pct = [&]( float iP ) -> float {
      const size_t idx = std::min(_BenchFrameMs.size() - 1u, static_cast<size_t>(iP * static_cast<float>(_BenchFrameMs.size() - 1u)));
      return _BenchFrameMs[idx];
    };
    for ( const auto & [name, stats] : _PassTotals )
      std::cout << "GPU_PASS " << name << " mean_ms=" << stats._TotalMs / _BenchFrameMs.size()
                << " frames=" << stats._Frames << std::endl;
    std::cout << ( _HordeBenchCount ? "HORDE_BENCH: enemies=" : "SMOKE_BENCH: final_enemies=" )
              << ( _HordeBenchCount ? _HordeBenchCount : _EnemySys.CountAliveEnemies(_World) )
              << " frames=" << _BenchFrameMs.size()
              << " p50=" << pct(0.50f) << "ms"
              << " p95=" << pct(0.95f) << "ms"
              << " p99=" << pct(0.99f) << "ms" << std::endl;
  }

  _Audio.Shutdown();
  _Physics.Shutdown();
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  _SelectionOutline.Shutdown();
  _DebugDraw.Shutdown();
#endif
  _Decals.Shutdown();
  _Particles.Shutdown();
  _SkyAtmosphere.Shutdown();
  _Dlss.Shutdown();
  _Deferred.Shutdown();
  _RtAccel.Shutdown();
  _GpuScene.Shutdown();
}

// ----------------------------------------------------------------------------
// Input & Cursor Management
// ----------------------------------------------------------------------------
void HumorlessHalApp::UpdateCursorCapture( RTRT::Framework::AppContext & ioContext )
{
  if ( !ioContext._Window || ( _SmokeFrameLimit > 0u ) )
    return;

  const bool wantCapture = ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) && !IsGameOver() );
  if ( wantCapture != _CursorCaptured )
  {
    glfwSetInputMode(ioContext._Window.get(), GLFW_CURSOR, wantCapture ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    _CursorCaptured     = wantCapture;
    _SkipNextMouseDelta = true;
  }
}

void HumorlessHalApp::PollInputOnce( RTRT::Framework::AppContext & ioContext, float iDeltaTime )
{
  if ( _InputPolledThisFrame )
    return;
  _InputPolledThisFrame = true;

  if ( ioContext._Window )
    _Gamepad.Poll(iDeltaTime);

  _Input.PollGlfwWindow(ioContext._Window.get(), &_Gamepad, iDeltaTime);

  const bool playActive = ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) );
  if ( playActive && _CursorCaptured )
  {
    if ( _SkipNextMouseDelta )
    {
      _SkipNextMouseDelta = false;
    }
    else
    {
      const Vec2 mouseDelta = _Input.GetMouseDelta();
      _PendingLookYawRad   += mouseDelta.x * kDegToRad;
      _PendingLookPitchRad -= mouseDelta.y * kDegToRad;
    }

    if ( _Gamepad.IsConnected() )
    {
      const Vec2 rawStick(
        _Gamepad.GetAxis(GLFW_GAMEPAD_AXIS_RIGHT_X, 0.0f),
        _Gamepad.GetAxis(GLFW_GAMEPAD_AXIS_RIGHT_Y, 0.0f));
      const Vec2 stick = RTRT::Framework::InputActionMap::ApplyRadialDeadzone(rawStick, 0.16f, 1.8f);
      const float stickSpeedRad = 2.6f;
      _PendingLookYawRad   += stick.x * stickSpeedRad * iDeltaTime;
      _PendingLookPitchRad -= stick.y * stickSpeedRad * iDeltaTime;
    }
  }
}

// ----------------------------------------------------------------------------
// Fixed Simulation Tick (60 Hz)
// ----------------------------------------------------------------------------
void HumorlessHalApp::OnFixedUpdate( RTRT::Framework::AppContext & ioContext, float iFixedDt )
{
  PollInputOnce(ioContext, std::max(iFixedDt, _LastDeltaTime));

  const bool piePlaying = _EditorWorkspace.History().IsPlaying();
  const bool playActive = ( !_Paused && ( !_EditorMode || piePlaying ) );
  if ( !playActive )
  {
    _PendingLookYawRad   = 0.0f;
    _PendingLookPitchRad = 0.0f;
    _PendingWeaponSlot   = -1;
    _PendingWeaponCycle  = 0;
    return;
  }

  _World.SnapshotPreviousTransforms();

  if ( _Input.IsActionPressed("Respawn") )
    RespawnAtDefaultSpawn();

  if ( IsGameOver() || ( _MapPreset == "colonnade" && _Colonnade.Complete() ) )
  {
    _PendingLookYawRad = _PendingLookPitchRad = 0.0f;
    _PendingWeaponSlot = -1;
    _PendingWeaponCycle = 0;
    _AudioDirector.Update(_Audio, iFixedDt);
    _Audio.Update(iFixedDt);
    return;
  }

  HalMoveInput move;
  move._MoveForward           = _Input.GetAxis("MoveForward");
  move._MoveRight             = _Input.GetAxis("MoveRight");
  move._LookDeltaYawRad       = _PendingLookYawRad;
  move._LookDeltaPitchRad     = _PendingLookPitchRad;
  move._JumpPressed           = _Input.ConsumeBufferedActionPress("Jump");
  move._JumpHeld              = _Input.IsActionDown("Jump");
  move._CrouchHeld            = _Input.IsActionDown("Crouch");
  move._WalkHeld              = _Input.IsActionDown("Walk");
  move._TestRocketJumpPressed = ( _MapPreset == "gym" ) && _Input.ConsumeBufferedActionPress("TestRocketJump");

  if ( _StressSeconds )
  {
    move = {};
    move._LookDeltaYawRad = iFixedDt * ( 2.0f * kPi / 12.0f );
    if ( auto * vit = _World.GetComponent<HalVitalityComponent>(_PlayerEntity) )
      vit->_Health = 100000.0f;
  }

  _PendingLookYawRad   = 0.0f;
  _PendingLookPitchRad = 0.0f;

  bool jumped       = false;
  bool landed       = false;
  bool rocketJumped = false;
  _PlayerController.FixedTick(iFixedDt, move, _Config, _World, _Physics, _PlayerEntity, &jumped, &landed, &rocketJumped);

  if ( jumped ) _AudioDirector.PlaySfx2D(_Audio, "sfx_jump", 0.72f, 1.0f);
  if ( landed )
  {
    const auto * lp = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
    const float dropH = lp ? lp->_LastDropHeight : 0.0f;
    const float landVol = std::clamp(0.48f + dropH * 0.08f, 0.48f, 0.90f);
    _AudioDirector.PlaySfx2D(_Audio, "sfx_land", landVol, 1.0f);
  }
  if ( rocketJumped ) _AudioDirector.PlaySfx2D(_Audio, "sfx_rocket_jump", 0.88f, 1.0f);

  // Combat & Arsenal systems
  if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
  {
    const Vec3 eyePos = _PlayerController.GetEyePosition(*player);
    const Vec3 fwd    = _PlayerController.GetLookForward(*player);
    const Vec3 right  = _PlayerController.GetLookRight(*player);
    const Vec3 up     = _PlayerController.GetLookUp(*player);
    _Audio.UpdateListener(eyePos, fwd, up, player->_Velocity);

    HalWeaponInput wepIn;
    wepIn._FireHeld           = _StressSeconds || ( _CursorCaptured && _Input.IsActionDown("Fire") );
    wepIn._FirePressed        = _CursorCaptured && _Input.IsActionPressed("Fire");
    wepIn._SelectSlot         = _PendingWeaponSlot;
    wepIn._CycleDelta         = _PendingWeaponCycle;
    wepIn._QuickSwitchPressed = _Input.IsActionPressed("QuickSwitch");

    _PendingWeaponSlot  = -1;
    _PendingWeaponCycle = 0;

    _WeaponSys.FixedTick(
      iFixedDt, wepIn, _CombatDb, _DamageSys, _PlayerEntity,
      eyePos, fwd, right, up, _World, _Assets, _Physics, &_Feedback);

    if ( ( _MapPreset == "range" || _MapPreset == "colonnade" ) && !_RangeHeavyCalloutPlayed )
    {
      if ( const auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
      {
        if ( static_cast<uint8_t>(inv->_PendingWeapon) >= static_cast<uint8_t>(HalWeaponId::Minigun) )
        {
          _RangeHeavyCalloutPlayed = true;
          _AudioDirector.TriggerVoiceLine(_Audio, "vox_heavy_weapon", 0.20f);
        }
      }
    }
  }

  // 15 Hz FlowField solve toward Hal
  if ( _FlowField.IsValid() && ( ( _FlowSolveCounter++ % 4u ) == 0u ) )
  {
    if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
      _FlowField.SolveToTarget(player->_Position);
  }

  _GateSys.FixedTick(iFixedDt, _World, _Physics);
  if ( !_StressSeconds )
    _WaveDirector.FixedTick(iFixedDt, _EnemyDb, _EnemySys, _GateSys, _PlayerEntity, _World, _Assets, _Physics, &_Feedback);
  _EnemySys.FixedTick(iFixedDt, _EnemyDb, _Config, _DamageSys, _PlayerEntity, _FlowField, _World, _Assets, _Physics, &_Feedback);

  _ProjectileSys.FixedTick(iFixedDt, _Config, _DamageSys, _World, _Physics, &_Feedback);
  if ( _StressSeconds )
    _WaveDirector.FixedTick(iFixedDt, _EnemyDb, _EnemySys, _GateSys, _PlayerEntity, _World, _Assets, _Physics, &_Feedback);
  _DamageSys.TickVitalityAndDummies(iFixedDt, _World, &_Physics);
  _PickupSys.FixedTick(iFixedDt, _CombatDb, _WeaponSys, _PlayerEntity, _World, _Assets, &_Feedback);
  if ( _MapPreset == "colonnade" )
    _Colonnade.Tick(_PlayerEntity, _World, _WaveDirector, _WeaponSys, _CombatDb, _Feedback, _TotalKills, _TotalScore);
  UpdateKitingTrackAndStations(iFixedDt);

  // Peace / War / Climax music crossfade via HalAudioDirector
  _ActiveMusicState = _WaveDirector.GetMusicState();
  _AudioDirector.SyncMusic(_Audio, _MapPreset, _ActiveMusicState, _Paused, _EditorMode && !piePlaying);

  FlushCombatFeedback(iFixedDt);

  _Physics.Step(iFixedDt, 1);
  _Decals.Update(iFixedDt);
  _Particles.Step(iFixedDt);
  _AudioDirector.Update(_Audio, iFixedDt);
  _Audio.Update(iFixedDt);
}

void HumorlessHalApp::UpdateKitingTrackAndStations( float iFixedDt )
{
  const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
  if ( !player )
    return;

  if ( _LapActive )
    _CurrentLapSec += iFixedDt;

  _ActiveStationTitle.clear();
  _ActiveStationHint.clear();
  if ( const auto * stations = _World.TryGetPool<HalGymStationComponent>() )
  {
    const auto & handles = stations->Handles();
    const auto & data    = stations->Data();
    float bestDistSq = 1e30f;
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const auto * tr = _World.GetTransform(handles[i]);
      if ( !tr )
        continue;
      const Vec3 stPos = Vec3(tr->_WorldMatrix[3]);
      const Vec2 d(player->_Position.x - stPos.x, player->_Position.z - stPos.z);
      const float r = data[i]._TriggerRadius;
      const float dSq = d.x * d.x + d.y * d.y;
      if ( ( dSq <= r * r ) && ( dSq < bestDistSq ) )
      {
        bestDistSq = dSq;
        _ActiveStationTitle = data[i]._Title;
        _ActiveStationHint  = data[i]._Hint;
      }
    }
  }
  if ( !_ActiveStationTitle.empty() && ( _ActiveStationTitle != _PrevStationTitle ) )
    _AudioDirector.PlaySfx2D(_Audio, "sfx_codex_open", 0.58f, 1.0f);
  _PrevStationTitle = _ActiveStationTitle;

  if ( _TotalCheckpoints == 0u )
    return;

  if ( const auto * cps = _World.TryGetPool<HalKitingCheckpointComponent>() )
  {
    const auto & handles = cps->Handles();
    const auto & data    = cps->Data();
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      if ( data[i]._OrderIndex != _NextCheckpointIdx )
        continue;
      const auto * tr = _World.GetTransform(handles[i]);
      if ( !tr )
        continue;
      const Vec3 cpPos = Vec3(tr->_WorldMatrix[3]);
      const Vec2 d(player->_Position.x - cpPos.x, player->_Position.z - cpPos.z);
      const float r = data[i]._Radius;
      if ( ( d.x * d.x + d.y * d.y ) <= ( r * r ) )
      {
        _AudioDirector.PlaySfx2D(_Audio, "sfx_checkpoint", 0.78f, 1.0f + 0.04f * static_cast<float>(_NextCheckpointIdx));
        if ( _NextCheckpointIdx == 0u )
        {
          if ( _LapActive )
          {
            _LastLapSec = _CurrentLapSec;
            if ( ( _BestLapSec <= 0.0f ) || ( _LastLapSec < _BestLapSec ) )
              _BestLapSec = _LastLapSec;
          }
          _LapActive     = true;
          _CurrentLapSec = 0.0f;
        }
        _NextCheckpointIdx = ( _NextCheckpointIdx + 1u ) % _TotalCheckpoints;
        UpdateCheckpointVisuals();
        break;
      }
    }
  }
}

void HumorlessHalApp::UpdateCheckpointVisuals()
{
  const auto * cps = _World.TryGetPool<HalKitingCheckpointComponent>();
  if ( !cps || cps->Empty() )
    return;

  const RTRT::Core::MaterialHandle matNext =
    RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(_Assets, Vec3(1.00f, 0.82f, 0.15f), 0.5f, 1.0f);
  const RTRT::Core::MaterialHandle matPassed =
    RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(_Assets, Vec3(0.18f, 0.82f, 0.98f), 0.5f, 1.0f);
  const RTRT::Core::MaterialHandle matUpcoming =
    RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(_Assets, Vec3(0.141f, 0.788f, 0.478f), 0.5f, 1.0f);

  const auto & handles = cps->Handles();
  const auto & data    = cps->Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    auto * rend = _World.GetRenderable(handles[i]);
    if ( !rend )
      continue;

    const uint32_t order = data[i]._OrderIndex;
    const bool isNext = ( order == _NextCheckpointIdx );
    const bool isPassed = _LapActive &&
      ( ( _NextCheckpointIdx == 0u ) ? ( order > 0u ) : ( order < _NextCheckpointIdx ) );

    const RTRT::Core::MaterialHandle targetMat = isNext ? matNext : ( isPassed ? matPassed : matUpcoming );
    if ( targetMat.IsValid() && ( rend->_Material != targetMat ) )
    {
      rend->_Material = targetMat;
      _World.MarkRenderableDirty(handles[i]);
    }
  }
}

// ----------------------------------------------------------------------------
// Per-Frame Update
// ----------------------------------------------------------------------------
void HumorlessHalApp::UpdateEditorFreeCamera( RTRT::Framework::AppContext & ioContext, float iDeltaTime )
{
  if ( !_EditorMode || _EditorWorkspace.History().IsPlaying() || !ioContext._Window )
  {
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
    _EditorFreeCamDragging = false;
#endif
    return;
  }

  const bool rmbDown = ( glfwGetMouseButton(ioContext._Window.get(), GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS );
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  if ( !rmbDown )
  {
    _EditorFreeCamDragging = false;
    return;
  }
  if ( !_EditorFreeCamDragging )
  {
    if ( ImGui::GetIO().WantCaptureMouse )
      return;
    _EditorFreeCamDragging = true;
  }
#else
  if ( !rmbDown )
    return;
#endif

  const Vec2 md = _Input.GetMouseDelta();
  _EditorCamYawRad   += md.x * kDegToRad;
  _EditorCamPitchRad  = std::clamp(_EditorCamPitchRad - md.y * kDegToRad, -1.5f, 1.5f);

  Vec3 fwd, right, up;
  BuildEditorFreeCamBasis(_EditorCamYawRad, _EditorCamPitchRad, fwd, right, up);
  const float speed = 18.0f * ( ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ) ? 2.5f : 1.0f );
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_W) == GLFW_PRESS ) _EditorCamPos += fwd * speed * iDeltaTime;
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_S) == GLFW_PRESS ) _EditorCamPos -= fwd * speed * iDeltaTime;
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_D) == GLFW_PRESS ) _EditorCamPos += right * speed * iDeltaTime;
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_A) == GLFW_PRESS ) _EditorCamPos -= right * speed * iDeltaTime;
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_E) == GLFW_PRESS ) _EditorCamPos += Vec3(0.0f, 1.0f, 0.0f) * speed * iDeltaTime;
  if ( glfwGetKey(ioContext._Window.get(), GLFW_KEY_Q) == GLFW_PRESS ) _EditorCamPos -= Vec3(0.0f, 1.0f, 0.0f) * speed * iDeltaTime;
}

void HumorlessHalApp::OnUpdate( RTRT::Framework::AppContext & ioContext, float iDeltaTime )
{
  _LastDeltaTime = std::max(1e-4f, iDeltaTime);
  PollInputOnce(ioContext, _LastDeltaTime);

  _HitmarkerTimer   = std::max(0.0f, _HitmarkerTimer - _LastDeltaTime);
  _DamagePulse      = std::max(0.0f, _DamagePulse - _LastDeltaTime / 0.45f);
  _PickupToastTimer = std::max(0.0f, _PickupToastTimer - _LastDeltaTime);

  const ImGuiIO & io = ImGui::GetIO();
  if ( !io.WantTextInput )
  {
    // Weapon slot keys [1..6] & scroll wheel during active play
    if ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) && !IsGameOver() )
    {
      for ( int k = 0; k < 6; ++k )
      {
        if ( ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + k), false) )
          _PendingWeaponSlot = k;
      }
      if ( !io.WantCaptureMouse && ( std::fabs(io.MouseWheel) > 0.1f ) )
        _PendingWeaponCycle = ( io.MouseWheel > 0.0f ) ? -1 : 1;
    }

#if !defined(HAL_COLONNADE_PLAYTEST) && ( !defined(RTRT_SHIPPING) || !RTRT_SHIPPING )
    if ( ImGui::IsKeyPressed(ImGuiKey_F1, false) )
    {
      _EditorMode = !_EditorMode;
      _Paused     = false;
      _EditorWorkspace._ShowSceneEditor = _EditorMode;
      _EditorWorkspace._ShowDockspace   = _EditorMode;
      _EditorWorkspace.SceneEd().SetShowGreyboxPalette(_EditorMode);
      if ( _EditorMode )
      {
        if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
        {
          _EditorCamPos      = _PlayerController.GetEyePosition(*player) + Vec3(0.0f, 2.0f, 4.0f);
          _EditorCamYawRad   = player->_YawRad;
          _EditorCamPitchRad = std::clamp(player->_PitchRad - 0.15f, -1.4f, 1.4f);
        }
      }
      UpdateCursorCapture(ioContext);
    }
#endif

    if ( ImGui::IsKeyPressed(ImGuiKey_Escape, false) )
    {
      if ( _EditorMode && !_EditorWorkspace.History().IsPlaying() )
      {
        _EditorMode = false;
        _EditorWorkspace._ShowSceneEditor = false;
        _EditorWorkspace._ShowDockspace   = false;
        _EditorWorkspace.SceneEd().SetShowGreyboxPalette(false);
      }
      else
      {
        _Paused = !_Paused;
        _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.68f, 1.0f);
      }
      UpdateCursorCapture(ioContext);
    }
  }

  const bool pieNow = _EditorWorkspace.History().IsPlaying();
  if ( pieNow != _PrevPiePlaying )
  {
    _PrevPiePlaying = pieNow;
    _EditorWorkspace._ShowDockspace = ( _EditorMode && !pieNow );
    SyncPhysicsAndSpawnPlayer();
  _PickupSys.BindPickupVisuals(_World, _Assets);
  _World.UpdateTransformHierarchy();
    UpdateCursorCapture(ioContext);
  }
  _EditorWorkspace._ShowDockspace = ( _EditorMode && !pieNow );

  const bool playActive = ( !_Paused && ( !_EditorMode || pieNow ) );
  if ( !playActive )
  {
    _AudioDirector.SyncMusic(_Audio, _MapPreset, _WaveDirector.GetMusicState(), _Paused, _EditorMode && !pieNow);
    _AudioDirector.Update(_Audio, _LastDeltaTime);
    _Audio.Update(_LastDeltaTime);
  }

  // Wind and twinkle use elapsed play time. Leave the authored sun and moon fixed.
  if ( playActive && !_World.SkyAtmospheres().Empty() )
  {
    auto * sky = _World.GetSkyAtmosphere(_World.SkyAtmospheres().Handles()[0]);
    RTRT::AdvanceSkyAnimation(sky->_Settings, _LastDeltaTime);
  }

  UpdateEditorFreeCamera(ioContext, _LastDeltaTime);

  // Sync 1st-person view weapon silhouettes & drive animation LOD + GPU compute skinning
  Vec3 viewerPos = _EditorCamPos;
  if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
  {
    if ( !_EditorMode || pieNow )
      viewerPos = _PlayerController.GetEyePosition(*player);

    if ( const auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
    {
      const bool showViewWep = ( !_EditorMode || pieNow );
      _ViewWeapons.Update(
        _LastDeltaTime, showViewWep, *inv,
        _PlayerController.GetEyePosition(*player),
        _PlayerController.GetLookForward(*player),
        _PlayerController.GetLookRight(*player),
        _PlayerController.GetLookUp(*player),
        player->_LastHorizontalSpeed,
        player->_Grounded,
        _World,
        _Assets);
    }
  }

  _EnemySys.UpdateVisualLod(_World, _Assets, viewerPos, _Config._DefaultFovDeg, _EffectivePreset);
  if ( playActive )
    _World.UpdateAnimationsLod(_LastDeltaTime, _Assets, viewerPos, _PrevViewProjValid ? &_PrevViewProj : nullptr);
  if ( const auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
    _ViewWeapons.PostAnimationTick(*inv, _World);
  _World.UpdateTransformHierarchy();
  _World.UpdateLodGroups(viewerPos);
  if ( !_World.SkinInstances().Empty() )
    _World.UpdateSkinning(_Assets, false);

  RTRT::Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);
  const auto blur = ResolveObjectBlur(_EffectivePreset, _Graphics._Settings._ObjectBlur);
  if ( playActive && blur._Pairs )
  {
    pkt._MotionDeltaSeconds = _LastDeltaTime;
    pkt._MotionViewer = viewerPos;
    pkt._MotionRange = blur._Range;
    pkt._MotionHysteresis = blur._Hysteresis;
    pkt._CompactVelocity = blur._Compact;
  }
  // Shadow, GI and reflection rays trace bit 0. Keep first-person rigs and other non-casters out of those rays.
  for ( auto & instance : pkt._UpdatedInstances )
    if ( !instance._CastShadow )
    {
      instance._RayTraceMask &= ~1u;
      instance._ViewModelFill = instance._Visible && _ViewWeapons.Contains(instance._Entity);
    }
  _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
  if ( !pkt._DirtyMeshes.empty() || !pkt._RemovedMeshes.empty() )
    _InvalidateSunCache = true;

  if ( _EffectivePreset == Preset::Low || ( !_Graphics._Shadows && !_GiSamples ) )
    _RtSceneReady = false;
  else if ( _RtAccel.IsInitialized() && ( !_RtSceneReady || pkt.HasGeometryOrInstanceChanges() ) )
  {
    const bool rebuild = !_RtSceneReady || !pkt._DirtyMeshes.empty() || !pkt._RemovedMeshes.empty();
    std::string err;
    _RtSceneReady = rebuild ? _RtAccel.Build(_GpuScene, &err, true)
                                : _RtAccel.UpdateTlas(_GpuScene, &err);
    if ( !_RtSceneReady )
    {
      std::cerr << "HumorlessHalApp: disabling ray tracing: " << err << std::endl;
      _RtAccel.Shutdown();
      ApplyGraphics();
    }
  }

  RTRT::Framework::TelemetryCounters counters;
  counters._VisibleInstances = _Deferred.GetLastVisibleInstanceCount();
  counters._CulledInstances  = _Deferred.GetLastCulledInstanceCount();
  counters._ActiveParticles  = _Particles.ActiveParticleCount();
  counters._ActiveDecals     = _Decals.ActiveDecalCount();
  const RTRT::AudioStats aStats = _Audio.GetStats();
  counters._ActiveVoices = aStats._ActiveVoices;
  counters._StolenVoices = aStats._StolenVoicesTotal;
  _EditorWorkspace.Telemetry().SetCounters(counters);
  _InputPolledThisFrame = false;

  ++_PresentedFrames;
  if ( ( _SmokeFrameLimit > 0u ) && ( _PresentedFrames >= _SmokeFrameLimit ) )
    ioContext._ShouldQuit = true;
}

// ----------------------------------------------------------------------------
// UI & Vector Combat HUD (GDD Section 9.1)
// ----------------------------------------------------------------------------
void HumorlessHalApp::DrawCombatHud( const RTRT::Framework::AppContext & iContext, const Mat4x4 & iViewProj )
{
  const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
  if ( !player )
    return;

  ImDrawList * dl = ImGui::GetForegroundDrawList();
  const ImGuiViewport * mainVp = ImGui::GetMainViewport();
  const ImVec2 vpSize = ( mainVp && ( mainVp->Size.x > 0.0f ) && ( mainVp->Size.y > 0.0f ) )
    ? mainVp->Size
    : ImGui::GetIO().DisplaySize;
  const float w = std::max(1.0f, vpSize.x);
  const float h = std::max(1.0f, vpSize.y);
  const ImVec2 center(w * 0.5f, h * 0.5f);
  const float resScale  = std::clamp(std::min(w / 1280.0f, h / 720.0f), 0.90f, 2.0f);
  const float fontScale = GetHudFontScaleFactor(_HudFontPreset);
  const float uiScale   = ( fontScale * 0.5f ) * resScale;

  ImFont * bodyFont    = _HudBodyFont ? _HudBodyFont : ImGui::GetFont();
  ImFont * displayFont = _HudDisplayFont ? _HudDisplayFont : bodyFont;
  const float bodySz   = 23.0f * uiScale;
  const float smallSz  = 21.0f * uiScale;
  const float bannerSz = 30.0f * uiScale;
  const float subSz    = 30.0f * uiScale;

  // Fade inward from the edges, leaving the aiming area clear.
  if ( _DamagePulse > 0.0f && !_Paused && !IsGameOver() )
  {
    const float edge = std::min(w, h) * 0.19f;
    const ImU32 red = IM_COL32(235, 16, 8, int(255 * _DamageStrength * _DamagePulse));
    const ImU32 clear = IM_COL32(235, 16, 8, 0);
    dl->AddRectFilledMultiColor({0, 0}, {w, edge}, red, red, clear, clear);
    dl->AddRectFilledMultiColor({0, h - edge}, {w, h}, clear, clear, red, red);
    dl->AddRectFilledMultiColor({0, 0}, {edge, h}, red, clear, clear, red);
    dl->AddRectFilledMultiColor({w - edge, 0}, {w, h}, clear, red, red, clear);

    if ( _HasDamageChevron )
    {
      const float angle = _DamageChevronAng - player->_YawRad;
      const float x = std::sin(angle) * resScale;
      const float y = -std::cos(angle) * resScale;
      auto point = [&]( float radius, float side ) {
        return ImVec2(center.x + radius * x - side * y, center.y + radius * y + side * x);
      };
      const ImVec2 marks[] = { point(74, -22), point(86, 0), point(74, 22) };
      const int alpha = int(255 * std::min(1.0f, _DamagePulse * 2.0f));
      dl->AddPolyline(marks, 3, IM_COL32(52, 5, 0, alpha), 10.0f * resScale);
      dl->AddPolyline(marks, 3, IM_COL32(255, 54, 28, alpha), 6.0f * resScale);
    }
  }

  // Center crosshair + hitmarker X-ticks
  if ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) )
  {
    const ImU32 crossCol = IM_COL32(255, 255, 255, 220);
    const ImU32 shadowCol = IM_COL32(0, 0, 0, 145);
    dl->AddLine(ImVec2(center.x - 9.0f, center.y), ImVec2(center.x - 3.0f, center.y), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x + 3.0f, center.y), ImVec2(center.x + 9.0f, center.y), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x, center.y - 9.0f), ImVec2(center.x, center.y - 3.0f), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x, center.y + 3.0f), ImVec2(center.x, center.y + 9.0f), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x - 8.0f, center.y), ImVec2(center.x - 3.0f, center.y), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x + 3.0f, center.y), ImVec2(center.x + 8.0f, center.y), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x, center.y - 8.0f), ImVec2(center.x, center.y - 3.0f), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x, center.y + 3.0f), ImVec2(center.x, center.y + 8.0f), crossCol, 1.5f);
    dl->AddCircleFilled(center, 1.8f, IM_COL32(43, 196, 217, 255));

    if ( _HitmarkerTimer > 0.0f )
    {
      const ImU32 hmCol = _HitmarkerKill ? IM_COL32(255, 70, 50, 255) : IM_COL32(255, 240, 120, 255);
      const float r0 = 5.0f;
      const float r1 = _HitmarkerKill ? 14.0f : 11.0f;
      dl->AddLine(ImVec2(center.x - r1, center.y - r1), ImVec2(center.x - r0, center.y - r0), hmCol, 2.2f);
      dl->AddLine(ImVec2(center.x + r0, center.y - r0), ImVec2(center.x + r1, center.y - r1), hmCol, 2.2f);
      dl->AddLine(ImVec2(center.x - r1, center.y + r1), ImVec2(center.x - r0, center.y + r0), hmCol, 2.2f);
      dl->AddLine(ImVec2(center.x + r0, center.y + r0), ImVec2(center.x + r1, center.y + r1), hmCol, 2.2f);
    }
  }

  // Projected 3D Target Dummy readouts (HP / AR / DPS / STAGGER / GIBBED)
  if ( const auto * dummies = _World.TryGetPool<HalTargetDummyComponent>() )
  {
    const auto & handles = dummies->Handles();
    const auto & data    = dummies->Data();
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const RTRT::Core::EntityHandle ent = handles[i];
      const auto * tr  = _World.GetTransform(ent);
      const auto * vit = _World.GetComponent<HalVitalityComponent>(ent);
      if ( !tr || !vit )
        continue;

      const Vec3 worldTop = Vec3(tr->_WorldMatrix[3]) + Vec3(0.0f, 1.45f, 0.0f);
      if ( glm::length(worldTop - player->_Position) > 68.0f )
        continue;

      const Vec4 clip = iViewProj * Vec4(worldTop, 1.0f);
      if ( clip.w <= 0.1f )
        continue;
      const Vec3 ndc = Vec3(clip) / clip.w;
      if ( ( ndc.x < -1.0f ) || ( ndc.x > 1.0f ) || ( ndc.y < -1.0f ) || ( ndc.y > 1.0f ) )
        continue;

      const float sx = ( ndc.x * 0.5f + 0.5f ) * w;
      const float sy = ( ndc.y * 0.5f + 0.5f ) * h; // Vulkan proj already Y-flipped!

      char labelBuf[96];
      if ( vit->_Dead )
        std::snprintf(labelBuf, sizeof(labelBuf), "%s [%.1fs]", data[i]._LastHitGibbed ? "GIBBED!" : "DEAD", data[i]._RespawnTimer);
      else if ( vit->_Armor > 0.0f )
        std::snprintf(labelBuf, sizeof(labelBuf), "HP %.0f | AR %.0f", vit->_Health, vit->_Armor);
      else
        std::snprintf(labelBuf, sizeof(labelBuf), "HP %.0f", vit->_Health);

      const ImVec2 ts = bodyFont->CalcTextSizeA(bodySz, 10000.0f, 0.0f, labelBuf);
      const float padX = 10.0f * uiScale;
      const float padY = 5.0f * uiScale;
      dl->AddRectFilled(ImVec2(sx - ts.x * 0.5f - padX, sy - ts.y * 0.5f - padY),
                        ImVec2(sx + ts.x * 0.5f + padX, sy + ts.y * 0.5f + padY),
                        IM_COL32(12, 16, 22, 195), 5.0f * uiScale);
      dl->AddText(bodyFont, bodySz, ImVec2(sx - ts.x * 0.5f, sy - ts.y * 0.5f),
                  vit->_Dead ? IM_COL32(255, 110, 80, 255) : IM_COL32(240, 244, 250, 255),
                  labelBuf);

      if ( ( data[i]._DisplayDps > 1.0f ) || ( vit->_StaggerTimer > 0.0f ) )
      {
        char subBuf[64];
        if ( vit->_StaggerTimer > 0.0f )
          std::snprintf(subBuf, sizeof(subBuf), "STAGGER  DPS %.0f", data[i]._DisplayDps);
        else
          std::snprintf(subBuf, sizeof(subBuf), "DPS %.0f (LAST %.0f)", data[i]._DisplayDps, data[i]._LastHitDamage);
        const ImVec2 sts = bodyFont->CalcTextSizeA(smallSz, 10000.0f, 0.0f, subBuf);
        dl->AddText(bodyFont, smallSz, ImVec2(sx - sts.x * 0.5f, sy + ts.y * 0.5f + padY + 3.0f * uiScale), IM_COL32(255, 212, 85, 255), subBuf);
      }
    }
  }

  // Bottom-Left: Health / Armor (100/200 Overcharge) + Speed telemetry
  const float cardMargin = 20.0f * uiScale;
  const float cardH      = 184.0f * uiScale;
  const float cardPad    = 16.0f * uiScale;
  const float rounding   = 8.0f * uiScale;
  const float borderW    = 1.5f * uiScale;
  const uint32_t cardBg  = IM_COL32(16, 20, 28, 212);

  const ImVec2 cardMin(cardMargin, h - cardMargin - cardH);
  const ImVec2 cardMax(cardMargin + 520.0f * uiScale, h - cardMargin);
  dl->AddRectFilled(cardMin, cardMax, cardBg, rounding);
  dl->AddRect(cardMin, cardMax, IM_COL32(43, 196, 217, 185), rounding, 0, borderW);

  float hpVal = 100.0f, arVal = 0.0f;
  if ( const auto * vit = _World.GetComponent<HalVitalityComponent>(_PlayerEntity) )
  {
    hpVal = std::max(0.0f, vit->_Health);
    arVal = std::max(0.0f, vit->_Armor);
  }

  const ImU32 hpCol = ( hpVal > 100.0f ) ? IM_COL32(60, 230, 255, 255)
    : ( ( hpVal <= 25.0f ) ? IM_COL32(255, 70, 60, 255) : IM_COL32(95, 240, 145, 255) );
  const ImU32 arCol = ( arVal > 100.0f ) ? IM_COL32(255, 215, 75, 255) : IM_COL32(85, 190, 255, 255);

  const float vitIconSz = 36.0f * uiScale;
  const float vitDispSz = 46.0f * uiScale;
  char hpBuf[32], arBuf[32];
  std::snprintf(hpBuf, sizeof(hpBuf), "%.0f HP", hpVal);
  std::snprintf(arBuf, sizeof(arBuf), "%.0f AR", arVal);

  DrawVitalityIcon(dl, HalVitalityIcon::Health,
                   Vec2(cardMin.x + cardPad, cardMin.y + 15.0f * uiScale),
                   Vec2(cardMin.x + cardPad + vitIconSz, cardMin.y + 15.0f * uiScale + vitIconSz),
                   hpCol, 0u, cardBg);
  dl->AddText(displayFont, vitDispSz, ImVec2(cardMin.x + cardPad + 44.0f * uiScale, cardMin.y + 10.0f * uiScale), hpCol, hpBuf);

  const ImVec2 arSz = displayFont->CalcTextSizeA(vitDispSz, 10000.0f, 0.0f, arBuf);
  const float arTextX = cardMax.x - cardPad - arSz.x;
  dl->AddText(displayFont, vitDispSz, ImVec2(arTextX, cardMin.y + 10.0f * uiScale), arCol, arBuf);
  DrawVitalityIcon(dl, HalVitalityIcon::Armor,
                   Vec2(arTextX - 42.0f * uiScale, cardMin.y + 15.0f * uiScale),
                   Vec2(arTextX - 6.0f * uiScale, cardMin.y + 15.0f * uiScale + vitIconSz),
                   arCol, 0u, cardBg);

  char spdBuf[96];
  std::snprintf(spdBuf, sizeof(spdBuf), "SPD %4.1f | APEX %.2f | DROP %.1f",
                player->_LastHorizontalSpeed, player->_LastJumpApexGain, player->_LastDropHeight);
  dl->AddText(bodyFont, bodySz, ImVec2(cardMin.x + cardPad, cardMin.y + 76.0f * uiScale), IM_COL32(210, 220, 234, 255), spdBuf);

  const float barFrac = std::clamp(player->_LastHorizontalSpeed / std::max(1.0f, _Config._MaxGroundSpeed), 0.0f, 1.35f);
  const ImVec2 barMin(cardMin.x + cardPad, cardMin.y + 112.0f * uiScale);
  const ImVec2 barMax(cardMax.x - cardPad, cardMin.y + 124.0f * uiScale);
  dl->AddRectFilled(barMin, barMax, IM_COL32(34, 42, 56, 225), 4.0f * uiScale);
  dl->AddRectFilled(barMin, ImVec2(barMin.x + ( barMax.x - barMin.x ) * std::min(1.0f, barFrac), barMax.y), IM_COL32(43, 196, 217, 255), 4.0f * uiScale);

  char fpsBuf[64];
  const char * mapLabel = ( _MapPreset == "colonnade" ) ? "THE SUNLIT COLONNADE"
    : ( _MapPreset == "range" ) ? "FIRING RANGE"
    : ( ( _MapPreset == "crucible" ) ? "ARENA CRUCIBLE" : "MOVEMENT GYM" );
  std::snprintf(fpsBuf, sizeof(fpsBuf), "FPS %.0f | FOV %.0f | %s",
                1.0f / std::max(1e-4f, _LastDeltaTime), _Config._DefaultFovDeg, mapLabel);
  dl->AddText(bodyFont, smallSz, ImVec2(cardMin.x + cardPad, cardMin.y + 136.0f * uiScale), IM_COL32(165, 180, 200, 255), fpsBuf);

  // Bottom-Right: Active Weapon, Vector Silhouettes, Reserve Ammo & 5-Pool Bar Strip
  if ( const auto * inv = _World.GetComponent<HalWeaponInventoryComponent>(_PlayerEntity) )
  {
    const HalWeaponDef & def = _CombatDb.GetWeapon(inv->_ActiveWeapon);
    const bool dualPistolsActive = ( def._Id == HalWeaponId::Pistol ) && inv->_DualPistols;
    const std::string & wepName = dualPistolsActive ? def._DualDisplayName : def._DisplayName;

    const ImVec2 wMin(w - cardMargin - 620.0f * uiScale, h - cardMargin - cardH);
    const ImVec2 wMax(w - cardMargin, h - cardMargin);
    dl->AddRectFilled(wMin, wMax, cardBg, rounding);
    dl->AddRect(wMin, wMax, IM_COL32(217, 138, 43, 195), rounding, 0, borderW);

    // Header Row: Active weapon vector icon + name + reserve ammo icon & count
    DrawWeaponIcon(dl, def._Id, dualPistolsActive,
                   Vec2(wMin.x + cardPad, wMin.y + 10.0f * uiScale),
                   Vec2(wMin.x + cardPad + 86.0f * uiScale, wMin.y + 50.0f * uiScale),
                   IM_COL32(255, 206, 95, 255), 0u, cardBg);

    char ammoBuf[32];
    const bool isFiniteAmmo = ( def._AmmoPool != HalAmmoPool::Infinite );
    const int32_t activeAmmoVal = isFiniteAmmo ? inv->_Ammo[static_cast<size_t>(def._AmmoPool)] : 0;
    if ( !isFiniteAmmo )
      std::snprintf(ammoBuf, sizeof(ammoBuf), "INF");
    else
      std::snprintf(ammoBuf, sizeof(ammoBuf), "%d", activeAmmoVal);

    const float headerAmmoSz = 50.0f * uiScale;
    const ImVec2 as = displayFont->CalcTextSizeA(headerAmmoSz, 10000.0f, 0.0f, ammoBuf);
    const uint32_t activeAmmoCol = ( isFiniteAmmo && ( activeAmmoVal == 0 ) )
      ? IM_COL32(255, 80, 65, 255)
      : IM_COL32(250, 205, 95, 255);
    const float ammoTextX    = wMax.x - as.x - cardPad;
    const float ammoIconSz   = 28.0f * uiScale;
    const float ammoIconMinX = ammoTextX - 34.0f * uiScale;
    dl->AddText(displayFont, headerAmmoSz, ImVec2(ammoTextX, wMin.y + 6.0f * uiScale),
                ( isFiniteAmmo && ( activeAmmoVal == 0 ) ) ? IM_COL32(255, 90, 75, 255) : IM_COL32(250, 250, 252, 255),
                ammoBuf);
    DrawAmmoPoolIcon(dl, def._AmmoPool,
                     Vec2(ammoIconMinX, wMin.y + 17.0f * uiScale),
                     Vec2(ammoIconMinX + ammoIconSz, wMin.y + 17.0f * uiScale + ammoIconSz),
                     activeAmmoCol, 0u, cardBg);

    const float nameX    = wMin.x + cardPad + 94.0f * uiScale;
    const float maxNameW = std::max(60.0f * uiScale, ammoIconMinX - nameX - 10.0f * uiScale);
    float drawWepSz      = 26.0f * uiScale;
    ImVec2 nameSz        = displayFont->CalcTextSizeA(drawWepSz, 10000.0f, 0.0f, wepName.c_str());
    if ( nameSz.x > maxNameW )
    {
      drawWepSz *= maxNameW / std::max(1.0f, nameSz.x);
      nameSz     = displayFont->CalcTextSizeA(drawWepSz, 10000.0f, 0.0f, wepName.c_str());
    }
    dl->AddText(displayFont, drawWepSz, ImVec2(nameX, wMin.y + 30.0f * uiScale - nameSz.y * 0.5f),
                IM_COL32(245, 196, 95, 255), wepName.c_str());

    // Middle Row: 5 finite ammo pool icons, labels & bars
    const float innerW   = ( wMax.x - wMin.x ) - 2.0f * cardPad;
    const float poolGap  = 10.0f * uiScale;
    const float poolColW = ( innerW - 4.0f * poolGap ) / 5.0f;
    for ( int p = 1; p <= 5; ++p )
    {
      const HalAmmoPool pool = static_cast<HalAmmoPool>(p);
      const float x0 = wMin.x + cardPad + static_cast<float>(p - 1) * ( poolColW + poolGap );
      const float y0 = wMin.y + 68.0f * uiScale;
      const int32_t cur = inv->_Ammo[static_cast<size_t>(p)];
      const int32_t mx  = std::max(1, _CombatDb.GetAmmoMax(pool));
      const float frac  = std::clamp(static_cast<float>(cur) / static_cast<float>(mx), 0.0f, 1.0f);

      const bool isActivePool = ( def._AmmoPool == pool );
      const uint32_t pIconCol = isActivePool
        ? IM_COL32(255, 190, 65, 255)
        : ( ( cur == 0 ) ? IM_COL32(130, 95, 95, 200) : IM_COL32(110, 205, 240, 240) );
      const float pIconSz = 19.0f * uiScale;
      DrawAmmoPoolIcon(dl, pool,
                       Vec2(x0, y0 + 1.0f * uiScale),
                       Vec2(x0 + pIconSz, y0 + 1.0f * uiScale + pIconSz),
                       pIconCol, 0u, cardBg);

      char pBuf[24];
      std::snprintf(pBuf, sizeof(pBuf), "%s %d", HalCombatDatabase::AmmoPoolName(pool), cur);
      const float labelOffsetX = 23.0f * uiScale;
      const float maxLabelW    = std::max(24.0f * uiScale, poolColW - labelOffsetX);
      float pFontSz            = 18.5f * uiScale;
      ImVec2 pTextSz           = bodyFont->CalcTextSizeA(pFontSz, 10000.0f, 0.0f, pBuf);
      if ( pTextSz.x > maxLabelW )
      {
        pFontSz *= maxLabelW / std::max(1.0f, pTextSz.x);
        pTextSz  = bodyFont->CalcTextSizeA(pFontSz, 10000.0f, 0.0f, pBuf);
      }
      dl->AddText(bodyFont, pFontSz, ImVec2(x0 + labelOffsetX, y0 + 10.5f * uiScale - pTextSz.y * 0.5f),
                  isActivePool ? IM_COL32(255, 224, 150, 255) : IM_COL32(205, 215, 230, 255), pBuf);
      dl->AddRectFilled(ImVec2(x0, y0 + 26.0f * uiScale), ImVec2(x0 + poolColW, y0 + 35.0f * uiScale), IM_COL32(38, 46, 60, 225), 3.0f * uiScale);
      dl->AddRectFilled(ImVec2(x0, y0 + 26.0f * uiScale), ImVec2(x0 + poolColW * frac, y0 + 35.0f * uiScale),
                        isActivePool ? IM_COL32(245, 175, 55, 255) : IM_COL32(90, 185, 220, 225), 3.0f * uiScale);
    }

    // Bottom Row: Weapon Slot strip [1..6] with vector weapon silhouettes
    const float slotGap = 8.0f * uiScale;
    const float slotW   = ( innerW - 5.0f * slotGap ) / 6.0f;
    const float slotH   = 50.0f * uiScale;
    const float slotY   = wMin.y + 118.0f * uiScale;
    for ( int s = 0; s < 6; ++s )
    {
      const HalWeaponId wid = static_cast<HalWeaponId>(s);
      const bool unlocked   = ( inv->_UnlockedMask & WeaponBit(wid) ) != 0u;
      const bool active     = ( inv->_PendingWeapon == wid );
      const float sx        = wMin.x + cardPad + static_cast<float>(s) * ( slotW + slotGap );
      const uint32_t pillFill = active
        ? IM_COL32(217, 138, 43, 240)
        : ( unlocked ? IM_COL32(36, 46, 62, 225) : IM_COL32(22, 26, 34, 165) );

      dl->AddRectFilled(ImVec2(sx, slotY), ImVec2(sx + slotW, slotY + slotH), pillFill, 5.0f * uiScale);
      if ( active )
        dl->AddRect(ImVec2(sx, slotY), ImVec2(sx + slotW, slotY + slotH), IM_COL32(255, 225, 135, 255), 5.0f * uiScale, 0, 1.4f * uiScale);

      char slotBuf[16];
      std::snprintf(slotBuf, sizeof(slotBuf), "%d", s + 1);
      dl->AddText(displayFont, 16.0f * uiScale, ImVec2(sx + 6.0f * uiScale, slotY + 3.0f * uiScale),
                  active ? IM_COL32(255, 250, 235, 255) : ( unlocked ? IM_COL32(195, 210, 230, 230) : IM_COL32(105, 112, 125, 175) ),
                  slotBuf);

      const uint32_t iconTint = active
        ? IM_COL32(255, 248, 232, 255)
        : ( unlocked ? IM_COL32(205, 220, 240, 245) : IM_COL32(85, 94, 108, 150) );
      DrawWeaponIcon(dl, wid, ( wid == HalWeaponId::Pistol ) && inv->_DualPistols,
                     Vec2(sx + 18.0f * uiScale, slotY + 6.0f * uiScale),
                     Vec2(sx + slotW - 5.0f * uiScale, slotY + slotH - 5.0f * uiScale),
                     iconTint, 0u, pillFill);
    }
  }

  // Top-center encounter banner
  float topY = 18.0f * uiScale;
  if ( _MapPreset == "crucible" || _MapPreset == "colonnade" )
  {
    const uint32_t alive = _EnemySys.CountAliveEnemies(_World);
    char bannerBuf[128];
    ImU32 bannerCol = IM_COL32(250, 200, 90, 255);
    if ( _MapPreset == "colonnade" )
    {
      if ( _WaveDirector.IsActive() )
      {
        std::snprintf(bannerBuf, sizeof(bannerBuf), "COURT %u/3   WAVE %u/%u   HOSTILES %u   SECRETS %u/6",
                      _Colonnade.Cleared()+1, _WaveDirector.GetCurrentWaveIndex(), _WaveDirector.GetTotalWaves(),
                      alive + _WaveDirector.GetPendingSpawns(), _Colonnade.Secrets());
        bannerCol = IM_COL32(255, 145, 70, 255);
      }
      else
      {
        std::snprintf(bannerBuf, sizeof(bannerBuf), "%s   |   KILLS %u   |   SECRETS %u/6   |   SCORE %u",
                      _Colonnade.Objective(), _TotalKills, _Colonnade.Secrets(), _TotalScore);
        if ( _Colonnade.Complete() )
          bannerCol = IM_COL32(95, 245, 150, 255);
      }
    }
    else if ( _WaveDirector.IsVictory() )
    {
      std::snprintf(bannerBuf, sizeof(bannerBuf), "ARENA CLEARED!  |  KILLS: %u  |  SCORE: %u", _TotalKills, _TotalScore);
      bannerCol = IM_COL32(95, 245, 150, 255);
    }
    else if ( _WaveDirector.IsActive() )
    {
      std::snprintf(bannerBuf, sizeof(bannerBuf), "WAVE %u / %u  |  HOSTILES: %u  |  KILLS: %u  |  SCORE: %u",
                    _WaveDirector.GetCurrentWaveIndex(), _WaveDirector.GetTotalWaves(),
                    alive + _WaveDirector.GetPendingSpawns(), _TotalKills, _TotalScore);
      bannerCol = IM_COL32(255, 145, 70, 255);
    }
    else
    {
      std::snprintf(bannerBuf, sizeof(bannerBuf), "ARENA CRUCIBLE  —  Walk to the Obelisk to Begin");
    }
    const ImVec2 bs = displayFont->CalcTextSizeA(bannerSz, 10000.0f, 0.0f, bannerBuf);
    const float bPadX = 24.0f * uiScale;
    const float bPadY = 10.0f * uiScale;
    const ImVec2 bMin(center.x - bs.x * 0.5f - bPadX, topY);
    const ImVec2 bMax(center.x + bs.x * 0.5f + bPadX, topY + bs.y + 2.0f * bPadY);
    dl->AddRectFilled(bMin, bMax, IM_COL32(16, 20, 28, 215), rounding);
    dl->AddRect(bMin, bMax, bannerCol, rounding, 0, borderW);
    dl->AddText(displayFont, bannerSz, ImVec2(bMin.x + bPadX, bMin.y + bPadY), bannerCol, bannerBuf);
    topY = bMax.y + 12.0f * uiScale;
  }

  // Top-center Station Callout, Pickup Toast & Kiting Track
  if ( !_ActiveStationTitle.empty() )
  {
    const float titleSz = 28.0f * uiScale;
    const float hintSz  = 23.0f * uiScale;
    const float maxStW  = std::max(360.0f * uiScale, w - 120.0f * uiScale);
    const ImVec2 tSz = displayFont->CalcTextSizeA(titleSz, maxStW, maxStW, _ActiveStationTitle.c_str());
    const ImVec2 hSz = bodyFont->CalcTextSizeA(hintSz, maxStW, maxStW, _ActiveStationHint.c_str());
    const float boxW = std::max(tSz.x, hSz.x) + 36.0f * uiScale;
    const float boxH = tSz.y + hSz.y + 26.0f * uiScale;
    const ImVec2 stMin(center.x - boxW * 0.5f, topY);
    const ImVec2 stMax(center.x + boxW * 0.5f, topY + boxH);
    dl->AddRectFilled(stMin, stMax, IM_COL32(16, 20, 28, 212), rounding);
    dl->AddRect(stMin, stMax, IM_COL32(217, 138, 43, 215), rounding, 0, borderW);
    dl->AddText(displayFont, titleSz, ImVec2(stMin.x + 18.0f * uiScale, stMin.y + 9.0f * uiScale), IM_COL32(245, 185, 85, 255), _ActiveStationTitle.c_str(), nullptr, maxStW);
    dl->AddText(bodyFont, hintSz, ImVec2(stMin.x + 18.0f * uiScale, stMin.y + 15.0f * uiScale + tSz.y), IM_COL32(226, 232, 240, 255), _ActiveStationHint.c_str(), nullptr, maxStW);
    topY = stMax.y + 12.0f * uiScale;
  }

  if ( ( _TotalCheckpoints > 0u ) && ( _LapActive || ( _BestLapSec > 0.0f ) ) )
  {
    char lapBuf[128];
    std::snprintf(lapBuf, sizeof(lapBuf), "KITE TRACK  CP %u/%u   LAP: %.2fs   BEST: %.2fs",
                  _NextCheckpointIdx, _TotalCheckpoints, _CurrentLapSec, _BestLapSec);
    const float lapSz = 26.0f * uiScale;
    const ImVec2 ls = displayFont->CalcTextSizeA(lapSz, 10000.0f, 0.0f, lapBuf);
    const ImVec2 lpMin(center.x - ls.x * 0.5f - 22.0f * uiScale, topY);
    const ImVec2 lpMax(center.x + ls.x * 0.5f + 22.0f * uiScale, topY + ls.y + 16.0f * uiScale);
    dl->AddRectFilled(lpMin, lpMax, IM_COL32(16, 28, 22, 212), rounding);
    dl->AddRect(lpMin, lpMax, IM_COL32(36, 201, 122, 215), rounding, 0, borderW);
    dl->AddText(displayFont, lapSz, ImVec2(lpMin.x + 22.0f * uiScale, lpMin.y + 8.0f * uiScale), IM_COL32(130, 245, 175, 255), lapBuf);
    topY = lpMax.y + 12.0f * uiScale;
  }

  if ( ( _PickupToastTimer > 0.0f ) && !_PickupToastText.empty() )
  {
    const float toastSz = 28.0f * uiScale;
    const ImVec2 ts = displayFont->CalcTextSizeA(toastSz, 10000.0f, 0.0f, _PickupToastText.c_str());
    const ImVec2 tMin(center.x - ts.x * 0.5f - 20.0f * uiScale, topY);
    const ImVec2 tMax(center.x + ts.x * 0.5f + 20.0f * uiScale, topY + ts.y + 14.0f * uiScale);
    dl->AddRectFilled(tMin, tMax, IM_COL32(20, 34, 42, 218), 6.0f * uiScale);
    dl->AddText(displayFont, toastSz, ImVec2(tMin.x + 20.0f * uiScale, tMin.y + 7.0f * uiScale), IM_COL32(140, 235, 255, 255), _PickupToastText.c_str());
  }

  // Bottom-center Hal Voice Subtitle Banner
  const std::string & subtitle = _AudioDirector.GetActiveSubtitle();
  if ( !subtitle.empty() )
  {
    const std::string fullLine = "HAL: \"" + subtitle + "\"";
    const float maxTextW = std::max(360.0f * uiScale, w - 220.0f * uiScale);
    const ImVec2 ts = bodyFont->CalcTextSizeA(subSz, maxTextW, maxTextW, fullLine.c_str());
    const float boxW = ts.x + 42.0f * uiScale;
    const float boxH = ts.y + 24.0f * uiScale;
    const float bottomY = h - cardMargin - cardH - 18.0f * uiScale;
    const ImVec2 sMin(center.x - boxW * 0.5f, bottomY - boxH);
    const ImVec2 sMax(center.x + boxW * 0.5f, bottomY);
    dl->AddRectFilled(sMin, sMax, IM_COL32(12, 16, 24, 228), rounding);
    dl->AddRect(sMin, sMax, IM_COL32(245, 175, 55, 215), rounding, 0, borderW);
    dl->AddText(bodyFont, subSz, ImVec2(sMin.x + 21.0f * uiScale, sMin.y + 12.0f * uiScale), IM_COL32(250, 238, 200, 255), fullLine.c_str(), nullptr, maxTextW);
  }
}

bool HumorlessHalApp::IsGameOver() const
{
  const auto * vit = _World.GetComponent<HalVitalityComponent>(_PlayerEntity);
  return _HordeBenchCount == 0u && vit && vit->_Dead;
}

void HumorlessHalApp::DrawGameOver( RTRT::Framework::AppContext & ioContext )
{
  const ImGuiViewport * vp = ImGui::GetMainViewport();
  const ImVec2 center = vp->GetCenter();
  const float scale = std::min({ GetHudFontScaleFactor(_HudFontPreset) / 1.2f *
    std::clamp(std::min(vp->Size.x / 1280.0f, vp->Size.y / 720.0f), 0.8f, 2.0f),
    vp->Size.x / 500.0f, vp->Size.y / 320.0f });
  if ( scale <= 0.0f )
    return;

  ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                                                IM_COL32(12, 5, 9, 165));
  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(460.0f * scale, 286.0f * scale));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(19, 23, 31, 246));
  ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(235, 153, 49, 255));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f * scale);
  bool retry = false;
  if ( ImGui::Begin("##HalGameOver", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking) )
  {
    auto line = [scale]( float y, const char * text, ImU32 color )
    {
      ImGui::SetCursorPos(ImVec2(( ImGui::GetWindowWidth() - ImGui::CalcTextSize(text).x ) * 0.5f, y * scale));
      ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", text);
    };
    ImGui::PushFont(_HudDisplayFont, 52.0f * scale);
    line(24.0f, "GAME OVER", IM_COL32(255, 100, 72, 255));
    ImGui::PopFont();
    ImGui::PushFont(_HudBodyFont, 20.0f * scale);
    char stats[96];
    std::snprintf(stats, sizeof(stats), "KILLS   %u      |      SCORE   %u", _TotalKills, _TotalScore);
    line(91.0f, stats, IM_COL32(255, 213, 135, 255));
    const char * destination = "Respawn at start";
    if ( _MapPreset == "colonnade" )
      destination = _Colonnade.Cleared() ? "Return to last checkpoint" : "Restart level";
    else if ( _MapPreset == "crucible" )
      destination = "Restart arena";
    line(134.0f, destination, IM_COL32(232, 237, 244, 255));
    ImGui::SetCursorPos(ImVec2(70.0f * scale, 170.0f * scale));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(23, 20, 17, 255));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(245, 169, 57, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 207, 106, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(221, 130, 32, 255));
    retry = ImGui::Button("RETRY   [R]", ImVec2(320.0f * scale, 48.0f * scale));
    ImGui::PopStyleColor(4);
    line(239.0f, "[Esc]  Pause menu", IM_COL32(184, 197, 212, 255));
    ImGui::PopFont();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
  if ( retry )
  {
    _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.68f, 1.0f);
    RespawnAtDefaultSpawn();
    UpdateCursorCapture(ioContext);
  }
}

void HumorlessHalApp::ApplyGraphics()
{
  const auto & settings = _Graphics._Settings;
  _EffectivePreset = ResolvePreset(settings._Preset, _Metal, _AutoRt || _Graphics._Compute);
  if ( _EffectivePreset != Preset::Low && ( !_RtAccel.IsInitialized() || ( !_NativeRt && !_Graphics._Compute ) ) )
  {
    std::cerr << "HumorlessHal: native ray tracing unavailable, falling back to raster sun shadows." << std::endl;
    _EffectivePreset = Preset::Low;
  }
  _GiSamples = _EffectivePreset == Preset::Ultra ? 2u : _EffectivePreset == Preset::High ? 1u : 0u;
  if ( _Graphics._GiSamples >= 0 && _EffectivePreset != Preset::Low )
    _GiSamples = static_cast<uint32_t>(_Graphics._GiSamples);
  _AntiAliasing = ResolveAA(settings._AA, _EffectivePreset, _Metal, _Dlss.IsDlssSrSupported());
  // An explicit internal size takes precedence over automatic native DLAA.
  if ( settings._AA == AntiAliasing::Auto && settings._RenderSize._Width && _AntiAliasing == AntiAliasing::DLAA )
    _AntiAliasing = AntiAliasing::FXAA;
  if ( _EffectivePreset == Preset::Low )
    _RtSceneReady = false;
  _PrevViewProjValid = false;
  _RayPath.clear();
}

// ----------------------------------------------------------------------------
void HumorlessHalApp::DrawGraphicsSettings()
{
  auto & settings = _Graphics._Settings;
  bool changed = false;
  int preset = int(settings._Preset);
  if ( ImGui::Combo("Preset", &preset, kPresets, IM_ARRAYSIZE(kPresets)) )
  {
    settings._Preset = _SavedGraphics._Preset = static_cast<Preset>(preset);
    _Graphics._GiSamples = -1;
    changed = true;
  }
  ImGui::BeginDisabled(_EffectivePreset == Preset::Low);
  if ( ImGui::Checkbox("Per-object motion blur", &settings._ObjectBlur) )
  {
    _SavedGraphics._ObjectBlur = settings._ObjectBlur;
    changed = true;
  }
  ImGui::EndDisabled();
  if ( ImGui::BeginCombo("Anti-aliasing", kAaLabels[int(settings._AA)]) )
  {
    for ( int i = 0; i < 5; ++i )
    {
      const auto aa = static_cast<AntiAliasing>(i);
      if ( !_Dlss.IsDlssSrSupported() && ( aa == AntiAliasing::DLAA || aa == AntiAliasing::DlssQuality ) )
        continue;
      if ( ImGui::Selectable(kAaLabels[i], settings._AA == aa) )
      {
        settings._AA = _SavedGraphics._AA = aa;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }

  static const char * sizes[] = { "auto", "native", "1280x720", "1600x900", "1920x1080", "2560x1440" };
  const auto size = settings._RenderSize;
  const std::string label = size._Width ? std::to_string(size._Width) + "x" + std::to_string(size._Height)
                                        : ( settings._Native ? "native" : "auto" );
  ImGui::BeginDisabled(_AntiAliasing == AntiAliasing::DLAA || _AntiAliasing == AntiAliasing::DlssQuality);
  if ( ImGui::BeginCombo("Render size", label.c_str()) )
  {
    for ( const char * option : sizes )
      if ( ImGui::Selectable(option, label == option) )
      {
        ParseGraphicsOption("--render-size", option, _Graphics);
        _SavedGraphics._RenderSize = settings._RenderSize;
        _SavedGraphics._Native = settings._Native;
        changed = true;
      }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  if ( changed )
  {
    ApplyGraphics();
    if ( !SaveGraphics(GraphicsPath(), _SavedGraphics) )
      std::cerr << "HumorlessHal: could not save graphics settings." << std::endl;
  }
  ImGui::Text("%s / %s / RT %s", kPresets[int(_EffectivePreset)], kAaLabels[int(_AntiAliasing)], _RayPath.c_str());
  ImGui::Text("Render %ux%u / Output %ux%u", _LastRenderSize._Width, _LastRenderSize._Height,
              _LastOutputWidth, _LastOutputHeight);
  if ( _EffectivePreset == Preset::Low && _Graphics._Shadows )
    ImGui::TextUnformatted("Raster sun shadows");
}

// ----------------------------------------------------------------------------
void HumorlessHalApp::DrawPauseMenu( RTRT::Framework::AppContext & ioContext )
{
  const ImGuiViewport * mainVp = ImGui::GetMainViewport();
  const ImVec2 vpSize = ( mainVp && ( mainVp->Size.x > 0.0f ) && ( mainVp->Size.y > 0.0f ) )
    ? mainVp->Size
    : ImGui::GetIO().DisplaySize;
  const ImVec2 center = mainVp
    ? mainVp->GetCenter()
    : ImVec2(vpSize.x * 0.5f, vpSize.y * 0.5f);
  const float resScale  = std::clamp(std::min(vpSize.x / 1280.0f, vpSize.y / 720.0f), 0.90f, 2.0f);
  const float menuScale = ( GetHudFontScaleFactor(_HudFontPreset) * 0.5f ) * resScale;
  const float btnH      = 42.0f * menuScale;

  if ( _HudBodyFont )
    ImGui::PushFont(_HudBodyFont, 24.0f * menuScale);

  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(540.0f * menuScale, std::min(vpSize.y, 780.0f * menuScale)), ImGuiCond_Always);
  if ( ImGui::Begin("PAUSED##HalPause", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize) )
  {
    ImGui::TextUnformatted("Humorless Hal");
    ImGui::Separator();
    if ( ImGui::Button("Resume", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
    if ( ImGui::Button("Respawn (R)", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      RespawnAtDefaultSpawn();
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
    if ( ImGui::Button("Level 1: The Sunlit Colonnade", ImVec2(-1.0f, btnH)) )
    {
      SwitchMapPreset("colonnade");
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
#ifndef HAL_COLONNADE_PLAYTEST
    if ( ImGui::Button("Map: Greybox_01_MovementGym", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      SwitchMapPreset("gym");
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
    if ( ImGui::Button("Map: Greybox_02_FiringRange", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      SwitchMapPreset("range");
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
    if ( ImGui::Button("Map: Greybox_03_ArenaCrucible", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      SwitchMapPreset("crucible");
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
    if ( ImGui::Button("Open Dev Editor (F1)", ImVec2(-1.0f, btnH)) )
    {
      _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
      _Paused = false;
      _EditorMode = true;
      _EditorWorkspace._ShowSceneEditor = true;
      _EditorWorkspace._ShowDockspace   = true;
      _EditorWorkspace.SceneEd().SetShowGreyboxPalette(true);
      UpdateCursorCapture(ioContext);
    }
#endif
#endif
    ImGui::Separator();
    DrawGraphicsSettings();
    ImGui::Separator();
    ImGui::TextUnformatted("Audio Mixer");
    float masterVol = _Audio.GetMasterVolume();
    if ( ImGui::SliderFloat("Master", &masterVol, 0.0f, 1.0f, "%.2f") )
      _Audio.SetMasterVolume(masterVol);
    float sfxVol = _Audio.GetSfxVolume();
    if ( ImGui::SliderFloat("SFX / Voice", &sfxVol, 0.0f, 1.0f, "%.2f") )
      _Audio.SetSfxVolume(sfxVol);
    float musicVol = _Audio.GetMusicVolume();
    if ( ImGui::SliderFloat("Music", &musicVol, 0.0f, 1.0f, "%.2f") )
      _Audio.SetMusicVolume(musicVol);
    bool muted = _Audio.IsMuted();
    if ( ImGui::Checkbox("Mute Audio", &muted) )
      _Audio.SetMuted(muted);
    ImGui::Separator();
    ImGui::TextUnformatted("Font Size");
    static const char * kFontLabels[3] = { "Small", "Standard", "Large" };
    const float availW = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float presetBtnW = ( availW - 2.0f * spacing ) / 3.0f;
    for ( int32_t i = 0; i < 3; ++i )
    {
      if ( i > 0 )
        ImGui::SameLine();
      const bool selected = ( _HudFontPreset == i );
      if ( selected )
      {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.54f, 0.17f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.93f, 0.62f, 0.24f, 1.00f));
      }
      if ( ImGui::Button(kFontLabels[i], ImVec2(presetBtnW, btnH * 0.85f)) )
      {
        _AudioDirector.PlaySfx2D(_Audio, "sfx_ui_click", 0.70f, 1.0f);
        _HudFontPreset = i;
      }
      if ( selected )
        ImGui::PopStyleColor(2);
    }
    ImGui::Separator();
    if ( ImGui::Button("Quit", ImVec2(-1.0f, btnH)) )
      ioContext._ShouldQuit = true;
  }
  ImGui::End();

  if ( _HudBodyFont )
    ImGui::PopFont();
}

void HumorlessHalApp::OnRenderUI( RTRT::Framework::AppContext & ioContext )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  const bool showWorkspace = _EditorMode || _EditorWorkspace._ShowTelemetry;
  if ( showWorkspace )
  {
    const RTRT::Framework::SceneEditorResult edRes =
      _EditorWorkspace.DrawWorkspace(_World, _Assets, &_Particles, _LastDeltaTime);
    if ( edRes._WorldLoaded )
    {
      _EnemySys.ResetCaches();
      _CurrentWorldPath  = _EditorWorkspace.SceneEd().GetWorldFilePath();
      _GpuScene.ClearScene();
      _RtSceneReady = false;
      _PrevViewProjValid = false;
      SyncPhysicsAndSpawnPlayer();
  _PickupSys.BindPickupVisuals(_World, _Assets);
  _World.UpdateTransformHierarchy();
      _NextCheckpointIdx = 0u;
      _TotalCheckpoints  = 0u;
      _LapActive         = false;
      _CurrentLapSec     = 0.0f;
      if ( const auto * cps = _World.TryGetPool<HalKitingCheckpointComponent>() )
        _TotalCheckpoints = cps->Size();
      UpdateCheckpointVisuals();
    }
    else if ( edRes._WorldModified || edRes._PhysicsDirty )
    {
      _World.UpdateTransformHierarchy();
      _Physics.SyncCollidersFromWorld(_World, _Assets);
    }
  }

  if ( _EditorMode && !_EditorWorkspace.History().IsPlaying() )
  {
    const ImGuiViewport * mainVp = ImGui::GetMainViewport();
    const Vec2 vpPos(mainVp ? mainVp->Pos.x : 0.0f, mainVp ? mainVp->Pos.y : 0.0f);
    const Vec2 vpSize(
      mainVp ? mainVp->Size.x : static_cast<float>(std::max(1, ioContext._Width)),
      mainVp ? mainVp->Size.y : static_cast<float>(std::max(1, ioContext._Height)));
    const float aspect = ( vpSize.y > 0.0f ) ? ( vpSize.x / vpSize.y ) : 1.0f;
    const float vFovRad = ComputeVerticalFovRadians(_Config._DefaultFovDeg, aspect);

    Vec3 fwd, right, up;
    BuildEditorFreeCamBasis(_EditorCamYawRad, _EditorCamPitchRad, fwd, right, up);
    const Mat4x4 view = glm::lookAt(_EditorCamPos, _EditorCamPos + fwd, up);
    const Mat4x4 proj = glm::perspectiveRH_ZO(vFovRad, aspect, 0.1f, 300.0f);

    if ( _EditorWorkspace.SceneEd().DrawGizmo(_World, view, proj, vpPos, vpSize, false) )
    {
      _World.UpdateTransformHierarchy();
      _Physics.SyncCollidersFromWorld(_World, _Assets);
    }

    _EditorWorkspace.SceneEd().ProcessViewportPicking(
      _World, _Assets, vpPos, vpSize, view, proj, _EditorCamPos, fwd, false);
  }
#endif

  if ( !_EditorMode || _EditorWorkspace.History().IsPlaying() )
  {
    UpdateCursorCapture(ioContext);
    if ( !IsGameOver() )
      DrawCombatHud(ioContext, _LastViewProj);
    else if ( !_Paused )
      DrawGameOver(ioContext);
  }

  if ( _Paused )
    DrawPauseMenu(ioContext);
}

// ----------------------------------------------------------------------------
// Vulkan 1.3 Frame Recording
// ----------------------------------------------------------------------------
void HumorlessHalApp::OnRenderVulkan( RTRT::Framework::AppContext & ioContext, RTRT::Gpu::RenderGraph & ioGraph )
{
  // AppHost has collected the previous frame before resetting this graph.
  const auto & timings = ioGraph.GetLastPassTimings();
  _EditorWorkspace.Telemetry().RecordFrame(_LastDeltaTime * 1000.0f, timings);
  if ( _SmokeFrameLimit )
  {
    const bool eligible = !_HordeBenchCount || ( !_WaveDirector.GetPendingSpawns()
      && _EnemySys.CountAliveEnemies(_World) == _HordeBenchCount );
    const double now = _StressSeconds ? glfwGetTime() : 0.0;
    if ( _StressSeconds && !_MeasurePrevious && !_WaveDirector.GetPendingSpawns() && !eligible )
    {
      std::cerr << "STRESS aborted: spawn queue drained without the target population." << std::endl;
      ioContext._ShouldQuit = true;
    }
    if ( _StressSeconds && _MeasurePrevious && !eligible )
    {
      std::cerr << "STRESS aborted: population changed, alive=" << _EnemySys.CountAliveEnemies(_World) << std::endl;
      ioContext._ShouldQuit = true;
    }
    if ( eligible && _MeasurePrevious )
    {
      const double dt = _StressSeconds ? now - _StressLast : _LastDeltaTime;
      _BenchFrameMs.push_back(static_cast<float>(dt * 1000.0));
      if ( _StressSeconds )
      {
        const double elapsed = now - _StressStart;
        _StressComplete = elapsed >= _StressSeconds;
        if ( elapsed >= _StressReport || _StressComplete )
        {
          std::vector<float> window(_BenchFrameMs.begin() + _StressOffset, _BenchFrameMs.end());
          std::sort(window.begin(), window.end());
          std::cout << "STRESS seconds=" << elapsed << " alive=" << _HordeBenchCount
                    << " kills=" << _TotalKills << " frames=" << window.size()
                    << " p50=" << window[(window.size() - 1u) / 2u]
                    << " p95=" << window[(window.size() - 1u) * 95u / 100u]
                    << " p99=" << window[(window.size() - 1u) * 99u / 100u]
                    << " max=" << window.back() << std::endl;
          _StressOffset = _BenchFrameMs.size();
          _StressReport += 60.0;
        }
        if ( _StressComplete )
          ioContext._ShouldQuit = true;
      }
      for ( const auto & pass : timings )
      {
        auto & stats = _PassTotals[pass._Name];
        ++stats._Frames;
        if ( pass._GpuMilliseconds > 0.0 && pass._GpuMilliseconds < 1000.0 )
          stats._TotalMs += pass._GpuMilliseconds;
      }
    }
    _BenchWarmupFrames = eligible ? _BenchWarmupFrames + 1u : 0u;
    _MeasurePrevious = _BenchWarmupFrames >= 20u;
    if ( _StressSeconds )
    {
      _StressLast = now;
      if ( _BenchWarmupFrames == 20u )
      {
        _StressStart = now;
        std::cout << "STRESS start seconds=" << _StressSeconds << " alive=" << _HordeBenchCount << std::endl;
      }
    }
  }

  const uint32_t w = static_cast<uint32_t>(std::max(1, ioContext._Width));
  const uint32_t h = static_cast<uint32_t>(std::max(1, ioContext._Height));
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  const float vFovRad = ComputeVerticalFovRadians(_Config._DefaultFovDeg, aspect);

  Vec3 camPos(0.0f, 1.62f, 0.0f);
  Vec3 camFwd(0.0f, 0.0f, -1.0f);
  Vec3 camRight(1.0f, 0.0f, 0.0f);
  Vec3 camUp(0.0f, 1.0f, 0.0f);

  if ( _EditorMode && !_EditorWorkspace.History().IsPlaying() )
  {
    camPos = _EditorCamPos;
    BuildEditorFreeCamBasis(_EditorCamYawRad, _EditorCamPitchRad, camFwd, camRight, camUp);
  }
  else if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
  {
    camPos   = _PlayerController.GetEyePosition(*player);
    camFwd   = _PlayerController.GetLookForward(*player);
    camRight = _PlayerController.GetLookRight(*player);
    camUp    = _PlayerController.GetLookUp(*player);
  }

  const Mat4x4 view = glm::lookAt(camPos, camPos + camFwd, camUp);
  Mat4x4 proj = glm::perspectiveRH_ZO(vFovRad, aspect, 0.1f, 300.0f);
  proj[1][1] *= -1.0f; // Vulkan NDC Y-down
  const Mat4x4 viewProj = proj * view;
  _LastViewProj = viewProj;

  const bool resized = w != _LastOutputWidth || h != _LastOutputHeight;
  if ( resized )
  {
    _PrevViewProjValid = false;
    _LastOutputWidth = w;
    _LastOutputHeight = h;
  }
  RTRT::DlssMode dlssMode = RTRT::DlssMode::Off;
  if ( _AntiAliasing == AntiAliasing::DLAA )
    dlssMode = RTRT::DlssMode::DLAA;
  else if ( _AntiAliasing == AntiAliasing::DlssQuality )
    dlssMode = RTRT::DlssMode::Quality;

  // Release the previous Streamline viewport before changing mode or target size.
  if ( _LastDlssMode != RTRT::DlssMode::Off && ( resized || _LastDlssMode != dlssMode ) )
  {
    _Dlss.Initialize(*ioContext._GpuDevice);
    if ( dlssMode != RTRT::DlssMode::Off && !_Dlss.IsDlssSrSupported() )
    {
      dlssMode = RTRT::DlssMode::Off;
      _AntiAliasing = AntiAliasing::FXAA;
    }
  }
  _LastDlssMode = dlssMode;
  const bool useDlss = dlssMode != RTRT::DlssMode::Off;
  const auto renderSize = _Dlss.QueryOptimalSettings(w, h, dlssMode);
  const Resolution internal = useDlss ? Resolution{ renderSize._RenderWidth, renderSize._RenderHeight }
                                      : RenderSize(_Graphics._Settings, { w, h }, _Metal);
  const uint32_t renderW = internal._Width;
  const uint32_t renderH = internal._Height;
  const auto blur = ResolveObjectBlur(_EffectivePreset, _Graphics._Settings._ObjectBlur);
  const bool rasterSun = _EffectivePreset == Preset::Low && _Graphics._Shadows;
  const char * rayPath = !_RtSceneReady ? "off" :
    ( !_Graphics._Compute && _NativeRt && _RtAccel.HasHwTlas() ? "hardware" : "compute" );
  const bool halfResShadows = _EffectivePreset == Preset::Medium && _RtSceneReady && _Graphics._Shadows;
  RTRT::Render::DeferredCameraData cam;
  if ( _EffectivePreset == Preset::Low || _EffectivePreset == Preset::Medium )
  {
    cam._ClipDecalBounds = true;
    cam._AdditiveBurstStride = _EffectivePreset == Preset::Low ? 4u : 2u;
  }
  const bool reportGraphics = resized || internal != _LastRenderSize || _RayPath != rayPath;
  if ( reportGraphics )
  {
    _PrevViewProjValid = false;
    _LastRenderSize = internal;
    _RayPath = rayPath;
    std::cout << "HAL_GRAPHICS gpu=" << ioContext._GpuDevice->GetFeatures()._DeviceName
              << " backend=" << ( _Metal ? "Metal" : "Vulkan" ) << " vsync=off rays=" << rayPath
              << " preset=" << kPresets[int(_EffectivePreset)] << " aa=" << kAaLabels[int(_AntiAliasing)]
              << " output=" << w << "x" << h << " render=" << renderW << "x" << renderH
              << " gi=" << _GiSamples << " shadows=" << ( rasterSun ? "raster" : ( _RtSceneReady && _Graphics._Shadows ? "rt" : "off" ) )
              << " reflections=" << ( _GiSamples && _Graphics._Reflections )
              << " denoise=" << ( _GiSamples && _Graphics._Denoise )
              << " blurPairs=" << blur._Pairs << " blurRange=" << blur._Range
              << " blurHysteresis=" << blur._Hysteresis << " compactVelocity=" << blur._Compact
              << " halfResRtShadows=" << halfResShadows
              << " burstStride=" << cam._AdditiveBurstStride << " clipDecals=" << cam._ClipDecalBounds << std::endl;
  }
  if ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) && _PrevViewProjValid )
  {
    cam._MotionDeltaSeconds = _LastDeltaTime;
    cam._BlurPairs = blur._Pairs;
    cam._ShutterFraction = blur._ShutterFraction;
    cam._MaxBlurPixels1080 = blur._MaxPixels1080;
  }
  cam._FastFXAA = _EffectivePreset != Preset::Ultra;
  cam._FXAA = _AntiAliasing == AntiAliasing::FXAA;
  Mat4x4 jitteredProj = proj;
  if ( useDlss )
  {
    cam._JitterOffsetPixels = RTRT::Render::DlssUpscaler::ComputeHaltonJitter(_PresentedFrames, renderW, w);
    jitteredProj[2][0] -= 2.0f * cam._JitterOffsetPixels.x / renderW;
    jitteredProj[2][1] -= 2.0f * cam._JitterOffsetPixels.y / renderH;
  }
  cam._ViewProj           = jitteredProj * view;
  cam._InvViewProj        = glm::inverse(cam._ViewProj);
  cam._PrevViewProj       = _PrevViewProjValid ? _PrevViewProj : viewProj;
  cam._UnjitteredViewProj = viewProj;
  cam._ViewMatrix         = view;
  cam._ProjMatrix         = proj;
  cam._CameraPos          = camPos;
  cam._CameraRight        = camRight;
  cam._CameraUp           = camUp;
  cam._CameraForward      = camFwd;
  cam._Near               = 0.1f;
  cam._Far                = 300.0f;
  cam._FovYRadians        = vFovRad;
  cam._Orthographic       = false;
  cam._BackgroundColor    = Vec3(0.45f, 0.62f, 0.85f);
  cam._Exposure           = 0.55f;
  cam._ToneMapping        = true;
  cam._EnableSkybox       = true;

  const bool resetGiHistory = !_PrevViewProjValid;
  _PrevViewProj      = viewProj;
  _PrevViewProjValid = true;

  RTRT::Render::SkyAtmosphere * activeSky = nullptr;
  if ( !_World.SkyAtmospheres().Empty() && _SkyAtmosphere.IsInitialized() )
  {
    const bool authoring = _EditorMode && !_EditorWorkspace.History().IsPlaying();
    const auto skySettings = ResolveSky(_World.SkyAtmospheres().Data()[0]._Settings, authoring ? Preset::Ultra : _EffectivePreset);
    if ( skySettings.IsAtmosphereActive() )
    {
      if ( reportGraphics )
      {
        std::cout << "HAL_SKY clouds=" << skySettings._CloudsEnabled
                  << " cloudShadowStrength=" << skySettings._CloudShadowStrength
                  << " shafts=" << skySettings._SunShaftsEnabled << " fog=" << skySettings._FogEnabled
                  << " night=" << skySettings._NightEnabled << " milkyWay=" << skySettings._MilkyWayIntensity
                  << " hour=" << skySettings._TimeOfDayHours << std::endl;
      }
      _SkyAtmosphere.RecordUpdate(ioGraph, skySettings, cam._InvViewProj, cam._CameraPos);
      activeSky = &_SkyAtmosphere;
      if ( skySettings._DriveSunLight )
      {
        const RTRT::Light sunLight = RTRT::BuildAtmosphereSunLight(skySettings, cam._CameraPos.y);
        _GpuScene.SetInjectedSunLight(&sunLight);
      }
      else
      {
        _GpuScene.SetInjectedSunLight(nullptr);
      }
    }
    else
    {
      _SkyAtmosphere.SetInactive();
      _GpuScene.SetInjectedSunLight(nullptr);
    }
  }

  RTRT::Render::DeferredHybridSettings hybrid;
  if ( _Graphics._Compute )
    hybrid._RtBackend = RTRT::Render::RayTraceBackend::ComputeBvh;
  hybrid._DisableReflections = !_Graphics._Reflections;
  hybrid._NearFirstGBuffer = _EffectivePreset == Preset::Low || _EffectivePreset == Preset::Medium;
  hybrid._RasterSunShadows = rasterSun;
  hybrid._HalfResRtShadows = halfResShadows;
  hybrid._InvalidateSunCache = _InvalidateSunCache || resetGiHistory;
  if ( rasterSun )
    _InvalidateSunCache = false;
  hybrid._EnableRtShadows = _RtSceneReady && _Graphics._Shadows;
  hybrid._EnableRtGiReflections = _RtSceneReady && _GiSamples > 0u;
  hybrid._EnableDenoiser = hybrid._EnableRtGiReflections && _Graphics._Denoise;
  hybrid._GiSamplesPerPixel = _GiSamples;
  hybrid._ResetGiHistory = resetGiHistory;
  hybrid._FrameIndex = _PresentedFrames;
  _Deferred.RecordFrame(
    ioGraph,
    _GpuScene,
    cam,
    renderW,
    renderH,
    ioContext._SwapchainImage,
    _RtSceneReady ? &_RtAccel : nullptr,
    &hybrid,
    w,
    h,
    useDlss ? &_Dlss : nullptr,
    dlssMode,
    resetGiHistory,
    nullptr,
    false,
    activeSky,
    _Decals.IsInitialized() ? &_Decals : nullptr,
    &_Particles);

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  const bool editorActive = ( _EditorMode && !_EditorWorkspace.History().IsPlaying() );
  if ( editorActive && _OutlineSettings._Enabled && _SelectionOutline.IsInitialized() )
  {
    std::vector<uint32_t> selectedInstances;
    _EditorWorkspace.SceneEd().CollectSelectedGpuInstances(_World, _GpuScene, selectedInstances);
    if ( !selectedInstances.empty() )
    {
      _SelectionOutline.RecordPass(
        ioGraph, _GpuScene, viewProj, selectedInstances, ioContext._SwapchainImage, w, h, _OutlineSettings);
    }
  }

  if ( _DebugDraw.IsInitialized() )
  {
    const auto & toggles = _EditorWorkspace.Telemetry().Toggles();
    if ( toggles._ShowPhysicsColliders )
    {
      std::vector<RTRT::Physics::PhysicsDebugLine> lines;
      _Physics.CollectDebugLines(lines, RTRT::Physics::kCollisionMaskAll);
      _DebugDraw.AddPhysicsLines(lines);
    }
    if ( toggles._ShowFlowField )
      _EditorWorkspace.SceneEd().EmitFlowFieldDebug(_DebugDraw);

    if ( _EditorMode || _MapPreset != "colonnade" )
      EmitHalDebugGizmos(_World, _DebugDraw, static_cast<int32_t>(_NextCheckpointIdx), _LapActive);

    // Weapon tracer streaks
    for ( const HalTracerSegment & trSeg : _Feedback._Tracers )
    {
      const float alpha = 1.0f - std::clamp(trSeg._Age / std::max(0.01f, trSeg._MaxAge), 0.0f, 1.0f);
      Vec4 col = trSeg._Color;
      col.w *= alpha;
      _DebugDraw.AddLine(trSeg._Start, trSeg._End, col, 2.0f, 0.25f);
    }

    if ( editorActive )
    {
      const auto & selectedList = _EditorWorkspace.SceneEd().GetSelectedEntities();
      for ( RTRT::Core::EntityHandle sel : selectedList )
      {
        if ( !sel.IsValid() || !_World.IsAlive(sel) || _World.GetRenderable(sel) )
          continue;
        if ( const auto * tr = _World.GetTransform(sel) )
        {
          const Vec3 pos = Vec3(tr->_WorldMatrix[3]);
          _DebugDraw.AddWireBox(pos, Vec3(0.55f), Vec4(1.0f, 0.55f, 0.08f, 1.0f), 2.5f);
        }
      }
    }

    if ( _DebugDraw.SegmentCount() > 0u )
      _DebugDraw.RecordPass(ioGraph, viewProj, ioContext._SwapchainImage, w, h, _Deferred.GetLastDepthTexture(), true);
  }
#endif
}

} // namespace Hal
