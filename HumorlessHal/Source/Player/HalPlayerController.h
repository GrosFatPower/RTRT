#ifndef _Hal_PlayerController_
#define _Hal_PlayerController_

#include "Core/HalConfig.h"
#include "Core/HalTypes.h"

#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalMoveInput
// Per-fixed-tick input snapshot consumed by HalPlayerController::FixedTick.
// ----------------------------------------------------------------------------
struct HalMoveInput
{
  float _MoveForward           = 0.0f; // [-1, +1]
  float _MoveRight             = 0.0f; // [-1, +1]
  float _LookDeltaYawRad       = 0.0f; // + = turn right (clockwise from above)
  float _LookDeltaPitchRad     = 0.0f; // + = look up
  bool  _JumpPressed           = false;
  bool  _JumpHeld              = false;
  bool  _CrouchHeld            = false;
  bool  _WalkHeld              = false;
  bool  _TestRocketJumpPressed = false;
};

// ----------------------------------------------------------------------------
// HalPlayerController
// Serious-style arcade locomotion over Jolt CharacterVirtual:
// - 100% omnidirectional speed (10.5 m/s forward, backward, strafe)
// - 65% air control, zero fall damage, coyote time + jump buffer
// - Crouch height switching blocked automatically under low ceilings
// - Explosion self-knockback (rocket-jump) impulse support
// ----------------------------------------------------------------------------
class HalPlayerController
{
public:
  HalPlayerController() = default;
  ~HalPlayerController() = default;

  bool SpawnPlayer( const Vec3 & iFeetPos,
                    float iYawDeg,
                    const HalMovementConfig & iConfig,
                    RTRT::World::EntityWorld & ioWorld,
                    RTRT::Physics::PhysicsWorld & ioPhysics,
                    RTRT::Core::EntityHandle & ioPlayerEntity );

  void RespawnPlayer( const Vec3 & iFeetPos,
                      float iYawDeg,
                      const HalMovementConfig & iConfig,
                      RTRT::World::EntityWorld & ioWorld,
                      RTRT::Physics::PhysicsWorld & ioPhysics,
                      RTRT::Core::EntityHandle iPlayerEntity );

  void ApplyExplosionImpulse( HalPlayerComponent & ioPlayer,
                              const Vec3 & iExplosionCenter,
                              float iRadius,
                              float iBaseImpulse,
                              const HalMovementConfig & iConfig ) const;

  void FixedTick( float iFixedDt,
                  const HalMoveInput & iInput,
                  const HalMovementConfig & iConfig,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Physics::PhysicsWorld & ioPhysics,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  bool * oJumped = nullptr,
                  bool * oLanded = nullptr,
                  bool * oRocketJumped = nullptr );

  Vec3 GetEyePosition( const HalPlayerComponent & iPlayer ) const noexcept;
  Vec3 GetLookForward( const HalPlayerComponent & iPlayer ) const noexcept;
  Vec3 GetLookRight( const HalPlayerComponent & iPlayer ) const noexcept;
  Vec3 GetLookUp( const HalPlayerComponent & iPlayer ) const noexcept;
};

} // namespace Hal

#endif /* _Hal_PlayerController_ */
