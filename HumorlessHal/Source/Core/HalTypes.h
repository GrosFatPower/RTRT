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
// Combat Enumerations
// ----------------------------------------------------------------------------
enum class HalTeam : uint8_t
{
  Neutral = 0,
  Player,
  Enemy,
  Dummy
};

enum class HalDamageType : uint8_t
{
  Bullet = 0,
  Buckshot,
  Explosive,
  Energy,
  Melee
};

enum class HalAmmoPool : uint8_t
{
  Infinite = 0,
  Shells   = 1,
  Bullets  = 2,
  Rockets  = 3,
  Grenades = 4,
  Energy   = 5,
  Count    = 6
};

enum class HalWeaponId : uint8_t
{
  Pistol          = 0,
  Shotgun         = 1,
  Minigun         = 2,
  RocketLauncher  = 3,
  GrenadeLauncher = 4,
  LaserRepeater   = 5,
  Count           = 6
};

constexpr uint32_t WeaponBit( HalWeaponId iId ) noexcept
{
  return 1u << static_cast<uint32_t>(iId);
}

constexpr uint32_t kAllWeaponsMask = ( 1u << static_cast<uint32_t>(HalWeaponId::Count) ) - 1u;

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
// HalVitalityComponent
// 100/200 Overcharge Health & Armor with flat 66% armor absorption, stagger
// threshold, and overkill gibbing state.
// ----------------------------------------------------------------------------
struct HalVitalityComponent
{
  float   _Health              = 100.0f;
  float   _MaxHealth           = 100.0f;
  float   _OverchargeMaxHealth = 200.0f;
  float   _Armor               = 0.0f;
  float   _MaxArmor            = 100.0f;
  float   _OverchargeMaxArmor  = 200.0f;
  float   _ArmorAbsorption     = 0.66f;
  HalTeam _Team                = HalTeam::Neutral;

  float   _StaggerAccum        = 0.0f;
  float   _StaggerThreshold    = 65.0f;
  float   _StaggerTimer        = 0.0f;
  float   _StaggerCooldown     = 0.0f;
  float   _OverkillGibRatio    = 0.35f;

  bool    _Dead                = false;
  bool    _Gibbed              = false;
};

// ----------------------------------------------------------------------------
// HalWeaponInventoryComponent
// Direct-reserve arsenal state (zero magazine reloads, 0.18 s switch).
// ----------------------------------------------------------------------------
enum class HalPistolHand : uint8_t { None, Right, Left };

struct HalWeaponInventoryComponent
{
  uint32_t    _UnlockedMask     = WeaponBit(HalWeaponId::Pistol) | WeaponBit(HalWeaponId::RocketLauncher);
  bool        _DualPistols      = false;
  HalPistolHand _LastDualShot   = HalPistolHand::None;
  HalWeaponId _ActiveWeapon     = HalWeaponId::Pistol;
  HalWeaponId _PendingWeapon    = HalWeaponId::Pistol;
  HalWeaponId _PreviousWeapon   = HalWeaponId::Pistol;

  float       _SwapTimer        = 0.0f;
  float       _FireCooldown     = 0.0f;
  float       _MinigunSpinup    = 0.0f;
  bool        _MinigunSpinning  = false;
  float       _RecoilKick       = 0.0f;
  float       _MuzzleFlashTimer = 0.0f;
  float       _BarrelSpinAngle  = 0.0f;
  float       _BarrelSpinSpeed  = 0.0f; // Normalized visual speed, independent of firing readiness

  int32_t     _Ammo[static_cast<size_t>(HalAmmoPool::Count)] = { 0, 0, 0, 20, 0, 0 };
};

// ----------------------------------------------------------------------------
// HalProjectileComponent
// Runtime state for Rockets, Bounce Grenades, and piercing Laser Bolts.
// ----------------------------------------------------------------------------
struct HalProjectileComponent
{
  RTRT::Core::EntityHandle _Owner;
  HalTeam                  _Team              = HalTeam::Player;
  HalWeaponId              _WeaponId          = HalWeaponId::RocketLauncher;
  HalDamageType            _DamageType        = HalDamageType::Explosive;

  Vec3                     _Velocity          = Vec3(0.0f);
  float                    _GravityScale      = 0.0f;
  float                    _Radius            = 0.16f;

  float                    _DirectDamage      = 0.0f;
  float                    _SplashDamage      = 0.0f;
  float                    _SplashRadius      = 0.0f;
  float                    _SplashImpulse     = 0.0f;
  float                    _SelfDamageScale   = 0.35f;

  uint32_t                 _MaxBounces        = 0u;
  uint32_t                 _BounceCount       = 0u;
  float                    _BounceRestitution = 0.58f;

  uint32_t                 _MaxPierces        = 0u;
  uint32_t                 _PierceCount       = 0u;
  RTRT::Core::EntityHandle _LastPiercedEntity;

  float                    _Age               = 0.0f;
  float                    _MaxLifetime       = 5.0f;
  bool                     _Detonated         = false;
};

// ----------------------------------------------------------------------------
// HalPickupComponent
// Health, Armor, Overcharge, Ammo, Dual-Pistol, and Firing Range restock pads.
// ----------------------------------------------------------------------------
struct HalPickupComponent
{
  std::string _PickupId;
  float       _RespawnSeconds = 0.0f; // 0 = one-shot
  float       _RespawnTimer   = 0.0f;
  float       _BobPhase       = 0.0f;
  float       _BaseY          = 0.0f;
  bool        _HasBaseY       = false;
  bool        _Available      = true;
  bool        _VisualBound    = false;
  std::string _BaitTriggerId;
};

// ----------------------------------------------------------------------------
// HalTargetDummyComponent
// Firing Range target tracking live DPS, stagger, overkill gibs, and respawn.
// ----------------------------------------------------------------------------
struct HalTargetDummyComponent
{
  std::string _Label;
  float       _LaneDistanceM    = 0.0f;
  float       _RespawnDelaySec  = 2.5f;
  float       _RespawnTimer     = 0.0f;
  float       _BaseHealth       = 100.0f;
  float       _BaseArmor        = 0.0f;

  float       _DpsWindowTimer   = 0.0f;
  float       _DpsAccumDamage   = 0.0f;
  float       _DisplayDps       = 0.0f;
  float       _LastHitDamage    = 0.0f;
  float       _LastHitAge       = 99.0f;
  bool        _LastHitGibbed    = false;
  bool        _LastHitStaggered = false;

  Vec3        _BasePos          = Vec3(0.0f);
  bool        _HasBasePos       = false;
};

// ----------------------------------------------------------------------------
// Enemy Enumerations
// ----------------------------------------------------------------------------
enum class HalEnemyArchetype : uint8_t
{
  JackalSwarmer  = 0,
  SolarCaster    = 1,
  OverloadZealot = 2,
  BronzeMinotaur = 3,
  SandGargoyle   = 4,
  Count          = 5
};

enum class HalEnemyState : uint8_t
{
  SpawnIn = 0,
  Approach,
  Windup,
  Attack,
  Charge,
  Recover,
  Stunned,
  Dead
};

// ----------------------------------------------------------------------------
// HalEnemyComponent & HalFlyingComponent (Runtime Horde AI)
// ----------------------------------------------------------------------------
struct HalEnemyComponent
{
  HalEnemyArchetype _Archetype      = HalEnemyArchetype::JackalSwarmer;
  HalEnemyState     _State          = HalEnemyState::Approach;
  float             _StateTimer     = 0.0f;
  float             _AttackCooldown = 0.4f;
  float             _ScreamTimer    = 0.0f;
  float             _Radius         = 0.45f;
  float             _HalfHeight     = 0.55f;
  Vec3              _Velocity       = Vec3(0.0f);
  Vec3              _ChargeDir      = Vec3(0.0f, 0.0f, -1.0f);
  float             _StrafeSign     = 1.0f;
  uint32_t          _WaveId         = 0u;
  uint32_t          _ScoreValue     = 100u;
  bool                     _ChainDetonated  = false;
  bool                     _DropSpawned     = false;
  RTRT::Core::EntityHandle _AnimatorEntity;
  uint8_t                  _VisualLevel    = 0u;
  HalEnemyState            _AnimState       = HalEnemyState::SpawnIn;
  float                    _AttackAnimTimer = 0.0f;
};

struct HalFlyingComponent
{
  float _CruiseAltitude = 12.0f;
  float _OrbitAngle     = 0.0f;
  float _OrbitRadius    = 20.0f;
  float _OrbitDirection = 1.0f;
};

// ----------------------------------------------------------------------------
// Arena Gates, Spawn Alcoves & Encounter Triggers (Serialized)
// ----------------------------------------------------------------------------
struct HalArenaGateComponent
{
  std::string _GateId;
  Vec3        _ClosedPos     = Vec3(0.0f);
  Vec3        _OpenPos       = Vec3(0.0f);
  bool        _HasPositions  = false;
  bool        _Locked        = false;
  float       _SlideProgress = 0.0f; // 0 = open, 1 = closed
  float       _SlideSpeed    = 3.0f;
};

struct HalSpawnAlcoveComponent
{
  std::string _AlcoveId;
  float       _SpawnRadius  = 4.0f;
  float       _FacingYawDeg = 0.0f;
};

struct HalEncounterTriggerComponent
{
  std::string _TriggerId;
  float       _Radius     = 14.0f;
  bool        _Triggered  = false;
  std::string _WavePreset = "crucible";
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
