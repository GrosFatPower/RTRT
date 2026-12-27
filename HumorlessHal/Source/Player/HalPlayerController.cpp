#include "Player/HalPlayerController.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Hal
{

namespace
{

constexpr float kPi         = 3.14159265358979323846f;
constexpr float kDegToRad   = kPi / 180.0f;
constexpr float kMaxPitch   = 89.0f * kDegToRad;
constexpr float kStickDownV = -1.5f;

Vec3 HorizontalForwardFromYaw( float iYawRad ) noexcept
{
  // Yaw = 0 faces -Z; positive yaw turns right (+X).
  return Vec3(std::sin(iYawRad), 0.0f, -std::cos(iYawRad));
}

Vec3 HorizontalRightFromYaw( float iYawRad ) noexcept
{
  return Vec3(std::cos(iYawRad), 0.0f, std::sin(iYawRad));
}

Vec4 YawToQuat( float iYawRad ) noexcept
{
  const glm::quat q = glm::angleAxis(-iYawRad, Vec3(0.0f, 1.0f, 0.0f));
  return Vec4(q.x, q.y, q.z, q.w);
}

void MoveTowardsHorizontal( Vec3 & ioVel, const Vec3 & iWishVel, float iMaxDelta ) noexcept
{
  const Vec3 delta(iWishVel.x - ioVel.x, 0.0f, iWishVel.z - ioVel.z);
  const float dist = std::sqrt(delta.x * delta.x + delta.z * delta.z);
  if ( dist <= iMaxDelta || dist <= 1e-6f )
  {
    ioVel.x = iWishVel.x;
    ioVel.z = iWishVel.z;
    return;
  }

  const float scale = iMaxDelta / dist;
  ioVel.x += delta.x * scale;
  ioVel.z += delta.z * scale;
}

} // namespace

// ----------------------------------------------------------------------------
// SpawnPlayer
// ----------------------------------------------------------------------------
bool HalPlayerController::SpawnPlayer( const Vec3 & iFeetPos,
                                       float iYawDeg,
                                       const HalMovementConfig & iConfig,
                                       RTRT::World::EntityWorld & ioWorld,
                                       RTRT::Physics::PhysicsWorld & ioPhysics,
                                       RTRT::Core::EntityHandle & ioPlayerEntity )
{
  if ( !ioPlayerEntity.IsValid() || !ioWorld.IsAlive(ioPlayerEntity) )
  {
    ioPlayerEntity = ioWorld.CreateEntity("HalPlayer");
    if ( auto * tag = ioWorld.GetTag(ioPlayerEntity) )
      tag->_Flags |= RTRT::World::EntityFlag_Transient;
  }

  HalPlayerComponent * existing = ioWorld.GetComponent<HalPlayerComponent>(ioPlayerEntity);
  if ( existing && existing->_CharacterId.IsValid() )
    ioPhysics.DestroyCharacter(existing->_CharacterId);

  RTRT::Physics::CharacterDesc desc;
  desc._Position        = iFeetPos;
  desc._Radius          = iConfig._CapsuleRadius;
  desc._Height          = iConfig._StandingHeight;
  desc._MaxSlopeDeg     = iConfig._MaxSlopeDeg;
  desc._StepUpHeight    = iConfig._StepUpHeight;
  desc._StepDownHeight  = iConfig._StepDownHeight;
  desc._Mass            = 80.0f;
  desc._MaxPushStrength = 120.0f;
  desc._Layer           = RTRT::Physics::CollisionLayer::Character;
  desc._CollisionMask   = RTRT::Physics::kCollisionMaskSolidWorld;
  desc._CreateInnerBody = true;
  desc._Entity          = ioPlayerEntity;

  const RTRT::Physics::CharacterId charId = ioPhysics.CreateCharacter(desc);
  if ( !charId.IsValid() )
    return false;

  ioPhysics.SetCharacterPosition(charId, iFeetPos);

  HalPlayerComponent & player = ioWorld.AddComponent<HalPlayerComponent>(ioPlayerEntity);
  player = HalPlayerComponent{};
  player._CharacterId      = charId;
  player._Position         = iFeetPos;
  player._YawRad           = iYawDeg * kDegToRad;
  player._CurrentHeight    = iConfig._StandingHeight;
  player._CurrentEyeHeight = iConfig._StandingEyeHeight;
  player._FallStartY       = iFeetPos.y;

  if ( auto * tr = ioWorld.GetTransform(ioPlayerEntity) )
  {
    tr->_LocalPos = iFeetPos;
    tr->_LocalRot = YawToQuat(player._YawRad);
    ioWorld.MarkTransformDirty(ioPlayerEntity);
  }

  return true;
}

// ----------------------------------------------------------------------------
// RespawnPlayer
// ----------------------------------------------------------------------------
void HalPlayerController::RespawnPlayer( const Vec3 & iFeetPos,
                                         float iYawDeg,
                                         const HalMovementConfig & iConfig,
                                         RTRT::World::EntityWorld & ioWorld,
                                         RTRT::Physics::PhysicsWorld & ioPhysics,
                                         RTRT::Core::EntityHandle iPlayerEntity )
{
  HalPlayerComponent * player = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity);
  if ( !player || !player->_CharacterId.IsValid() )
    return;

  ioPhysics.SetCharacterHeight(player->_CharacterId, iConfig._StandingHeight);
  ioPhysics.SetCharacterPosition(player->_CharacterId, iFeetPos);

  player->_Position            = iFeetPos;
  player->_Velocity            = Vec3(0.0f);
  player->_PendingImpulse      = Vec3(0.0f);
  player->_GroundNormal        = Vec3(0.0f, 1.0f, 0.0f);
  player->_YawRad              = iYawDeg * kDegToRad;
  player->_PitchRad            = 0.0f;
  player->_CurrentHeight       = iConfig._StandingHeight;
  player->_CurrentEyeHeight    = iConfig._StandingEyeHeight;
  player->_CoyoteTimer         = 0.0f;
  player->_JumpBufferTimer     = 0.0f;
  player->_LastHorizontalSpeed = 0.0f;
  player->_JumpTakeoffY        = iFeetPos.y;
  player->_PeakJumpApexY       = iFeetPos.y;
  player->_LastJumpApexGain    = 0.0f;
  player->_FallStartY          = iFeetPos.y;
  player->_LastDropHeight      = 0.0f;
  player->_Grounded            = false;
  player->_WasGrounded         = false;
  player->_Crouched            = false;
  player->_SlidingSteepSlope   = false;
  player->_CeilingHit          = false;
  player->_TrackingJumpApex    = false;

  if ( auto * tr = ioWorld.GetTransform(iPlayerEntity) )
  {
    tr->_LocalPos = iFeetPos;
    tr->_LocalRot = YawToQuat(player->_YawRad);
    ioWorld.MarkTransformDirty(iPlayerEntity);
  }
}

// ----------------------------------------------------------------------------
// ApplyExplosionImpulse
// ----------------------------------------------------------------------------
void HalPlayerController::ApplyExplosionImpulse( HalPlayerComponent & ioPlayer,
                                                 const Vec3 & iExplosionCenter,
                                                 float iRadius,
                                                 float iBaseImpulse,
                                                 const HalMovementConfig & iConfig ) const
{
  const float safeRadius = std::max(0.1f, iRadius);
  const Vec3 centerOfMass = ioPlayer._Position + Vec3(0.0f, 0.5f * ioPlayer._CurrentHeight, 0.0f);
  Vec3 toPlayer = centerOfMass - iExplosionCenter;
  const float dist = glm::length(toPlayer);
  if ( dist >= safeRadius )
    return;

  if ( dist > 1e-4f )
    toPlayer /= dist;
  else
    toPlayer = Vec3(0.0f, 1.0f, 0.0f);

  // Bias near-feet blasts slightly upward so rocket jumps feel consistent.
  toPlayer.y = std::max(toPlayer.y, 0.65f);
  toPlayer = glm::normalize(toPlayer);

  const float falloff = 1.0f - ( dist / safeRadius );
  const float mag = iBaseImpulse * falloff * iConfig._RocketJumpPlayerMultiplier;
  ioPlayer._PendingImpulse += toPlayer * mag;
}

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalPlayerController::FixedTick( float iFixedDt,
                                     const HalMoveInput & iInput,
                                     const HalMovementConfig & iConfig,
                                     RTRT::World::EntityWorld & ioWorld,
                                     RTRT::Physics::PhysicsWorld & ioPhysics,
                                     RTRT::Core::EntityHandle iPlayerEntity,
                                     bool * oJumped,
                                     bool * oLanded,
                                     bool * oRocketJumped )
{
  if ( oJumped )       *oJumped       = false;
  if ( oLanded )       *oLanded       = false;
  if ( oRocketJumped ) *oRocketJumped = false;

  if ( iFixedDt <= 0.0f )
    return;

  HalPlayerComponent * player = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity);
  if ( !player || !player->_CharacterId.IsValid() )
    return;

  // 1. Look orientation
  player->_YawRad   += iInput._LookDeltaYawRad;
  player->_PitchRad  = std::clamp(player->_PitchRad + iInput._LookDeltaPitchRad, -kMaxPitch, kMaxPitch);

  const Vec3 fwd   = HorizontalForwardFromYaw(player->_YawRad);
  const Vec3 right = HorizontalRightFromYaw(player->_YawRad);

  Vec3 wishDir = fwd * iInput._MoveForward + right * iInput._MoveRight;
  const float wishLen = std::sqrt(wishDir.x * wishDir.x + wishDir.z * wishDir.z);
  if ( wishLen > 1.0f )
  {
    wishDir.x /= wishLen;
    wishDir.z /= wishLen;
  }

  // 2. Crouch / uncrouch (Jolt rejects uncrouch automatically under low ceilings)
  if ( iInput._CrouchHeld )
  {
    if ( !player->_Crouched )
    {
      if ( ioPhysics.SetCharacterHeight(player->_CharacterId, iConfig._CrouchHeight) )
      {
        player->_Crouched      = true;
        player->_CurrentHeight = iConfig._CrouchHeight;
      }
    }
  }
  else if ( player->_Crouched )
  {
    if ( ioPhysics.SetCharacterHeight(player->_CharacterId, iConfig._StandingHeight) )
    {
      player->_Crouched      = false;
      player->_CurrentHeight = iConfig._StandingHeight;
    }
  }

  const float targetEyeH = player->_Crouched ? iConfig._CrouchEyeHeight : iConfig._StandingEyeHeight;
  const float eyeBlend   = std::min(1.0f, 16.0f * iFixedDt);
  player->_CurrentEyeHeight += ( targetEyeH - player->_CurrentEyeHeight ) * eyeBlend;

  // 3. Test rocket-jump pulse (for Greybox vertical meter calibration before weapons exist)
  if ( iInput._TestRocketJumpPressed )
  {
    const Vec3 lookFwd = GetLookForward(*player);
    Vec3 blastOffset = Vec3(0.0f, -0.35f, 0.0f);
    if ( lookFwd.y < -0.15f )
    {
      // Slightly behind look direction gives intuitive forward+up rocket-jump arc.
      blastOffset += Vec3(lookFwd.x, 0.0f, lookFwd.z) * 0.45f;
    }
    ApplyExplosionImpulse(*player, player->_Position + blastOffset, 4.5f, iConfig._RocketJumpImpulse, iConfig);
    if ( oRocketJumped )
      *oRocketJumped = true;
  }

  // 4. Jump buffer & coyote timers
  if ( iInput._JumpPressed )
    player->_JumpBufferTimer = iConfig._JumpBufferSec;
  else
    player->_JumpBufferTimer = std::max(0.0f, player->_JumpBufferTimer - iFixedDt);

  if ( player->_Grounded && !player->_SlidingSteepSlope )
    player->_CoyoteTimer = iConfig._CoyoteTimeSec;
  else
    player->_CoyoteTimer = std::max(0.0f, player->_CoyoteTimer - iFixedDt);

  // 5. Horizontal arcade acceleration (100% speed omnidirectional)
  float maxSpeed = iConfig._MaxGroundSpeed;
  if ( player->_Crouched )
    maxSpeed = iConfig._CrouchSpeed;
  else if ( iInput._WalkHeld )
    maxSpeed = iConfig._WalkModifierSpeed;

  const Vec3 wishVel(wishDir.x * maxSpeed, 0.0f, wishDir.z * maxSpeed);

  const bool onWalkableGround = player->_Grounded && !player->_SlidingSteepSlope;
  if ( onWalkableGround )
  {
    if ( wishLen > 1e-4f )
      MoveTowardsHorizontal(player->_Velocity, wishVel, iConfig._GroundAccel * iFixedDt);
    else
      MoveTowardsHorizontal(player->_Velocity, Vec3(0.0f), iConfig._GroundDecel * iFixedDt);
  }
  else
  {
    // 65% air control: responsive redirection while preserving high momentum (e.g. rocket jumps).
    const float airAccel = iConfig._GroundAccel * std::clamp(iConfig._AirControl, 0.0f, 1.0f);
    if ( wishLen > 1e-4f )
    {
      const float curHorizSpeed = std::sqrt(player->_Velocity.x * player->_Velocity.x + player->_Velocity.z * player->_Velocity.z);
      if ( curHorizSpeed > maxSpeed )
      {
        const Vec3 dir(wishDir.x, 0.0f, wishDir.z);
        const float proj = player->_Velocity.x * dir.x + player->_Velocity.z * dir.z;
        const float add  = std::min(airAccel * iFixedDt, std::max(0.0f, maxSpeed - proj));
        player->_Velocity.x += dir.x * add;
        player->_Velocity.z += dir.z * add;
      }
      else
      {
        MoveTowardsHorizontal(player->_Velocity, wishVel, airAccel * iFixedDt);
      }
    }
  }

  // 6. Pending explosion impulse (rocket-jump) & jump launch
  bool launchedThisTick = false;
  if ( glm::length(player->_PendingImpulse) > 1e-4f )
  {
    player->_Velocity       += player->_PendingImpulse;
    player->_PendingImpulse  = Vec3(0.0f);
    if ( player->_Velocity.y > 0.5f )
    {
      player->_CoyoteTimer      = 0.0f;
      player->_JumpBufferTimer  = 0.0f;
      player->_JumpTakeoffY     = player->_Position.y;
      player->_PeakJumpApexY    = player->_Position.y;
      player->_TrackingJumpApex = true;
      launchedThisTick          = true;
    }
  }

  if ( ( player->_JumpBufferTimer > 0.0f ) && ( player->_CoyoteTimer > 0.0f ) && !launchedThisTick )
  {
    player->_Velocity.y       = iConfig._JumpSpeed;
    player->_JumpBufferTimer  = 0.0f;
    player->_CoyoteTimer      = 0.0f;
    player->_JumpTakeoffY     = player->_Position.y;
    player->_PeakJumpApexY    = player->_Position.y;
    player->_TrackingJumpApex = true;
    launchedThisTick          = true;
    if ( oJumped )
      *oJumped = true;
  }

  // 7. Gravity / ground stick
  if ( onWalkableGround && !launchedThisTick )
    player->_Velocity.y = kStickDownV;
  else
    player->_Velocity.y -= iConfig._Gravity * iFixedDt;

  // 8. Move Jolt CharacterVirtual
  player->_WasGrounded = player->_Grounded;
  RTRT::Physics::CharacterState state;
  const Vec3 gravityVec(0.0f, -iConfig._Gravity, 0.0f);
  if ( ioPhysics.MoveCharacter(player->_CharacterId, player->_Velocity, gravityVec, iFixedDt, state) )
  {
    player->_Position          = state._Position;
    player->_Grounded          = state._Grounded;
    player->_SlidingSteepSlope = state._SlidingSteepSlope;
    player->_CeilingHit        = state._CeilingHit;
    player->_GroundNormal      = state._GroundNormal;

    // Reconcile horizontal speed with resolved wall/slope slides.
    player->_Velocity.x = state._LinearVelocity.x;
    player->_Velocity.z = state._LinearVelocity.z;

    if ( state._CeilingHit && ( player->_Velocity.y > 0.0f ) )
      player->_Velocity.y = 0.0f;

    // Zero residual upward velocity on ground contact so stair step-up never pops the player.
    if ( state._Grounded && !state._SlidingSteepSlope && !launchedThisTick )
      player->_Velocity.y = 0.0f;
    else if ( launchedThisTick && !state._Grounded )
      player->_Velocity.y = std::min(player->_Velocity.y, state._LinearVelocity.y);
    else if ( !state._Grounded )
      player->_Velocity.y = state._LinearVelocity.y;
  }

  // 9. Jump apex & drop-height telemetry (fall damage is strictly 0)
  player->_LastHorizontalSpeed = std::sqrt(player->_Velocity.x * player->_Velocity.x + player->_Velocity.z * player->_Velocity.z);

  if ( player->_TrackingJumpApex )
  {
    if ( player->_Position.y > player->_PeakJumpApexY )
      player->_PeakJumpApexY = player->_Position.y;
  }

  if ( player->_WasGrounded && !player->_Grounded )
  {
    player->_FallStartY = player->_Position.y;
  }
  else if ( !player->_Grounded )
  {
    if ( player->_Position.y > player->_FallStartY )
      player->_FallStartY = player->_Position.y;
  }

  if ( !player->_WasGrounded && player->_Grounded )
  {
    if ( player->_TrackingJumpApex )
    {
      player->_LastJumpApexGain = std::max(0.0f, player->_PeakJumpApexY - player->_JumpTakeoffY);
      player->_TrackingJumpApex = false;
    }

    const float dropH = std::max(0.0f, player->_FallStartY - player->_Position.y);
    if ( dropH > 0.5f )
    {
      player->_LastDropHeight = dropH;
      player->_MaxDropHeight  = std::max(player->_MaxDropHeight, dropH);
      if ( oLanded )
        *oLanded = true;
    }
    player->_FallStartY = player->_Position.y;
  }

  // 10. Sync entity transform
  if ( auto * tr = ioWorld.GetTransform(iPlayerEntity) )
  {
    tr->_LocalPos = player->_Position;
    tr->_LocalRot = YawToQuat(player->_YawRad);
    ioWorld.MarkTransformDirty(iPlayerEntity);
  }
}

// ----------------------------------------------------------------------------
// Camera Basis Helpers
// ----------------------------------------------------------------------------
Vec3 HalPlayerController::GetEyePosition( const HalPlayerComponent & iPlayer ) const noexcept
{
  return iPlayer._Position + Vec3(0.0f, iPlayer._CurrentEyeHeight, 0.0f);
}

Vec3 HalPlayerController::GetLookForward( const HalPlayerComponent & iPlayer ) const noexcept
{
  const float cosPitch = std::cos(iPlayer._PitchRad);
  return glm::normalize(Vec3(
    std::sin(iPlayer._YawRad) * cosPitch,
    std::sin(iPlayer._PitchRad),
    -std::cos(iPlayer._YawRad) * cosPitch));
}

Vec3 HalPlayerController::GetLookRight( const HalPlayerComponent & iPlayer ) const noexcept
{
  return HorizontalRightFromYaw(iPlayer._YawRad);
}

Vec3 HalPlayerController::GetLookUp( const HalPlayerComponent & iPlayer ) const noexcept
{
  return glm::normalize(glm::cross(GetLookRight(iPlayer), GetLookForward(iPlayer)));
}

} // namespace Hal
