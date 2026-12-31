#ifndef _Hal_ViewWeaponRig_
#define _Hal_ViewWeaponRig_

#include "Core/HalTypes.h"

#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include <array>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalViewWeaponRig
// 1st-person view weapon rig combining production animated M5 .glb weapons
// (HeavyPistol + Dual twin, CoachShotgun, RotaryMinigun, RocketLauncher) and
// greybox placeholders for M7 slots (GrenadeLauncher, LaserRepeater).
// Marked Transient with CastShadow = false and ReceivesDecals = false.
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
               RTRT::World::EntityWorld & ioWorld,
               const RTRT::Assets::Registry & iAssets );

  // Re-applies additive Z-axis barrel cluster spin after UpdateAnimationsLod
  // so animation evaluation never overwrites the minigun barrel rotation.
  void PostAnimationTick( const HalWeaponInventoryComponent & iInv,
                          RTRT::World::EntityWorld & ioWorld );

  RTRT::Core::EntityHandle GetWeaponAnchor( HalWeaponId iId ) const noexcept
  {
    return _WeaponEntities[static_cast<size_t>(iId)];
  }
  RTRT::Core::EntityHandle GetDualPistolLeftAnchor() const noexcept { return _DualPistolLeft; }
  RTRT::Core::EntityHandle GetWeaponAnimator( HalWeaponId iId ) const noexcept
  {
    return _WeaponInstances[static_cast<size_t>(iId)]._AnimatorEntity;
  }
  RTRT::Core::EntityHandle GetDualPistolLeftAnimator() const noexcept { return _DualLeftInstance._AnimatorEntity; }
  RTRT::Core::EntityHandle GetMinigunBarrelsEntity() const noexcept { return _MinigunBarrelsEntity; }
  RTRT::Core::EntityHandle GetLoadedRocket() const noexcept { return _LoadedRocket; }
  bool Contains( RTRT::Core::EntityHandle iEntity ) const;

private:
  RTRT::Core::EntityHandle SpawnProxyPart( RTRT::World::EntityWorld & ioWorld,
                                           RTRT::Assets::Registry & ioAssets,
                                           const std::string & iName,
                                           const Vec3 & iSize,
                                           const Vec3 & iColor );

  RTRT::Core::EntityHandle SpawnAnchor( RTRT::World::EntityWorld & ioWorld,
                                        const std::string & iName );

  void TriggerDrawClip( HalWeaponId iId,
                        bool iDualActive,
                        RTRT::World::EntityWorld & ioWorld,
                        const RTRT::Assets::Registry & iAssets );

  void TriggerShootClip( HalWeaponId iId,
                         bool iDualActive,
                         RTRT::World::EntityWorld & ioWorld );

  void SetClip( RTRT::Core::EntityHandle iAnimEnt,
                RTRT::Core::AnimClipHandle iClip,
                bool iLoop,
                float iSpeed,
                bool iPlaying,
                bool iRestart,
                RTRT::World::EntityWorld & ioWorld,
                const RTRT::Assets::Registry * iAssetsForImmediateEval = nullptr );

  struct WeaponAnimClips
  {
    RTRT::Core::AnimClipHandle _Idle;
    RTRT::Core::AnimClipHandle _Walk;
    RTRT::Core::AnimClipHandle _Draw;
    RTRT::Core::AnimClipHandle _Shoot;
    RTRT::Core::AnimClipHandle _Pump;
  };

  RTRT::Core::EntityHandle _LoadedRocket;

  std::array<RTRT::Core::EntityHandle, static_cast<size_t>(HalWeaponId::Count)>  _WeaponEntities;
  std::array<RTRT::Assets::ModelPrefab, static_cast<size_t>(HalWeaponId::Count)> _WeaponPrefabs;
  std::array<RTRT::Assets::ModelInstance, static_cast<size_t>(HalWeaponId::Count)> _WeaponInstances;
  std::array<WeaponAnimClips, static_cast<size_t>(HalWeaponId::Count)>           _WeaponClips;
  std::array<bool, static_cast<size_t>(HalWeaponId::Count)>                      _WeaponVisible{};
  std::array<bool, static_cast<size_t>(HalWeaponId::Count)>                      _ShotgunPumpPending{};

  RTRT::Core::EntityHandle    _DualPistolLeft;
  RTRT::Assets::ModelInstance _DualLeftInstance;
  bool                        _DualLeftVisible   = false;
  bool                        _DualAlternateLeft = false;

  RTRT::Core::EntityHandle    _MinigunBarrelsEntity;
  Vec4                        _MinigunBarrelsBaseRot = Vec4(0.0f, 0.0f, 0.0f, 1.0f);

  HalWeaponId                 _LastActiveWeapon  = HalWeaponId::Count;
  float                       _LastFireCooldown  = 0.0f;
  float                       _BobPhase          = 0.0f;
  bool                        _Created           = false;
};

} // namespace Hal

#endif /* _Hal_ViewWeaponRig_ */
