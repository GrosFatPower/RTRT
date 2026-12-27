#ifndef _Hal_CombatConfig_
#define _Hal_CombatConfig_

#include "Core/HalTypes.h"

#include <array>
#include <string>
#include <unordered_map>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalWeaponDelivery & HalWeaponDef
// ----------------------------------------------------------------------------
enum class HalWeaponDelivery : uint8_t
{
  Hitscan = 0,
  Projectile
};

struct HalWeaponDef
{
  HalWeaponId       _Id                = HalWeaponId::Pistol;
  std::string       _Key;
  std::string       _DisplayName;
  std::string       _DualDisplayName;
  HalAmmoPool       _AmmoPool          = HalAmmoPool::Infinite;
  int32_t           _AmmoPerShot       = 0;
  HalWeaponDelivery _Delivery          = HalWeaponDelivery::Hitscan;
  HalDamageType     _DamageType        = HalDamageType::Bullet;

  float             _FireRate          = 3.5f;
  float             _DualFireRate      = 7.0f;
  float             _SpinupTime        = 0.0f;
  uint32_t          _PelletCount       = 1u;
  float             _SpreadYawDeg      = 0.0f;
  float             _SpreadPitchDeg    = 0.0f;

  float             _DirectDamage      = 22.0f;
  float             _SplashDamage      = 0.0f;
  float             _SplashRadius      = 0.0f;
  float             _SplashImpulse     = 0.0f;
  float             _SelfDamageScale   = 0.0f;
  float             _StaggerForce      = 18.0f;

  float             _ProjectileSpeed   = 0.0f;
  float             _GravityScale      = 0.0f;
  float             _ProjectileRadius  = 0.16f;
  uint32_t          _MaxBounces        = 0u;
  float             _BounceRestitution = 0.58f;
  float             _MaxLifetime       = 5.0f;
  uint32_t          _MaxPierces        = 0u;
  float             _Range             = 140.0f;

  std::string       _SfxId;
  Vec4              _TracerColor       = Vec4(1.0f, 0.88f, 0.45f, 0.95f);
};

// ----------------------------------------------------------------------------
// HalPickupKind & HalPickupDef
// ----------------------------------------------------------------------------
enum class HalPickupKind : uint8_t
{
  Health = 0,
  Armor,
  Ammo,
  DualPistol,
  RestockAll
};

struct HalPickupDef
{
  std::string   _Id;
  std::string   _DisplayName;
  HalPickupKind _Kind       = HalPickupKind::Health;
  HalAmmoPool   _AmmoPool   = HalAmmoPool::Infinite;
  float         _Amount     = 0.0f;
  bool          _Overcharge = false;
  Vec3          _Color      = Vec3(0.2f, 0.85f, 0.45f);
};

// ----------------------------------------------------------------------------
// HalCombatDatabase
// Holds GDD-aligned weapon & pickup definitions loaded from Config/*.json.
// ----------------------------------------------------------------------------
class HalCombatDatabase
{
public:
  HalCombatDatabase();

  void PopulateDefaults();
  bool LoadWeaponsJson( const std::string & iPath );
  bool LoadPickupsJson( const std::string & iPath );

  const HalWeaponDef & GetWeapon( HalWeaponId iId ) const noexcept;
  const HalPickupDef * FindPickup( const std::string & iPickupId ) const;

  float   GetSwapDurationSec() const noexcept { return _SwapDurationSec; }
  int32_t GetAmmoMax( HalAmmoPool iPool ) const noexcept;

  static const char * AmmoPoolName( HalAmmoPool iPool ) noexcept;
  static const char * WeaponShortLabel( HalWeaponId iId ) noexcept;

private:
  float _SwapDurationSec = 0.18f;
  std::array<int32_t, static_cast<size_t>(HalAmmoPool::Count)>   _AmmoMax = {};
  std::array<HalWeaponDef, static_cast<size_t>(HalWeaponId::Count)> _Weapons;
  std::unordered_map<std::string, HalPickupDef>                  _Pickups;
};

} // namespace Hal

#endif /* _Hal_CombatConfig_ */
