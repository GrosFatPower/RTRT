#include "Encounters/HalWaveDirector.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Hal
{

void HalWaveDirector::Reset()
{
  _Waves.clear();
  _PendingQueue.clear();
  _Active                = false;
  _Victory               = false;
  _BenchmarkMode         = false;
  _SustainHorde          = false;
  _TargetCounts.fill(0u);
  _CourtMode             = false;
  _CurrentWaveIndex      = 0u;
  _CurrentWaveSize       = 0u;
  _WaveElapsedSec        = 0.0f;
  _SpawnCooldownSec      = 0.0f;
  _OpeningBurstRemaining = 0u;
  _AlcoveCursor          = 0u;
  _MusicState            = HalMusicState::Peace;
}

void HalWaveDirector::EnqueueWave( uint32_t iWaveZeroBased )
{
  if ( iWaveZeroBased >= _Waves.size() )
    return;

  const HalWaveDef & def = _Waves[iWaveZeroBased];
  const uint32_t waveId = iWaveZeroBased + 1u;

  // Interleave archetypes round-robin so specials are mixed evenly across the wave
  std::vector<std::pair<HalEnemyArchetype, uint32_t>> remaining = def._Composition;
  uint32_t total = 0u;
  for ( const auto & pair : remaining )
    total += pair.second;

  uint32_t enqueued = 0u;
  while ( enqueued < total )
  {
    for ( auto & pair : remaining )
    {
      if ( pair.second > 0u )
      {
        _PendingQueue.push_back(PendingSpawn{ pair.first, waveId });
        --pair.second;
        ++enqueued;
      }
    }
  }

  _CurrentWaveIndex      = waveId;
  _CurrentWaveSize       = total;
  _WaveElapsedSec        = 0.0f;
  _SpawnCooldownSec      = 0.0f;
  _OpeningBurstRemaining = def._OpeningBurst;
}

void HalWaveDirector::StartCrucibleEncounter( RTRT::World::EntityWorld & ioWorld,
                                              const HalArenaGateSystem & iGates )
{
  Reset();

  // 3-Wave Crucible Onslaught: 20 + 30 + 42 = 92 enemies across all 5 archetypes
  HalWaveDef w1;
  w1._OverlapRatio       = 0.25f;
  w1._MaxWaveDuration    = 60.0f;
  w1._SpawnIntervalSec   = 0.65f;
  w1._MaxConcurrentAlive = 12u;
  w1._OpeningBurst       = 4u;
  w1._Composition        = {
    { HalEnemyArchetype::JackalSwarmer,  14u },
    { HalEnemyArchetype::SolarCaster,     4u },
    { HalEnemyArchetype::OverloadZealot,  2u }
  };

  HalWaveDef w2;
  w2._OverlapRatio       = 0.25f;
  w2._MaxWaveDuration    = 75.0f;
  w2._SpawnIntervalSec   = 0.50f;
  w2._MaxConcurrentAlive = 18u;
  w2._OpeningBurst       = 5u;
  w2._Composition        = {
    { HalEnemyArchetype::JackalSwarmer,  16u },
    { HalEnemyArchetype::SolarCaster,     6u },
    { HalEnemyArchetype::OverloadZealot,  4u },
    { HalEnemyArchetype::BronzeMinotaur,  1u },
    { HalEnemyArchetype::SandGargoyle,    3u }
  };

  HalWaveDef w3;
  w3._OverlapRatio       = 0.25f;
  w3._MaxWaveDuration    = 90.0f;
  w3._SpawnIntervalSec   = 0.40f;
  w3._MaxConcurrentAlive = 24u;
  w3._OpeningBurst       = 6u;
  w3._Composition        = {
    { HalEnemyArchetype::JackalSwarmer,  20u },
    { HalEnemyArchetype::SolarCaster,     7u },
    { HalEnemyArchetype::OverloadZealot,  6u },
    { HalEnemyArchetype::BronzeMinotaur,  3u },
    { HalEnemyArchetype::SandGargoyle,    6u }
  };

  _Waves.push_back(std::move(w1));
  _Waves.push_back(std::move(w2));
  _Waves.push_back(std::move(w3));

  _Active     = true;
  _MusicState = HalMusicState::War;
  iGates.SetAllGatesLocked(ioWorld, true);
  EnqueueWave(0u);
}

void HalWaveDirector::StartCourt( std::vector<HalWaveDef> iWaves, const Vec3 & iCenter )
{
  Reset();
  if ( iWaves.empty() )
    return;
  _Waves = std::move(iWaves);
  _CourtMode = true;
  _CourtCenter = iCenter;
  _Active = true;
  _MusicState = HalMusicState::War;
  EnqueueWave(0u);
}

void HalWaveDirector::StartBenchmarkHorde( uint32_t iCount, bool iSustain )
{
  Reset();
  _BenchmarkMode = true;
  _SustainHorde = iSustain;
  _Active        = true;
  _MusicState    = HalMusicState::Climax;

  const HalEnemyArchetype pattern[10] = {
    HalEnemyArchetype::JackalSwarmer,
    HalEnemyArchetype::JackalSwarmer,
    HalEnemyArchetype::JackalSwarmer,
    HalEnemyArchetype::JackalSwarmer,
    HalEnemyArchetype::SolarCaster,
    HalEnemyArchetype::SolarCaster,
    HalEnemyArchetype::OverloadZealot,
    HalEnemyArchetype::OverloadZealot,
    HalEnemyArchetype::BronzeMinotaur,
    HalEnemyArchetype::SandGargoyle
  };

  for ( uint32_t i = 0u; i < iCount; ++i )
  {
    const auto type = pattern[i % 10u];
    _PendingQueue.push_back(PendingSpawn{ type, 1u });
    ++_TargetCounts[static_cast<size_t>(type)];
  }

  _CurrentWaveIndex = 1u;
  _CurrentWaveSize  = iCount;
}

void HalWaveDirector::TriggerBaitAmbush( uint32_t iZealotCount )
{
  for ( uint32_t i = 0u; i < iZealotCount; ++i )
    _PendingQueue.push_front(PendingSpawn{ HalEnemyArchetype::OverloadZealot, _CurrentWaveIndex > 0u ? _CurrentWaveIndex : 1u });
  _OpeningBurstRemaining = std::max(_OpeningBurstRemaining, 2u);
  _MusicState = HalMusicState::War;
}

void HalWaveDirector::FixedTick( float iFixedDt,
                                 const HalEnemyDatabase & iEnemyDb,
                                 HalEnemySystem & ioEnemySys,
                                 const HalArenaGateSystem & iGates,
                                 RTRT::Core::EntityHandle iPlayerEntity,
                                 RTRT::World::EntityWorld & ioWorld,
                                 RTRT::Assets::Registry & ioAssets,
                                 RTRT::Physics::PhysicsWorld & ioPhysics,
                                 HalCombatFeedbackBuffer * ioFeedback )
{
  Vec3 playerPos(0.0f);
  if ( const auto * pl = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity) )
    playerPos = pl->_Position;

  // 1. Check proximity encounter triggers when idle
  if ( !_Active && !_Victory )
  {
    if ( auto * trigPool = ioWorld.TryGetPool<HalEncounterTriggerComponent>() )
    {
      const auto & handles = trigPool->Handles();
      auto & data          = trigPool->Data();
      for ( size_t i = 0u; i < handles.size(); ++i )
      {
        if ( data[i]._Triggered )
          continue;
        const auto * tr = ioWorld.GetTransform(handles[i]);
        if ( !tr )
          continue;
        const Vec3 tPos = Vec3(tr->_WorldMatrix[3]);
        const Vec2 d(playerPos.x - tPos.x, playerPos.z - tPos.z);
        if ( ( d.x * d.x + d.y * d.y ) <= ( data[i]._Radius * data[i]._Radius ) )
        {
          data[i]._Triggered = true;
          StartCrucibleEncounter(ioWorld, iGates);
          if ( ioFeedback )
          {
            ioFeedback->PushSfx2D("sfx_gate_slam", 0.90f, 1.0f);
            ioFeedback->_EncounterLockedIn = true;
          }
          break;
        }
      }
    }
  }

  // Timed stress runs replace casualties after combat, before rendering.
  // Keep the initial spawn throttle and the original mix of archetypes.
  const bool replenish = _SustainHorde && _PendingQueue.empty();
  if ( replenish )
  {
    auto missing = _TargetCounts;
    if ( const auto * pool = ioWorld.TryGetPool<HalEnemyComponent>() )
    {
      for ( size_t i = 0; i < pool->Handles().size(); ++i )
      {
        const auto * vit = ioWorld.GetComponent<HalVitalityComponent>(pool->Handles()[i]);
        auto & count = missing[static_cast<size_t>(pool->Data()[i]._Archetype)];
        if ( vit && !vit->_Dead && count )
          --count;
      }
    }
    for ( size_t i = 0; i < missing.size(); ++i )
      for ( uint32_t n = 0; n < missing[i]; ++n )
        _PendingQueue.push_back({ static_cast<HalEnemyArchetype>(i), 1u });
  }

  // 2. Drain spawn queue (fast burst in benchmark mode; paced trickle + active cap in gameplay)
  if ( !_PendingQueue.empty() )
  {
    std::vector<Vec3> alcovePositions;
    if ( _CourtMode )
    {
      for ( float x : { -24.0f, 24.0f } )
        for ( float z : { -26.0f, 26.0f } )
          alcovePositions.push_back(_CourtCenter + Vec3(x, 0, z));
    }
    else if ( const auto * alcoves = ioWorld.TryGetPool<HalSpawnAlcoveComponent>() )
    {
      for ( RTRT::Core::EntityHandle aEnt : alcoves->Handles() )
      {
        if ( const auto * tr = ioWorld.GetTransform(aEnt) )
          alcovePositions.push_back(Vec3(tr->_WorldMatrix[3]));
      }
    }
    if ( alcovePositions.empty() )
      alcovePositions.push_back(Vec3(0.0f, 0.0f, -45.0f));

    // Prefer alcoves at least 26 m away from Hal to prevent instant back-spawns
    std::vector<Vec3> eligibleAlcoves;
    float bestDistSq = -1.0f;
    Vec3 farthestAlcove = alcovePositions[0];
    for ( const Vec3 & pos : alcovePositions )
    {
      const float dx = pos.x - playerPos.x;
      const float dz = pos.z - playerPos.z;
      const float distSq = dx * dx + dz * dz;
      if ( distSq > bestDistSq )
      {
        bestDistSq = distSq;
        farthestAlcove = pos;
      }
      if ( distSq >= ( 26.0f * 26.0f ) )
        eligibleAlcoves.push_back(pos);
    }
    if ( eligibleAlcoves.empty() )
      eligibleAlcoves.push_back(farthestAlcove);

    const uint32_t queueSize = static_cast<uint32_t>(_PendingQueue.size());
    uint32_t toSpawn = 0u;
    if ( _BenchmarkMode )
    {
      toSpawn = replenish ? queueSize : std::min<uint32_t>(kMaxSpawnsPerTick, queueSize);
    }
    else
    {
      uint32_t maxAlive = 16u;
      float interval    = 0.50f;
      if ( ( _CurrentWaveIndex > 0u ) && ( _CurrentWaveIndex <= _Waves.size() ) )
      {
        const HalWaveDef & curDef = _Waves[_CurrentWaveIndex - 1u];
        maxAlive = curDef._MaxConcurrentAlive;
        interval = curDef._SpawnIntervalSec;
      }

      const uint32_t aliveTotal = ioEnemySys.CountAliveEnemies(ioWorld);
      const uint32_t headroom   = ( aliveTotal < maxAlive ) ? ( maxAlive - aliveTotal ) : 0u;
      if ( headroom > 0u )
      {
        if ( _OpeningBurstRemaining > 0u )
        {
          toSpawn = std::min({ _OpeningBurstRemaining, headroom, queueSize, kMaxSpawnsPerTick });
          _OpeningBurstRemaining -= toSpawn;
          _SpawnCooldownSec = interval;
        }
        else
        {
          _SpawnCooldownSec -= iFixedDt;
          if ( _SpawnCooldownSec <= 0.0f )
          {
            toSpawn = 1u;
            _SpawnCooldownSec = std::max(0.05f, _SpawnCooldownSec + interval);
          }
        }
      }
    }

    for ( uint32_t s = 0u; s < toSpawn; ++s )
    {
      const PendingSpawn req = _PendingQueue.front();
      _PendingQueue.pop_front();

      const Vec3 base = eligibleAlcoves[_AlcoveCursor % eligibleAlcoves.size()];
      const float angle = static_cast<float>(_AlcoveCursor) * 2.39996f;
      const float rad   = 2.5f + static_cast<float>(_AlcoveCursor % 4u) * 1.4f;
      const Vec3 offset(std::cos(angle) * rad, 0.0f, std::sin(angle) * rad);
      const Vec3 spawnPos = _CourtMode ? base + offset : Vec3(
        std::clamp(base.x + offset.x, -52.0f, 52.0f),
        0.0f,
        std::clamp(base.z + offset.z, -52.0f, 52.0f));
      ++_AlcoveCursor;

      ioEnemySys.SpawnEnemy(req._Archetype, spawnPos, req._WaveId, iEnemyDb, ioWorld, ioAssets, ioPhysics);
      if ( !_BenchmarkMode && ioFeedback )
      {
        if ( req._Archetype == HalEnemyArchetype::BronzeMinotaur )
          ioFeedback->_MinotaurSpawned = true;
        else if ( req._Archetype == HalEnemyArchetype::SandGargoyle )
          ioFeedback->_FlyerSpawned = true;
      }
    }
  }

  if ( !_Active || _BenchmarkMode )
    return;

  // 3. Zero-lull Wave Overlap Rule (<= 25% of current wave remaining alive triggers Wave N+1)
  _WaveElapsedSec += iFixedDt;
  if ( _CurrentWaveIndex < _Waves.size() )
  {
    const HalWaveDef & curDef = _Waves[_CurrentWaveIndex - 1u];
    const uint32_t aliveInWave = ioEnemySys.CountAliveEnemies(ioWorld, _CurrentWaveIndex);
    const uint32_t overlapCap  = static_cast<uint32_t>(std::ceil(static_cast<float>(_CurrentWaveSize) * curDef._OverlapRatio));

    if ( _PendingQueue.empty() && ( ( aliveInWave <= overlapCap ) || ( _WaveElapsedSec >= curDef._MaxWaveDuration ) ) )
    {
      EnqueueWave(_CurrentWaveIndex); // next wave (zero-based index == previous 1-based index)
      if ( _CurrentWaveIndex == _Waves.size() )
        _MusicState = HalMusicState::Climax;
    }
  }
  else if ( _PendingQueue.empty() && ( ioEnemySys.CountAliveEnemies(ioWorld) == 0u ) )
  {
    _Active     = false;
    _Victory    = true;
    _MusicState = HalMusicState::Victory;
    if ( !_CourtMode )
      iGates.SetAllGatesLocked(ioWorld, false);
    if ( ioFeedback )
    {
      ioFeedback->PushSfx2D("sfx_victory_sting", 0.90f, 1.0f);
      ioFeedback->_EncounterVictory = true;
    }
  }
}

} // namespace Hal
