#ifndef _Hal_ArenaGateSystem_
#define _Hal_ArenaGateSystem_

#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalArenaGateSystem
// Smoothly slides cyan arena lock-in gates between open and closed positions.
// ----------------------------------------------------------------------------
class HalArenaGateSystem
{
public:
  HalArenaGateSystem() = default;
  ~HalArenaGateSystem() = default;

  void SetAllGatesLocked( RTRT::World::EntityWorld & ioWorld, bool iLocked ) const;

  void FixedTick( float iFixedDt,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Physics::PhysicsWorld & ioPhysics ) const;
};

} // namespace Hal

#endif /* _Hal_ArenaGateSystem_ */
