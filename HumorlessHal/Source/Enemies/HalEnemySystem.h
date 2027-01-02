#ifndef _Hal_EnemySystem_
#define _Hal_EnemySystem_

#include "Combat/HalCombatEvents.h"
#include "Combat/HalDamageSystem.h"
#include "Core/HalConfig.h"
#include "Enemies/HalEnemyConfig.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/AI/SpatialHashGrid.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Hal
{

enum class Preset;

// ----------------------------------------------------------------------------
// HalEnemySystem
// Drives all 5 horde archetypes over RTRT::AI::SpatialHashGrid (zero-alloc
// separation) + FlowField2D (O(1) stair/pillar navigation) + KinematicHitbox.
// ----------------------------------------------------------------------------
class HalEnemySystem
{
public:
  HalEnemySystem();
  ~HalEnemySystem() = default;

  void ResetCaches() noexcept;
  void PreloadAssets( const HalEnemyDatabase & iDb, RTRT::Assets::Registry & ioAssets );

  void UpdateVisualLod( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets,
                        const Vec3 & iViewerPos, float iHorizontalFovDeg, Preset iPreset );

  RTRT::Core::EntityHandle SpawnEnemy( HalEnemyArchetype iArchetype,
                                       const Vec3 & iFeetPos,
                                       uint32_t iWaveId,
                                       const HalEnemyDatabase & iDb,
                                       RTRT::World::EntityWorld & ioWorld,
                                       RTRT::Assets::Registry & ioAssets,
                                       RTRT::Physics::PhysicsWorld & ioPhysics );

  uint32_t CountAliveEnemies( const RTRT::World::EntityWorld & iWorld,
                              uint32_t iWaveIdFilter = 0u ) const noexcept;

  void ClearAllEnemies( RTRT::World::EntityWorld & ioWorld,
                        RTRT::Physics::PhysicsWorld & ioPhysics );

  void FixedTick( float iFixedDt,
                  const HalEnemyDatabase & iDb,
                  const HalMovementConfig & iMoveConfig,
                  const HalDamageSystem & iDamageSys,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  const RTRT::AI::FlowField2D & iFlowField,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Assets::Registry & ioAssets,
                  RTRT::Physics::PhysicsWorld & ioPhysics,
                  HalCombatFeedbackBuffer * ioFeedback );

private:
  void SetVisualLevel( RTRT::World::EntityWorld & ioWorld, RTRT::Core::EntityHandle iEntity, uint8_t iLevel ) const;
  void SyncEnemyAnimation( HalEnemyComponent & ioEnemy,
                           const RTRT::Assets::ModelPrefab & iPrefab,
                           RTRT::World::EntityWorld & ioWorld ) const;

  void SpawnEnemyProjectile( RTRT::Core::EntityHandle iOwner,
                             const Vec3 & iOrigin,
                             const Vec3 & iDir,
                             float iSpeed,
                             float iDamage,
                             const Vec3 & iColor,
                             RTRT::World::EntityWorld & ioWorld,
                             RTRT::Assets::Registry & ioAssets ) const;

  RTRT::AI::SpatialHashGrid            _SpatialGrid;
  std::vector<RTRT::AI::SpatialAgent>  _AgentScratch;
  std::vector<uint32_t>                _AgentIndexMap; // SpatialAgent idx -> enemy pool idx
  std::vector<RTRT::Core::EntityHandle> _DestroyScratch;

  std::array<RTRT::Core::MeshHandle, static_cast<size_t>(HalEnemyArchetype::Count)>     _CachedMeshes;
  std::array<RTRT::Core::MaterialHandle, static_cast<size_t>(HalEnemyArchetype::Count)> _CachedMaterials;
  std::array<RTRT::Assets::ModelPrefab, static_cast<size_t>(HalEnemyArchetype::Count)>  _CachedPrefabs;
  std::vector<RTRT::Core::MeshHandle> _PendingLodMeshes;
  std::unordered_map<uint64_t, std::vector<RTRT::Core::MeshHandle>> _VisualMeshes;
  bool                       _AssetsReady = false;
  RTRT::Core::MeshHandle     _DropMesh;
  RTRT::Core::MaterialHandle _DropMaterial;
  RTRT::Core::MeshHandle     _OrbMesh;
  RTRT::Core::MaterialHandle _GreenOrbMat;
  RTRT::Core::MaterialHandle _AmberOrbMat;
  uint32_t                   _SpawnRng = 0xCAFE1234u;
};

} // namespace Hal

#endif /* _Hal_EnemySystem_ */
