#ifndef _Hal_Types_
#define _Hal_Types_

#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsComponents.h>

#include "MathUtil.h"

#include <cstdint>
#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalPlayerSpawnComponent
// Serialized marker entity defining where Hal spawns / respawns in a level.
// ----------------------------------------------------------------------------
struct HalPlayerSpawnComponent
{
  float _SpawnYawDeg = 0.0f;
  bool  _IsDefault   = true;
};

// ----------------------------------------------------------------------------
// HalGymStationComponent
// Interactive callout zone used in Greybox validation maps.
// ----------------------------------------------------------------------------
struct HalGymStationComponent
{
  std::string _StationId;
  std::string _Title;
  std::string _Hint;
  float       _TriggerRadius = 5.0f;
};

// ----------------------------------------------------------------------------
// HalKitingCheckpointComponent
// Ordered beacon node for timed figure-8 kiting tracks.
// ----------------------------------------------------------------------------
struct HalKitingCheckpointComponent
{
  std::string _TrackId    = "figure8";
  uint32_t    _OrderIndex = 0u;
  float       _Radius     = 2.5f;
};

// ----------------------------------------------------------------------------
// HalPlayerComponent
// Runtime Serious-style movement & telemetry state for Hal's CharacterVirtual.
// ----------------------------------------------------------------------------
struct HalPlayerComponent
{
  RTRT::Physics::CharacterId _CharacterId;

  Vec3  _Position            = Vec3(0.0f); // Feet/base world position
  Vec3  _Velocity            = Vec3(0.0f);
  Vec3  _PendingImpulse      = Vec3(0.0f);
  Vec3  _GroundNormal        = Vec3(0.0f, 1.0f, 0.0f);

  float _YawRad              = 0.0f;
  float _PitchRad            = 0.0f;

  float _CurrentHeight       = 1.80f;
  float _CurrentEyeHeight    = 1.62f;

  float _CoyoteTimer         = 0.0f;
  float _JumpBufferTimer     = 0.0f;

  // Live telemetry for Greybox Movement Gym verification
  float _LastHorizontalSpeed = 0.0f;
  float _JumpTakeoffY        = 0.0f;
  float _PeakJumpApexY       = 0.0f;
  float _LastJumpApexGain    = 0.0f;
  float _FallStartY          = 0.0f;
  float _LastDropHeight      = 0.0f;
  float _MaxDropHeight       = 0.0f;

  bool  _Grounded            = false;
  bool  _WasGrounded         = false;
  bool  _Crouched            = false;
  bool  _SlidingSteepSlope   = false;
  bool  _CeilingHit          = false;
  bool  _TrackingJumpApex    = false;
};

} // namespace Hal

#endif /* _Hal_Types_ */
