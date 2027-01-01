#ifndef _Hal_WaveDirector_
#define _Hal_WaveDirector_

#include "Core/HalTypes.h"
#include "Encounters/HalArenaGateSystem.h"
#include "Enemies/HalEnemySystem.h"

#include <array>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace Hal
{

enum class HalMusicState : uint8_t
{
  Peace = 0,
  War,
  Climax,
  Victory
};

struct HalWaveDef
{
  std::vector<std::pair<HalEnemyArchetype, uint32_t>> _Composition;
  float    _OverlapRatio       = 0.25f;
  float    _MaxWaveDuration    = 45.0f;
  float    _SpawnIntervalSec   = 0.55f;
  uint32_t _MaxConcurrentAlive = 14u;
  uint32_t _OpeningBurst       = 4u;
};

// ----------------------------------------------------------------------------
// HalWaveDirector
// Drives multi-wave arena lock-ins with the <=25% alive zero-lull overlap rule,
// <=16 spawns/tick throttling across perimeter alcoves, and bait ambushes.
// ----------------------------------------------------------------------------
class HalWaveDirector
{
public:
  static constexpr uint32_t kMaxSpawnsPerTick = 16u;

  HalWaveDirector() = default;
  ~HalWaveDirector() = default;

  void Reset();
  void StartCourt( std::vector<HalWaveDef> iWaves, const Vec3 & iCenter );
  void StartCrucibleEncounter( RTRT::World::EntityWorld & ioWorld,
                               const HalArenaGateSystem & iGates );
  void StartBenchmarkHorde( uint32_t iCount, bool iSustain = false );
  void TriggerBaitAmbush( uint32_t iZealotCount = 6u );

  void FixedTick( float iFixedDt,
                  const HalEnemyDatabase & iEnemyDb,
                  HalEnemySystem & ioEnemySys,
                  const HalArenaGateSystem & iGates,
                  RTRT::Core::EntityHandle iPlayerEntity,
                  RTRT::World::EntityWorld & ioWorld,
                  RTRT::Assets::Registry & ioAssets,
                  RTRT::Physics::PhysicsWorld & ioPhysics,
                  HalCombatFeedbackBuffer * ioFeedback );

  bool          IsActive() const noexcept { return _Active; }
  bool          IsVictory() const noexcept { return _Victory; }
  uint32_t      GetCurrentWaveIndex() const noexcept { return _CurrentWaveIndex; }
  uint32_t      GetTotalWaves() const noexcept { return static_cast<uint32_t>(_Waves.size()); }
  uint32_t      GetPendingSpawns() const noexcept { return static_cast<uint32_t>(_PendingQueue.size()); }
  HalMusicState GetMusicState() const noexcept { return _MusicState; }

private:
  bool _SustainHorde = false;
  std::array<uint32_t, static_cast<size_t>(HalEnemyArchetype::Count)> _TargetCounts{};

  struct PendingSpawn
  {
    HalEnemyArchetype _Archetype = HalEnemyArchetype::JackalSwarmer;
    uint32_t          _WaveId    = 1u;
  };

  void EnqueueWave( uint32_t iWaveZeroBased );

  std::vector<HalWaveDef>   _Waves;
  std::deque<PendingSpawn>  _PendingQueue;
  bool                      _Active            = false;
  bool                      _Victory           = false;
  bool                      _BenchmarkMode     = false;
  bool                      _CourtMode         = false;
  Vec3                      _CourtCenter       = Vec3(0.0f);
  uint32_t                  _CurrentWaveIndex  = 0u; // 1-based display index
  uint32_t                  _CurrentWaveSize       = 0u;
  float                     _WaveElapsedSec        = 0.0f;
  float                     _SpawnCooldownSec      = 0.0f;
  uint32_t                  _OpeningBurstRemaining = 0u;
  uint32_t                  _AlcoveCursor          = 0u;
  HalMusicState             _MusicState            = HalMusicState::Peace;
};

} // namespace Hal

#endif /* _Hal_WaveDirector_ */
