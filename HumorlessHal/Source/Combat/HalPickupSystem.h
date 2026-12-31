#ifndef _Hal_PickupSystem_
#define _Hal_PickupSystem_

#include "Combat/HalCombatConfig.h"
#include "Combat/HalCombatEvents.h"
#include "Combat/HalWeaponSystem.h"

#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalPickupSystem
// Hover-bobbing & spinning 3D kit pickups, proximity collection, 100/200
// overcharge caps, ammo pools, dual-pistol upgrade, and respawning Firing
// Range restock pedestals.
// ----------------------------------------------------------------------------
class HalPickupSystem
{
public:
  HalPickupSystem() = default;
  ~HalPickupSystem() = default;

  void ResetCaches() noexcept;

  void BindPickupVisuals( RTRT::World::EntityWorld & ioWorld,
                          RTRT::Assets::Registry & ioAssets );

  void FixedTick( float iFixedDt,
                  const HalCombatDatabase & iDb,
                  const HalWeaponSystem & iWeaponSys,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Assets::Registry & ioAssets,
                  HalCombatFeedbackBuffer * ioFeedback );

private:
  void EnsureKitsLoaded( RTRT::Assets::Registry & ioAssets );
  bool BindSinglePickup( RTRT::Core::EntityHandle iEnt,
                         HalPickupComponent & ioPickup,
                         RTRT::World::EntityWorld & ioWorld,
                         RTRT::Assets::Registry & ioAssets );

  RTRT::Assets::ModelPrefab _HealthKitPrefab;
  RTRT::Assets::ModelPrefab _ArmorKitPrefab;
  RTRT::Assets::ModelPrefab _AmmoKitPrefab;
  bool                      _KitsLoadAttempted = false;
};

} // namespace Hal

#endif /* _Hal_PickupSystem_ */
