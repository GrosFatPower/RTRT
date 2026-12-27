#ifndef _Hal_ViewWeaponRig_
#define _Hal_ViewWeaponRig_

#include "Core/HalTypes.h"

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include <array>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalViewWeaponRig
// Procedural 1st-person greybox silhouettes for all 6 Humorless Hal weapons
// (plus left-hand twin when Dual Pistols are unlocked). Marked Transient with
// CastShadow = false and ReceivesDecals = false so they never pollute saves.
// ----------------------------------------------------------------------------
class HalViewWeaponRig
{
public:
  HalViewWeaponRig() = default;
  ~HalViewWeaponRig() = default;

  void EnsureCreated( RTRT::World::EntityWorld & ioWorld,
                      RTRT::Assets::Registry & ioAssets );

  void Clear( RTRT::World::EntityWorld & ioWorld );

  void Update( float iDeltaTime,
               bool iVisible,
               const HalWeaponInventoryComponent & iInv,
               const Vec3 & iEyePos,
               const Vec3 & iLookFwd,
               const Vec3 & iLookRight,
               const Vec3 & iLookUp,
               float iHorizSpeed,
               bool iGrounded,
               RTRT::World::EntityWorld & ioWorld );

private:
  RTRT::Core::EntityHandle SpawnPart( RTRT::World::EntityWorld & ioWorld,
                                      RTRT::Assets::Registry & ioAssets,
                                      const std::string & iName,
                                      const Vec3 & iSize,
                                      const Vec3 & iColor );

  std::array<RTRT::Core::EntityHandle, static_cast<size_t>(HalWeaponId::Count)> _WeaponEntities;
  RTRT::Core::EntityHandle _DualPistolLeft;
  float                    _BobPhase = 0.0f;
  bool                     _Created  = false;
};

} // namespace Hal

#endif /* _Hal_ViewWeaponRig_ */
