#ifndef _RTRT_Physics_PhysicsComponents_
#define _RTRT_Physics_PhysicsComponents_

#include <RTRT/Core/Handle.h>

#include "MathUtil.h"

#include <cstdint>

namespace RTRT::Physics
{

// ----------------------------------------------------------------------------
// BodyId
// Opaque physics body identifier (wraps Jolt BodyID without exposing Jolt).
// ----------------------------------------------------------------------------
struct BodyId
{
  static constexpr uint32_t kInvalid = 0xFFFFFFFFu;
  uint32_t _Value = kInvalid;

  constexpr bool IsValid() const noexcept { return ( _Value != kInvalid ); }
  constexpr bool operator==( const BodyId & iOther ) const noexcept = default;
};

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
  HeightField
};

// ----------------------------------------------------------------------------
// BodyDesc
// ----------------------------------------------------------------------------
struct BodyDesc
{
  MotionType         _MotionType  = MotionType::Static;
  ShapeType          _ShapeType   = ShapeType::Box;
  Vec3               _Position    = Vec3(0.0f);
  Vec4               _Rotation    = Vec4(0.0f, 0.0f, 0.0f, 1.0f); // Quaternion (x, y, z, w)
  Vec3               _HalfExtents = Vec3(0.5f);                   // Box
  float              _Radius      = 0.5f;                         // Sphere / Capsule
  float              _HalfHeight  = 0.5f;                         // Capsule
  float              _Friction    = 0.5f;
  float              _Restitution = 0.0f;
  Core::EntityHandle _Entity;
};

// ----------------------------------------------------------------------------
// RaycastHit
// ----------------------------------------------------------------------------
struct RaycastHit
{
  bool               _Hit      = false;
  float              _Fraction = 1.0f;
  float              _Distance = 0.0f;
  Vec3               _Position = Vec3(0.0f);
  Vec3               _Normal   = Vec3(0.0f, 1.0f, 0.0f);
  BodyId             _BodyId;
  Core::EntityHandle _Entity;
};

} // namespace RTRT::Physics

#endif /* _RTRT_Physics_PhysicsComponents_ */
