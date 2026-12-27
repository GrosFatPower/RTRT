#ifndef _Hal_PickupSystem_
#define _Hal_PickupSystem_

#include "Combat/HalCombatConfig.h"
#include "Combat/HalCombatEvents.h"
#include "Combat/HalWeaponSystem.h"

#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalPickupSystem
// Hover-bobbing, proximity collection, 100/200 overcharge caps, ammo pools,
// dual-pistol upgrade, and respawning Firing Range restock pedestals.
// ----------------------------------------------------------------------------
class HalPickupSystem
{
public:
  HalPickupSystem() = default;
  ~HalPickupSystem() = default;

  void FixedTick( float iFixedDt,
                  const HalCombatDatabase & iDb,
                  const HalWeaponSystem & iWeaponSys,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  RTRT::World::EntityWorld & ioWorld,
                  HalCombatFeedbackBuffer * ioFeedback ) const;
};

} // namespace Hal

#endif /* _Hal_PickupSystem_ */
