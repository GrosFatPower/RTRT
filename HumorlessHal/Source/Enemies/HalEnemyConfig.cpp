#include "Enemies/HalEnemyConfig.h"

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

Vec3 ReadVec3( const Json & iObj, const char * iKey, const Vec3 & iDef )
{
  auto it = iObj.find(iKey);
  if ( ( it != iObj.end() ) && it->is_array() && ( it->size() >= 3u ) )
    return Vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
  return iDef;
}

} // namespace

HalEnemyDatabase::HalEnemyDatabase()
{
  PopulateDefaults();
}

void HalEnemyDatabase::PopulateDefaults()
{
  // 0. Anubis Jackal-Fiend (Fast Melee Swarmer — Ivory)
  {
    HalEnemyDef & e = _Enemies[static_cast<size_t>(HalEnemyArchetype::JackalSwarmer)];
    e._Archetype = HalEnemyArchetype::JackalSwarmer;
    e._Id = "jackal_swarmer"; e._DisplayName = "Jackal Swarmer";
    e._Color = Vec3(0.92f, 0.90f, 0.84f); e._Size = Vec3(1.125f, 1.575f, 1.725f);
    e._Radius = 0.68f; e._MaxHealth = 45.0f; e._MoveSpeed = 8.8f; e._ChargeSpeed = 8.8f;
    e._StaggerThreshold = 35.0f; e._PreferredMaxRange = 3.0f; e._AttackRange = 3.0f;
    e._WindupSec = 0.40f; e._CooldownSec = 1.25f; e._RecoverSec = 0.25f;
    e._Damage = 12.0f; e._ScoreValue = 100u;
  }
  // 1. Solar Cultist (Ranged Projectile Caster — Neon Green)
  {
    HalEnemyDef & e = _Enemies[static_cast<size_t>(HalEnemyArchetype::SolarCaster)];
    e._Archetype = HalEnemyArchetype::SolarCaster;
    e._Id = "solar_caster"; e._DisplayName = "Solar Caster";
    e._Color = Vec3(0.18f, 0.95f, 0.35f); e._Size = Vec3(1.275f, 3.075f, 1.275f);
    e._Radius = 0.75f; e._MaxHealth = 80.0f; e._MoveSpeed = 5.0f; e._ChargeSpeed = 5.0f;
    e._StaggerThreshold = 45.0f; e._PreferredMinRange = 18.0f; e._PreferredMaxRange = 30.0f;
    e._AttackRange = 38.0f; e._WindupSec = 0.85f; e._CooldownSec = 2.9f; e._RecoverSec = 0.30f;
    e._Damage = 14.0f; e._ProjectileSpeed = 18.0f; e._BurstCount = 1u; e._ScoreValue = 200u;
  }
  // 2. Overload Zealot (Suicidal Bomb-Runner — Blazing Red-Orange)
  {
    HalEnemyDef & e = _Enemies[static_cast<size_t>(HalEnemyArchetype::OverloadZealot)];
    e._Archetype = HalEnemyArchetype::OverloadZealot;
    e._MinLodTriangles = 2000u; // Keep layered clothing and the emissive core intact.
    e._Id = "overload_zealot"; e._DisplayName = "Overload Zealot";
    e._Color = Vec3(1.00f, 0.32f, 0.08f); e._Size = Vec3(1.20f, 2.625f, 1.05f);
    e._Radius = 0.72f; e._MaxHealth = 40.0f; e._MoveSpeed = 11.6f; e._ChargeSpeed = 11.6f;
    e._StaggerThreshold = 30.0f; e._PreferredMaxRange = 2.7f; e._AttackRange = 2.7f;
    e._WindupSec = 0.0f; e._CooldownSec = 0.5f; e._RecoverSec = 0.0f;
    e._Damage = 40.0f; e._SplashRadius = 2.8f; e._ChainDamage = 90.0f; e._ChainRadius = 4.5f;
    e._ScoreValue = 175u;
  }
  // 3. Bronze Minotaur (Heavy Charging Brute — Deep Bronze-Crimson)
  {
    HalEnemyDef & e = _Enemies[static_cast<size_t>(HalEnemyArchetype::BronzeMinotaur)];
    e._Archetype = HalEnemyArchetype::BronzeMinotaur;
    e._Id = "bronze_minotaur"; e._DisplayName = "Bronze Minotaur";
    e._Color = Vec3(0.72f, 0.18f, 0.14f); e._Size = Vec3(2.475f, 4.275f, 2.325f);
    e._Radius = 1.35f; e._MaxHealth = 420.0f; e._MoveSpeed = 6.8f; e._ChargeSpeed = 15.0f;
    e._StaggerThreshold = 140.0f; e._PreferredMinRange = 11.0f; e._PreferredMaxRange = 28.0f;
    e._AttackRange = 28.0f; e._WindupSec = 0.90f; e._CooldownSec = 2.8f; e._RecoverSec = 1.35f;
    e._Damage = 35.0f; e._ScoreValue = 500u;
  }
  // 4. Winged Sand-Gargoyle (Aerial Harasser — Violet)
  {
    HalEnemyDef & e = _Enemies[static_cast<size_t>(HalEnemyArchetype::SandGargoyle)];
    e._Archetype = HalEnemyArchetype::SandGargoyle;
    e._Id = "sand_gargoyle"; e._DisplayName = "Winged Sand-Gargoyle";
    e._Color = Vec3(0.64f, 0.24f, 0.95f); e._Size = Vec3(3.30f, 0.975f, 1.725f);
    e._Radius = 1.05f; e._MaxHealth = 70.0f; e._MoveSpeed = 8.5f; e._ChargeSpeed = 8.5f;
    e._StaggerThreshold = 40.0f; e._PreferredMinRange = 14.0f; e._PreferredMaxRange = 32.0f;
    e._AttackRange = 40.0f; e._WindupSec = 0.45f; e._CooldownSec = 3.1f; e._RecoverSec = 0.25f;
    e._Damage = 10.0f; e._ProjectileSpeed = 20.0f; e._BurstCount = 2u;
    e._Flying = true; e._MinAltitude = 9.0f; e._MaxAltitude = 16.0f; e._ScoreValue = 220u;
  }
}

bool HalEnemyDatabase::LoadEnemiesJson( const std::string & iPath )
{
  std::string text;
  if ( !RTRT::Assets::Vfs::Get().ReadText(iPath, text) )
  {
    std::ifstream file(iPath);
    if ( !file.is_open() )
      return false;
    text.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  }

  Json root;
  try
  {
    root = Json::parse(text);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "HalEnemyDatabase: parse error in " << iPath << ": " << e.what() << std::endl;
    return false;
  }

  if ( root.contains("enemies") && root["enemies"].is_array() )
  {
    for ( const Json & ej : root["enemies"] )
    {
      const int arch = ej.value("archetype", -1);
      if ( ( arch < 0 ) || ( arch >= static_cast<int>(HalEnemyArchetype::Count) ) )
        continue;
      HalEnemyDef & e = _Enemies[static_cast<size_t>(arch)];
      e._Archetype         = static_cast<HalEnemyArchetype>(arch);
      e._Id                = ej.value("id", e._Id);
      e._DisplayName       = ej.value("displayName", e._DisplayName);
      e._ModelPath         = ej.value("modelPath", e._ModelPath);
      e._MinLodTriangles   = ej.value("minLodTriangles", e._MinLodTriangles);
      e._ModelScale        = ej.value("modelScale", e._ModelScale);
      e._Color             = ReadVec3(ej, "color", e._Color);
      e._Size              = ReadVec3(ej, "size", e._Size);
      e._Radius            = ej.value("radius", e._Radius);
      e._MaxHealth         = ej.value("maxHealth", e._MaxHealth);
      e._MoveSpeed         = ej.value("moveSpeed", e._MoveSpeed);
      e._ChargeSpeed       = ej.value("chargeSpeed", e._ChargeSpeed);
      e._StaggerThreshold  = ej.value("staggerThreshold", e._StaggerThreshold);
      e._PreferredMinRange = ej.value("preferredMinRange", e._PreferredMinRange);
      e._PreferredMaxRange = ej.value("preferredMaxRange", e._PreferredMaxRange);
      e._AttackRange       = ej.value("attackRange", e._AttackRange);
      e._WindupSec         = ej.value("windupSec", e._WindupSec);
      e._CooldownSec       = ej.value("cooldownSec", e._CooldownSec);
      e._RecoverSec        = ej.value("recoverSec", e._RecoverSec);
      e._Damage            = ej.value("damage", e._Damage);
      e._ProjectileSpeed   = ej.value("projectileSpeed", e._ProjectileSpeed);
      e._BurstCount        = ej.value("burstCount", e._BurstCount);
      e._SplashRadius      = ej.value("splashRadius", e._SplashRadius);
      e._ChainDamage       = ej.value("chainDamage", e._ChainDamage);
      e._ChainRadius       = ej.value("chainRadius", e._ChainRadius);
      e._Flying            = ej.value("flying", e._Flying);
      e._MinAltitude       = ej.value("minAltitude", e._MinAltitude);
      e._MaxAltitude       = ej.value("maxAltitude", e._MaxAltitude);
      e._ScoreValue        = ej.value("scoreValue", e._ScoreValue);
    }
  }
  return true;
}

const HalEnemyDef & HalEnemyDatabase::GetEnemy( HalEnemyArchetype iArch ) const noexcept
{
  const size_t idx = std::min(static_cast<size_t>(iArch), static_cast<size_t>(HalEnemyArchetype::Count) - 1u);
  return _Enemies[idx];
}

} // namespace Hal
