#ifndef _Hal_ProjectileSystem_
#define _Hal_ProjectileSystem_

#include "Combat/HalCombatEvents.h"
#include "Combat/HalDamageSystem.h"
#include "Core/HalConfig.h"

#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalProjectileSystem
// Swept-sphere simulation for Rockets, Bounce Grenades, and piercing Laser Bolts.
// ----------------------------------------------------------------------------
class HalProjectileSystem
{
public:
  HalProjectileSystem() = default;
  ~HalProjectileSystem() = default;

  static Vec4 FlightRotation( const Vec3 & iDir );

  void FixedTick( float iFixedDt,
                  const HalMovementConfig & iMoveConfig,
                  const HalDamageSystem & iDamageSys,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Physics::PhysicsWorld & ioPhysics,
                  HalCombatFeedbackBuffer * ioFeedback ) const;
};

} // namespace Hal

#endif /* _Hal_ProjectileSystem_ */
