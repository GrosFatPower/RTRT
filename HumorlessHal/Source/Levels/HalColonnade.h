#ifndef _Hal_Colonnade_
#define _Hal_Colonnade_

#include "Combat/HalWeaponSystem.h"
#include "Encounters/HalWaveDirector.h"

#include <array>

namespace Hal
{

class HalColonnade
{
public:
  bool Build( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets );
  bool BakeNavigation( const RTRT::Physics::PhysicsWorld & iPhysics, RTRT::AI::FlowField2D & oFlow ) const;
  void Tick( RTRT::Core::EntityHandle iPlayer, RTRT::World::EntityWorld & ioWorld,
             HalWaveDirector & ioDirector, const HalWeaponSystem & iWeapons, const HalCombatDatabase & iDb,
             HalCombatFeedbackBuffer & ioFeedback, uint32_t iKills, uint32_t iScore );
  void Restore( RTRT::World::EntityWorld & ioWorld, HalWeaponInventoryComponent & oInventory,
                uint32_t & oKills, uint32_t & oScore );
  Vec3 SpawnPosition() const;
  const char * Objective() const;
  uint32_t Secrets() const;
  uint32_t Cleared() const { return _Cleared; }
  bool Complete() const { return _Complete; }

private:
  void UpdateGates( RTRT::World::EntityWorld & ioWorld, bool iInCombat );
  std::array<RTRT::Core::EntityHandle, 3> _Gates;
  std::array<RTRT::Core::EntityHandle, 2> _Entrances;
  std::array<Vec3, 6> _Secrets;
  uint32_t _Found = 0;
  uint32_t _Cleared = 0;
  uint32_t _CheckpointKills = 0;
  uint32_t _CheckpointScore = 0;
  uint32_t _CheckpointSecrets = 0;
  HalWeaponInventoryComponent _Inventory;
  bool _Complete = false;
};

} // namespace Hal

#endif
