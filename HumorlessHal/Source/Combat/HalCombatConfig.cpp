#include "Combat/HalCombatConfig.h"

#include <RTRT/Assets/Vfs.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>

namespace Hal
{

namespace
{

using Json = nlohmann::json;

bool ReadTextFile( const std::string & iPath, std::string & oText )
{
  if ( RTRT::Assets::Vfs::Get().ReadText(iPath, oText) )
    return true;
  std::ifstream file(iPath);
  if ( !file.is_open() )
    return false;
  oText.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  return true;
}

HalAmmoPool ParseAmmoPool( const std::string & iStr )
{
  if ( iStr == "shells" )   return HalAmmoPool::Shells;
  if ( iStr == "bullets" )  return HalAmmoPool::Bullets;
  if ( iStr == "rockets" )  return HalAmmoPool::Rockets;
  if ( iStr == "grenades" ) return HalAmmoPool::Grenades;
  if ( iStr == "energy" )   return HalAmmoPool::Energy;
  return HalAmmoPool::Infinite;
}

HalDamageType ParseDamageType( const std::string & iStr )
{
  if ( iStr == "buckshot" )  return HalDamageType::Buckshot;
  if ( iStr == "explosive" ) return HalDamageType::Explosive;
  if ( iStr == "energy" )    return HalDamageType::Energy;
  if ( iStr == "melee" )     return HalDamageType::Melee;
  return HalDamageType::Bullet;
}

HalWeaponDelivery ParseDelivery( const std::string & iStr )
{
  return ( iStr == "projectile" ) ? HalWeaponDelivery::Projectile : HalWeaponDelivery::Hitscan;
}

HalPickupKind ParsePickupKind( const std::string & iStr )
{
  if ( iStr == "armor" )       return HalPickupKind::Armor;
  if ( iStr == "ammo" )        return HalPickupKind::Ammo;
  if ( iStr == "dual_pistol" ) return HalPickupKind::DualPistol;
  if ( iStr == "restock_all" ) return HalPickupKind::RestockAll;
  return HalPickupKind::Health;
}

Vec3 ReadVec3( const Json & iObj, const char * iKey, const Vec3 & iDef )
{
  auto it = iObj.find(iKey);
  if ( ( it != iObj.end() ) && it->is_array() && ( it->size() >= 3u ) )
    return Vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
  return iDef;
}

Vec4 ReadVec4( const Json & iObj, const char * iKey, const Vec4 & iDef )
{
  auto it = iObj.find(iKey);
  if ( ( it != iObj.end() ) && it->is_array() && ( it->size() >= 4u ) )
    return Vec4((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>(), (*it)[3].get<float>());
  return iDef;
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR & Built-In GDD Defaults
// ----------------------------------------------------------------------------
HalCombatDatabase::HalCombatDatabase()
{
  PopulateDefaults();
}

void HalCombatDatabase::PopulateDefaults()
{
  _SwapDurationSec = 0.18f;
  _AmmoMax = { 0, 100, 500, 50, 50, 400 };

  // 1. Heavy Service Pistol (upgrades to Dual)
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::Pistol)];
    w._Id              = HalWeaponId::Pistol;
    w._Key             = "pistol";
    w._DisplayName     = "Heavy Service Pistol";
    w._DualDisplayName = "Dual Heavy Pistols";
    w._AmmoPool        = HalAmmoPool::Infinite;
    w._AmmoPerShot     = 0;
    w._Delivery        = HalWeaponDelivery::Hitscan;
    w._DamageType      = HalDamageType::Bullet;
    w._FireRate        = 3.5f;
    w._DualFireRate    = 7.0f;
    w._DirectDamage    = 22.0f;
    w._StaggerForce    = 18.0f;
    w._Range           = 140.0f;
    w._SfxId           = "sfx_pistol";
    w._TracerColor     = Vec4(1.0f, 0.88f, 0.45f, 0.95f);
  }
  // 2. Coach Shotgun (14 pellets horizontal fan)
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::Shotgun)];
    w._Id              = HalWeaponId::Shotgun;
    w._Key             = "shotgun";
    w._DisplayName     = "Coach Shotgun";
    w._DualDisplayName = "Coach Shotgun";
    w._AmmoPool        = HalAmmoPool::Shells;
    w._AmmoPerShot     = 2;
    w._Delivery        = HalWeaponDelivery::Hitscan;
    w._DamageType      = HalDamageType::Buckshot;
    w._FireRate        = 1.15f;
    w._DualFireRate    = 1.15f;
    w._PelletCount     = 14u;
    w._SpreadYawDeg    = 6.5f;
    w._SpreadPitchDeg  = 2.5f;
    w._DirectDamage    = 13.0f;
    w._StaggerForce    = 9.0f;
    w._Range           = 60.0f;
    w._SfxId           = "sfx_shotgun";
    w._TracerColor     = Vec4(1.0f, 0.72f, 0.25f, 0.9f);
  }
  // 3. M-600 Rotary Minigun
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::Minigun)];
    w._Id              = HalWeaponId::Minigun;
    w._Key             = "minigun";
    w._DisplayName     = "M-600 Rotary Minigun";
    w._DualDisplayName = "M-600 Rotary Minigun";
    w._AmmoPool        = HalAmmoPool::Bullets;
    w._AmmoPerShot     = 1;
    w._Delivery        = HalWeaponDelivery::Hitscan;
    w._DamageType      = HalDamageType::Bullet;
    w._FireRate        = 18.0f;
    w._DualFireRate    = 18.0f;
    w._SpinupTime      = 0.22f;
    w._SpreadYawDeg    = 1.2f;
    w._SpreadPitchDeg  = 1.2f;
    w._DirectDamage    = 16.0f;
    w._StaggerForce    = 10.0f;
    w._Range           = 130.0f;
    w._SfxId           = "sfx_minigun";
    w._TracerColor     = Vec4(1.0f, 0.92f, 0.55f, 0.85f);
  }
  // 4. Goliath Rocket Launcher
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::RocketLauncher)];
    w._Id              = HalWeaponId::RocketLauncher;
    w._Key             = "rocket";
    w._DisplayName     = "Goliath Rocket Launcher";
    w._DualDisplayName = "Goliath Rocket Launcher";
    w._AmmoPool        = HalAmmoPool::Rockets;
    w._AmmoPerShot     = 1;
    w._Delivery        = HalWeaponDelivery::Projectile;
    w._DamageType      = HalDamageType::Explosive;
    w._FireRate        = 1.25f;
    w._DualFireRate    = 1.25f;
    w._DirectDamage    = 120.0f;
    w._SplashDamage    = 100.0f;
    w._SplashRadius    = 5.5f;
    w._SplashImpulse   = 14.5f;
    w._SelfDamageScale = 0.35f;
    w._StaggerForce    = 95.0f;
    w._ProjectileSpeed = 38.0f;
    w._ProjectileRadius = 0.18f;
    w._MaxLifetime     = 6.0f;
    w._SfxId           = "sfx_rocket";
    w._TracerColor     = Vec4(1.0f, 0.42f, 0.10f, 1.0f);
  }
  // 5. Jackal Bounce Grenade Launcher
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::GrenadeLauncher)];
    w._Id                = HalWeaponId::GrenadeLauncher;
    w._Key               = "grenade";
    w._DisplayName       = "Jackal Bounce Grenade";
    w._DualDisplayName   = "Jackal Bounce Grenade";
    w._AmmoPool          = HalAmmoPool::Grenades;
    w._AmmoPerShot       = 1;
    w._Delivery          = HalWeaponDelivery::Projectile;
    w._DamageType        = HalDamageType::Explosive;
    w._FireRate          = 1.6f;
    w._DualFireRate      = 1.6f;
    w._DirectDamage      = 0.0f;
    w._SplashDamage      = 150.0f;
    w._SplashRadius      = 6.2f;
    w._SplashImpulse     = 13.5f;
    w._SelfDamageScale   = 0.35f;
    w._StaggerForce      = 110.0f;
    w._ProjectileSpeed   = 28.0f;
    w._GravityScale      = 1.0f;
    w._ProjectileRadius  = 0.16f;
    w._MaxBounces        = 4u;
    w._BounceRestitution = 0.58f;
    w._MaxLifetime       = 2.2f;
    w._SfxId             = "sfx_grenade";
    w._TracerColor       = Vec4(0.95f, 0.85f, 0.20f, 1.0f);
  }
  // 6. Star-Priest Laser Repeater
  {
    HalWeaponDef & w = _Weapons[static_cast<size_t>(HalWeaponId::LaserRepeater)];
    w._Id              = HalWeaponId::LaserRepeater;
    w._Key             = "laser";
    w._DisplayName     = "Star-Priest Laser Repeater";
    w._DualDisplayName = "Star-Priest Laser Repeater";
    w._AmmoPool        = HalAmmoPool::Energy;
    w._AmmoPerShot     = 1;
    w._Delivery        = HalWeaponDelivery::Projectile;
    w._DamageType      = HalDamageType::Energy;
    w._FireRate        = 10.0f;
    w._DualFireRate    = 10.0f;
    w._DirectDamage    = 32.0f;
    w._StaggerForce    = 28.0f;
    w._ProjectileSpeed = 75.0f;
    w._ProjectileRadius = 0.14f;
    w._MaxLifetime     = 3.0f;
    w._MaxPierces      = 1u;
    w._SfxId           = "sfx_laser";
    w._TracerColor     = Vec4(0.15f, 0.92f, 1.0f, 1.0f);
  }

  _Pickups.clear();
  auto addPickup = [&]( const char * iId, const char * iName, HalPickupKind iKind, HalAmmoPool iPool, float iAmt, bool iOc, Vec3 iCol ) {
    HalPickupDef p;
    p._Id          = iId;
    p._DisplayName = iName;
    p._Kind        = iKind;
    p._AmmoPool    = iPool;
    p._Amount      = iAmt;
    p._Overcharge  = iOc;
    p._Color       = iCol;
    _Pickups[p._Id] = std::move(p);
  };
  addPickup("vitality_pill",       "Vitality Pill (+2 HP)",        HalPickupKind::Health,     HalAmmoPool::Infinite, 2.0f,   true,  Vec3(0.18f, 0.92f, 0.48f));
  addPickup("scarab_shard",        "Scarab Shard (+2 Armor)",      HalPickupKind::Armor,      HalAmmoPool::Infinite, 2.0f,   true,  Vec3(0.22f, 0.78f, 0.98f));
  addPickup("field_stim",          "Field Stim (+15 HP)",          HalPickupKind::Health,     HalAmmoPool::Infinite, 15.0f,  false, Vec3(0.20f, 0.85f, 0.40f));
  addPickup("medkit",              "Medkit (+35 HP)",              HalPickupKind::Health,     HalAmmoPool::Infinite, 35.0f,  false, Vec3(0.14f, 0.78f, 0.35f));
  addPickup("large_field_kit",     "Large Field Kit (+75 HP)",     HalPickupKind::Health,     HalAmmoPool::Infinite, 75.0f,  false, Vec3(0.10f, 0.95f, 0.45f));
  addPickup("light_vest",          "Light Vest (+25 Armor)",       HalPickupKind::Armor,      HalAmmoPool::Infinite, 25.0f,  false, Vec3(0.20f, 0.65f, 0.95f));
  addPickup("heavy_plate",         "Heavy Plate (+50 Armor)",      HalPickupKind::Armor,      HalAmmoPool::Infinite, 50.0f,  false, Vec3(0.16f, 0.52f, 0.92f));
  addPickup("pharaonic_aegis",     "Pharaonic Aegis (+100 Armor)", HalPickupKind::Armor,      HalAmmoPool::Infinite, 100.0f, false, Vec3(0.25f, 0.72f, 1.00f));
  addPickup("ankh_heart",          "Ankh Heart (+100 HP OC)",      HalPickupKind::Health,     HalAmmoPool::Infinite, 100.0f, true,  Vec3(1.00f, 0.32f, 0.45f));
  addPickup("titan_carapace",      "Titan Carapace (+100 AR OC)",  HalPickupKind::Armor,      HalAmmoPool::Infinite, 100.0f, true,  Vec3(1.00f, 0.80f, 0.22f));
  addPickup("shell_box",           "Buckshot Shells (+20)",        HalPickupKind::Ammo,       HalAmmoPool::Shells,   20.0f,  false, Vec3(0.88f, 0.26f, 0.20f));
  addPickup("bullet_belt",         "Minigun Belt (+100)",          HalPickupKind::Ammo,       HalAmmoPool::Bullets,  100.0f, false, Vec3(0.95f, 0.78f, 0.20f));
  addPickup("rocket_pack",         "Rocket Pack (+10)",            HalPickupKind::Ammo,       HalAmmoPool::Rockets,  10.0f,  false, Vec3(0.95f, 0.46f, 0.14f));
  addPickup("grenade_pack",        "Grenade Pack (+10)",           HalPickupKind::Ammo,       HalAmmoPool::Grenades, 10.0f,  false, Vec3(0.75f, 0.82f, 0.18f));
  addPickup("energy_battery",      "Energy Battery (+80)",         HalPickupKind::Ammo,       HalAmmoPool::Energy,   80.0f,  false, Vec3(0.16f, 0.90f, 1.00f));
  addPickup("dual_pistol_upgrade", "Dual Pistols Upgrade",         HalPickupKind::DualPistol, HalAmmoPool::Infinite, 1.0f,   false, Vec3(1.00f, 0.88f, 0.25f));
  addPickup("firing_range_restock","Full Arsenal Restock",         HalPickupKind::RestockAll, HalAmmoPool::Infinite, 1.0f,   false, Vec3(0.98f, 0.62f, 0.15f));
}

// ----------------------------------------------------------------------------
// JSON Loaders
// ----------------------------------------------------------------------------
bool HalCombatDatabase::LoadWeaponsJson( const std::string & iPath )
{
  std::string text;
  if ( !ReadTextFile(iPath, text) )
    return false;

  Json root;
  try
  {
    root = Json::parse(text);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "HalCombatDatabase: failed to parse " << iPath << ": " << e.what() << std::endl;
    return false;
  }

  _SwapDurationSec = root.value("swapDurationSec", _SwapDurationSec);
  if ( root.contains("ammoMax") && root["ammoMax"].is_object() )
  {
    const Json & am = root["ammoMax"];
    _AmmoMax[static_cast<size_t>(HalAmmoPool::Shells)]   = am.value("shells", 100);
    _AmmoMax[static_cast<size_t>(HalAmmoPool::Bullets)]  = am.value("bullets", 500);
    _AmmoMax[static_cast<size_t>(HalAmmoPool::Rockets)]  = am.value("rockets", 50);
    _AmmoMax[static_cast<size_t>(HalAmmoPool::Grenades)] = am.value("grenades", 50);
    _AmmoMax[static_cast<size_t>(HalAmmoPool::Energy)]   = am.value("energy", 400);
  }

  if ( root.contains("weapons") && root["weapons"].is_array() )
  {
    for ( const Json & wj : root["weapons"] )
    {
      const int slot = wj.value("slot", -1);
      if ( ( slot < 0 ) || ( slot >= static_cast<int>(HalWeaponId::Count) ) )
        continue;
      HalWeaponDef & w = _Weapons[static_cast<size_t>(slot)];
      w._Id                = static_cast<HalWeaponId>(slot);
      w._Key               = wj.value("id", w._Key);
      w._DisplayName       = wj.value("displayName", w._DisplayName);
      w._DualDisplayName   = wj.value("dualDisplayName", w._DisplayName);
      w._AmmoPool          = ParseAmmoPool(wj.value("ammoPool", std::string("infinite")));
      w._AmmoPerShot       = wj.value("ammoPerShot", w._AmmoPerShot);
      w._Delivery          = ParseDelivery(wj.value("delivery", std::string("hitscan")));
      w._DamageType        = ParseDamageType(wj.value("damageType", std::string("bullet")));
      w._FireRate          = std::max(0.1f, wj.value("fireRate", w._FireRate));
      w._DualFireRate      = std::max(0.1f, wj.value("dualFireRate", w._FireRate));
      w._SpinupTime        = std::max(0.0f, wj.value("spinupTime", w._SpinupTime));
      w._PelletCount       = std::max(1u, wj.value("pelletCount", w._PelletCount));
      w._SpreadYawDeg      = wj.value("spreadYawDeg", w._SpreadYawDeg);
      w._SpreadPitchDeg    = wj.value("spreadPitchDeg", w._SpreadPitchDeg);
      w._DirectDamage      = wj.value("directDamage", w._DirectDamage);
      w._SplashDamage      = wj.value("splashDamage", w._SplashDamage);
      w._SplashRadius      = wj.value("splashRadius", w._SplashRadius);
      w._SplashImpulse     = wj.value("splashImpulse", w._SplashImpulse);
      w._SelfDamageScale   = wj.value("selfDamageScale", w._SelfDamageScale);
      w._StaggerForce      = wj.value("staggerForce", w._StaggerForce);
      w._ProjectileSpeed   = wj.value("projectileSpeed", w._ProjectileSpeed);
      w._GravityScale      = wj.value("gravityScale", w._GravityScale);
      w._ProjectileRadius  = std::max(0.02f, wj.value("projectileRadius", w._ProjectileRadius));
      w._MaxBounces        = wj.value("maxBounces", w._MaxBounces);
      w._BounceRestitution = wj.value("bounceRestitution", w._BounceRestitution);
      w._MaxLifetime       = std::max(0.1f, wj.value("maxLifetime", w._MaxLifetime));
      w._MaxPierces        = wj.value("maxPierces", w._MaxPierces);
      w._Range             = std::max(1.0f, wj.value("range", w._Range));
      w._SfxId             = wj.value("sfxId", w._SfxId);
      w._TracerColor       = ReadVec4(wj, "tracerColor", w._TracerColor);
    }
  }
  return true;
}

bool HalCombatDatabase::LoadPickupsJson( const std::string & iPath )
{
  std::string text;
  if ( !ReadTextFile(iPath, text) )
    return false;

  Json root;
  try
  {
    root = Json::parse(text);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "HalCombatDatabase: failed to parse " << iPath << ": " << e.what() << std::endl;
    return false;
  }

  if ( root.contains("pickups") && root["pickups"].is_array() )
  {
    for ( const Json & pj : root["pickups"] )
    {
      HalPickupDef p;
      p._Id          = pj.value("id", std::string());
      if ( p._Id.empty() )
        continue;
      p._DisplayName = pj.value("displayName", p._Id);
      p._Kind        = ParsePickupKind(pj.value("kind", std::string("health")));
      p._AmmoPool    = ParseAmmoPool(pj.value("ammoPool", std::string("infinite")));
      p._Amount      = pj.value("amount", 0.0f);
      p._Overcharge  = pj.value("overcharge", false);
      p._Color       = ReadVec3(pj, "color", p._Color);
      _Pickups[p._Id] = std::move(p);
    }
  }
  return true;
}

// ----------------------------------------------------------------------------
// Accessors
// ----------------------------------------------------------------------------
const HalWeaponDef & HalCombatDatabase::GetWeapon( HalWeaponId iId ) const noexcept
{
  const size_t idx = std::min(static_cast<size_t>(iId), static_cast<size_t>(HalWeaponId::Count) - 1u);
  return _Weapons[idx];
}

const HalPickupDef * HalCombatDatabase::FindPickup( const std::string & iPickupId ) const
{
  auto it = _Pickups.find(iPickupId);
  return ( it != _Pickups.end() ) ? &it->second : nullptr;
}

int32_t HalCombatDatabase::GetAmmoMax( HalAmmoPool iPool ) const noexcept
{
  const size_t idx = static_cast<size_t>(iPool);
  return ( idx < _AmmoMax.size() ) ? _AmmoMax[idx] : 0;
}

const char * HalCombatDatabase::AmmoPoolName( HalAmmoPool iPool ) noexcept
{
  switch ( iPool )
  {
  case HalAmmoPool::Shells:   return "SHL";
  case HalAmmoPool::Bullets:  return "BLT";
  case HalAmmoPool::Rockets:  return "RKT";
  case HalAmmoPool::Grenades: return "GRN";
  case HalAmmoPool::Energy:   return "NRG";
  default:                    return "INF";
  }
}

const char * HalCombatDatabase::WeaponShortLabel( HalWeaponId iId ) noexcept
{
  switch ( iId )
  {
  case HalWeaponId::Pistol:          return "PISTOL";
  case HalWeaponId::Shotgun:         return "SHOTGUN";
  case HalWeaponId::Minigun:         return "MINIGUN";
  case HalWeaponId::RocketLauncher:  return "ROCKET";
  case HalWeaponId::GrenadeLauncher: return "GRENADE";
  case HalWeaponId::LaserRepeater:   return "LASER";
  default:                           return "?";
  }
}

} // namespace Hal
