#include "App/HalGraphics.h"
#include "SkyAtmosphereSettings.h"
#include "Audio/HalAudioDirector.h"
#include "Combat/HalCombatConfig.h"
#include "Combat/HalDamageSystem.h"
#include "Combat/HalPickupSystem.h"
#include "Combat/HalProjectileSystem.h"
#include "Combat/HalWeaponSystem.h"
#include "Core/HalConfig.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"
#include "Encounters/HalArenaGateSystem.h"
#include "Encounters/HalWaveDirector.h"
#include "Enemies/HalEnemyConfig.h"
#include "Enemies/HalEnemySystem.h"
#include "Levels/HalArenaCrucibleBuilder.h"
#include "Levels/HalColonnade.h"
#include "Levels/HalFiringRangeBuilder.h"
#include "Levels/HalMovementGymBuilder.h"
#include "Player/HalPlayerController.h"
#include "Player/HalViewWeaponRig.h"
#include "UI/HalHudIcons.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/Audio/AudioEngine.h>
#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/World/EntityWorld.h>
#include <RTRT/World/Serializer.h>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{

constexpr float kFixedDt = 1.0f / 60.0f;

int gPassed = 0;
int gFailed = 0;

bool Check( bool iCond, const char * iMsg )
{
  if ( !iCond )
  {
    std::cerr << "  [FAIL] " << iMsg << std::endl;
    return false;
  }
  return true;
}

void RunTest( const char * iName, bool ( *iFn )() )
{
  std::cout << "[RUN] " << iName << std::endl;
  const bool ok = iFn();
  if ( ok )
  {
    std::cout << "[PASS] " << iName << std::endl;
    ++gPassed;
  }
  else
  {
    std::cout << "[FAIL] " << iName << std::endl;
    ++gFailed;
  }
}

bool TestSkyPresets()
{
  using namespace Hal;
  RTRT::SkyAtmosphereSettings sky;
  sky._Mode = RTRT::SkyMode::Atmosphere;
  RTRT::ApplySkyAtmospherePreset(sky, RTRT::SkyAtmospherePreset::MoonlitNight);
  sky._FogEnabled = true;
  sky._CloudShadowStrength = 0.67f;
  sky._SunShaftsEnabled = true;
  sky._DayCycleSpeed = 2.0f;
  const auto sun = RTRT::ComputeSunDirection(sky);
  const auto moon = RTRT::ComputeMoonDirection(sky);
  RTRT::AdvanceSkyAnimation(sky, 0.25f);
  bool ok = Check(sky._SkyTimeSeconds == 0.25f && sky._TimeOfDayHours == 23.0f
                  && RTRT::ComputeSunDirection(sky) == sun && RTRT::ComputeMoonDirection(sky) == moon,
                  "Wind and twinkle advance without moving the sun or moon");

  for ( auto preset : { Preset::Low, Preset::Medium, Preset::High, Preset::Ultra } )
  {
    const auto resolved = ResolveSky(sky, preset);
    ok &= Check(resolved._CloudsEnabled == ( preset != Preset::Low )
                && resolved._CloudShadowStrength == ( preset >= Preset::High ? 0.67f : 0.0f )
                && resolved._SunShaftsEnabled == ( preset == Preset::Ultra ), "Sky effects follow the effective preset");
    ok &= Check(resolved._NightEnabled && resolved._MoonLightEnabled && resolved._FogEnabled
                && resolved._StarIntensity == sky._StarIntensity && resolved._SkyTimeSeconds == 0.25f
                && resolved._MilkyWayIntensity == ( preset == Preset::Low ? 0.0f : 0.45f ),
                "Preserve authored fog, moonlight and stars");
  }
  sky._CloudsEnabled = false;
  sky._SunShaftsEnabled = false;
  sky._NightEnabled = false;
  sky._FogEnabled = false;
  const auto ultra = ResolveSky(sky, ResolvePreset(Preset::Auto, false, true));
  ok &= Check(!ultra._CloudsEnabled && !ultra._SunShaftsEnabled && !ultra._NightEnabled && !ultra._FogEnabled,
              "Windows Auto Ultra respects disabled map effects");
  return ok;
}

bool TestGraphicsSettings()
{
  using namespace Hal;
  GraphicsOptions options;
  bool ok = Check(ResolvePreset(Preset::Auto, false, true) == Preset::Ultra, "Windows keeps Ultra");
  ok &= Check(ResolveAA(AntiAliasing::Auto, Preset::Ultra, false, true) == AntiAliasing::DLAA, "DLAA on supported Windows GPUs");
  ok &= Check(ResolveAA(AntiAliasing::Auto, Preset::Ultra, false, false) == AntiAliasing::FXAA, "Ultra FXAA fallback");
  ok &= Check(ResolvePreset(Preset::Auto, false, false) == Preset::Low, "Vulkan raster fallback");
  ok &= Check(ResolvePreset(Preset::Auto, true, true) == Preset::Medium, "Metal hybrid default");
  ok &= Check(ResolvePreset(Preset::Auto, true, false) == Preset::Low, "Metal without native shaders");
  ok &= Check(ResolveAA(AntiAliasing::DLAA, Preset::Medium, true, false) == AntiAliasing::Off, "Revalidate unsupported AA");
  ok &= Check(RenderSize(options._Settings, { 2560, 1440 }, true) == Resolution{ 1920, 1080 }, "Retina ceiling");
  ok &= Check(RenderSize(options._Settings, { 2560, 1600 }, true) == Resolution{ 1728, 1080 }, "Retain aspect ratio");
  ok &= Check(RenderSize(options._Settings, { 2560, 1440 }, false) == Resolution{ 2560, 1440 }, "Windows native");
  ok &= Check(!ParseGraphicsOption("--render-size", "1920x1080junk", options), "Reject malformed dimensions");
  ok &= Check(!ParseGraphicsOption("--gi-samples", "9", options), "Reject invalid samples");
  ok &= Check(ParseGraphicsOption("--gi-samples", "0", options) && options._Settings._Preset == Preset::Medium, "Shadows only");
  ok &= Check(ParseGraphicsOption("--preset", "ultra", options) && options._GiSamples == -1, "Restore preset samples");
  ok &= Check(ParseGraphicsOption("--render-size", "1600x900", options), "Explicit internal size");
  ok &= Check(ParseGraphicsOption("--aa", "fxaa", options), "Explicit AA");
  ok &= Check(!options._Settings._ObjectBlur && !ResolveObjectBlur(Preset::Ultra, false)._Pairs,
              "Existing Ultra output is opt-in for motion blur");
  ok &= Check(!ParseGraphicsOption("--motion-blur", "fast", options), "Reject malformed blur choice");
  ok &= Check(ParseGraphicsOption("--motion-blur", "off", options) && !options._Settings._ObjectBlur,
              "Disable per-object blur");
  ok &= Check(ParseGraphicsOption("--motion-blur", "on", options) && options._Settings._ObjectBlur,
              "Enable per-object blur");
  const auto medium = ResolveObjectBlur(Preset::Medium, true);
  ok &= Check(!ResolveObjectBlur(Preset::Low, true)._Pairs && medium._Pairs == 2u
           && medium._ShutterFraction == 0.25f && medium._MaxPixels1080 == 8.0f
           && medium._Compact && medium._Range == 12.0f && medium._Hysteresis == 2.0f
           && !ResolveObjectBlur(Preset::Ultra, true)._Compact && !ResolveObjectBlur(Preset::Ultra, true)._Range
           && ResolveObjectBlur(Preset::High, true)._Pairs == 4u
           && ResolveObjectBlur(Preset::Ultra, true)._Pairs == 6u, "Per-object blur budgets");
  const auto file = std::filesystem::temp_directory_path() /
    ( "hal-graphics-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json" );
  ok &= Check(SaveGraphics(file, options._Settings), "Save graphics preferences");
  const auto saved = LoadGraphics(file);
  ok &= Check(saved._ObjectBlur && saved._AA == AntiAliasing::FXAA && saved._Preset == Preset::Ultra
           && saved._RenderSize == Resolution{ 1600, 900 }, "Restore graphics preferences");
  std::ofstream(file) << "{bad";
  ok &= Check(LoadGraphics(file)._Preset == Preset::Auto, "Corrupt settings recover to Auto");
  std::filesystem::remove(file);
  return ok;
}

void MakeFlatFloor( RTRT::Physics::PhysicsWorld & ioPhysics, float iHalfSize = 60.0f )
{
  RTRT::Physics::BodyDesc floor;
  floor._MotionType  = RTRT::Physics::MotionType::Static;
  floor._ShapeType   = RTRT::Physics::ShapeType::Box;
  floor._Layer       = RTRT::Physics::CollisionLayer::StaticWorld;
  floor._Position    = Vec3(0.0f, -0.5f, 0.0f);
  floor._HalfExtents = Vec3(iHalfSize, 0.5f, iHalfSize);
  ioPhysics.AddBody(floor);
}

// ----------------------------------------------------------------------------
// 1. Config & HalWorld Custom Component Pool Persistence
// ----------------------------------------------------------------------------
bool TestConfigAndWorldPoolPersistence()
{
  Hal::HalMovementConfig cfg;
  const std::string cfgPath = Hal::ResolveHalPath("Config/GameplayConfig.json");
  if ( !Check(Hal::HalMovementConfig::LoadFromJsonFile(cfgPath, cfg), "Load GameplayConfig.json") )
    return false;

  bool ok = true;
  ok &= Check(std::fabs(cfg._MaxGroundSpeed - 10.5f) < 1e-3f, "maxGroundSpeed == 10.5");
  ok &= Check(std::fabs(cfg._AirControl - 0.65f) < 1e-3f, "airControl == 0.65");
  ok &= Check(std::fabs(cfg._JumpSpeed - 7.8f) < 1e-3f, "jumpSpeed == 7.8");
  ok &= Check(std::fabs(cfg._Gravity - 22.0f) < 1e-3f, "gravity == 22.0");
  ok &= Check(std::fabs(cfg._StepUpHeight - 0.45f) < 1e-3f, "stepUpHeight == 0.45");
  ok &= Check(std::fabs(cfg._MaxSlopeDeg - 46.0f) < 1e-3f, "maxSlopeDeg == 46.0");

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld src;
  Hal::RegisterHalComponentPools(src);

  const auto spEnt = src.CreateEntity("Spawn");
  src.GetTransform(spEnt)->_LocalPos = Vec3(1.0f, 0.5f, -2.0f);
  src.AddComponent<Hal::HalPlayerSpawnComponent>(spEnt, Hal::HalPlayerSpawnComponent{ 45.0f, true });

  const auto stEnt = src.CreateEntity("Station");
  src.AddComponent<Hal::HalGymStationComponent>(stEnt, Hal::HalGymStationComponent{ "stairs", "Stairs", "Climb", 8.0f });

  const auto cpEnt = src.CreateEntity("CP0");
  src.AddComponent<Hal::HalKitingCheckpointComponent>(cpEnt, Hal::HalKitingCheckpointComponent{ "figure8", 3u, 2.75f });

  std::string jsonStr;
  ok &= Check(RTRT::World::Serializer::SaveWorldToString(src, assets, jsonStr), "SaveWorldToString");

  RTRT::World::EntityWorld dst;
  Hal::RegisterHalComponentPools(dst);
  ok &= Check(RTRT::World::Serializer::LoadWorldFromString(jsonStr, dst, assets), "LoadWorldFromString");

  const auto dstSpawn = Hal::FindPlayerSpawnEntity(dst);
  ok &= Check(dstSpawn.IsValid(), "Round-tripped spawn entity exists");
  if ( dstSpawn.IsValid() )
  {
    const auto * sp = dst.GetComponent<Hal::HalPlayerSpawnComponent>(dstSpawn);
    ok &= Check(sp && std::fabs(sp->_SpawnYawDeg - 45.0f) < 1e-3f, "Spawn yaw round-tripped");
  }

  const auto * stPool = dst.TryGetPool<Hal::HalGymStationComponent>();
  ok &= Check(stPool && ( stPool->Size() == 1u ) && ( stPool->Data()[0]._StationId == "stairs" ), "Station round-tripped");

  const auto * cpPool = dst.TryGetPool<Hal::HalKitingCheckpointComponent>();
  ok &= Check(cpPool && ( cpPool->Size() == 1u ) && ( cpPool->Data()[0]._OrderIndex == 3u ), "Checkpoint round-tripped");

  return ok;
}

// ----------------------------------------------------------------------------
// 2. Omnidirectional 10.5 m/s Kiting, Jump Apex, Coyote, Buffer & Air Control
// ----------------------------------------------------------------------------
bool TestOmnidirectionalKitingAndAirControl()
{
  Hal::HalMovementConfig cfg;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  if ( !Check(physics.Initialize(Vec3(0.0f, -cfg._Gravity, 0.0f)), "PhysicsWorld::Initialize") )
    return false;
  MakeFlatFloor(physics);

  Hal::HalPlayerController ctrl;
  RTRT::Core::EntityHandle playerEnt;
  if ( !Check(ctrl.SpawnPlayer(Vec3(0.0f, 0.05f, 0.0f), 0.0f, cfg, world, physics, playerEnt), "SpawnPlayer") )
    return false;

  // Settle on ground
  Hal::HalMoveInput idle;
  for ( int i = 0; i < 10; ++i )
    ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);

  bool ok = true;
  auto measureDirSpeed = [&]( float iFwd, float iRight, const char * iLabel ) {
    Hal::HalMoveInput in;
    in._MoveForward = iFwd;
    in._MoveRight   = iRight;
    for ( int i = 0; i < 30; ++i )
      ctrl.FixedTick(kFixedDt, in, cfg, world, physics, playerEnt);
    const auto * p = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
    const bool match = p && ( std::fabs(p->_LastHorizontalSpeed - cfg._MaxGroundSpeed) <= 0.20f );
    if ( !match && p )
      std::cerr << "    " << iLabel << " speed = " << p->_LastHorizontalSpeed << std::endl;
    ok &= Check(match, iLabel);

    // Stop crisply
    for ( int i = 0; i < 25; ++i )
      ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);
    const auto * pStop = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
    ok &= Check(pStop && ( pStop->_LastHorizontalSpeed < 0.1f ), "Crisp stop after release");
  };

  measureDirSpeed( 1.0f,  0.0f, "Forward speed == 10.5 m/s");
  measureDirSpeed(-1.0f,  0.0f, "Backward speed == 10.5 m/s");
  measureDirSpeed( 0.0f, -1.0f, "Left strafe speed == 10.5 m/s");
  measureDirSpeed( 0.0f,  1.0f, "Right strafe speed == 10.5 m/s");

  // Jump apex ~1.38 m
  ctrl.RespawnPlayer(Vec3(0.0f, 0.05f, 0.0f), 0.0f, cfg, world, physics, playerEnt);
  for ( int i = 0; i < 10; ++i )
    ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);

  float maxY = 0.0f;
  bool jumped = false;
  Hal::HalMoveInput jumpIn;
  jumpIn._JumpPressed = true;
  jumpIn._JumpHeld    = true;
  ctrl.FixedTick(kFixedDt, jumpIn, cfg, world, physics, playerEnt, &jumped);
  ok &= Check(jumped, "Jump launched");

  for ( int i = 0; i < 60; ++i )
  {
    Hal::HalMoveInput airIn;
    airIn._MoveRight = 1.0f; // 65% air control steer right while airborne
    ctrl.FixedTick(kFixedDt, airIn, cfg, world, physics, playerEnt);
    const auto * p = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
    if ( p )
      maxY = std::max(maxY, p->_Position.y);
  }
  const auto * pAfterJump = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  ok &= Check(( maxY >= 1.25f ) && ( maxY <= 1.55f ), "Jump apex near ~1.38 m");
  ok &= Check(pAfterJump && ( pAfterJump->_Position.x > 1.5f ), "65% mid-air strafe redirection");

  // Coyote time jump after brief airborne ticks
  auto * pMut = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  pMut->_Grounded    = false;
  pMut->_CoyoteTimer = cfg._CoyoteTimeSec;
  bool coyoteJumped = false;
  ctrl.FixedTick(kFixedDt, jumpIn, cfg, world, physics, playerEnt, &coyoteJumped);
  ok &= Check(coyoteJumped, "Coyote time allows delayed jump");

  // Jump buffering prior to landing (0.10 m drop takes ~0.095 s < 0.12 s buffer window)
  ctrl.RespawnPlayer(Vec3(0.0f, 0.10f, 0.0f), 0.0f, cfg, world, physics, playerEnt);
  bool bufferedJumped = false;
  for ( int i = 0; i < 12; ++i )
  {
    Hal::HalMoveInput bufIn;
    bufIn._JumpPressed = ( i == 0 );
    bool j = false;
    ctrl.FixedTick(kFixedDt, bufIn, cfg, world, physics, playerEnt, &j);
    if ( j )
      bufferedJumped = true;
  }
  ok &= Check(bufferedJumped, "Jump buffer triggers on landing");

  return ok;
}

// ----------------------------------------------------------------------------
// 3. Movement Gym: Stairs (blind backward), Ramps, Steep Wall, Crouch & RocketJump
// ----------------------------------------------------------------------------
bool TestGymStairsRampsCrouchAndRocketJump()
{
  Hal::HalMovementConfig cfg;
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  if ( !Check(Hal::BuildMovementGymWorld(world, assets), "BuildMovementGymWorld") )
    return false;

  RTRT::Physics::PhysicsWorld physics;
  if ( !Check(physics.Initialize(Vec3(0.0f, -cfg._Gravity, 0.0f)), "PhysicsWorld::Initialize") )
    return false;
  world.UpdateTransformHierarchy();
  physics.SyncCollidersFromWorld(world, assets);

  Hal::HalPlayerController ctrl;
  RTRT::Core::EntityHandle playerEnt;
  if ( !Check(ctrl.SpawnPlayer(Vec3(0.0f, 0.05f, 0.0f), 0.0f, cfg, world, physics, playerEnt), "SpawnPlayer") )
    return false;

  bool ok = true;

  auto runBackpedal = [&]( const Vec3 & iStart, float iStartYawDeg, int iTicks ) -> Vec3 {
    ctrl.RespawnPlayer(iStart, iStartYawDeg, cfg, world, physics, playerEnt);
    Hal::HalMoveInput idle;
    for ( int i = 0; i < 8; ++i )
      ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);

    Hal::HalMoveInput back;
    back._MoveForward = -1.0f; // facing +Z (yaw 180) so backpedaling moves along -Z up the flight!
    for ( int i = 0; i < iTicks; ++i )
      ctrl.FixedTick(kFixedDt, back, cfg, world, physics, playerEnt);

    return world.GetComponent<Hal::HalPlayerComponent>(playerEnt)->_Position;
  };

  // Stairs (all aligned rising along -Z to z = -22)
  const Vec3 s015 = runBackpedal(Vec3(-24.0f, 0.05f, -14.2f), 180.0f, 80);
  const Vec3 s030 = runBackpedal(Vec3(-19.5f, 0.05f, -15.0f), 180.0f, 80);
  const Vec3 s044 = runBackpedal(Vec3(-15.0f, 0.05f, -15.2f), 180.0f, 55);
  const Vec3 s055 = runBackpedal(Vec3(-10.5f, 0.05f, -15.5f), 180.0f, 80);

  std::cout << "    stairs y: 0.15=" << s015.y << " 0.30=" << s030.y
            << " 0.44=(" << s044.x << "," << s044.y << "," << s044.z << ")"
            << " 0.55=" << s055.y << std::endl;
  ok &= Check(s015.y > 2.2f, "Blind backpedal climbs 0.15 m stairs");
  ok &= Check(s030.y > 2.2f, "Blind backpedal climbs 0.30 m stairs");
  ok &= Check(s044.y > 2.4f, "Blind backpedal climbs 0.44 m stairs");
  ok &= Check(s055.y < 1.2f, "0.55 m stairs block passive walk-up (>0.45 m limit)");

  // Ramps (15°, 30°, 45° walkable, 52° blocked)
  const Vec3 r15 = runBackpedal(Vec3(11.0f, 0.05f, -9.5f), 180.0f, 110);
  const Vec3 r30 = runBackpedal(Vec3(16.0f, 0.05f, -15.5f), 180.0f, 80);
  const Vec3 r45 = runBackpedal(Vec3(21.0f, 0.05f, -17.5f), 180.0f, 80);
  const Vec3 r52 = runBackpedal(Vec3(26.0f, 0.05f, -18.2f), 180.0f, 80);

  ok &= Check(r15.y > 2.8f, "Climbs 15 deg ramp");
  ok &= Check(r30.y > 2.8f, "Climbs 30 deg ramp");
  ok &= Check(r45.y > 2.8f, "Climbs 45 deg ramp");
  ok &= Check(r52.y < 1.8f, "52 deg steep wall rejects walk-up (>46 deg limit)");

  // Crouch vent (1.15 m clearance at x=24, z=9..19)
  ctrl.RespawnPlayer(Vec3(24.0f, 0.05f, 7.5f), 180.0f, cfg, world, physics, playerEnt);
  Hal::HalMoveInput crouchFwd;
  crouchFwd._MoveForward = 1.0f;
  crouchFwd._CrouchHeld  = true;
  for ( int i = 0; i < 65; ++i )
    ctrl.FixedTick(kFixedDt, crouchFwd, cfg, world, physics, playerEnt);

  const auto * pInside = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  ok &= Check(pInside && pInside->_Position.z > 11.5f && pInside->_Position.z < 18.0f, "Crouched player enters 1.15 m vent");

  // Attempt uncrouch inside vent — must stay crouched
  Hal::HalMoveInput standIdle;
  for ( int i = 0; i < 10; ++i )
    ctrl.FixedTick(kFixedDt, standIdle, cfg, world, physics, playerEnt);
  const auto * pBlocked = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  ok &= Check(pBlocked && pBlocked->_Crouched, "Uncrouch blocked inside 1.15 m vent");

  // Exit vent and uncrouch
  Hal::HalMoveInput standFwd;
  standFwd._MoveForward = 1.0f;
  for ( int i = 0; i < 120; ++i )
    ctrl.FixedTick(kFixedDt, standFwd, cfg, world, physics, playerEnt);
  const auto * pOut = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  ok &= Check(pOut && !pOut->_Crouched && pOut->_Position.z > 19.5f, "Uncrouches after exiting vent");

  // 12 m drop landing (zero fall damage, drop telemetry recorded)
  ctrl.RespawnPlayer(Vec3(-32.0f, 12.1f, 34.0f), 0.0f, cfg, world, physics, playerEnt);
  Hal::HalMoveInput idle;
  for ( int i = 0; i < 120; ++i )
    ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);
  const auto * pDrop = world.GetComponent<Hal::HalPlayerComponent>(playerEnt);
  ok &= Check(pDrop && pDrop->_Grounded && ( pDrop->_MaxDropHeight > 11.0f ), "12 m drop lands safely and records telemetry");

  // Rocket-jump vertical impulse > 3.2 m apex
  ctrl.RespawnPlayer(Vec3(0.0f, 0.05f, -28.0f), 0.0f, cfg, world, physics, playerEnt);
  for ( int i = 0; i < 10; ++i )
    ctrl.FixedTick(kFixedDt, idle, cfg, world, physics, playerEnt);

  float peakRj = 0.0f;
  Hal::HalMoveInput rjIn;
  rjIn._TestRocketJumpPressed = true;
  for ( int i = 0; i < 90; ++i )
  {
    ctrl.FixedTick(kFixedDt, ( i == 0 ) ? rjIn : idle, cfg, world, physics, playerEnt);
    peakRj = std::max(peakRj, world.GetComponent<Hal::HalPlayerComponent>(playerEnt)->_Position.y);
  }
  std::cout << "    rocket-jump peak y=" << peakRj << std::endl;
  ok &= Check(peakRj > 3.2f, "Rocket-jump apex exceeds 3.2 m");

  // Verify .world.json save/load round-trip excludes transient HalPlayer entity
  std::string gymJson;
  ok &= Check(RTRT::World::Serializer::SaveWorldToString(world, assets, gymJson), "Movement Gym SaveWorldToString");
  RTRT::Assets::Registry rtAssets;
  RTRT::World::EntityWorld rtWorld;
  Hal::RegisterHalComponentPools(rtWorld);
  ok &= Check(RTRT::World::Serializer::LoadWorldFromString(gymJson, rtWorld, rtAssets), "Movement Gym LoadWorldFromString");
  ok &= Check(rtWorld.EntityCount() == ( world.EntityCount() - 1u ), "Transient HalPlayer excluded from world save");

  return ok;
}

// ----------------------------------------------------------------------------
// 4. Cleanroom Asset & License Compliance Audit
// ----------------------------------------------------------------------------
bool TestAssetLicenseAudit()
{
  namespace fs = std::filesystem;
  const std::string assetsDirStr = Hal::ResolveHalPath("Assets");
  std::error_code ec;
  const fs::path assetsDir = fs::absolute(fs::path(assetsDirStr), ec).lexically_normal();
  if ( !Check(!ec && fs::exists(assetsDir, ec), "HumorlessHal/Assets directory exists") )
    return false;
  const fs::path manifestPath = assetsDir / "CREDITS_LICENSES.json";

  if ( !Check(fs::exists(manifestPath), "CREDITS_LICENSES.json exists") )
    return false;

  std::ifstream file(manifestPath);
  if ( !Check(file.is_open(), "Open CREDITS_LICENSES.json") )
    return false;

  nlohmann::json manifest;
  try
  {
    file >> manifest;
  }
  catch ( ... )
  {
    return Check(false, "Parse CREDITS_LICENSES.json");
  }

  std::unordered_set<std::string> disallowed;
  if ( manifest.contains("disallowedLicenses") && manifest["disallowedLicenses"].is_array() )
  {
    for ( const auto & lic : manifest["disallowedLicenses"] )
      disallowed.insert(lic.get<std::string>());
  }

  bool ok = true;
  std::unordered_set<std::string> approvedPaths;
  if ( manifest.contains("assets") && manifest["assets"].is_array() )
  {
    for ( const auto & entry : manifest["assets"] )
    {
      const std::string path    = entry.value("path", "");
      const std::string license = entry.value("license", "");
      ok &= Check(!path.empty() && !license.empty(), "Manifest entry has path and license");
      ok &= Check(disallowed.find(license) == disallowed.end(), "Manifest license is allowed");
      approvedPaths.insert(path);
    }
  }

  for ( const auto & it : fs::recursive_directory_iterator(assetsDir, ec) )
  {
    if ( !it.is_regular_file(ec) )
      continue;
    const fs::path itemAbs = fs::absolute(it.path(), ec).lexically_normal();
    const std::string rel = itemAbs.lexically_relative(assetsDir).generic_string();
    if ( ec || rel.empty() || ( rel == "." ) )
    {
      std::cerr << "    Failed to compute relative path for: " << it.path().generic_string() << std::endl;
      ok = false;
      continue;
    }
    if ( rel == "CREDITS_LICENSES.json" )
      continue;
    const bool found = ( approvedPaths.find(rel) != approvedPaths.end() );
    if ( !found )
      std::cerr << "    Unlicensed file in HumorlessHal/Assets/: " << rel << std::endl;
    ok &= Check(found, "Every asset in HumorlessHal/Assets/ has a manifest entry");
  }

  // Hard Quarantine Check: ensure no source file in HumorlessHal/ references legacy root Assets/ folders
  const fs::path srcDir = assetsDir.parent_path() / "Source";
  if ( fs::exists(srcDir, ec) )
  {
    for ( const auto & it : fs::recursive_directory_iterator(srcDir, ec) )
    {
      if ( !it.is_regular_file() )
        continue;
      std::ifstream sf(it.path());
      std::string line;
      while ( std::getline(sf, line) )
      {
        if ( line.find("#include") != std::string::npos )
          continue;
        const size_t firstNonWs = line.find_first_not_of(" \t");
        if ( ( firstNonWs != std::string::npos ) && ( line.compare(firstNonWs, 2u, "//") == 0 ) )
          continue;
        const bool hasLegacyRef =
          ( line.find("RTRT/Assets/") != std::string::npos ) ||
          ( line.find("../Assets/") != std::string::npos ) ||
          ( line.find("Assets/Scenes/") != std::string::npos ) ||
          ( line.find("Assets/Models/") != std::string::npos );
        if ( hasLegacyRef )
          std::cerr << "    Quarantine violation in: " << it.path().generic_string() << " -> " << line << std::endl;
        ok &= Check(!hasLegacyRef, "No HumorlessHal source file references legacy root Assets/");
      }
    }
  }

  return ok;
}

// ----------------------------------------------------------------------------
// 5. Editor Viewport Picking (Greybox Brush + Empty Sky Miss)
// ----------------------------------------------------------------------------
bool TestEditorViewportPicking()
{
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);

  const auto boxEnt = world.CreateEntity("PickableBox");
  world.GetTransform(boxEnt)->_LocalPos = Vec3(0.0f, 1.0f, -5.0f);
  world.MarkTransformDirty(boxEnt);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape        = RTRT::World::GreyboxShapeType::Box;
  brush._Dimensions   = Vec3(2.0f, 2.0f, 2.0f);
  brush._AutoCollider = false;
  world.AddComponent<RTRT::World::GreyboxBrushComponent>(boxEnt, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(world, assets, boxEnt);

  const auto markerEnt = world.CreateEntity("PickableSpawn");
  world.GetTransform(markerEnt)->_LocalPos = Vec3(4.0f, 1.0f, -5.0f);
  world.MarkTransformDirty(markerEnt);
  world.AddComponent<Hal::HalPlayerSpawnComponent>(markerEnt, Hal::HalPlayerSpawnComponent{});

  world.UpdateTransformHierarchy();

  const Vec3 camPos(0.0f, 1.0f, 0.0f);
  const Vec3 camFwd(0.0f, 0.0f, -1.0f);
  const Vec3 camUp(0.0f, 1.0f, 0.0f);
  const Mat4x4 view = glm::lookAt(camPos, camPos + camFwd, camUp);
  const Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), 1280.0f / 720.0f, 0.1f, 300.0f);

  RTRT::Framework::SceneEditor editor;
  const auto hitCenter = editor.PickEntityAtScreenPos(
    world, assets, Vec2(640.0f, 360.0f), Vec2(0.0f), Vec2(1280.0f, 720.0f), view, proj, camPos, camFwd, false);
  const auto hitSky = editor.PickEntityAtScreenPos(
    world, assets, Vec2(20.0f, 20.0f), Vec2(0.0f), Vec2(1280.0f, 720.0f), view, proj, camPos, camFwd, false);

  // Project markerEnt onto screen space to verify marker sphere picking
  const Vec4 clipM = ( proj * view ) * Vec4(4.0f, 1.0f, -5.0f, 1.0f);
  const Vec3 ndcM  = Vec3(clipM) / clipM.w;
  const Vec2 screenM(( ndcM.x * 0.5f + 0.5f ) * 1280.0f, ( 0.5f - ndcM.y * 0.5f ) * 720.0f);
  const auto hitMarker = editor.PickEntityAtScreenPos(
    world, assets, screenM, Vec2(0.0f), Vec2(1280.0f, 720.0f), view, proj, camPos, camFwd, false);

  bool ok = true;
  ok &= Check(hitCenter == boxEnt, "Center ray picks Greybox box");
  ok &= Check(!hitSky.IsValid(), "Corner sky ray returns invalid handle");
  ok &= Check(hitMarker == markerEnt, "Ray picks non-renderable HalPlayerSpawn marker");
  return ok;
}

// ----------------------------------------------------------------------------
// 6. Armor 66% Absorption, Overcharge Caps (100/200), Stagger & Overkill Gibs
// ----------------------------------------------------------------------------
bool TestArmorOverchargeAndGibMath()
{
  Hal::HalCombatDatabase db;
  db.LoadPickupsJson(Hal::ResolveHalPath("Config/Pickups.json"));

  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);

  const auto player = world.CreateEntity("HalPlayer");
  world.AddComponent<Hal::HalPlayerComponent>(player);
  auto & vit = world.AddComponent<Hal::HalVitalityComponent>(player);
  vit._Health = 100.0f;
  vit._Armor  = 100.0f;
  world.AddComponent<Hal::HalWeaponInventoryComponent>(player);

  // Incoming 100 dmg -> ceil(100 * 0.66) = 66 armor dmg, 34 HP dmg
  Hal::HalDamageSystem dmgSys;
  Hal::HalCombatFeedbackBuffer fb;
  const auto attacker = world.CreateEntity("Attacker");
  const Vec3 origin(5.0f, 0.0f, -3.0f);
  world.GetTransform(attacker)->_LocalPos = origin;
  world.UpdateTransformHierarchy();
  const Hal::HalDamageResult r1 = dmgSys.ApplyDamage(
    world, player, 100.0f, Hal::HalDamageType::Bullet, 0.0f, Vec3(0.0f), Vec3(0.0f, 1.0f, 0.0f),
    attacker, false, 0.0f, &fb);

  bool ok = true;
  ok &= Check(fb._PlayerDamageTaken == 100.0f && fb._HasDamageOrigin && fb._LastDamageOrigin == origin,
              "Armored hit points toward the attacker, not the impact on Hal");
  fb.ClearFrameEvents();
  ok &= Check(!fb._HasDamageOrigin && fb._PlayerDamageTaken == 0.0f, "Damage feedback clears after consumption");
  ok &= Check(std::fabs(r1._ArmorDamage - 66.0f) < 1e-3f, "66% armor damage == 66");
  ok &= Check(std::fabs(r1._HealthDamage - 34.0f) < 1e-3f, "34% health damage == 34");
  ok &= Check(std::fabs(vit._Armor - 34.0f) < 1e-3f && std::fabs(vit._Health - 66.0f) < 1e-3f, "Remaining 66 HP / 34 AR");

  // Pickup caps: standard medkit stops at 100, overcharge pill & ankh reach 200
  Hal::HalWeaponSystem wepSys;
  Hal::HalPickupSystem pkSys;
  RTRT::Assets::Registry assets;
  const auto medEnt = world.CreateEntity("Medkit");
  world.GetTransform(medEnt)->_LocalPos = Vec3(0.0f, 0.9f, 0.0f);
  auto & medPk = world.AddComponent<Hal::HalPickupComponent>(medEnt);
  medPk._PickupId = "medkit";
  pkSys.FixedTick(kFixedDt, db, wepSys, player, world, assets, &fb);
  ok &= Check(std::fabs(vit._Health - 100.0f) < 1e-3f, "Medkit caps cleanly at 100 HP");

  const auto ankhEnt = world.CreateEntity("Ankh");
  world.GetTransform(ankhEnt)->_LocalPos = Vec3(0.0f, 0.9f, 0.0f);
  auto & ankhPk = world.AddComponent<Hal::HalPickupComponent>(ankhEnt);
  ankhPk._PickupId = "ankh_heart";
  pkSys.FixedTick(kFixedDt, db, wepSys, player, world, assets, &fb);
  ok &= Check(std::fabs(vit._Health - 200.0f) < 1e-3f, "Ankh Heart overcharges to 200 HP");

  // Stagger & Overkill Gib on target dummy (55 HP)
  const auto dummy = world.CreateEntity("GibDummy");
  auto & dVit = world.AddComponent<Hal::HalVitalityComponent>(dummy);
  dVit._Health           = 55.0f;
  dVit._MaxHealth        = 55.0f;
  dVit._StaggerThreshold = 65.0f;
  const Hal::HalDamageResult stag = dmgSys.ApplyDamage(
    world, dummy, 10.0f, Hal::HalDamageType::Buckshot, 70.0f, Vec3(0.0f), Vec3(0.0f, 1.0f, 0.0f), player, false, 0.0f, &fb);
  ok &= Check(stag._Staggered, "Burst >= stagger threshold triggers stagger");

  // 100 dmg drops 45 HP -> -55 HP (<= -0.35 * 55) -> gibbed!
  const Hal::HalDamageResult kill = dmgSys.ApplyDamage(
    world, dummy, 100.0f, Hal::HalDamageType::Bullet, 0.0f, Vec3(0.0f), Vec3(0.0f, 1.0f, 0.0f), player, false, 0.0f, &fb);
  ok &= Check(kill._Killed && kill._Gibbed, "Overkill <= -35% MaxHP triggers gib");
  return ok;
}

// ----------------------------------------------------------------------------
// 7. Hitscan Weapons, Shotgun 14-Pellet Fan, Minigun Spinup & Ammo Pools
// ----------------------------------------------------------------------------
bool TestWeaponsHitscanAndAmmoPools()
{
  Hal::HalCombatDatabase db;
  bool ok = true;
  ok &= Check(db.LoadWeaponsJson(Hal::ResolveHalPath("Config/Weapons.json")), "Load Weapons.json");

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -22.0f, 0.0f));

  const auto player = world.CreateEntity("HalPlayer");
  auto & inv = world.AddComponent<Hal::HalWeaponInventoryComponent>(player);
  Hal::HalWeaponSystem wepSys;
  wepSys.GrantAllWeaponsAndAmmo(inv, db);

  // Target dummy directly ahead at z = -6 (close range for full 14-pellet shotgun fan)
  const auto dummy = world.CreateEntity("Dummy");
  world.GetTransform(dummy)->_LocalPos = Vec3(0.0f, 1.0f, -6.0f);
  world.UpdateTransformHierarchy();
  auto & dVit = world.AddComponent<Hal::HalVitalityComponent>(dummy);
  dVit._Health    = 500.0f;
  dVit._MaxHealth = 500.0f;
  RTRT::Physics::BodyDesc bd;
  bd._MotionType  = RTRT::Physics::MotionType::Kinematic;
  bd._ShapeType   = RTRT::Physics::ShapeType::Box;
  bd._Layer       = RTRT::Physics::CollisionLayer::KinematicHitbox;
  bd._Position    = Vec3(0.0f, 1.0f, -6.0f);
  bd._HalfExtents = Vec3(1.5f, 1.5f, 0.5f);
  bd._Entity      = dummy;
  physics.AddBody(bd);

  Hal::HalDamageSystem dmgSys;
  Hal::HalCombatFeedbackBuffer fb;
  const Vec3 eye(0.0f, 1.0f, 0.0f), fwd(0.0f, 0.0f, -1.0f), right(1.0f, 0.0f, 0.0f), up(0.0f, 1.0f, 0.0f);

  // Pistol fires free (infinite pool)
  Hal::HalWeaponInput fire;
  fire._FireHeld = true;
  wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(std::fabs(dVit._Health - 478.0f) < 1e-2f, "Pistol deals 22 dmg");

  inv._DualPistols = true;
  for ( int shot = 0; shot < 3; ++shot )
  {
    Hal::HalCombatFeedbackBuffer effects;
    inv._FireCooldown = 0.0f;
    wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &effects);
    const bool left = shot == 1;
    ok &= Check(inv._LastDualShot == ( left ? Hal::HalPistolHand::Left : Hal::HalPistolHand::Right ),
                "Dual pistol firing hand alternates right-left-right");
    ok &= Check(effects._Tracers.size() == 1u, "One tracer per dual pistol shot");
    if ( effects._Tracers.empty() )
      continue;
    const auto & tracer = effects._Tracers.front();
    ok &= Check(left ? tracer._Start.x < 0.0f : tracer._Start.x > 0.0f, "Tracer starts on firing side");
    bool flash = false, sparks = false;
    for ( const auto & event : effects._Vfx )
    {
      if ( event._PresetName == "MuzzleFlash" )
        flash = glm::length(event._Origin - tracer._Start) < 1e-4f;
      if ( event._PresetName == "ImpactSparks" )
        sparks = glm::length(event._Origin - tracer._End) < 1e-4f;
    }
    ok &= Check(flash && sparks, "Dual pistol flash and impact match tracer endpoints");
  }
  inv._DualPistols = false;

  // Switch to Shotgun (0.18 s swap; wait 18 ticks so Pistol's 0.286 s cooldown also clears)
  Hal::HalWeaponInput selSg;
  selSg._SelectSlot = 1;
  wepSys.FixedTick(kFixedDt, selSg, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  Hal::HalWeaponInput idle;
  for ( int i = 0; i < 18; ++i )
    wepSys.FixedTick(kFixedDt, idle, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);

  const float hpBeforeSg = dVit._Health;
  const int32_t shBefore = inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Shells)];
  wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Shells)] == shBefore - 2, "Shotgun consumes 2 shells");
  ok &= Check(( hpBeforeSg - dVit._Health ) >= 160.0f, "Shotgun 14-pellet fan lands heavy close-range burst");

  // Switch to Minigun and confirm 0.22 s spin-up delays first round then consumes bullets
  Hal::HalWeaponInput selMg;
  selMg._SelectSlot = 2;
  wepSys.FixedTick(kFixedDt, selMg, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  for ( int i = 0; i < 54; ++i )
    wepSys.FixedTick(kFixedDt, idle, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);

  const int32_t bltStart = inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Bullets)];
  wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Bullets)] == bltStart, "Minigun spins up before firing");
  for ( int i = 0; i < 18; ++i )
    wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Bullets)] < bltStart, "Minigun fires after 0.22 s spin-up");

  // Verify killing a dummy removes its hitbox (no ghost sparks/decals) and respawn restores it.
  {
    const auto d2 = world.CreateEntity("GhostCheckDummy");
    world.GetTransform(d2)->_LocalPos = Vec3(8.0f, 1.0f, -6.0f);
    world.UpdateTransformHierarchy();
    auto & v2 = world.AddComponent<Hal::HalVitalityComponent>(d2);
    v2._Health    = 20.0f;
    v2._MaxHealth = 20.0f;
    auto & dm2 = world.AddComponent<Hal::HalTargetDummyComponent>(d2);
    dm2._BaseHealth      = 20.0f;
    dm2._RespawnDelaySec = 2.5f;
    RTRT::Physics::ColliderComponent c2;
    c2._MotionType  = RTRT::Physics::MotionType::Kinematic;
    c2._ShapeType   = RTRT::Physics::ShapeType::Box;
    c2._Layer       = RTRT::Physics::CollisionLayer::KinematicHitbox;
    c2._HalfExtents = Vec3(0.6f, 1.0f, 0.4f);
    c2._Dirty       = true;
    world.AddComponent<RTRT::Physics::ColliderComponent>(d2, c2);
    physics.SyncCollidersFromWorld(world, assets);

    Hal::HalWeaponInput selPistol;
    selPistol._SelectSlot = 0;
    wepSys.FixedTick(kFixedDt, selPistol, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    for ( int i = 0; i < 18; ++i )
      wepSys.FixedTick(kFixedDt, idle, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);

    // Shot 1 kills dummy (22 dmg > 20 HP)
    fb.ClearFrameEvents();
    wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    ok &= Check(v2._Dead, "GhostCheckDummy killed by pistol");

    // Wait cooldown and fire through empty spot — must NOT hit or spawn ImpactSparks/decals!
    for ( int i = 0; i < 20; ++i )
      wepSys.FixedTick(kFixedDt, idle, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    fb.ClearFrameEvents();
    wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    bool spawnedImpactSparks = false;
    for ( const auto & vfx : fb._Vfx )
    {
      if ( vfx._PresetName == "ImpactSparks" )
        spawnedImpactSparks = true;
    }
    ok &= Check(!spawnedImpactSparks && fb._Decals.empty(), "No ghost ImpactSparks or decals on dead dummy spot");

    // Respawn dummy after 2.6 s and confirm shot hits again
    for ( int i = 0; i < 160; ++i )
      dmgSys.TickVitalityAndDummies(kFixedDt, world, &physics);
    ok &= Check(!v2._Dead, "GhostCheckDummy respawned");
    for ( int i = 0; i < 20; ++i )
      wepSys.FixedTick(kFixedDt, idle, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    fb.ClearFrameEvents();
    wepSys.FixedTick(kFixedDt, fire, db, dmgSys, player, Vec3(8.0f, 1.0f, 0.0f), fwd, right, up, world, assets, physics, &fb);
    ok &= Check(fb._HitConfirmed && v2._Dead, "Respawned dummy hitbox restored");
  }

  return ok;
}

// ----------------------------------------------------------------------------
// 8. Projectiles: Rocket Splash, Bounce Grenade Bank-Shot & Laser Pierce
// ----------------------------------------------------------------------------
bool TestProjectilesSplashBounceAndPierce()
{
  Hal::HalMovementConfig movCfg;
  Hal::HalDamageSystem dmgSys;
  Hal::HalProjectileSystem projSys;
  Hal::HalCombatFeedbackBuffer fb;

  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -movCfg._Gravity, 0.0f));
  MakeFlatFloor(physics);

  // Wall at z = -10 to test grenade bounce
  RTRT::Physics::BodyDesc wall;
  wall._MotionType  = RTRT::Physics::MotionType::Static;
  wall._ShapeType   = RTRT::Physics::ShapeType::Box;
  wall._Layer       = RTRT::Physics::CollisionLayer::StaticWorld;
  wall._Position    = Vec3(0.0f, 3.0f, -10.0f);
  wall._HalfExtents = Vec3(8.0f, 3.0f, 0.5f);
  physics.AddBody(wall);

  // Bounce grenade launched toward wall
  const auto grn = world.CreateEntity("TestGrenade");
  world.GetTransform(grn)->_LocalPos = Vec3(0.0f, 2.0f, -7.0f);
  Hal::HalProjectileComponent gp;
  gp._WeaponId          = Hal::HalWeaponId::GrenadeLauncher;
  gp._DamageType        = Hal::HalDamageType::Explosive;
  gp._Velocity          = Vec3(0.0f, 2.0f, -20.0f);
  gp._GravityScale      = 1.0f;
  gp._Radius            = 0.16f;
  gp._SplashDamage      = 150.0f;
  gp._SplashRadius      = 6.2f;
  gp._MaxBounces        = 4u;
  gp._BounceRestitution = 0.6f;
  gp._MaxLifetime       = 2.2f;
  world.AddComponent<Hal::HalProjectileComponent>(grn, gp);

  for ( int i = 0; i < 20; ++i )
    projSys.FixedTick(kFixedDt, movCfg, dmgSys, world, physics, &fb);
  const auto * gpAfter = world.GetComponent<Hal::HalProjectileComponent>(grn);
  bool ok = true;
  ok &= Check(gpAfter && ( gpAfter->_BounceCount >= 1u ) && ( gpAfter->_Velocity.z > 0.0f ), "Bounce grenade reflects off wall");

  // Laser Repeater pierces 1 target and hits second target behind it
  auto spawnTarget = [&]( const char * iName, float iX, float iZ ) -> RTRT::Core::EntityHandle {
    const auto e = world.CreateEntity(iName);
    world.GetTransform(e)->_LocalPos = Vec3(iX, 1.5f, iZ);
    world.UpdateTransformHierarchy();
    auto & v = world.AddComponent<Hal::HalVitalityComponent>(e);
    v._Health = 60.0f;
    v._MaxHealth = 60.0f;
    RTRT::Physics::BodyDesc b;
    b._MotionType  = RTRT::Physics::MotionType::Kinematic;
    b._ShapeType   = RTRT::Physics::ShapeType::Box;
    b._Layer       = RTRT::Physics::CollisionLayer::KinematicHitbox;
    b._Position    = Vec3(iX, 1.5f, iZ);
    b._HalfExtents = Vec3(0.6f, 1.0f, 0.4f);
    b._Entity      = e;
    physics.AddBody(b);
    return e;
  };
  const auto t1 = spawnTarget("Pierce1", 12.0f, -4.0f);
  const auto t2 = spawnTarget("Pierce2", 12.0f, -7.5f);

  const auto bolt = world.CreateEntity("TestLaser");
  world.GetTransform(bolt)->_LocalPos = Vec3(12.0f, 1.5f, -1.0f);
  Hal::HalProjectileComponent lp;
  lp._WeaponId     = Hal::HalWeaponId::LaserRepeater;
  lp._DamageType   = Hal::HalDamageType::Energy;
  lp._Velocity     = Vec3(0.0f, 0.0f, -75.0f);
  lp._Radius       = 0.14f;
  lp._DirectDamage = 32.0f;
  lp._MaxPierces   = 1u;
  lp._MaxLifetime  = 2.0f;
  world.AddComponent<Hal::HalProjectileComponent>(bolt, lp);

  for ( int i = 0; i < 15; ++i )
    projSys.FixedTick(kFixedDt, movCfg, dmgSys, world, physics, &fb);
  ok &= Check(std::fabs(world.GetComponent<Hal::HalVitalityComponent>(t1)->_Health - 28.0f) < 1e-2f, "Laser hits target 1 for 32 dmg");
  ok &= Check(std::fabs(world.GetComponent<Hal::HalVitalityComponent>(t2)->_Health - 28.0f) < 1e-2f, "Laser pierces and hits target 2 for 32 dmg");

  // Rocket splash damages target inside radius & respects wall occlusion
  const auto r1 = spawnTarget("SplashIn", 24.0f, -4.0f);
  const auto rkt = world.CreateEntity("TestRocket");
  world.GetTransform(rkt)->_LocalPos = Vec3(24.0f, 1.5f, -3.5f);
  Hal::HalProjectileComponent rp;
  rp._WeaponId     = Hal::HalWeaponId::RocketLauncher;
  rp._DamageType   = Hal::HalDamageType::Explosive;
  rp._Velocity     = Vec3(0.0f, 0.0f, -38.0f);
  rp._Radius       = 0.18f;
  rp._DirectDamage = 120.0f;
  rp._SplashDamage = 100.0f;
  rp._SplashRadius = 5.5f;
  rp._MaxLifetime  = 2.0f;
  world.AddComponent<Hal::HalProjectileComponent>(rkt, rp);

  for ( int i = 0; i < 8; ++i )
    projSys.FixedTick(kFixedDt, movCfg, dmgSys, world, physics, &fb);
  ok &= Check(world.GetComponent<Hal::HalVitalityComponent>(r1)->_Dead, "Rocket direct + splash kills and gibs dummy");
  return ok;
}

// ----------------------------------------------------------------------------
// 9. Firing Range World Generation & Serialization Round-Trip
// ----------------------------------------------------------------------------
bool TestFiringRangeWorldRoundTrip()
{
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  bool ok = true;
  ok &= Check(Hal::BuildFiringRangeWorld(world, assets), "BuildFiringRangeWorld");

  const auto * dummies = world.TryGetPool<Hal::HalTargetDummyComponent>();
  const auto * pickups = world.TryGetPool<Hal::HalPickupComponent>();
  ok &= Check(dummies && ( dummies->Size() >= 14u ), "Firing range has >= 14 target dummies");
  ok &= Check(pickups && ( pickups->Size() >= 8u ), "Firing range has >= 8 pickup pedestals");

  std::string json;
  ok &= Check(RTRT::World::Serializer::SaveWorldToString(world, assets, json), "Firing range SaveWorldToString");

  RTRT::Assets::Registry rtAssets;
  RTRT::World::EntityWorld rtWorld;
  Hal::RegisterHalComponentPools(rtWorld);
  ok &= Check(RTRT::World::Serializer::LoadWorldFromString(json, rtWorld, rtAssets), "Firing range LoadWorldFromString");
  ok &= Check(rtWorld.EntityCount() == world.EntityCount(), "Firing range entity count preserved");
  return ok;
}

// ----------------------------------------------------------------------------
// Enemy visual LOD and restoration on preset change
// ----------------------------------------------------------------------------
bool TestEnemyVisualLod()
{
  Hal::HalEnemyDatabase db;
  if ( !db.LoadEnemiesJson(Hal::ResolveHalPath("Config/Enemies.json")) )
    return false;
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -9.81f, 0.0f));
  Hal::HalEnemySystem system;
  const auto root = system.SpawnEnemy(Hal::HalEnemyArchetype::JackalSwarmer, Vec3(0.0f), 1u, db, world, assets, physics);
  system.SpawnEnemy(Hal::HalEnemyArchetype::OverloadZealot, Vec3(0.0f, 0.0f, -15.0f), 1u, db, world, assets, physics);
  const uint32_t baseMeshCount = assets.MeshCount();
  auto * enemy = world.GetComponent<Hal::HalEnemyComponent>(root);
  if ( !Check(enemy != nullptr, "Spawned Jackal") )
    return false;
  auto * anim = world.GetAnimator(enemy->_AnimatorEntity);
  if ( !Check(anim != nullptr, "Jackal has an animator") )
    return false;
  const Vec3 origin = world.GetTransform(root)->_LocalPos;
  auto updateAt = [&]( float iDistance, Hal::Preset iPreset ) {
    const Vec3 eye = origin + Vec3(0.0f, 0.0f, iDistance);
    system.UpdateVisualLod(world, assets, eye, 90.0f, iPreset);
    world.UpdateAnimationsLod(1.0f / 60.0f, assets, eye, nullptr);
    world.UpdateTransformHierarchy();
    world.UpdateLodGroups(eye);
    world.UpdateSkinning(assets, false);
  };
  auto update = [&]( float iSize, bool iEnabled ) {
    updateAt(enemy->_HalfHeight / iSize, iEnabled ? Hal::Preset::Low : Hal::Preset::Ultra);
  };
  update(0.05f, false);
  bool ok = Check(assets.MeshCount() == baseMeshCount && world.TryGetPool<RTRT::World::LodGroupComponent>()->Empty(),
                  "Full detail starts without generated meshes or LOD groups");
  update(0.05f, true);
  auto * groups = world.TryGetPool<RTRT::World::LodGroupComponent>();
  if ( !Check(!groups->Empty(), "Enemy has generated mesh levels") )
    return false;
  const uint32_t sharedMeshCount = assets.MeshCount();
  uint32_t zealotGroups = 0u;
  for ( const auto & group : groups->Data() )
  {
    const auto * base = assets.GetMesh(group._Meshes[0]);
    const auto * farMesh = assets.GetMesh(group._Meshes[2]);
    ok &= Check(group._ActiveLevel == 2u && base && farMesh && farMesh->TriangleCount() < base->TriangleCount()
      && farMesh->HasSkinning() == base->HasSkinning(), "Far mesh reduces triangles and preserves skinning");
    if ( base && base->_SourcePath.find("OverloadZealot.glb") != std::string::npos )
    {
      ++zealotGroups;
      ok &= Check(base->TriangleCount() >= 2000u, "Keep small layered Zealot parts at full detail");
    }
  }
  ok &= Check(zealotGroups > 0u, "Zealot body receives geometry LOD");
  const float before = anim->_Time;
  bool reused = false;
  for ( int i = 0; i < 4; ++i )
  {
    update(0.115f, true);
    reused |= world.GetLastAnimLodStats()._SkippedGpuSkinCount > 0u;
  }
  ok &= Check(reused && anim->_Time != before && anim->_LastEvalPeriod == 4u, "Reuse poses without stopping animation time");
  ok &= Check(enemy->_VisualLevel == 2u, "Remain in far hysteresis band");
  update(0.13f, true);
  ok &= Check(enemy->_VisualLevel == 1u && anim->_LastEvalPeriod == 2u, "Intermediate pose rate");
  update(0.28f, true);
  ok &= Check(enemy->_VisualLevel == 1u, "Keep intermediate detail inside the near hysteresis band");
  update(0.32f, true);
  ok &= Check(enemy->_VisualLevel == 0u && anim->_LastEvalPeriod == 1u, "Near detail restored");
  update(0.25f, true);
  ok &= Check(enemy->_VisualLevel == 1u, "Enter intermediate detail below 25.2 percent");
  update(0.11f, true);
  ok &= Check(enemy->_VisualLevel == 1u, "Retain intermediate detail above the far entry threshold");
  update(0.10f, true);
  ok &= Check(enemy->_VisualLevel == 2u, "Enter far detail below 10.35 percent");

  updateAt(10.0f, Hal::Preset::Medium);
  ok &= Check(enemy->_VisualLevel == 2u && anim->_LastEvalPeriod == 1u, "Medium restores close motion on a far mesh");
  for ( int i = 0; i < 4; ++i )
  {
    const auto previous = anim->_LastPoseEvalFrame;
    updateAt(13.0f, Hal::Preset::Medium);
    ok &= Check(anim->_LastPoseEvalFrame == previous + 1u, "Medium evaluates every close pose");
  }
  updateAt(15.0f, Hal::Preset::Medium);
  ok &= Check(anim->_LastEvalPeriod == 2u, "Medium staggers poses outside close range");
  updateAt(25.0f, Hal::Preset::Medium);
  ok &= Check(anim->_MinPoseEvalPeriod == 2u, "Keep intermediate pose cadence when retreating");
  updateAt(27.0f, Hal::Preset::Medium);
  ok &= Check(anim->_LastEvalPeriod == 4u, "Medium retains distant pose reuse");
  updateAt(24.0f, Hal::Preset::Medium);
  ok &= Check(anim->_LastEvalPeriod == 2u, "Restore intermediate poses on approach");
  updateAt(13.0f, Hal::Preset::Medium);
  ok &= Check(anim->_LastEvalPeriod == 2u, "Keep intermediate cadence inside the near band");
  updateAt(12.0f, Hal::Preset::Medium);
  ok &= Check(anim->_LastEvalPeriod == 1u, "Restore close poses on approach");
  updateAt(12.0f, Hal::Preset::Low);
  ok &= Check(anim->_LastEvalPeriod == 4u, "Low retains mesh-based pose cadence");
  update(0.05f, false);
  for ( const auto & group : groups->Data() )
    ok &= Check(group._ActiveLevel == 0u, "Quality preset restores the original mesh");
  ok &= Check(anim->_LastEvalPeriod == 1u, "Quality preset restores standard animation cadence");
  ok &= Check(assets.MeshCount() == sharedMeshCount, "LOD changes reuse the same meshes");
  return ok;
}

// ----------------------------------------------------------------------------
// 10. All 5 Enemy Archetypes & Overload Zealot Chain-Explosion
// ----------------------------------------------------------------------------
bool TestEnemyArchetypesAndZealotChain()
{
  Hal::HalEnemyDatabase db;
  bool ok = true;
  ok &= Check(db.LoadEnemiesJson(Hal::ResolveHalPath("Config/Enemies.json")), "Load Enemies.json");

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  Hal::HalMovementConfig movCfg;
  physics.Initialize(Vec3(0.0f, -movCfg._Gravity, 0.0f));
  MakeFlatFloor(physics);

  const auto player = world.CreateEntity("HalPlayer");
  world.AddComponent<Hal::HalPlayerComponent>(player)._Position = Vec3(0.0f, 0.0f, 30.0f);
  world.AddComponent<Hal::HalVitalityComponent>(player)._Team = Hal::HalTeam::Player;

  Hal::HalEnemySystem enemySys;
  Hal::HalDamageSystem dmgSys;
  RTRT::AI::FlowField2D flow;
  Hal::HalCombatFeedbackBuffer fb;

  // Spawn all 5 archetypes
  for ( int i = 0; i < 5; ++i )
    enemySys.SpawnEnemy(static_cast<Hal::HalEnemyArchetype>(i), Vec3(static_cast<float>(i) * 8.0f - 16.0f, 0.0f, 0.0f), 1u, db, world, assets, physics);
  ok &= Check(enemySys.CountAliveEnemies(world) == 5u, "All 5 enemy archetypes spawned");

  // Zealot chain-explosion kills adjacent Jackal Swarmer within 2.25 m inner core
  const auto zealot = enemySys.SpawnEnemy(Hal::HalEnemyArchetype::OverloadZealot, Vec3(0.0f, 0.0f, -15.0f), 2u, db, world, assets, physics);
  const auto jackal = enemySys.SpawnEnemy(Hal::HalEnemyArchetype::JackalSwarmer, Vec3(2.2f, 0.0f, -15.0f), 2u, db, world, assets, physics);
  world.UpdateTransformHierarchy();

  dmgSys.ApplyDamage(world, zealot, 50.0f, Hal::HalDamageType::Bullet, 0.0f, Vec3(0.0f, 1.0f, -15.0f), Vec3(0.0f, 1.0f, 0.0f), player, false, 0.0f, &fb, &physics);
  enemySys.FixedTick(kFixedDt, db, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
  ok &= Check(!world.IsAlive(zealot), "Zealot destroyed");
  ok &= Check(!world.IsAlive(jackal) || world.GetComponent<Hal::HalVitalityComponent>(jackal)->_Dead, "Zealot chain-explosion kills adjacent Jackal");

  // Zealot self-detonation deals a single 40 dmg hit to Hal (no double-damage stacking)
  enemySys.ClearAllEnemies(world, physics);
  auto & pVit = *world.GetComponent<Hal::HalVitalityComponent>(player);
  pVit._Health = 100.0f;
  pVit._Armor  = 0.0f;
  pVit._Dead   = false;
  enemySys.SpawnEnemy(Hal::HalEnemyArchetype::OverloadZealot, Vec3(0.0f, 0.0f, 28.5f), 2u, db, world, assets, physics);
  world.UpdateTransformHierarchy();
  enemySys.FixedTick(kFixedDt, db, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
  ok &= Check(pVit._Health >= 59.5f, "Zealot self-detonation deals single 40 dmg hit (no double stack)");
  return ok;
}

// ----------------------------------------------------------------------------
// 11. Wave Director Paced Trickle, Active Cap, Overlap Rule & Bait Ambush
// ----------------------------------------------------------------------------
bool TestWaveDirectorOverlapAndBaitAmbush()
{
  Hal::HalEnemyDatabase db;
  Hal::HalMovementConfig movCfg;
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -movCfg._Gravity, 0.0f));
  MakeFlatFloor(physics);

  const auto player = world.CreateEntity("HalPlayer");
  world.AddComponent<Hal::HalPlayerComponent>(player)._Position = Vec3(0.0f, 0.0f, 20.0f);
  world.AddComponent<Hal::HalVitalityComponent>(player)._Team = Hal::HalTeam::Player;

  Hal::HalEnemySystem enemySys;
  Hal::HalArenaGateSystem gates;
  Hal::HalWaveDirector director;
  Hal::HalCombatFeedbackBuffer fb;

  // Benchmark mode still spawns at kMaxSpawnsPerTick (16)
  director.StartBenchmarkHorde(40u);
  director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  bool ok = true;
  ok &= Check(enemySys.CountAliveEnemies(world) == Hal::HalWaveDirector::kMaxSpawnsPerTick, "Benchmark spawn throttle == 16/tick");

  // Stress mode keeps the spawn throttle, then replaces casualties by type.
  enemySys.ClearAllEnemies(world, physics);
  director.StartBenchmarkHorde(40u, true);
  auto tick = [&]() {
    director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  };
  tick();
  ok &= Check(enemySys.CountAliveEnemies(world) == 16u, "Stress initial spawn throttle");
  tick();
  tick();
  auto * enemies = world.TryGetPool<Hal::HalEnemyComponent>();
  if ( !Check(enemies && enemies->Handles().size() == 40u, "Stress roster spawned") )
    return false;
  for ( size_t i = 0u; i < 21u; ++i )
    world.GetComponent<Hal::HalVitalityComponent>(enemies->Handles()[i])->_Dead = true;
  tick();
  tick();
  std::array<uint32_t, 5> counts{};
  for ( size_t i = 0; i < enemies->Handles().size(); ++i )
    if ( !world.GetComponent<Hal::HalVitalityComponent>(enemies->Handles()[i])->_Dead )
      ++counts[static_cast<size_t>(enemies->Data()[i]._Archetype)];
  ok &= Check(counts == std::array<uint32_t, 5>{ 16, 8, 8, 4, 4 }, "Stress replaces a burst without counting lingering corpses twice");

  // Reset and verify paced Crucible waves
  enemySys.ClearAllEnemies(world, physics);
  director.StartCrucibleEncounter(world, gates);
  ok &= Check(director.IsActive() && ( director.GetTotalWaves() == 3u ), "Crucible 3-wave encounter active");

  // First tick spawns opening burst (4 enemies)
  director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  ok &= Check(enemySys.CountAliveEnemies(world) == 4u, "Wave 1 opening burst == 4");

  // Stepping 900 ticks (15 s) without killing caps alive count at Wave 1 max (12), leaving 8 pending
  for ( int i = 0; i < 900; ++i )
    director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  ok &= Check(enemySys.CountAliveEnemies(world, 1u) == 12u, "Wave 1 active cap == 12");
  ok &= Check(director.GetPendingSpawns() == 8u, "Wave 1 leaves 8 pending while at cap");

  // Clear Wave 1 alive enemies and let remaining 8 drain over 600 ticks (10 s)
  enemySys.ClearAllEnemies(world, physics);
  for ( int i = 0; i < 600; ++i )
    director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  ok &= Check(director.GetPendingSpawns() == 0u, "Wave 1 drained remaining 8 enemies");

  // Clear remaining Wave 1 enemies -> triggers Wave 2 immediately
  enemySys.ClearAllEnemies(world, physics);
  director.FixedTick(kFixedDt, db, enemySys, gates, player, world, assets, physics, &fb);
  ok &= Check(director.GetCurrentWaveIndex() == 2u, "Wave 2 triggered by <=25% overlap rule");

  // Bait ambush enqueues 6 Zealots
  const uint32_t before = director.GetPendingSpawns();
  director.TriggerBaitAmbush(6u);
  ok &= Check(director.GetPendingSpawns() == before + 6u, "Bait ambush queues 6 Zealots");
  return ok;
}

// ----------------------------------------------------------------------------
// 12. Arena Crucible World & FlowField2D Bake Verification
// ----------------------------------------------------------------------------
bool TestCrucibleArenaAndFlowFieldBake()
{
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  bool ok = true;
  ok &= Check(Hal::BuildArenaCrucibleWorld(world, assets), "BuildArenaCrucibleWorld");

  const auto * gates   = world.TryGetPool<Hal::HalArenaGateComponent>();
  const auto * alcoves = world.TryGetPool<Hal::HalSpawnAlcoveComponent>();
  ok &= Check(gates && ( gates->Size() == 4u ), "Crucible has 4 sliding gates");
  ok &= Check(alcoves && ( alcoves->Size() == 4u ), "Crucible has 4 spawn alcoves");

  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -22.0f, 0.0f));
  world.UpdateTransformHierarchy();
  physics.SyncCollidersFromWorld(world, assets);

  RTRT::AABB<Vec3> bounds;
  bounds.Insert(Vec3(-58.0f, -1.0f, -58.0f));
  bounds.Insert(Vec3( 58.0f, 12.0f,  58.0f));
  RTRT::AI::FlowField2D flow;
  ok &= Check(flow.BakeFromPhysics(physics, bounds, RTRT::AI::FlowBakeSettings{}), "Crucible FlowField bake");
  ok &= Check(flow.CountWalkableCells() > 10000u, "Crucible has > 10k walkable cells");
  ok &= Check(flow.SolveToTarget(Vec3(0.0f, 0.0f, 44.0f)), "Crucible FlowField solve");
  return ok;
}

// ----------------------------------------------------------------------------
// 13. 200-Enemy Horde CPU Simulation Budget (<= 6.9 ms mean, <= 12.0 ms p99)
// ----------------------------------------------------------------------------
bool Test200EnemyHordeCpuBudget()
{
  Hal::HalEnemyDatabase db;
  Hal::HalMovementConfig movCfg;
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::BuildArenaCrucibleWorld(world, assets);

  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -movCfg._Gravity, 0.0f));
  world.UpdateTransformHierarchy();
  physics.SyncCollidersFromWorld(world, assets);

  RTRT::AABB<Vec3> bounds;
  bounds.Insert(Vec3(-58.0f, -1.0f, -58.0f));
  bounds.Insert(Vec3( 58.0f, 12.0f,  58.0f));
  RTRT::AI::FlowField2D flow;
  flow.BakeFromPhysics(physics, bounds, RTRT::AI::FlowBakeSettings{});
  flow.SolveToTarget(Vec3(0.0f, 0.0f, 44.0f));

  const auto player = world.CreateEntity("HalPlayer");
  world.AddComponent<Hal::HalPlayerComponent>(player)._Position = Vec3(0.0f, 0.0f, 44.0f);
  auto & pVit = world.AddComponent<Hal::HalVitalityComponent>(player);
  pVit._Health = 99999.0f;
  pVit._MaxHealth = 99999.0f;
  pVit._Team = Hal::HalTeam::Player;

  Hal::HalEnemySystem enemySys;
  Hal::HalDamageSystem dmgSys;
  Hal::HalProjectileSystem projSys;
  Hal::HalCombatFeedbackBuffer fb;

  for ( int i = 0; i < 200; ++i )
  {
    const float ang = static_cast<float>(i) * 0.314159f;
    const float rad = 14.0f + static_cast<float>(i % 10) * 3.0f;
    const Hal::HalEnemyArchetype arch = static_cast<Hal::HalEnemyArchetype>(i % 5);
    enemySys.SpawnEnemy(arch, Vec3(std::cos(ang) * rad, 0.0f, std::sin(ang) * rad), 1u, db, world, assets, physics);
  }
  world.UpdateTransformHierarchy();

  std::vector<double> tickMs;
  tickMs.reserve(120u);
  for ( int t = 0; t < 120; ++t )
  {
    const auto t0 = std::chrono::steady_clock::now();
    if ( ( t % 4 ) == 0 )
      flow.SolveToTarget(Vec3(0.0f, 0.0f, 44.0f));
    enemySys.FixedTick(kFixedDt, db, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
    projSys.FixedTick(kFixedDt, movCfg, dmgSys, world, physics, &fb);
    dmgSys.TickVitalityAndDummies(kFixedDt, world, &physics);
    fb.ClearFrameEvents();
    const auto t1 = std::chrono::steady_clock::now();
    tickMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
  }

  std::sort(tickMs.begin(), tickMs.end());
  double sum = 0.0;
  for ( double v : tickMs ) sum += v;
  const double mean = sum / static_cast<double>(tickMs.size());
  const double p99  = tickMs[static_cast<size_t>(0.99 * static_cast<double>(tickMs.size() - 1u))];
  std::cout << "    200-enemy CPU tick: mean=" << mean << "ms p99=" << p99 << "ms" << std::endl;

  bool ok = true;
  ok &= Check(mean <= 6.9, "200-enemy CPU mean <= 6.9 ms");
  ok &= Check(p99  <= 12.0, "200-enemy CPU p99 <= 12.0 ms");
  return ok;
}

// ----------------------------------------------------------------------------
// 14. AudioDirector Sound Bank (56 MP3s), Voice Priority/Queue & Weapon SFX
// ----------------------------------------------------------------------------
bool TestAudioDirectorAndSoundBank()
{
  RTRT::AudioEngine audio;
  Hal::HalAudioDirector director;

  bool ok = true;
  const uint32_t loaded = director.RegisterSoundBank(audio);
  ok &= Check(loaded == Hal::HalAudioDirector::kTotalGeneratedAssets, "All 56 generated MP3 audio files loaded");

  // Representative checks across Music, Ambience, SFX & all 12 Hal Voice lines
  const char * checkIds[] = {
    "music_peace", "music_war", "music_climax", "music_menu", "music_catacombs_peace", "music_boss_titan",
    "ambience_desert_wind", "ambience_catacomb_hum",
    "sfx_pistol", "sfx_shotgun", "sfx_minigun", "sfx_minigun_spinup", "sfx_minigun_spindown", "sfx_dry_fire",
    "sfx_rocket", "sfx_grenade", "sfx_grenade_bounce", "sfx_laser", "sfx_explosion", "sfx_gib", "sfx_hit", "sfx_kill",
    "sfx_swap", "sfx_zealot_scream", "sfx_minotaur_roar", "sfx_enemy_fire", "sfx_gate_slam", "sfx_victory_sting",
    "sfx_jump", "sfx_land", "sfx_rocket_jump", "sfx_pickup", "sfx_checkpoint", "sfx_player_hurt", "sfx_player_death",
    "sfx_jackal_lunge", "sfx_caster_windup", "sfx_gargoyle_screech", "sfx_boss_roar", "sfx_boss_shockwave",
    "sfx_secret_found", "sfx_wall_crumble", "sfx_ui_click", "sfx_codex_open",
    "vox_level_start", "vox_arena_lock", "vox_bait_trap", "vox_minotaur_spotted", "vox_wave_cleared", "vox_low_health",
    "vox_heavy_weapon", "vox_secret_found", "vox_overcharged", "vox_flyers_spotted", "vox_boss_spotted", "vox_boss_defeated"
  };
  for ( const char * id : checkIds )
  {
    ok &= Check(audio.HasSound(id), id);
    ok &= Check(audio.GetSoundDuration(id) > 0.02f, "Loaded sound has valid duration > 0.02s");
  }

  // Test ambient loop start / stop query helpers
  director.StartAmbientLoop(audio, "ambience_desert_wind", 0.16f);
  ok &= Check(audio.IsSoundPlaying("ambience_desert_wind"), "Ambient loop reported playing");
  director.StopAmbientLoop(audio);
  ok &= Check(!audio.IsSoundPlaying("ambience_desert_wind"), "Ambient loop stopped cleanly");

  // Test Major interrupting Flavor voice line
  ok &= Check(director.TriggerVoiceLine(audio, "vox_level_start"), "Flavor voice line starts");
  ok &= Check(director.GetActiveVoiceId() == "vox_level_start", "Active voice is vox_level_start");
  ok &= Check(!director.GetActiveSubtitle().empty(), "Active subtitle populated");
  ok &= Check(director.TriggerVoiceLine(audio, "vox_arena_lock"), "Major voice line interrupts Flavor");
  ok &= Check(!audio.IsSoundPlaying("vox_level_start"), "Interrupted Flavor voice stopped");
  ok &= Check(audio.IsSoundPlaying("vox_arena_lock"), "Interrupting Major voice is playing");
  ok &= Check(director.GetActiveVoiceId() == "vox_arena_lock", "Active voice switched to vox_arena_lock");

  // Test equal-priority Tactical voice queueing
  director.ResetEncounterState(audio);
  ok &= Check(director.TriggerVoiceLine(audio, "vox_minotaur_spotted"), "First tactical line starts");
  ok &= Check(director.TriggerVoiceLine(audio, "vox_flyers_spotted"), "Second tactical line queued");
  ok &= Check(director.GetActiveVoiceId() == "vox_minotaur_spotted", "First tactical line stays active");
  for ( int i = 0; i < 360; ++i ) // 6.0 s > 4.50s + 0.25s + 0.35s
  {
    director.Update(audio, kFixedDt);
    audio.Update(kFixedDt);
  }
  ok &= Check(director.GetActiveVoiceId() == "vox_flyers_spotted", "Queued second tactical line plays next");

  // Test HalWeaponSystem spin-up, spin-down, and dry-fire SFX emission
  Hal::HalCombatDatabase combatDb;
  combatDb.LoadWeaponsJson(Hal::ResolveHalPath("Config/Weapons.json"));
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0.0f, -22.0f, 0.0f));
  MakeFlatFloor(physics);

  const auto player = world.CreateEntity("AudioTestPlayer");
  auto & inv = world.AddComponent<Hal::HalWeaponInventoryComponent>(player);
  Hal::HalWeaponSystem wepSys;
  wepSys.GrantWeaponWithAmmo(inv, Hal::HalWeaponId::Minigun, 20, combatDb);
  inv._ActiveWeapon  = Hal::HalWeaponId::Minigun;
  inv._PendingWeapon = Hal::HalWeaponId::Minigun;

  Hal::HalDamageSystem dmgSys;
  Hal::HalCombatFeedbackBuffer fb;
  const Vec3 eye(0.0f, 1.0f, 0.0f), fwd(0.0f, 0.0f, -1.0f), right(1.0f, 0.0f, 0.0f), up(0.0f, 1.0f, 0.0f);

  auto hasSfx = [&]( const char * iId ) -> bool {
    for ( const auto & ev : fb._Sfx )
    {
      if ( ev._SoundId == iId )
        return true;
    }
    return false;
  };

  Hal::HalWeaponInput fire;
  fire._FireHeld = true;
  fb.ClearFrameEvents();
  wepSys.FixedTick(kFixedDt, fire, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(hasSfx("sfx_minigun_spinup"), "Minigun emits sfx_minigun_spinup on trigger pull");

  for ( int i = 0; i < 16; ++i )
    wepSys.FixedTick(kFixedDt, fire, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);

  Hal::HalWeaponInput release;
  fb.ClearFrameEvents();
  wepSys.FixedTick(kFixedDt, release, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(hasSfx("sfx_minigun_spindown"), "Minigun emits sfx_minigun_spindown on release");
  for ( const auto & event : fb._Sfx )
    director.PlaySfxEvent(audio, event);
  audio.Update(kFixedDt);
  for ( int i = 1; i < 35; ++i )
  {
    wepSys.FixedTick(kFixedDt, release, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
    audio.Update(kFixedDt);
  }
  ok &= Check(inv._MinigunSpinup == 0.0f && std::abs(inv._BarrelSpinSpeed - 0.49f) < 0.01f,
              "Barrels coast at half speed after firing readiness resets");
  for ( int i = 35; i < 69; ++i )
  {
    ok &= Check(audio.IsSoundPlaying("sfx_minigun_spindown"), "Spin-down sound lasts throughout the coast");
    wepSys.FixedTick(kFixedDt, release, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
    audio.Update(kFixedDt);
  }
  ok &= Check(inv._BarrelSpinSpeed == 0.0f && !audio.IsSoundPlaying("sfx_minigun_spindown"),
              "Barrels and spin-down sound stop together after 1.14 seconds");

  // Dry-fire when firing Rocket Launcher with 0 rockets
  inv._ActiveWeapon  = Hal::HalWeaponId::RocketLauncher;
  inv._PendingWeapon = Hal::HalWeaponId::RocketLauncher;
  inv._UnlockedMask |= Hal::WeaponBit(Hal::HalWeaponId::RocketLauncher);
  inv._Ammo[static_cast<size_t>(Hal::HalAmmoPool::Rockets)] = 0;
  inv._FireCooldown  = 0.0f;
  inv._SwapTimer     = 0.0f;
  fb.ClearFrameEvents();
  wepSys.FixedTick(kFixedDt, fire, combatDb, dmgSys, player, eye, fwd, right, up, world, assets, physics, &fb);
  ok &= Check(hasSfx("sfx_dry_fire"), "Empty weapon emits sfx_dry_fire before fallback swap");

  return ok;
}

// ----------------------------------------------------------------------------
// 15. HUD Vector Icons (Bounds, Winding & Convexity Audit + JSON Export)
// ----------------------------------------------------------------------------
struct HalIconEntry
{
  std::string                          _Name;
  std::string                          _Category;
  float                                _Aspect = 1.0f;
  std::vector<Hal::HalHudIconPrimitive> _Prims;
};

std::vector<HalIconEntry> CollectAllHudIcons()
{
  std::vector<HalIconEntry> icons;
  auto addWep = [&]( const char * iName, Hal::HalWeaponId iId, bool iDual ) {
    HalIconEntry e;
    e._Name     = iName;
    e._Category = "weapon";
    e._Aspect   = Hal::BuildWeaponIconPrimitives(iId, iDual, e._Prims);
    icons.push_back(std::move(e));
  };
  addWep("Pistol",           Hal::HalWeaponId::Pistol,          false);
  addWep("Dual Pistols",     Hal::HalWeaponId::Pistol,          true);
  addWep("Coach Shotgun",    Hal::HalWeaponId::Shotgun,         false);
  addWep("M-600 Minigun",    Hal::HalWeaponId::Minigun,         false);
  addWep("Rocket Launcher",  Hal::HalWeaponId::RocketLauncher,  false);
  addWep("Grenade Launcher", Hal::HalWeaponId::GrenadeLauncher, false);
  addWep("Laser Repeater",   Hal::HalWeaponId::LaserRepeater,   false);

  auto addAmmo = [&]( const char * iName, Hal::HalAmmoPool iPool ) {
    HalIconEntry e;
    e._Name     = iName;
    e._Category = "ammo";
    e._Aspect   = Hal::BuildAmmoPoolIconPrimitives(iPool, e._Prims);
    icons.push_back(std::move(e));
  };
  addAmmo("Infinite", Hal::HalAmmoPool::Infinite);
  addAmmo("Shells",   Hal::HalAmmoPool::Shells);
  addAmmo("Bullets",  Hal::HalAmmoPool::Bullets);
  addAmmo("Rockets",  Hal::HalAmmoPool::Rockets);
  addAmmo("Grenades", Hal::HalAmmoPool::Grenades);
  addAmmo("Energy",   Hal::HalAmmoPool::Energy);

  auto addVit = [&]( const char * iName, Hal::HalVitalityIcon iKind ) {
    HalIconEntry e;
    e._Name     = iName;
    e._Category = "vitality";
    e._Aspect   = Hal::BuildVitalityIconPrimitives(iKind, e._Prims);
    icons.push_back(std::move(e));
  };
  addVit("Health", Hal::HalVitalityIcon::Health);
  addVit("Armor",  Hal::HalVitalityIcon::Armor);

  return icons;
}

bool TestHudVectorIcons()
{
  bool ok = true;
  const std::vector<HalIconEntry> icons = CollectAllHudIcons();
  ok &= Check(icons.size() == 15u, "Expected 15 HUD vector icons (7 weapon + 6 ammo + 2 vitality)");

  for ( const HalIconEntry & icon : icons )
  {
    ok &= Check(icon._Aspect > 0.0f, "Icon aspect ratio must be positive");
    ok &= Check(icon._Prims.size() >= 2u, "Icon must contain at least 2 primitives");

    const float maxX = icon._Aspect + 0.01f;
    const float minX = -0.01f;
    const float maxY = 1.01f;
    const float minY = -0.01f;

    for ( const Hal::HalHudIconPrimitive & p : icon._Prims )
    {
      for ( uint32_t i = 0u; i < p._PointCount; ++i )
      {
        const Vec2 & pt = p._Points[i];
        const bool finite = std::isfinite(pt.x) && std::isfinite(pt.y);
        const bool inBounds = ( pt.x >= minX ) && ( pt.x <= maxX ) && ( pt.y >= minY ) && ( pt.y <= maxY );
        if ( !finite || !inBounds )
          std::cerr << "    Out-of-bounds point in icon " << icon._Name << ": (" << pt.x << ", " << pt.y << ")" << std::endl;
        ok &= Check(finite && inBounds, "Icon primitive point is finite and within bounds");
      }

      if ( p._Type == Hal::HalHudPrimType::ConvexPoly )
      {
        ok &= Check(( p._PointCount >= 3u ) && ( p._PointCount <= 8u ), "ConvexPoly vertex count in [3, 8]");
        if ( ( p._PointCount >= 3u ) && ( p._PointCount <= 8u ) )
        {
          float area2 = 0.0f;
          int   sign  = 0;
          bool  convex = true;
          for ( uint32_t i = 0u; i < p._PointCount; ++i )
          {
            const Vec2 & a = p._Points[i];
            const Vec2 & b = p._Points[( i + 1u ) % p._PointCount];
            const Vec2 & c = p._Points[( i + 2u ) % p._PointCount];
            area2 += ( a.x * b.y - b.x * a.y );

            const Vec2 e1 = b - a;
            const Vec2 e2 = c - b;
            const float cross = e1.x * e2.y - e1.y * e2.x;
            if ( std::fabs(cross) > 1e-5f )
            {
              const int curSign = ( cross > 0.0f ) ? 1 : -1;
              if ( sign == 0 )
                sign = curSign;
              else if ( curSign != sign )
                convex = false;
            }
          }
          if ( !convex || ( std::fabs(area2) <= 1e-6f ) )
            std::cerr << "    Non-convex or degenerate polygon in icon: " << icon._Name << " (area2=" << area2 << ")" << std::endl;
          ok &= Check(std::fabs(area2) > 1e-6f, "ConvexPoly has non-zero signed area");
          ok &= Check(convex, "ConvexPoly has strictly consistent winding (convex)");
        }
      }
      else if ( ( p._Type == Hal::HalHudPrimType::CircleFilled ) || ( p._Type == Hal::HalHudPrimType::CircleStroke ) )
      {
        const Vec2 & c = p._Points[0];
        const bool circleInBounds = ( ( c.x - p._Radius ) >= minX ) && ( ( c.x + p._Radius ) <= maxX ) &&
                                    ( ( c.y - p._Radius ) >= minY ) && ( ( c.y + p._Radius ) <= maxY );
        if ( !circleInBounds )
          std::cerr << "    Circle extends out of bounds in icon: " << icon._Name << std::endl;
        ok &= Check(circleInBounds, "Circle primitive stays within icon bounds");
      }
    }
  }

  return ok;
}

bool DumpHudIconsJson( const std::string & iOutPath )
{
  const std::vector<HalIconEntry> icons = CollectAllHudIcons();
  nlohmann::json root = nlohmann::json::array();

  auto primTypeName = []( Hal::HalHudPrimType iType ) -> const char * {
    switch ( iType )
    {
      case Hal::HalHudPrimType::RoundedRect:  return "rounded_rect";
      case Hal::HalHudPrimType::ConvexPoly:   return "convex_poly";
      case Hal::HalHudPrimType::CircleFilled: return "circle_filled";
      case Hal::HalHudPrimType::CircleStroke: return "circle_stroke";
      case Hal::HalHudPrimType::Line:         return "line";
    }
    return "unknown";
  };

  auto roleName = []( Hal::HalHudColorRole iRole ) -> const char * {
    switch ( iRole )
    {
      case Hal::HalHudColorRole::Primary:   return "primary";
      case Hal::HalHudColorRole::Secondary: return "secondary";
      case Hal::HalHudColorRole::Cutout:    return "cutout";
    }
    return "primary";
  };

  for ( const HalIconEntry & icon : icons )
  {
    nlohmann::json jPrims = nlohmann::json::array();
    for ( const Hal::HalHudIconPrimitive & p : icon._Prims )
    {
      nlohmann::json jPts = nlohmann::json::array();
      for ( uint32_t i = 0u; i < p._PointCount; ++i )
        jPts.push_back({ p._Points[i].x, p._Points[i].y });

      jPrims.push_back({
        { "type",      primTypeName(p._Type) },
        { "role",      roleName(p._Role) },
        { "points",    jPts },
        { "radius",    p._Radius },
        { "thickness", p._Thickness }
      });
    }

    root.push_back({
      { "name",       icon._Name },
      { "category",   icon._Category },
      { "aspect",     icon._Aspect },
      { "primitives", jPrims }
    });
  }

  std::ofstream out(iOutPath);
  if ( !out.is_open() )
  {
    std::cerr << "Failed to write icon JSON dump to: " << iOutPath << std::endl;
    return false;
  }
  out << root.dump(2) << std::endl;
  return true;
}

// ----------------------------------------------------------------------------
// 17. Sunlit Colonnade progression
// ----------------------------------------------------------------------------
bool TestSunlitColonnade()
{
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);
  RTRT::Assets::Registry assets;
  Hal::HalColonnade level;
  if ( !Check(level.Build(world, assets), "Build the sandstone kit and level") )
    return false;
  RTRT::Physics::PhysicsWorld physics;
  physics.Initialize(Vec3(0, -22, 0));
  physics.SyncCollidersFromWorld(world, assets);
  RTRT::AI::FlowField2D flow;
  bool ok = Check(level.BakeNavigation(physics, flow), "Bake navigation across all three courts");
  Hal::HalCombatDatabase db;
  db.LoadWeaponsJson(Hal::ResolveHalPath("Config/Weapons.json"));
  Hal::HalEnemyDatabase enemies;
  enemies.LoadEnemiesJson(Hal::ResolveHalPath("Config/Enemies.json"));
  Hal::HalEnemySystem horde;
  Hal::HalArenaGateSystem gates;
  Hal::HalWaveDirector waves;
  Hal::HalWeaponSystem weapons;
  Hal::HalCombatFeedbackBuffer feedback;
  Hal::HalMovementConfig movement;
  Hal::HalPlayerController controller;
  RTRT::Core::EntityHandle player;
  if ( !Check(controller.SpawnPlayer(level.SpawnPosition(), 0, movement, world, physics, player), "Spawn at the south seal") )
    return false;
  world.AddComponent<Hal::HalVitalityComponent>(player);
  auto & inv = world.AddComponent<Hal::HalWeaponInventoryComponent>(player);
  uint32_t kills = 0, score = 0;
  level.Restore(world, inv, kills, score);
  ok &= Check(inv._UnlockedMask == Hal::WeaponBit(Hal::HalWeaponId::Pistol), "Campaign starts with one pistol");
  auto visit = [&]( Vec3 pos ) {
    world.GetComponent<Hal::HalPlayerComponent>(player)->_Position = pos;
    level.Tick(player, world, waves, weapons, db, feedback, kills, score);
    score += feedback._ScoreEarned;
    feedback.ClearFrameEvents();
  };
  const uint32_t totals[] = { 20, 60, 120 };
  for ( int i = 0; i < 3; ++i )
  {
    const float z = -96.0f * i;
    RTRT::Physics::RaycastHit hit;
    auto closed = [&]() { return physics.Raycast(Vec3(0, 1, z-36), Vec3(0, 0, -1), 8, hit); };
    ok &= Check(closed(), "Exit blocks the player before victory");
    visit(Vec3(0, 0, z));
    ok &= Check(waves.IsActive() && flow.SolveToTarget(Vec3(0, 0, z)), "Court activates with a reachable center");
    if ( i == 1 )
    {
      gates.FixedTick(1, world, physics);
      auto entryClosed = [&]() { return physics.Raycast(Vec3(0, 1, z+36), Vec3(0, 0, 1), 8, hit); };
      ok &= Check(entryClosed(), "The Hall of Kings entrance seals during the fight");
      visit(Vec3(-37, 0, z));
      const auto stray = world.CreateEntity("Test projectile");
      world.AddComponent<Hal::HalProjectileComponent>(stray);
      waves.Reset();
      level.Restore(world, inv, kills, score);
      gates.FixedTick(1, world, physics);
      ok &= Check(!entryClosed() && !world.IsAlive(stray), "Retry clears projectiles and reopens the entrance");
      ok &= Check(kills == 20 && level.Secrets() == 2 && score == 2000 && level.SpawnPosition().z == -48 &&
                  (inv._UnlockedMask & Hal::WeaponBit(Hal::HalWeaponId::Shotgun)), "Recover at the first saved gate");
      visit(Vec3(0, 0, z));
    }
    const float side = i == 1 ? -1.0f : 1.0f;
    visit(Vec3(37*side, 0, z + (i-1)*6));
    visit(Vec3(-36*side, 3.8f, z + (i-1)*6 - 6));
    visit(Vec3(-36*side, 3.8f, z + (i-1)*6 - 6));
    ok &= Check(level.Secrets() == 2u*(i+1) && score == 1000*level.Secrets(), "Secrets award points only once");
    visit(Vec3(0, 0, z));
    gates.FixedTick(1, world, physics);
    const auto before = kills;
    for ( int step = 0; step < 300 && waves.IsActive(); ++step )
    {
      waves.FixedTick(1, enemies, horde, gates, player, world, assets, physics, &feedback);
      if ( step == 0 )
      {
        Hal::HalDamageSystem damage;
        for ( int frame = 0; frame < 60; ++frame )
          horde.FixedTick(kFixedDt, enemies, movement, damage, player, flow, world, assets, physics, &feedback);
      }
      if ( auto * pool = world.TryGetPool<Hal::HalEnemyComponent>() )
        for ( auto ent : pool->Handles() )
          ok &= Check(std::abs(world.GetTransform(ent)->_LocalPos.z - z) < 39, "Enemy spawns in the active court");
      kills += horde.CountAliveEnemies(world);
      horde.ClearAllEnemies(world, physics);
    }
    visit(Vec3(0, 0, z));
    gates.FixedTick(1, world, physics);
    ok &= Check(kills - before == totals[i] && !closed(), "Full encounter opens the physical exit");
    controller.RespawnPlayer(Vec3(0, 0.05f, z-35), 0, movement, world, physics, player);
    Hal::HalMoveInput forward;
    forward._MoveForward = 1;
    for ( int frame = 0; frame < 80; ++frame )
      controller.FixedTick(kFixedDt, forward, movement, world, physics, player);
    ok &= Check(world.GetComponent<Hal::HalPlayerComponent>(player)->_Position.z < z-46, "Hal crosses the open gate");
  }
  visit(Vec3(0, 0, -240));
  ok &= Check(level.Complete() && kills == 200 && inv._DualPistols &&
              (inv._UnlockedMask & Hal::WeaponBit(Hal::HalWeaponId::RocketLauncher)) &&
              (inv._UnlockedMask & Hal::WeaponBit(Hal::HalWeaponId::Minigun)), "Exit with all demo weapons");
  return ok;
}

// ----------------------------------------------------------------------------
// 16. Milestone M6.1 Production Assets Integration (Textures, VFX, Weapons, Enemies, Pickups)
// ----------------------------------------------------------------------------
bool TestM6ProductionAssetsIntegration()
{
  bool ok = true;
  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  Hal::RegisterHalComponentPools(world);

  // 1. Standalone VFX & Decal Textures
  const auto atlasH = RTRT::Assets::Loader::LoadTextureFromFile(
    Hal::ResolveHalPath("Assets/Vfx/Sprites_SmokeSparkRing.png"), assets, "Assets/Vfx/Sprites_SmokeSparkRing.png");
  const auto bulletH = RTRT::Assets::Loader::LoadTextureFromFile(
    Hal::ResolveHalPath("Assets/Vfx/Decal_BulletHole.png"), assets, "Assets/Vfx/Decal_BulletHole.png");
  const auto scorchH = RTRT::Assets::Loader::LoadTextureFromFile(
    Hal::ResolveHalPath("Assets/Vfx/Decal_ScorchCrater.png"), assets, "Assets/Vfx/Decal_ScorchCrater.png");

  ok &= Check(atlasH.IsValid() && assets.GetTexture(atlasH)->_Width == 1024 && assets.GetTexture(atlasH)->_Height == 1024,
              "Sprites_SmokeSparkRing.png loaded as 1024x1024");
  ok &= Check(bulletH.IsValid() && assets.GetTexture(bulletH)->_Width == 512 && assets.GetTexture(bulletH)->_Height == 512,
              "Decal_BulletHole.png loaded as 512x512");
  ok &= Check(scorchH.IsValid() && assets.GetTexture(scorchH)->_Width == 512 && assets.GetTexture(scorchH)->_Height == 512,
              "Decal_ScorchCrater.png loaded as 512x512");

  // 2. ParticlePresetDesc atlas JSON round-trip & Hal presets
  {
    RTRT::Render::ParticlePresetDesc p;
    p._Name           = "AtlasRoundTrip";
    p._AtlasCols      = 2u;
    p._AtlasRows      = 2u;
    p._AtlasTileIndex = 2;
    const std::string json = RTRT::Render::ParticlePresetDesc::SaveToJsonString(p);
    RTRT::Render::ParticlePresetDesc rt;
    ok &= Check(RTRT::Render::ParticlePresetDesc::LoadFromJsonString(json, rt), "ParticlePresetDesc round-trip parse");
    ok &= Check(rt._AtlasCols == 2u && rt._AtlasRows == 2u && rt._AtlasTileIndex == 2, "Atlas fields round-tripped");

    auto checkPreset = [&]( const char * iRel, int32_t iTile ) {
      RTRT::Render::ParticlePresetDesc pr;
      ok &= Check(RTRT::Render::ParticlePresetDesc::LoadFromFile(Hal::ResolveHalPath(iRel), pr), iRel);
      ok &= Check(pr._AtlasCols == 2u && pr._AtlasRows == 2u && pr._AtlasTileIndex == iTile, "Preset atlas tile matches");
      ok &= Check(pr._TextureAssetKey == "Assets/Vfx/Sprites_SmokeSparkRing.png", "Preset references VFX atlas");
    };
    checkPreset("Assets/Vfx/Explosion.vfx.json", 0);
    checkPreset("Assets/Vfx/ImpactSparks.vfx.json", 1);
    checkPreset("Assets/Vfx/MuzzleFlash.vfx.json", 3);
  }

  // Helper to check if any descendant entity in subtree is visible
  auto hasVisibleRenderable = [&]( auto && self, RTRT::Core::EntityHandle iRoot ) -> bool {
    if ( const auto * r = world.GetRenderable(iRoot) )
    {
      if ( r->_Visible )
        return true;
    }
    for ( RTRT::Core::EntityHandle ch : world.GetChildren(iRoot) )
    {
      if ( self(self, ch) )
        return true;
    }
    return false;
  };
  auto hasAnyRenderable = [&]( auto && self, RTRT::Core::EntityHandle iRoot ) -> bool {
    if ( world.GetRenderable(iRoot) != nullptr )
      return true;
    for ( RTRT::Core::EntityHandle ch : world.GetChildren(iRoot) )
    {
      if ( self(self, ch) )
        return true;
    }
    return false;
  };

  // 3. View Weapons (4 Demo .glb rigs + Dual Pistol twin + Minigun barrels + visibility toggle)
  {
    Hal::HalViewWeaponRig rig;
    rig.EnsureCreated(world, assets);

    const Hal::HalWeaponId demoWeps[4] = {
      Hal::HalWeaponId::Pistol,
      Hal::HalWeaponId::Shotgun,
      Hal::HalWeaponId::Minigun,
      Hal::HalWeaponId::RocketLauncher
    };
    std::unordered_set<uint64_t> seenClips;
    for ( Hal::HalWeaponId wid : demoWeps )
    {
      const auto aEnt = rig.GetWeaponAnimator(wid);
      ok &= Check(aEnt.IsValid() && world.GetAnimator(aEnt) != nullptr, "Demo view weapon has AnimatorComponent");
      if ( const auto * anim = world.GetAnimator(aEnt) )
      {
        ok &= Check(anim->_Clip.IsValid(), "Demo view weapon has valid clip handle");
        ok &= Check(seenClips.insert(anim->_Clip.ToU64()).second, "Demo view weapon clip handles do not collide across GLBs");
      }
    }
    ok &= Check(rig.GetDualPistolLeftAnimator().IsValid(), "Dual pistol left twin has AnimatorComponent");
    ok &= Check(rig.GetMinigunBarrelsEntity().IsValid(), "RotaryMinigun exposes 'barrels' node entity");

    Hal::HalWeaponInventoryComponent inv;
    inv._DualPistols = true;
    inv._ActiveWeapon = Hal::HalWeaponId::Pistol;
    rig.Update(kFixedDt, true, inv, Vec3(0.0f, 1.6f, 0.0f), Vec3(0.0f, 0.0f, -1.0f),
               Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), 0.0f, true, world, assets);
    ok &= Check(hasVisibleRenderable(hasVisibleRenderable, rig.GetWeaponAnchor(Hal::HalWeaponId::Pistol)), "Active pistol subtree visible");
    ok &= Check(hasVisibleRenderable(hasVisibleRenderable, rig.GetDualPistolLeftAnchor()), "Dual pistol left subtree visible");
    world.UpdateTransformHierarchy();
    const auto * right = world.GetTransform(rig.GetWeaponAnimator(Hal::HalWeaponId::Pistol));
    const auto * left = world.GetTransform(rig.GetDualPistolLeftAnimator());
    ok &= Check(right && left, "Both pistol rigs have transforms");
    if ( right && left )
    {
      for ( int col = 0; col < 4; ++col )
      {
        Vec4 mirrored = right->_WorldMatrix[col];
        mirrored.x = -mirrored.x;
        ok &= Check(glm::length(left->_WorldMatrix[col] - mirrored) < 1e-5f, "Left pistol mirrors right across camera X");
      }
    }
    ok &= Check(!hasVisibleRenderable(hasVisibleRenderable, rig.GetWeaponAnchor(Hal::HalWeaponId::Shotgun)), "Inactive shotgun subtree hidden");

    inv._ActiveWeapon = Hal::HalWeaponId::Shotgun;
    rig.Update(kFixedDt, true, inv, Vec3(0.0f, 1.6f, 0.0f), Vec3(0.0f, 0.0f, -1.0f),
               Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), 0.0f, true, world, assets);
    ok &= Check(!hasVisibleRenderable(hasVisibleRenderable, rig.GetWeaponAnchor(Hal::HalWeaponId::Pistol)), "Pistol hidden after swap to shotgun");
    ok &= Check(!hasVisibleRenderable(hasVisibleRenderable, rig.GetDualPistolLeftAnchor()), "Dual left hidden after swap");
    ok &= Check(hasVisibleRenderable(hasVisibleRenderable, rig.GetWeaponAnchor(Hal::HalWeaponId::Shotgun)), "Shotgun visible after swap");

    // Sample a full walk loop after the launcher draw, moving the camera with the player.
    inv._ActiveWeapon = Hal::HalWeaponId::RocketLauncher;
    RTRT::Core::EntityHandle arms = RTRT::Core::EntityHandle::Invalid();
    for ( auto ent : world.SkinInstances().Handles() )
    {
      const auto * tag = world.GetTag(ent);
      if ( tag && tag->_Name == "Hal_Arms" )
        arms = ent;
    }
    ok &= Check(arms.IsValid(), "Launcher uses the re-skinned shotgun arms");
    for ( int frame = 0; arms.IsValid() && frame < 120; ++frame )
    {
      const Vec3 eye(10.5f * frame * kFixedDt, 1.6f, 0.0f);
      rig.Update(kFixedDt, true, inv, eye, Vec3(0, 0, -1), Vec3(1, 0, 0), Vec3(0, 1, 0), 10.5f, true, world, assets);
      world.UpdateAnimations(kFixedDt, assets);
      world.UpdateTransformHierarchy();
      if ( frame < 60 )
        continue;
      world.UpdateSkinning(assets);
      const auto * skin = world.GetSkinInstance(arms);
      const auto * rend = world.GetRenderable(arms);
      const auto * mesh = rend ? assets.GetMesh(rend->_Mesh) : nullptr;
      if ( !Check(mesh && rend->_Visible && skin->_PosedVertices.size() == mesh->_Vertices.size(), "Walking launcher arms remain skinned and visible") )
      {
        ok = false;
        break;
      }
      const Mat4x4 & model = world.GetTransform(arms)->_WorldMatrix;
      bool visible[2] = {};
      for ( size_t v = 0; v < skin->_PosedVertices.size(); ++v )
      {
        const Vec3 p = Vec3(model * Vec4(skin->_PosedVertices[v], 1.0f)) - eye;
        if ( p.z < -0.1f && std::abs(p.x) < -1.09f * p.z && std::abs(p.y) < -0.61f * p.z )
          visible[mesh->_Vertices[v].x > 0.0f ? 1 : 0] = true;
      }
      ok &= Check(visible[0] && visible[1], "Both launcher arms stay in the 95 degree 16:9 view during movement");
    }

    // Deferred culling uses the bind bounds before skinning. A point inside both
    // the unpadded box and the frustum guarantees the renderer cannot reject it.
    const auto * armsRenderable = world.GetRenderable(arms);
    const auto * armsMesh = armsRenderable ? assets.GetMesh(armsRenderable->_Mesh) : nullptr;
    if ( armsMesh )
    {
      const auto & box = armsMesh->_LocalBounds;
      const Vec3 frontTop(0.5f * (box._Low.x + box._High.x), box._High.y, box._High.z);
      const Vec3 eye(12.0f, 1.6f, -24.0f);
      const float aspect = 16.0f / 9.0f;
      const float vFov = 2.0f * std::atan(std::tan(glm::radians(47.5f)) / aspect);
      const Mat4x4 proj = glm::perspectiveRH_ZO(vFov, aspect, 0.1f, 300.0f);
      Hal::HalPlayerComponent player;
      Hal::HalPlayerController controller;
      player._PitchRad = glm::radians(6.0f);
      for ( int yaw = 0; yaw < 360; ++yaw )
      {
        player._YawRad = glm::radians(static_cast<float>(yaw));
        const Vec3 fwd = controller.GetLookForward(player);
        const Vec3 up = controller.GetLookUp(player);
        rig.Update(kFixedDt, true, inv, eye, fwd, controller.GetLookRight(player), up, 0.0f, true, world, assets);
        world.UpdateTransformHierarchy();
        const Mat4x4 & model = world.GetTransform(arms)->_WorldMatrix;
        const Vec4 clip = proj * glm::lookAt(eye, eye + fwd, up) * model * Vec4(frontTop, 1.0f);
        if ( !(clip.z > 0 && clip.z < clip.w && std::abs(clip.x) < clip.w && std::abs(clip.y) < clip.w) )
        {
          ok &= Check(false, "Launcher arm bind bounds stay in view throughout a stationary turn");
          break;
        }
      }
    }
    Hal::HalCombatDatabase db;
    db.LoadWeaponsJson(Hal::ResolveHalPath("Config/Weapons.json"));
    Hal::HalWeaponSystem weapons;
    weapons.PrepareRocketVisual(world.GetRenderable(rig.GetLoadedRocket()), assets);
    const auto shooter = world.CreateEntity("RocketTestPlayer");
    auto & inventory = world.AddComponent<Hal::HalWeaponInventoryComponent>(shooter);
    weapons.GrantAllWeaponsAndAmmo(inventory, db);
    inventory._ActiveWeapon = inventory._PendingWeapon = Hal::HalWeaponId::RocketLauncher;
    RTRT::Physics::PhysicsWorld physics;
    physics.Initialize(Vec3(0, -22, 0));
    Hal::HalWeaponInput fire;
    fire._FireHeld = fire._FirePressed = true;
    weapons.FixedTick(kFixedDt, fire, db, Hal::HalDamageSystem{}, shooter, Vec3(0, 2, 0),
                      Vec3(1, 0, 0), Vec3(0, 0, 1), Vec3(0, 1, 0), world, assets, physics, nullptr);
    world.UpdateTransformHierarchy();
    const auto * projectiles = world.TryGetPool<Hal::HalProjectileComponent>();
    ok &= Check(projectiles && projectiles->Size() == 1, "Rocket launcher fires one round");
    if ( projectiles && !projectiles->Empty() )
    {
      const auto round = projectiles->Handles().front();
      const auto * rend = world.GetRenderable(round);
      const auto * mesh = rend ? assets.GetMesh(rend->_Mesh) : nullptr;
      const auto * mat = rend ? assets.GetMaterial(rend->_Material) : nullptr;
      ok &= Check(mat && mat->_Name == "rockets" && mesh && !mesh->HasSkinning() && mesh->_Vertices.size() > 100,
                  "Fired round uses the textured launcher rocket without a skeleton");
      const Vec3 nose = Vec3(world.GetTransform(round)->_WorldMatrix * Vec4(0, 0, -1, 0));
      ok &= Check(nose.x > 0.99f, "Rocket points along the firing direction at spawn");
      const auto * loaded = world.GetRenderable(rig.GetLoadedRocket());
      ok &= Check(loaded && loaded->_Visible && round != rig.GetLoadedRocket(), "Loaded round and projectile are separate entities");
      for ( int frame = 0; frame < 45 && loaded; ++frame )
      {
        rig.Update(kFixedDt, true, inventory, Vec3(0, 2, 0), Vec3(1, 0, 0), Vec3(0, 0, 1),
                   Vec3(0, 1, 0), 0.0f, true, world, assets);
        world.UpdateAnimations(kFixedDt, assets);
        if ( frame < 35 )
          ok &= Check(!loaded->_Visible && rend && rend->_Visible, "Only the independent projectile shows during firing and blend-out");
        inventory._FireCooldown = std::max(0.0f, inventory._FireCooldown - kFixedDt);
      }
      ok &= Check(loaded && loaded->_Visible, "Next round appears at the muzzle after blend-out");
      world.DestroyEntity(round);
    }
    world.DestroyEntity(shooter);
    rig.Clear(world);
  }

  // 4. Enemies (4 Demo .glb skinned rigs, clip crossfading, death linger vs gib/Zealot instant destroy)
  {
    Hal::HalEnemyDatabase enemyDb;
    ok &= Check(enemyDb.LoadEnemiesJson(Hal::ResolveHalPath("Config/Enemies.json")), "Load Enemies.json with modelPaths");
    RTRT::Physics::PhysicsWorld physics;
    Hal::HalMovementConfig movCfg;
    physics.Initialize(Vec3(0.0f, -movCfg._Gravity, 0.0f));
    MakeFlatFloor(physics);

    const auto player = world.CreateEntity("M6TestPlayer");
    world.AddComponent<Hal::HalPlayerComponent>(player)._Position = Vec3(0.0f, 0.0f, 30.0f);
    world.AddComponent<Hal::HalVitalityComponent>(player)._Team = Hal::HalTeam::Player;

    Hal::HalEnemySystem enemySys;
    Hal::HalDamageSystem dmgSys;
    RTRT::AI::FlowField2D flow;
    Hal::HalCombatFeedbackBuffer fb;

    const Hal::HalEnemyArchetype demoArchs[4] = {
      Hal::HalEnemyArchetype::JackalSwarmer,
      Hal::HalEnemyArchetype::SolarCaster,
      Hal::HalEnemyArchetype::OverloadZealot,
      Hal::HalEnemyArchetype::BronzeMinotaur
    };
    enemySys.PreloadAssets(enemyDb, assets);
    assets.ConsumeDirtyMeshes();
    assets.ConsumeDirtyMaterials();
    assets.ConsumeDirtyTextures();
    const uint32_t skinBefore = world.SkinInstances().Size();
    std::vector<RTRT::Core::EntityHandle> spawned;
    for ( int i = 0; i < 4; ++i )
    {
      const auto e = enemySys.SpawnEnemy(demoArchs[i], Vec3(static_cast<float>(i) * 6.0f - 9.0f, 0.0f, 0.0f), 1u, enemyDb, world, assets, physics);
      spawned.push_back(e);
      const auto * ec = world.GetComponent<Hal::HalEnemyComponent>(e);
      ok &= Check(ec && ec->_AnimatorEntity.IsValid() && world.GetAnimator(ec->_AnimatorEntity) != nullptr, "Demo enemy has AnimatorComponent");
    }
    ok &= Check(world.SkinInstances().Size() >= skinBefore + 4u, "All 4 demo enemies attached SkinInstanceComponents");
    ok &= Check(assets.ConsumeDirtyMeshes().empty() && assets.ConsumeDirtyMaterials().empty()
             && assets.ConsumeDirtyTextures().empty(), "Preloaded enemy spawns require no new asset uploads");

    // Non-gibbed Jackal lingers in Dead state playing Death clip while CountAliveEnemies drops immediately
    const auto jackal = spawned[0];
    const auto jAnimEnt = world.GetComponent<Hal::HalEnemyComponent>(jackal)->_AnimatorEntity;
    const auto jAliveClip = world.GetAnimator(jAnimEnt)->_Clip;
    auto & jVit = *world.GetComponent<Hal::HalVitalityComponent>(jackal);
    jVit._Dead = true;
    jVit._Gibbed = false;
    enemySys.FixedTick(kFixedDt, enemyDb, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
    ok &= Check(world.IsAlive(jackal), "Non-gibbed Jackal lingers for Death animation");
    ok &= Check(world.GetComponent<Hal::HalEnemyComponent>(jackal)->_State == Hal::HalEnemyState::Dead, "Jackal state == Dead");
    ok &= Check(world.GetAnimator(jAnimEnt)->_Clip != jAliveClip, "Jackal crossfaded to Death clip");
    ok &= Check(enemySys.CountAliveEnemies(world) == 3u, "CountAliveEnemies excludes lingering corpse");

    // Overload Zealot is destroyed immediately on death
    const auto zealot = spawned[2];
    world.GetComponent<Hal::HalVitalityComponent>(zealot)->_Dead = true;
    enemySys.FixedTick(kFixedDt, enemyDb, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
    ok &= Check(!world.IsAlive(zealot), "OverloadZealot destroyed immediately on death");

    // Gibbed SolarCaster is destroyed immediately on death
    const auto caster = spawned[1];
    auto & cVit = *world.GetComponent<Hal::HalVitalityComponent>(caster);
    cVit._Dead = true;
    cVit._Gibbed = true;
    enemySys.FixedTick(kFixedDt, enemyDb, movCfg, dmgSys, player, flow, world, assets, physics, &fb);
    ok &= Check(!world.IsAlive(caster), "Gibbed SolarCaster destroyed immediately on death");

    enemySys.ClearAllEnemies(world, physics);
  }

  // 5. All 15 3D Pickup Kit Meshes & Subtree Respawn Visibility
  {
    const char * kAll15Pickups[15] = {
      "vitality_pill", "field_stim", "medkit", "large_field_kit", "ankh_heart",
      "scarab_shard", "light_vest", "heavy_plate", "pharaonic_aegis", "titan_carapace",
      "shell_box", "bullet_belt", "rocket_pack", "grenade_pack", "energy_battery"
    };
    Hal::HalPickupSystem pkSys;
    std::vector<RTRT::Core::EntityHandle> pkEnts;
    for ( const char * id : kAll15Pickups )
    {
      const auto ent = world.CreateEntity(std::string("Pk_") + id);
      auto & pk = world.AddComponent<Hal::HalPickupComponent>(ent);
      pk._PickupId       = id;
      pk._RespawnSeconds = 5.0f;
      pk._Available      = true;
      pkEnts.push_back(ent);
    }
    pkSys.BindPickupVisuals(world, assets);
    for ( size_t i = 0u; i < pkEnts.size(); ++i )
    {
      ok &= Check(world.GetRenderable(pkEnts[i]) == nullptr, "Placeholder box removed from pickup root");
      ok &= Check(hasAnyRenderable(hasAnyRenderable, pkEnts[i]), "Pickup upgraded to 3D kit mesh subtree");
      ok &= Check(hasVisibleRenderable(hasVisibleRenderable, pkEnts[i]), "Pickup subtree visible");
    }

    // Verify SetSubtreeVisible hides & restores
    RTRT::Assets::Loader::SetSubtreeVisible(world, pkEnts[0], false);
    ok &= Check(!hasVisibleRenderable(hasVisibleRenderable, pkEnts[0]), "SetSubtreeVisible hides pickup subtree");
    RTRT::Assets::Loader::SetSubtreeVisible(world, pkEnts[0], true);
    ok &= Check(hasVisibleRenderable(hasVisibleRenderable, pkEnts[0]), "SetSubtreeVisible restores pickup subtree");
  }

  return ok;
}

} // namespace

int main( int iArgc, char ** iArgv )
{
  for ( int i = 1; i + 1 < iArgc; ++i )
  {
    if ( std::string(iArgv[i]) == "--dump-icons-json" )
      return DumpHudIconsJson(iArgv[i + 1]) ? 0 : 1;
  }

  RunTest("unit_hal_graphics_settings", TestGraphicsSettings);
  RunTest("unit_hal_sky_presets", TestSkyPresets);
  RunTest("unit_hal_config_and_world_pool_persistence", TestConfigAndWorldPoolPersistence);
  RunTest("unit_hal_omnidirectional_kiting_and_air_control", TestOmnidirectionalKitingAndAirControl);
  RunTest("unit_hal_stairs_ramps_crouch_and_rocket_jump", TestGymStairsRampsCrouchAndRocketJump);
  RunTest("unit_hal_asset_license_audit", TestAssetLicenseAudit);
  RunTest("unit_hal_editor_viewport_picking", TestEditorViewportPicking);
  RunTest("unit_hal_armor_overcharge_and_gib_math", TestArmorOverchargeAndGibMath);
  RunTest("unit_hal_weapons_hitscan_and_ammo_pools", TestWeaponsHitscanAndAmmoPools);
  RunTest("unit_hal_projectiles_splash_bounce_and_pierce", TestProjectilesSplashBounceAndPierce);
  RunTest("unit_hal_firing_range_world_round_trip", TestFiringRangeWorldRoundTrip);
  RunTest("unit_hal_enemy_visual_lod", TestEnemyVisualLod);
  RunTest("unit_hal_enemy_archetypes_and_zealot_chain", TestEnemyArchetypesAndZealotChain);
  RunTest("unit_hal_wave_director_overlap_and_bait_ambush", TestWaveDirectorOverlapAndBaitAmbush);
  RunTest("unit_hal_crucible_arena_and_flow_field_bake", TestCrucibleArenaAndFlowFieldBake);
  RunTest("unit_hal_200_enemy_horde_cpu_budget", Test200EnemyHordeCpuBudget);
  RunTest("unit_hal_audio_director_and_sound_bank", TestAudioDirectorAndSoundBank);
  RunTest("unit_hal_hud_vector_icons", TestHudVectorIcons);
  RunTest("unit_hal_m6_production_assets_integration", TestM6ProductionAssetsIntegration);
  RunTest("unit_hal_sunlit_colonnade", TestSunlitColonnade);

  std::cout << "\nHalUnitTests Summary: " << gPassed << " passed, " << gFailed << " failed." << std::endl;
  return ( gFailed == 0 ) ? 0 : 1;
}
