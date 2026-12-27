#ifndef _Hal_DamageSystem_
#define _Hal_DamageSystem_

#include "Combat/HalCombatEvents.h"
#include "Core/HalConfig.h"
#include "Core/HalTypes.h"

#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

#include <cstdint>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalDamageResult
// Outcome summary returned by HalDamageSystem::ApplyDamage.
// ----------------------------------------------------------------------------
struct HalDamageResult
{
  bool  _Applied      = false;
  float _TotalDamage  = 0.0f;
  float _ArmorDamage  = 0.0f;
  float _HealthDamage = 0.0f;
  bool  _Staggered    = false;
  bool  _Killed       = false;
  bool  _Gibbed       = false;
};

// ----------------------------------------------------------------------------
// HalDamageSystem
// Centralized damage, 66% flat armor absorption, stagger, overkill gibbing,
// LOS-checked radial splash, and Firing Range target dummy maintenance.
// ----------------------------------------------------------------------------
class HalDamageSystem
{
public:
  HalDamageResult ApplyDamage( RTRT::World::EntityWorld & ioWorld,
                               RTRT::Core::EntityHandle iTarget,
                               float iRawDamage,
                               HalDamageType iType,
                               float iStaggerForce,
                               const Vec3 & iHitPos,
                               const Vec3 & iHitNormal,
                               RTRT::Core::EntityHandle iInstigator,
                               bool iIsSelfDamage,
                               float iSelfDamageScale,
                               HalCombatFeedbackBuffer * ioFeedback,
                               RTRT::Physics::PhysicsWorld * ioPhysics = nullptr ) const;

  uint32_t ApplyRadialSplash( RTRT::World::EntityWorld & ioWorld,
                              RTRT::Physics::PhysicsWorld & ioPhysics,
                              const Vec3 & iCenter,
                              float iRadius,
                              float iMaxDamage,
                              float iBaseImpulse,
                              HalDamageType iType,
                              float iStaggerForce,
                              float iSelfDamageScale,
                              RTRT::Core::EntityHandle iInstigator,
                              const HalMovementConfig & iMoveConfig,
                              HalCombatFeedbackBuffer * ioFeedback,
                              float iInnerFullDamageRadius = 0.0f ) const;

  void TickVitalityAndDummies( float iFixedDt,
                               RTRT::World::EntityWorld & ioWorld,
                               RTRT::Physics::PhysicsWorld * ioPhysics = nullptr ) const;
};

} // namespace Hal

#endif /* _Hal_DamageSystem_ */
