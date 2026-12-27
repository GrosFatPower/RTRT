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

  RTRT::World::ComponentHooks<HalVitalityComponent> vitHooks;
  vitHooks._Serialize = []( const HalVitalityComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteFloat("health", iComp._Health);
    ioWriter.WriteFloat("maxHealth", iComp._MaxHealth);
    ioWriter.WriteFloat("overchargeMaxHealth", iComp._OverchargeMaxHealth);
    ioWriter.WriteFloat("armor", iComp._Armor);
    ioWriter.WriteFloat("maxArmor", iComp._MaxArmor);
    ioWriter.WriteFloat("overchargeMaxArmor", iComp._OverchargeMaxArmor);
    ioWriter.WriteFloat("armorAbsorption", iComp._ArmorAbsorption);
    ioWriter.WriteUInt32("team", static_cast<uint32_t>(iComp._Team));
    ioWriter.WriteFloat("staggerThreshold", iComp._StaggerThreshold);
    ioWriter.WriteFloat("overkillGibRatio", iComp._OverkillGibRatio);
  };
  vitHooks._Deserialize = []( HalVitalityComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._Health              = iReader.ReadFloat("health", 100.0f);
    oComp._MaxHealth           = iReader.ReadFloat("maxHealth", 100.0f);
    oComp._OverchargeMaxHealth = iReader.ReadFloat("overchargeMaxHealth", 200.0f);
    oComp._Armor               = iReader.ReadFloat("armor", 0.0f);
    oComp._MaxArmor            = iReader.ReadFloat("maxArmor", 100.0f);
    oComp._OverchargeMaxArmor  = iReader.ReadFloat("overchargeMaxArmor", 200.0f);
    oComp._ArmorAbsorption     = iReader.ReadFloat("armorAbsorption", 0.66f);
    oComp._Team                = static_cast<HalTeam>(iReader.ReadUInt32("team", 0u));
    oComp._StaggerThreshold    = iReader.ReadFloat("staggerThreshold", 65.0f);
    oComp._OverkillGibRatio    = iReader.ReadFloat("overkillGibRatio", 0.35f);
  };
  ioWorld.RegisterComponentPool<HalVitalityComponent>("HalVitality", std::move(vitHooks));

  RTRT::World::ComponentHooks<HalPickupComponent> pickupHooks;
  pickupHooks._Serialize = []( const HalPickupComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("pickupId", iComp._PickupId);
    ioWriter.WriteFloat("respawnSeconds", iComp._RespawnSeconds);
    ioWriter.WriteString("baitTriggerId", iComp._BaitTriggerId);
  };
  pickupHooks._Deserialize = []( HalPickupComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._PickupId       = iReader.ReadString("pickupId", "vitality_pill");
    oComp._RespawnSeconds = iReader.ReadFloat("respawnSeconds", 0.0f);
    oComp._BaitTriggerId  = iReader.ReadString("baitTriggerId", "");
    oComp._Available      = true;
  };
  ioWorld.RegisterComponentPool<HalPickupComponent>("HalPickup", std::move(pickupHooks));

  RTRT::World::ComponentHooks<HalTargetDummyComponent> dummyHooks;
  dummyHooks._Serialize = []( const HalTargetDummyComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("label", iComp._Label);
    ioWriter.WriteFloat("laneDistanceM", iComp._LaneDistanceM);
    ioWriter.WriteFloat("respawnDelaySec", iComp._RespawnDelaySec);
    ioWriter.WriteFloat("baseHealth", iComp._BaseHealth);
    ioWriter.WriteFloat("baseArmor", iComp._BaseArmor);
  };
  dummyHooks._Deserialize = []( HalTargetDummyComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._Label           = iReader.ReadString("label", "Dummy");
    oComp._LaneDistanceM   = iReader.ReadFloat("laneDistanceM", 0.0f);
    oComp._RespawnDelaySec = iReader.ReadFloat("respawnDelaySec", 2.5f);
    oComp._BaseHealth      = iReader.ReadFloat("baseHealth", 100.0f);
    oComp._BaseArmor       = iReader.ReadFloat("baseArmor", 0.0f);
  };
  ioWorld.RegisterComponentPool<HalTargetDummyComponent>("HalTargetDummy", std::move(dummyHooks));

  RTRT::World::ComponentHooks<HalArenaGateComponent> gateHooks;
  gateHooks._Serialize = []( const HalArenaGateComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("gateId", iComp._GateId);
    ioWriter.WriteVec3("closedPos", iComp._ClosedPos);
    ioWriter.WriteVec3("openPos", iComp._OpenPos);
    ioWriter.WriteBool("hasPositions", iComp._HasPositions);
    ioWriter.WriteBool("locked", iComp._Locked);
    ioWriter.WriteFloat("slideSpeed", iComp._SlideSpeed);
  };
  gateHooks._Deserialize = []( HalArenaGateComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._GateId        = iReader.ReadString("gateId", "");
    oComp._ClosedPos     = iReader.ReadVec3("closedPos", Vec3(0.0f));
    oComp._OpenPos       = iReader.ReadVec3("openPos", Vec3(0.0f));
    oComp._HasPositions  = iReader.ReadBool("hasPositions", false);
    oComp._Locked        = iReader.ReadBool("locked", false);
    oComp._SlideSpeed    = iReader.ReadFloat("slideSpeed", 3.0f);
    oComp._SlideProgress = oComp._Locked ? 1.0f : 0.0f;
  };
  ioWorld.RegisterComponentPool<HalArenaGateComponent>("HalArenaGate", std::move(gateHooks));

  RTRT::World::ComponentHooks<HalSpawnAlcoveComponent> alcoveHooks;
  alcoveHooks._Serialize = []( const HalSpawnAlcoveComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("alcoveId", iComp._AlcoveId);
    ioWriter.WriteFloat("spawnRadius", iComp._SpawnRadius);
    ioWriter.WriteFloat("facingYawDeg", iComp._FacingYawDeg);
  };
  alcoveHooks._Deserialize = []( HalSpawnAlcoveComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._AlcoveId     = iReader.ReadString("alcoveId", "");
    oComp._SpawnRadius  = iReader.ReadFloat("spawnRadius", 4.0f);
    oComp._FacingYawDeg = iReader.ReadFloat("facingYawDeg", 0.0f);
  };
  ioWorld.RegisterComponentPool<HalSpawnAlcoveComponent>("HalSpawnAlcove", std::move(alcoveHooks));

  RTRT::World::ComponentHooks<HalEncounterTriggerComponent> trigHooks;
  trigHooks._Serialize = []( const HalEncounterTriggerComponent & iComp, RTRT::World::JsonArchiveWriter & ioWriter ) {
    ioWriter.WriteString("triggerId", iComp._TriggerId);
    ioWriter.WriteFloat("radius", iComp._Radius);
    ioWriter.WriteString("wavePreset", iComp._WavePreset);
  };
  trigHooks._Deserialize = []( HalEncounterTriggerComponent & oComp, const RTRT::World::JsonArchiveReader & iReader ) {
    oComp._TriggerId  = iReader.ReadString("triggerId", "crucible_start");
    oComp._Radius     = iReader.ReadFloat("radius", 14.0f);
    oComp._WavePreset = iReader.ReadString("wavePreset", "crucible");
    oComp._Triggered  = false;
  };
  ioWorld.RegisterComponentPool<HalEncounterTriggerComponent>("HalEncounterTrigger", std::move(trigHooks));

  // Runtime-only pools (excluded from .world.json serialization)
  ioWorld.RegisterComponentPool<HalPlayerComponent>("HalPlayer");
  ioWorld.RegisterComponentPool<HalWeaponInventoryComponent>("HalWeaponInventory");
  ioWorld.RegisterComponentPool<HalProjectileComponent>("HalProjectile");
  ioWorld.RegisterComponentPool<HalEnemyComponent>("HalEnemy");
  ioWorld.RegisterComponentPool<HalFlyingComponent>("HalFlying");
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
