#include "App/HumorlessHalApp.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"
#include "Editor/HalEditorInspectors.h"
#include "Levels/HalMovementGymBuilder.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Gpu/Swapchain.h>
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

} // namespace

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
HumorlessHalApp::HumorlessHalApp() = default;
HumorlessHalApp::~HumorlessHalApp() = default;

// ----------------------------------------------------------------------------
// Input & Procedural Audio Setup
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

  _Input.BindAction("TestRocketJump", InputBinding{ InputDeviceType::MouseButton, GLFW_MOUSE_BUTTON_RIGHT, 1.0f, 0.5f });
  _Input.BindAction("TestRocketJump", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_Q, 1.0f, 0.5f });
  _Input.BindAction("TestRocketJump", InputBinding{ InputDeviceType::GamepadButton, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, 1.0f, 0.5f });

  _Input.BindAction("Respawn", InputBinding{ InputDeviceType::Keyboard, GLFW_KEY_R, 1.0f, 0.5f });
}

void HumorlessHalApp::RegisterProceduralAudio()
{
  RTRT::ProceduralSoundDesc jumpSfx;
  jumpSfx._Waveform       = RTRT::WaveformType::Triangle;
  jumpSfx._StartFrequency = 180.0f;
  jumpSfx._EndFrequency   = 420.0f;
  jumpSfx._Duration       = 0.11f;
  jumpSfx._AttackTime     = 0.005f;
  jumpSfx._ReleaseTime    = 0.06f;
  jumpSfx._Volume         = 0.35f;
  _Audio.RegisterProceduralSound("sfx_jump", jumpSfx, RTRT::AudioBus::Sfx);

  RTRT::ProceduralSoundDesc landSfx;
  landSfx._Waveform       = RTRT::WaveformType::Noise;
  landSfx._StartFrequency = 140.0f;
  landSfx._EndFrequency   = 65.0f;
  landSfx._Duration       = 0.10f;
  landSfx._NoiseMix       = 0.65f;
  landSfx._Volume         = 0.32f;
  _Audio.RegisterProceduralSound("sfx_land", landSfx, RTRT::AudioBus::Sfx);

  RTRT::ProceduralSoundDesc rocketSfx;
  rocketSfx._Waveform       = RTRT::WaveformType::Sawtooth;
  rocketSfx._StartFrequency = 160.0f;
  rocketSfx._EndFrequency   = 38.0f;
  rocketSfx._NoiseMix       = 0.75f;
  rocketSfx._Duration       = 0.28f;
  rocketSfx._AttackTime     = 0.004f;
  rocketSfx._ReleaseTime    = 0.20f;
  rocketSfx._Volume         = 0.50f;
  _Audio.RegisterProceduralSound("sfx_rocket_jump", rocketSfx, RTRT::AudioBus::Sfx);

  RTRT::ProceduralSoundDesc cpSfx;
  cpSfx._Waveform       = RTRT::WaveformType::Sine;
  cpSfx._StartFrequency = 587.33f;
  cpSfx._EndFrequency   = 880.0f;
  cpSfx._Duration       = 0.14f;
  cpSfx._AttackTime     = 0.005f;
  cpSfx._ReleaseTime    = 0.08f;
  cpSfx._Volume         = 0.38f;
  _Audio.RegisterProceduralSound("sfx_checkpoint", cpSfx, RTRT::AudioBus::Sfx);
}

// ----------------------------------------------------------------------------
// World Loading & Physics Spawn
// ----------------------------------------------------------------------------
bool HumorlessHalApp::LoadOrBuildWorld( const std::string & iPath )
{
  const std::string resolvedPath = iPath.empty()
    ? ResolveHalPath("Assets/Greybox/Greybox_01_MovementGym.world.json")
    : ResolveHalPath(iPath);
  _CurrentWorldPath = resolvedPath;

  std::error_code ec;
  const bool fileExists = std::filesystem::exists(resolvedPath, ec);

  if ( _RebuildGym || ( iPath.empty() && !fileExists ) )
  {
    if ( !SaveMovementGymAsset(resolvedPath) )
      std::cerr << "HumorlessHalApp: Warning — failed to save " << resolvedPath << std::endl;
  }

  _World.Clear();
  _Assets.Clear();
  RegisterHalComponentPools(_World);

  if ( !RTRT::World::Serializer::LoadWorld(resolvedPath, _World, _Assets) )
  {
    std::cerr << "HumorlessHalApp: Failed to load '" << resolvedPath << "', building Movement Gym in memory." << std::endl;
    if ( !BuildMovementGymWorld(_World, _Assets) )
      return false;
  }

  _World.UpdateTransformHierarchy();
  _GpuScene.ClearScene();
  _PrevViewProjValid = false;

  SyncPhysicsAndSpawnPlayer();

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

void HumorlessHalApp::SyncPhysicsAndSpawnPlayer()
{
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
  _PlayerController.RespawnPlayer(spawnPos, spawnYawDeg, _Config, _World, _Physics, _PlayerEntity);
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
  const std::string cfgPath = ResolveHalPath("Config/GameplayConfig.json");
  HalMovementConfig::LoadFromJsonFile(cfgPath, _Config);

  ioContext.ReportInitProgress(0.20f, "Initializing Vulkan GPU scene & deferred pipeline...");
  if ( !_GpuScene.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err) )
  {
    std::cerr << "HumorlessHalApp: GpuScene::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_Deferred.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, scFmt) )
  {
    std::cerr << "HumorlessHalApp: DeferredPipeline::Initialize failed: " << err << std::endl;
    return 1;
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

  ioContext.ReportInitProgress(0.75f, "Initializing audio & input...");
  _Audio.Initialize();
  RegisterProceduralAudio();
  SetupDefaultInputBindings();

  if ( ioContext._Window )
    _Gamepad.SetDeviceSlot(0);

  RegisterHalSceneEditorInspectors(_EditorWorkspace.SceneEd());
  _EditorWorkspace.SceneEd().BindPhysicsWorld(&_Physics);
  _EditorWorkspace.SceneEd().BindFlowField(&_FlowField);
  _EditorWorkspace._ShowDockspace = false;

  ioContext.ReportInitProgress(0.85f, "Building Greybox_01_MovementGym...");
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

  _Audio.Shutdown();
  _Physics.Shutdown();
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  _SelectionOutline.Shutdown();
  _DebugDraw.Shutdown();
#endif
  _Particles.Shutdown();
  _SkyAtmosphere.Shutdown();
  _Deferred.Shutdown();
  _GpuScene.Shutdown();
}

// ----------------------------------------------------------------------------
// Input & Cursor Management
// ----------------------------------------------------------------------------
void HumorlessHalApp::UpdateCursorCapture( RTRT::Framework::AppContext & ioContext )
{
  if ( !ioContext._Window || ( _SmokeFrameLimit > 0u ) )
    return;

  const bool wantCapture = ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) );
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

    // Gamepad right-stick look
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
    return;
  }

  _World.SnapshotPreviousTransforms();

  if ( const auto * p = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
  {
    if ( _Input.IsActionPressed("Respawn") )
      RespawnAtDefaultSpawn();
    (void)p;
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
  move._TestRocketJumpPressed = _Input.ConsumeBufferedActionPress("TestRocketJump");

  _PendingLookYawRad   = 0.0f;
  _PendingLookPitchRad = 0.0f;

  bool jumped       = false;
  bool landed       = false;
  bool rocketJumped = false;
  _PlayerController.FixedTick(iFixedDt, move, _Config, _World, _Physics, _PlayerEntity, &jumped, &landed, &rocketJumped);

  if ( const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity) )
  {
    const Vec3 eyePos = _PlayerController.GetEyePosition(*player);
    const Vec3 fwd    = _PlayerController.GetLookForward(*player);
    const Vec3 up     = _PlayerController.GetLookUp(*player);
    _Audio.UpdateListener(eyePos, fwd, up, player->_Velocity);
  }

  if ( jumped )
    _Audio.PlaySound2D("sfx_jump", 0.7f, 1.0f);
  if ( landed )
    _Audio.PlaySound2D("sfx_land", 0.65f, 1.0f);
  if ( rocketJumped )
    _Audio.PlaySound2D("sfx_rocket_jump", 0.85f, 1.0f);

  UpdateKitingTrackAndStations(iFixedDt);

  _Physics.Step(iFixedDt, 1);
  _Particles.Step(iFixedDt);
  _Audio.Update(iFixedDt);
}

void HumorlessHalApp::UpdateKitingTrackAndStations( float iFixedDt )
{
  const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
  if ( !player )
    return;

  if ( _LapActive )
    _CurrentLapSec += iFixedDt;

  // Active Gym Station detection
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

  // Ordered figure-8 checkpoint progression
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
        _Audio.PlaySound2D("sfx_checkpoint", 0.75f, 1.0f + 0.04f * static_cast<float>(_NextCheckpointIdx));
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

  // Keep authored GreyboxBrushComponent::_GridColor untouched so map saves stay clean.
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

  const ImGuiIO & io = ImGui::GetIO();
  if ( !io.WantTextInput )
  {
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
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
      }
      UpdateCursorCapture(ioContext);
    }
  }

  // Detect PIE enter/exit transitions to re-sync physics and cursor capture
  const bool pieNow = _EditorWorkspace.History().IsPlaying();
  if ( pieNow != _PrevPiePlaying )
  {
    _PrevPiePlaying = pieNow;
    _EditorWorkspace._ShowDockspace = ( _EditorMode && !pieNow );
    SyncPhysicsAndSpawnPlayer();
    UpdateCursorCapture(ioContext);
  }
  _EditorWorkspace._ShowDockspace = ( _EditorMode && !pieNow );

  UpdateEditorFreeCamera(ioContext, _LastDeltaTime);

  _World.UpdateTransformHierarchy();

  RTRT::Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);
  _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);

  RTRT::Framework::TelemetryCounters counters;
  counters._VisibleInstances = _Deferred.GetLastVisibleInstanceCount();
  counters._CulledInstances  = _Deferred.GetLastCulledInstanceCount();
  counters._ActiveParticles  = _Particles.ActiveParticleCount();
  const RTRT::AudioStats aStats = _Audio.GetStats();
  counters._ActiveVoices = aStats._ActiveVoices;
  counters._StolenVoices = aStats._StolenVoicesTotal;
  _EditorWorkspace.Telemetry().SetCounters(counters);
  _EditorWorkspace.Telemetry().RecordFrame(_LastDeltaTime * 1000.0f, _Deferred.GetLastPassTimings());

  _InputPolledThisFrame = false;

  ++_PresentedFrames;
  if ( ( _SmokeFrameLimit > 0u ) && ( _PresentedFrames >= _SmokeFrameLimit ) )
    ioContext._ShouldQuit = true;
}

// ----------------------------------------------------------------------------
// UI & Vector Movement HUD
// ----------------------------------------------------------------------------
void HumorlessHalApp::DrawMovementHud( const RTRT::Framework::AppContext & iContext )
{
  const auto * player = _World.GetComponent<HalPlayerComponent>(_PlayerEntity);
  if ( !player )
    return;

  ImDrawList * dl = ImGui::GetForegroundDrawList();
  const float w = static_cast<float>(std::max(1, iContext._Width));
  const float h = static_cast<float>(std::max(1, iContext._Height));
  const ImVec2 center(w * 0.5f, h * 0.5f);

  // Clean center crosshair
  if ( !_Paused && ( !_EditorMode || _EditorWorkspace.History().IsPlaying() ) )
  {
    const ImU32 crossCol = IM_COL32(255, 255, 255, 215);
    const ImU32 shadowCol = IM_COL32(0, 0, 0, 140);
    dl->AddLine(ImVec2(center.x - 9.0f, center.y), ImVec2(center.x - 3.0f, center.y), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x + 3.0f, center.y), ImVec2(center.x + 9.0f, center.y), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x, center.y - 9.0f), ImVec2(center.x, center.y - 3.0f), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x, center.y + 3.0f), ImVec2(center.x, center.y + 9.0f), shadowCol, 3.0f);
    dl->AddLine(ImVec2(center.x - 8.0f, center.y), ImVec2(center.x - 3.0f, center.y), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x + 3.0f, center.y), ImVec2(center.x + 8.0f, center.y), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x, center.y - 8.0f), ImVec2(center.x, center.y - 3.0f), crossCol, 1.5f);
    dl->AddLine(ImVec2(center.x, center.y + 3.0f), ImVec2(center.x, center.y + 8.0f), crossCol, 1.5f);
    dl->AddCircleFilled(center, 1.8f, IM_COL32(43, 196, 217, 255));
  }

  // Bottom-left Movement Telemetry card
  const ImVec2 cardMin(20.0f, h - 134.0f);
  const ImVec2 cardMax(320.0f, h - 20.0f);
  dl->AddRectFilled(cardMin, cardMax, IM_COL32(16, 20, 28, 195), 6.0f);
  dl->AddRect(cardMin, cardMax, IM_COL32(43, 196, 217, 170), 6.0f, 0, 1.25f);

  const char * stateLabel = "GROUND";
  ImU32 stateColor = IM_COL32(60, 220, 130, 255);
  if ( player->_SlidingSteepSlope )
  {
    stateLabel = "STEEP SLOPE";
    stateColor = IM_COL32(255, 110, 75, 255);
  }
  else if ( !player->_Grounded )
  {
    stateLabel = "AIRBORNE";
    stateColor = IM_COL32(255, 196, 64, 255);
  }
  else if ( player->_Crouched )
  {
    stateLabel = "CROUCHED";
    stateColor = IM_COL32(80, 205, 240, 255);
  }

  char speedBuf[64];
  std::snprintf(speedBuf, sizeof(speedBuf), "SPEED  %5.2f m/s", player->_LastHorizontalSpeed);
  dl->AddText(ImVec2(cardMin.x + 14.0f, cardMin.y + 10.0f), IM_COL32(240, 244, 250, 255), speedBuf);
  dl->AddText(ImVec2(cardMax.x - 102.0f, cardMin.y + 10.0f), stateColor, stateLabel);

  // Speed bar scaled against 10.5 m/s target
  const float barFrac = std::clamp(player->_LastHorizontalSpeed / std::max(1.0f, _Config._MaxGroundSpeed), 0.0f, 1.35f);
  const ImVec2 barMin(cardMin.x + 14.0f, cardMin.y + 32.0f);
  const ImVec2 barMax(cardMax.x - 14.0f, cardMin.y + 42.0f);
  dl->AddRectFilled(barMin, barMax, IM_COL32(34, 42, 56, 220), 3.0f);
  const float fillW = ( barMax.x - barMin.x ) * std::min(1.0f, barFrac);
  dl->AddRectFilled(barMin, ImVec2(barMin.x + fillW, barMax.y), IM_COL32(43, 196, 217, 255), 3.0f);

  char line2[96];
  std::snprintf(line2, sizeof(line2), "APEX: %.2f m   POS: (%.1f, %.1f, %.1f)",
                player->_LastJumpApexGain, player->_Position.x, player->_Position.y, player->_Position.z);
  dl->AddText(ImVec2(cardMin.x + 14.0f, cardMin.y + 54.0f), IM_COL32(198, 206, 220, 255), line2);

  char line3[96];
  std::snprintf(line3, sizeof(line3), "DROP: %.1f m (MAX %.1f m)  FALL DMG: 0",
                player->_LastDropHeight, player->_MaxDropHeight);
  dl->AddText(ImVec2(cardMin.x + 14.0f, cardMin.y + 74.0f), IM_COL32(198, 206, 220, 255), line3);

  char line4[96];
  std::snprintf(line4, sizeof(line4), "FOV: %.0f deg   FPS: %.0f",
                _Config._DefaultFovDeg, 1.0f / std::max(1e-4f, _LastDeltaTime));
  dl->AddText(ImVec2(cardMin.x + 14.0f, cardMin.y + 94.0f), IM_COL32(150, 165, 185, 255), line4);

  // Top-center Station Callout & Kiting Lap Status
  if ( !_ActiveStationTitle.empty() )
  {
    const ImVec2 stMin(center.x - 270.0f, 18.0f);
    const ImVec2 stMax(center.x + 270.0f, 70.0f);
    dl->AddRectFilled(stMin, stMax, IM_COL32(16, 20, 28, 205), 6.0f);
    dl->AddRect(stMin, stMax, IM_COL32(217, 138, 43, 210), 6.0f, 0, 1.25f);
    dl->AddText(ImVec2(stMin.x + 14.0f, stMin.y + 8.0f), IM_COL32(245, 185, 85, 255), _ActiveStationTitle.c_str());
    dl->AddText(ImVec2(stMin.x + 14.0f, stMin.y + 28.0f), IM_COL32(226, 232, 240, 255), _ActiveStationHint.c_str());
  }

  if ( ( _TotalCheckpoints > 0u ) && ( _LapActive || ( _BestLapSec > 0.0f ) ) )
  {
    char lapBuf[128];
    std::snprintf(lapBuf, sizeof(lapBuf), "KITE TRACK  CP %u/%u   LAP: %.2fs   BEST: %.2fs",
                  _NextCheckpointIdx, _TotalCheckpoints, _CurrentLapSec, _BestLapSec);
    const ImVec2 lpMin(center.x - 210.0f, _ActiveStationTitle.empty() ? 18.0f : 78.0f);
    const ImVec2 lpMax(center.x + 210.0f, lpMin.y + 28.0f);
    dl->AddRectFilled(lpMin, lpMax, IM_COL32(16, 28, 22, 205), 6.0f);
    dl->AddRect(lpMin, lpMax, IM_COL32(36, 201, 122, 210), 6.0f, 0, 1.25f);
    dl->AddText(ImVec2(lpMin.x + 14.0f, lpMin.y + 7.0f), IM_COL32(130, 245, 175, 255), lapBuf);
  }

  // Bottom-right keybind strip
  const ImVec2 kbMin(w - 315.0f, h - 78.0f);
  const ImVec2 kbMax(w - 20.0f, h - 20.0f);
  dl->AddRectFilled(kbMin, kbMax, IM_COL32(16, 20, 28, 175), 6.0f);
  dl->AddText(ImVec2(kbMin.x + 12.0f, kbMin.y + 9.0f), IM_COL32(215, 222, 232, 255), "WASD Move | Space Jump | Ctrl Crouch");
  dl->AddText(ImVec2(kbMin.x + 12.0f, kbMin.y + 29.0f), IM_COL32(215, 222, 232, 255), "RMB/Q RocketJump | R Respawn | F1 Ed | F3 Stats");
}

void HumorlessHalApp::DrawPauseMenu( RTRT::Framework::AppContext & ioContext )
{
  const ImVec2 center(static_cast<float>(ioContext._Width) * 0.5f, static_cast<float>(ioContext._Height) * 0.5f);
  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(320.0f, 220.0f), ImGuiCond_Always);
  if ( ImGui::Begin("PAUSED##HalPause", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize) )
  {
    ImGui::TextUnformatted("Humorless Hal — Greybox Movement Gym");
    ImGui::Separator();
    if ( ImGui::Button("Resume", ImVec2(-1.0f, 34.0f)) )
    {
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
    if ( ImGui::Button("Respawn at Origin (R)", ImVec2(-1.0f, 34.0f)) )
    {
      RespawnAtDefaultSpawn();
      _Paused = false;
      UpdateCursorCapture(ioContext);
    }
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
    if ( ImGui::Button("Open Dev Editor (F1)", ImVec2(-1.0f, 34.0f)) )
    {
      _Paused = false;
      _EditorMode = true;
      _EditorWorkspace._ShowSceneEditor = true;
      _EditorWorkspace._ShowDockspace   = true;
      _EditorWorkspace.SceneEd().SetShowGreyboxPalette(true);
      UpdateCursorCapture(ioContext);
    }
#endif
    if ( ImGui::Button("Quit", ImVec2(-1.0f, 34.0f)) )
      ioContext._ShouldQuit = true;
  }
  ImGui::End();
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
      _CurrentWorldPath  = _EditorWorkspace.SceneEd().GetWorldFilePath();
      _GpuScene.ClearScene();
      _PrevViewProjValid = false;
      SyncPhysicsAndSpawnPlayer();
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
    DrawMovementHud(ioContext);

  if ( _Paused )
    DrawPauseMenu(ioContext);
}

// ----------------------------------------------------------------------------
// Vulkan 1.3 Frame Recording
// ----------------------------------------------------------------------------
void HumorlessHalApp::OnRenderVulkan( RTRT::Framework::AppContext & ioContext, RTRT::Gpu::RenderGraph & ioGraph )
{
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

  RTRT::Render::DeferredCameraData cam;
  cam._ViewProj           = viewProj;
  cam._InvViewProj        = glm::inverse(viewProj);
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
  cam._Exposure           = 1.0f;
  cam._ToneMapping        = true;
  cam._EnableSkybox       = true;

  _PrevViewProj      = viewProj;
  _PrevViewProjValid = true;

  RTRT::Render::SkyAtmosphere * activeSky = nullptr;
  if ( !_World.SkyAtmospheres().Empty() && _SkyAtmosphere.IsInitialized() )
  {
    const auto & skySettings = _World.SkyAtmospheres().Data()[0]._Settings;
    if ( skySettings.IsAtmosphereActive() )
    {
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

  _Deferred.RecordFrame(
    ioGraph,
    _GpuScene,
    cam,
    w,
    h,
    ioContext._SwapchainImage,
    nullptr,
    nullptr,
    w,
    h,
    nullptr,
    RTRT::DlssMode::Off,
    false,
    nullptr,
    false,
    activeSky,
    nullptr,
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

    if ( _EditorMode || toggles._ShowPhysicsColliders )
      EmitHalDebugGizmos(_World, _DebugDraw, static_cast<int32_t>(_NextCheckpointIdx), _LapActive);

    // Highlight selected non-renderable entities (spawns, stations, lights) in bright orange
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

    // Always draw subtle directional arrows on Kiting Track during active play
    if ( !_EditorMode && !toggles._ShowPhysicsColliders )
      EmitHalDebugGizmos(_World, _DebugDraw, static_cast<int32_t>(_NextCheckpointIdx), _LapActive);

    if ( _DebugDraw.SegmentCount() > 0u )
      _DebugDraw.RecordPass(ioGraph, viewProj, ioContext._SwapchainImage, w, h, _Deferred.GetLastDepthTexture(), true);
  }
#endif
}

} // namespace Hal
