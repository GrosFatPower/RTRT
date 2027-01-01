#ifndef _Hal_EnemyConfig_
#define _Hal_EnemyConfig_

#include "Core/HalTypes.h"

#include <array>
#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalEnemyDef
// Archetype specification matching GDD v1.0 Section 7.2.
// ----------------------------------------------------------------------------
struct HalEnemyDef
{
  HalEnemyArchetype _Archetype         = HalEnemyArchetype::JackalSwarmer;
  std::string       _Id;
  std::string       _DisplayName;
  std::string       _ModelPath;
  uint32_t          _MinLodTriangles   = 128u;
  float             _ModelScale        = 1.5f;
  Vec3              _Color             = Vec3(0.92f, 0.90f, 0.84f);
  Vec3              _Size              = Vec3(0.75f, 1.05f, 1.15f);
  float             _Radius            = 0.45f;
  float             _MaxHealth         = 55.0f;
  float             _MoveSpeed         = 11.5f;
  float             _ChargeSpeed       = 11.5f;
  float             _StaggerThreshold  = 35.0f;
  float             _PreferredMinRange = 0.0f;
  float             _PreferredMaxRange = 4.2f;
  float             _AttackRange       = 4.2f;
  float             _WindupSec         = 0.25f;
  float             _CooldownSec       = 1.0f;
  float             _RecoverSec        = 0.25f;
  float             _Damage            = 18.0f;
  float             _ProjectileSpeed   = 0.0f;
  uint32_t          _BurstCount        = 1u;
  float             _SplashRadius      = 0.0f;
  float             _ChainDamage       = 0.0f;
  float             _ChainRadius       = 0.0f;
  bool              _Flying            = false;
  float             _MinAltitude       = 0.0f;
  float             _MaxAltitude       = 0.0f;
  uint32_t          _ScoreValue        = 100u;
};

// ----------------------------------------------------------------------------
// HalEnemyDatabase
// ----------------------------------------------------------------------------
class HalEnemyDatabase
{
public:
  HalEnemyDatabase();

  void PopulateDefaults();
  bool LoadEnemiesJson( const std::string & iPath );

  const HalEnemyDef & GetEnemy( HalEnemyArchetype iArch ) const noexcept;

private:
  std::array<HalEnemyDef, static_cast<size_t>(HalEnemyArchetype::Count)> _Enemies;
};

} // namespace Hal

#endif /* _Hal_EnemyConfig_ */
