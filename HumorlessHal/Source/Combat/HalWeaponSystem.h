#ifndef _Hal_WeaponSystem_
#define _Hal_WeaponSystem_

#include "Combat/HalCombatConfig.h"
#include "Combat/HalCombatEvents.h"
#include "Combat/HalDamageSystem.h"
#include "Core/HalTypes.h"

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

#include <cstdint>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalWeaponInput
// ----------------------------------------------------------------------------
struct HalWeaponInput
{
  bool    _FireHeld           = false;
  bool    _FirePressed        = false;
  int32_t _SelectSlot         = -1;   // 0..5, or -1 for no direct slot selection
  int32_t _CycleDelta         = 0;    // -1 prev, +1 next
  bool    _QuickSwitchPressed = false;
};

// ----------------------------------------------------------------------------
// HalWeaponSystem
// Direct-reserve arsenal manager (zero magazine reloads, 0.18 s switch).
// Executes hitscan shots immediately and spawns projectile entities.
// ----------------------------------------------------------------------------
class HalWeaponSystem
{
public:
  HalWeaponSystem() = default;
  ~HalWeaponSystem() = default;

  void PrepareRocketVisual( const RTRT::World::RenderableComponent * iRound, RTRT::Assets::Registry & ioAssets );

  void GrantAllWeaponsAndAmmo( HalWeaponInventoryComponent & ioInv,
                               const HalCombatDatabase & iDb ) const;

  void GrantWeaponWithAmmo( HalWeaponInventoryComponent & ioInv,
                            HalWeaponId iId,
                            int32_t iAmmoAmount,
                            const HalCombatDatabase & iDb ) const;

  void FixedTick( float iFixedDt,
                  const HalWeaponInput & iInput,
                  const HalCombatDatabase & iDb,
                  const HalDamageSystem & iDamageSys,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  const Vec3 & iEyePos,
                  const Vec3 & iLookFwd,
                  const Vec3 & iLookRight,
                  const Vec3 & iLookUp,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Assets::Registry & ioAssets,
                  RTRT::Physics::PhysicsWorld & ioPhysics,
                  HalCombatFeedbackBuffer * ioFeedback );

private:
  void RequestSwap( HalWeaponInventoryComponent & ioInv,
                    HalWeaponId iTarget,
                    const HalCombatDatabase & iDb ) const;

  bool CanAffordShot( const HalWeaponInventoryComponent & iInv,
                      const HalWeaponDef & iDef ) const noexcept;

  HalWeaponId FindNextUsableWeapon( const HalWeaponInventoryComponent & iInv,
                                    const HalCombatDatabase & iDb,
                                    int32_t iDirection ) const noexcept;

  uint32_t NextSpreadSeed() noexcept;

  uint32_t _SpreadRng = 0x51A7C0DEu;
  RTRT::Core::MeshHandle     _RocketMesh;
  RTRT::Core::MaterialHandle _RocketMaterial;
};

} // namespace Hal

#endif /* _Hal_WeaponSystem_ */
