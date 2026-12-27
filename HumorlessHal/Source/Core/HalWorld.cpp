#include "Core/HalWorld.h"
#include "Core/HalTypes.h"

#include <RTRT/World/ComponentPool.h>

#include <filesystem>

namespace Hal
{

// ----------------------------------------------------------------------------
// RegisterHalComponentPools
// ----------------------------------------------------------------------------
void RegisterHalComponentPools( RTRT::World::EntityWorld & ioWorld )
{
  RTRT::World::ComponentHooks<HalPlayerSpawnComponent> spawnHooks;
  spawnHooks._Serialize = []( const HalPlayerSpawnComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteFloat("spawnYawDeg", iComp._SpawnYawDeg);
    ioWriter.WriteBool("isDefault", iComp._IsDefault);
  };
  spawnHooks._Deserialize = []( HalPlayerSpawnComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._SpawnYawDeg = iReader.ReadFloat("spawnYawDeg", 0.0f);
    oComp._IsDefault   = iReader.ReadBool("isDefault", true);
  };
  ioWorld.RegisterComponentPool<HalPlayerSpawnComponent>("HalPlayerSpawn", std::move(spawnHooks));

  RTRT::World::ComponentHooks<HalGymStationComponent> stationHooks;
  stationHooks._Serialize = []( const HalGymStationComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("stationId", iComp._StationId);
    ioWriter.WriteString("title", iComp._Title);
    ioWriter.WriteString("hint", iComp._Hint);
    ioWriter.WriteFloat("triggerRadius", iComp._TriggerRadius);
  };
  stationHooks._Deserialize = []( HalGymStationComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._StationId     = iReader.ReadString("stationId", "");
    oComp._Title         = iReader.ReadString("title", "");
    oComp._Hint          = iReader.ReadString("hint", "");
    oComp._TriggerRadius = iReader.ReadFloat("triggerRadius", 5.0f);
  };
  ioWorld.RegisterComponentPool<HalGymStationComponent>("HalGymStation", std::move(stationHooks));

  RTRT::World::ComponentHooks<HalKitingCheckpointComponent> cpHooks;
  cpHooks._Serialize = []( const HalKitingCheckpointComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("trackId", iComp._TrackId);
    ioWriter.WriteUInt32("orderIndex", iComp._OrderIndex);
    ioWriter.WriteFloat("radius", iComp._Radius);
  };
  cpHooks._Deserialize = []( HalKitingCheckpointComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._TrackId    = iReader.ReadString("trackId", "figure8");
    oComp._OrderIndex = iReader.ReadUInt32("orderIndex", 0u);
    oComp._Radius     = iReader.ReadFloat("radius", 2.5f);
  };
  ioWorld.RegisterComponentPool<HalKitingCheckpointComponent>("HalKitingCheckpoint", std::move(cpHooks));

  // Runtime-only player state pool (excluded from .world.json serialization)
  ioWorld.RegisterComponentPool<HalPlayerComponent>("HalPlayer");
}

// ----------------------------------------------------------------------------
// FindPlayerSpawnEntity
// ----------------------------------------------------------------------------
RTRT::Core::EntityHandle FindPlayerSpawnEntity( const RTRT::World::EntityWorld & iWorld )
{
  const auto * pool = iWorld.TryGetPool<HalPlayerSpawnComponent>();
  if ( !pool || pool->Empty() )
    return RTRT::Core::EntityHandle::Invalid();

  const auto & handles = pool->Handles();
  const auto & data    = pool->Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    if ( data[i]._IsDefault && iWorld.IsAlive(handles[i]) )
      return handles[i];
  }
  return handles[0];
}

// ----------------------------------------------------------------------------
// ResolveHalPath
// Checks CWD-relative HumorlessHal/<path>, raw <path>, and HAL_PROJECT_DIR/<path>.
// ----------------------------------------------------------------------------
std::string ResolveHalPath( const std::string & iRelativePath )
{
  namespace fs = std::filesystem;
  std::error_code ec;

  const fs::path raw(iRelativePath);
  if ( raw.is_absolute() )
    return raw.lexically_normal().generic_string();

  // Always prefer HumorlessHal/ to keep assets strictly quarantined from the engine root.
  const fs::path cwdHal = fs::path("HumorlessHal") / raw;
  if ( fs::exists(cwdHal, ec) )
    return cwdHal.lexically_normal().generic_string();

#if defined(HAL_PROJECT_DIR)
  const fs::path projPath = fs::path(HAL_PROJECT_DIR) / raw;
  if ( fs::exists(projPath, ec) )
    return projPath.lexically_normal().generic_string();
  return projPath.lexically_normal().generic_string();
#else
  return cwdHal.lexically_normal().generic_string();
#endif
}

} // namespace Hal
