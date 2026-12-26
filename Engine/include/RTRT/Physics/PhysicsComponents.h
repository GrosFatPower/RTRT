#ifndef _RTRT_Physics_PhysicsComponents_
#define _RTRT_Physics_PhysicsComponents_

#include <RTRT/Core/Handle.h>

#include "MathUtil.h"

#include <cstdint>
#include <vector>

namespace RTRT::Physics
{

// ----------------------------------------------------------------------------
// BodyId & CharacterId
// Opaque identifiers wrapping Jolt objects without exposing Jolt headers.
// ----------------------------------------------------------------------------
struct BodyId
{
  static constexpr uint32_t kInvalid = 0xFFFFFFFFu;
  uint32_t _Value = kInvalid;

  constexpr bool IsValid() const noexcept { return ( _Value != kInvalid ); }
  constexpr bool operator==( const BodyId & iOther ) const noexcept = default;
};

struct CharacterId
{
  static constexpr uint32_t kInvalid = 0xFFFFFFFFu;
  uint32_t _Value = kInvalid;

  constexpr bool IsValid() const noexcept { return ( _Value != kInvalid ); }
  constexpr bool operator==( const CharacterId & iOther ) const noexcept = default;
};

// ----------------------------------------------------------------------------
// CollisionLayer & CollisionLayerMask
// ----------------------------------------------------------------------------
enum class CollisionLayer : uint8_t
{
  StaticWorld     = 0,
  Character       = 1,
  KinematicHitbox = 2, // Query-only broadphase: zero hitbox-vs-hitbox Step() pairs
  DynamicProp     = 3,
  Projectile      = 4,
  TriggerVolume   = 5, // Query-only broadphase: overlap & raycast queries only
  Debris          = 6,
  Count           = 7
};

using CollisionLayerMask = uint16_t;

constexpr CollisionLayerMask LayerBit( CollisionLayer iLayer ) noexcept
{
  return static_cast<CollisionLayerMask>(1u << static_cast<uint16_t>(iLayer));
}

constexpr CollisionLayerMask kCollisionMaskAll = 0xFFFFu;
constexpr CollisionLayerMask kCollisionMaskSolidWorld =
  LayerBit(CollisionLayer::StaticWorld) |
  LayerBit(CollisionLayer::DynamicProp);
constexpr CollisionLayerMask kCollisionMaskCombatQuery =
  LayerBit(CollisionLayer::StaticWorld) |
  LayerBit(CollisionLayer::Character) |
  LayerBit(CollisionLayer::KinematicHitbox) |
  LayerBit(CollisionLayer::DynamicProp);

// ----------------------------------------------------------------------------
// MotionType & ShapeType
// ----------------------------------------------------------------------------
enum class MotionType : uint8_t
{
  Static = 0,
  Kinematic,
  Dynamic
};

enum class ShapeType : uint8_t
{
  Box = 0,
  Sphere,
  Capsule,
  HeightField,
  StaticMesh,
  ConvexHull,
  AutoStaticMesh
};

// ----------------------------------------------------------------------------
// BodyDesc
// ----------------------------------------------------------------------------
struct BodyDesc
{
  MotionType         _MotionType  = MotionType::Static;
  ShapeType          _ShapeType   = ShapeType::Box;
  CollisionLayer     _Layer       = CollisionLayer::Count; // Count = auto-select from _MotionType
  bool               _IsSensor    = false;
  Vec3               _Position    = Vec3(0.0f);
  Vec4               _Rotation    = Vec4(0.0f, 0.0f, 0.0f, 1.0f); // Quaternion (x, y, z, w)
  Vec3               _HalfExtents = Vec3(0.5f);                   // Box
  float              _Radius      = 0.5f;                         // Sphere / Capsule
  float              _HalfHeight  = 0.5f;                         // Capsule
  float              _Friction    = 0.5f;
  float              _Restitution = 0.0f;
  std::vector<Vec3>  _HullPoints;                                 // ConvexHull
  Core::EntityHandle _Entity;
};

// ----------------------------------------------------------------------------
// ColliderComponent
// Declarative ECS collider synchronized via PhysicsWorld::SyncCollidersFromWorld.
// ----------------------------------------------------------------------------
struct ColliderComponent
{
  MotionType     _MotionType  = MotionType::Static;
  ShapeType      _ShapeType   = ShapeType::AutoStaticMesh;
  CollisionLayer _Layer       = CollisionLayer::StaticWorld;
  bool           _IsTrigger   = false;
  Vec3           _LocalOffset = Vec3(0.0f);
  Vec3           _HalfExtents = Vec3(0.5f);
  float          _Radius      = 0.5f;
  float          _HalfHeight  = 0.5f;
  float          _Friction    = 0.5f;
  float          _Restitution = 0.0f;

  // Runtime state managed by PhysicsWorld (excluded from JSON serialization)
  BodyId         _RuntimeBody;
  bool           _Dirty       = true;
};

// ----------------------------------------------------------------------------
// CharacterDesc & CharacterState (wraps JPH::CharacterVirtual)
// ----------------------------------------------------------------------------
struct CharacterDesc
{
  Vec3               _Position        = Vec3(0.0f); // Feet/base world position
  float              _Radius          = 0.35f;
  float              _Height          = 1.80f;      // Total standing height (>= 2 * _Radius + 0.02f)
  float              _MaxSlopeDeg     = 46.0f;
  float              _StepUpHeight    = 0.45f;
  float              _StepDownHeight  = 0.45f;
  float              _Mass            = 75.0f;
  float              _MaxPushStrength = 100.0f;
  CollisionLayer     _Layer           = CollisionLayer::Character;
  CollisionLayerMask _CollisionMask   = kCollisionMaskSolidWorld;
  bool               _CreateInnerBody = true;       // Enables raycast/overlap hits against character
  Core::EntityHandle _Entity;
};

struct CharacterState
{
  Vec3               _Position           = Vec3(0.0f); // Feet/base world position
  Vec3               _LinearVelocity     = Vec3(0.0f);
  bool               _Grounded           = false;
  bool               _SlidingSteepSlope  = false;
  bool               _CeilingHit         = false;
  Vec3               _GroundNormal       = Vec3(0.0f, 1.0f, 0.0f);
  Vec3               _GroundVelocity     = Vec3(0.0f);
  Core::EntityHandle _GroundEntity;
};

// ----------------------------------------------------------------------------
// RaycastHit & PhysicsDebugLine
// ----------------------------------------------------------------------------
struct RaycastHit
{
  bool               _Hit      = false;
  float              _Fraction = 1.0f;
  float              _Distance = 0.0f;
  Vec3               _Position = Vec3(0.0f);
  Vec3               _Normal   = Vec3(0.0f, 1.0f, 0.0f);
  BodyId             _BodyId;
  CollisionLayer     _Layer    = CollisionLayer::StaticWorld;
  Core::EntityHandle _Entity;
};

struct PhysicsDebugLine
{
  Vec3 _Start = Vec3(0.0f);
  Vec3 _End   = Vec3(0.0f);
  Vec4 _Color = Vec4(0.2f, 0.9f, 0.3f, 1.0f);
};

} // namespace RTRT::Physics

#endif /* _RTRT_Physics_PhysicsComponents_ */
