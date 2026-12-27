#include "Levels/HalFiringRangeBuilder.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Physics/PhysicsComponents.h>
#include <RTRT/World/Serializer.h>

#include <glm/gtc/quaternion.hpp>

#include <filesystem>

namespace Hal
{

namespace
{

const Vec3 kColorFloor(0.329f, 0.345f, 0.376f);      // #545860 neutral dark floor
const Vec3 kColorWall(0.478f, 0.494f, 0.522f);       // #7A7E85 neutral mid-grey wall
const Vec3 kColorAmber(0.851f, 0.541f, 0.169f);      // #D98A2B distance bars & ledges
const Vec3 kColorCyan(0.169f, 0.769f, 0.851f);       // #2BC4D9 bank-shot / rocket wall
const Vec3 kColorDummyUnarmored(0.92f, 0.88f, 0.78f);// ivory proxy silhouette
const Vec3 kColorDummyArmored(0.76f, 0.24f, 0.18f);  // deep crimson-bronze armored proxy
const Vec3 kColorDummyLight(0.95f, 0.42f, 0.16f);    // blaze orange light gib/pierce proxy

Vec4 RotYDeg( float iDeg )
{
  const float rad = iDeg * 0.01745329251994329577f;
  const glm::quat q = glm::angleAxis(rad, Vec3(0.0f, 1.0f, 0.0f));
  return Vec4(q.x, q.y, q.z, q.w);
}

RTRT::Core::EntityHandle AddBoxBrush( RTRT::World::EntityWorld & ioWorld,
                                      RTRT::Assets::Registry & ioAssets,
                                      const std::string & iName,
                                      const Vec3 & iCenterPos,
                                      const Vec3 & iSize,
                                      const Vec3 & iColor,
                                      float iYawDeg = 0.0f )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iCenterPos;
  tr->_LocalRot = RotYDeg(iYawDeg);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape           = RTRT::World::GreyboxShapeType::Box;
  brush._Dimensions      = iSize;
  brush._GridColor       = iColor;
  brush._SubGridMeters   = 1.0f;
  brush._MajorGridMeters = 5.0f;
  brush._AutoCollider    = true;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
  return ent;
}

void AddTargetDummy( RTRT::World::EntityWorld & ioWorld,
                     RTRT::Assets::Registry & ioAssets,
                     const std::string & iName,
                     const std::string & iLabel,
                     const Vec3 & iFeetPos,
                     float iDistanceM,
                     float iHealth,
                     float iArmor,
                     const Vec3 & iColor,
                     const Vec3 & iSize = Vec3(0.95f, 1.85f, 0.70f) )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iFeetPos + Vec3(0.0f, 0.5f * iSize.y, 0.0f);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::RenderableComponent rend;
  rend._Mesh           = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, iSize);
  rend._Material       = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, iColor, 0.5f, 1.0f);
  rend._CastShadow     = true;
  rend._ReceivesDecals = true;
  ioWorld.AddRenderable(ent, rend);

  RTRT::Physics::ColliderComponent col;
  col._MotionType  = RTRT::Physics::MotionType::Kinematic;
  col._ShapeType   = RTRT::Physics::ShapeType::Box;
  col._Layer       = RTRT::Physics::CollisionLayer::KinematicHitbox;
  col._HalfExtents = iSize * 0.5f;
  col._Dirty       = true;
  ioWorld.AddComponent<RTRT::Physics::ColliderComponent>(ent, col);

  HalVitalityComponent vit;
  vit._Health           = iHealth;
  vit._MaxHealth        = iHealth;
  vit._Armor            = iArmor;
  vit._MaxArmor         = ( iArmor > 0.0f ) ? iArmor : 100.0f;
  vit._ArmorAbsorption  = 0.66f;
  vit._Team             = HalTeam::Dummy;
  vit._StaggerThreshold = 65.0f;
  vit._OverkillGibRatio = 0.35f;
  ioWorld.AddComponent<HalVitalityComponent>(ent, vit);

  HalTargetDummyComponent dummy;
  dummy._Label           = iLabel;
  dummy._LaneDistanceM   = iDistanceM;
  dummy._RespawnDelaySec = 2.5f;
  dummy._BaseHealth      = iHealth;
  dummy._BaseArmor       = iArmor;
  ioWorld.AddComponent<HalTargetDummyComponent>(ent, dummy);
}

void AddPickupPedestal( RTRT::World::EntityWorld & ioWorld,
                        RTRT::Assets::Registry & ioAssets,
                        const std::string & iName,
                        const std::string & iPickupId,
                        const Vec3 & iFloorPos,
                        const Vec3 & iColor,
                        float iRespawnSec = 3.0f )
{
  AddBoxBrush(ioWorld, ioAssets, iName + "_Base", iFloorPos + Vec3(0.0f, 0.25f, 0.0f), Vec3(1.1f, 0.5f, 1.1f), kColorWall);

  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iFloorPos + Vec3(0.0f, 1.05f, 0.0f);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::RenderableComponent rend;
  rend._Mesh           = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, Vec3(0.55f, 0.55f, 0.55f));
  rend._Material       = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, iColor, 0.25f, 1.0f);
  rend._CastShadow     = true;
  rend._ReceivesDecals = false;
  ioWorld.AddRenderable(ent, rend);

  HalPickupComponent pk;
  pk._PickupId       = iPickupId;
  pk._RespawnSeconds = iRespawnSec;
  pk._Available      = true;
  ioWorld.AddComponent<HalPickupComponent>(ent, pk);
}

void AddStationMarker( RTRT::World::EntityWorld & ioWorld,
                       const std::string & iId,
                       const std::string & iTitle,
                       const std::string & iHint,
                       const Vec3 & iPos,
                       float iRadius )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity("Station_" + iId);
  ioWorld.GetTransform(ent)->_LocalPos = iPos;
  ioWorld.MarkTransformDirty(ent);

  HalGymStationComponent station;
  station._StationId     = iId;
  station._Title         = iTitle;
  station._Hint          = iHint;
  station._TriggerRadius = iRadius;
  ioWorld.AddComponent<HalGymStationComponent>(ent, station);
}

} // namespace

// ----------------------------------------------------------------------------
// BuildFiringRangeWorld
// ----------------------------------------------------------------------------
bool BuildFiringRangeWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets )
{
  ioWorld.Clear();
  RegisterHalComponentPools(ioWorld);

  // Sunlit desert sky atmosphere
  {
    const RTRT::Core::EntityHandle skyEnt = ioWorld.CreateEntity("DesertSky");
    RTRT::World::SkyAtmosphereComponent sky;
    sky._Settings._Mode                  = RTRT::SkyMode::Atmosphere;
    sky._Settings._DriveSunLight         = true;
    sky._Settings._UseDirectSunAngles    = true;
    sky._Settings._DirectSunElevationDeg = 46.0f;
    sky._Settings._DirectSunAzimuthDeg   = 140.0f;
    sky._Settings._SunIlluminance        = 20.0f;
    sky._Settings._SkyLuminanceFactor    = 1.0f;
    ioWorld.AddSkyAtmosphere(skyEnt, sky);
  }

  // Player spawn at z = +18 facing -Z
  {
    const RTRT::Core::EntityHandle spawnEnt = ioWorld.CreateEntity("PlayerSpawn_Default");
    ioWorld.GetTransform(spawnEnt)->_LocalPos = Vec3(0.0f, 0.05f, 18.0f);
    ioWorld.MarkTransformDirty(spawnEnt);

    HalPlayerSpawnComponent spawn;
    spawn._SpawnYawDeg = 0.0f;
    spawn._IsDefault   = true;
    ioWorld.AddComponent<HalPlayerSpawnComponent>(spawnEnt, spawn);
  }

  // 80 m x 90 m floor (z = -50 .. +40) + 8 m perimeter walls
  AddBoxBrush(ioWorld, ioAssets, "Range_Floor", Vec3(0.0f, -0.5f, -5.0f), Vec3(80.0f, 1.0f, 90.0f), kColorFloor);
  AddBoxBrush(ioWorld, ioAssets, "Wall_Back",   Vec3(0.0f, 4.0f, -50.5f), Vec3(82.0f, 8.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_Rear",   Vec3(0.0f, 4.0f,  40.5f), Vec3(82.0f, 8.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_West",   Vec3(-40.5f, 4.0f, -5.0f), Vec3(1.0f, 8.0f, 90.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_East",   Vec3( 40.5f, 4.0f, -5.0f), Vec3(1.0f, 8.0f, 90.0f), kColorWall);

  // Shooting line markers at 5 m, 15 m, 30 m, 60 m from spawn z = +18
  const float laneDistances[4] = { 5.0f, 15.0f, 30.0f, 60.0f };
  for ( int i = 0; i < 4; ++i )
  {
    const float d = laneDistances[i];
    const float z = 18.0f - d;
    AddBoxBrush(ioWorld, ioAssets, "LaneBar_" + std::to_string(static_cast<int>(d)) + "m",
                Vec3(0.0f, 0.01f, z), Vec3(12.0f, 0.02f, 0.28f), kColorAmber);

    // Left lane: Unarmored dummy (80 HP); Right lane: Armored dummy (100 HP / 100 AR @ 66%)
    AddTargetDummy(ioWorld, ioAssets, "Dummy_Unarmored_" + std::to_string(static_cast<int>(d)) + "m",
                   std::to_string(static_cast<int>(d)) + "m Unarmored",
                   Vec3(-3.0f, 0.0f, z - 0.8f), d, 80.0f, 0.0f, kColorDummyUnarmored);
    AddTargetDummy(ioWorld, ioAssets, "Dummy_Armored_" + std::to_string(static_cast<int>(d)) + "m",
                   std::to_string(static_cast<int>(d)) + "m Armored",
                   Vec3(3.0f, 0.0f, z - 0.8f), d, 100.0f, 100.0f, kColorDummyArmored);
  }

  AddStationMarker(
    ioWorld,
    "lanes",
    "FIRING RANGE: BALLISTIC LANES (5m / 15m / 30m / 60m)",
    "Keys [1..6] switch weapons (0.18s swap, zero reloads). Test Unarmored vs 66% Armored dummies.",
    Vec3(0.0f, 0.5f, 18.0f),
    7.0f);

  // Cluster & Pierce Bay (x = -14, z = 0..-8)
  AddTargetDummy(ioWorld, ioAssets, "Cluster_Center", "Cluster (Gib)", Vec3(-14.0f, 0.0f, -4.0f), 22.0f, 55.0f, 0.0f, kColorDummyLight);
  AddTargetDummy(ioWorld, ioAssets, "Cluster_NW", "Cluster (Gib)", Vec3(-16.2f, 0.0f, -5.8f), 24.0f, 55.0f, 0.0f, kColorDummyLight);
  AddTargetDummy(ioWorld, ioAssets, "Cluster_NE", "Cluster (Gib)", Vec3(-11.8f, 0.0f, -5.8f), 24.0f, 55.0f, 0.0f, kColorDummyLight);
  AddTargetDummy(ioWorld, ioAssets, "Cluster_SW", "Cluster (Gib)", Vec3(-16.2f, 0.0f, -2.2f), 20.0f, 55.0f, 0.0f, kColorDummyLight);
  AddTargetDummy(ioWorld, ioAssets, "Cluster_SE", "Cluster (Gib)", Vec3(-11.8f, 0.0f, -2.2f), 20.0f, 55.0f, 0.0f, kColorDummyLight);

  // Two lined-up dummies for Laser Repeater 1-target pierce testing
  AddTargetDummy(ioWorld, ioAssets, "Pierce_Front", "Pierce #1", Vec3(-14.0f, 0.0f, 6.0f), 12.0f, 60.0f, 0.0f, kColorCyan);
  AddTargetDummy(ioWorld, ioAssets, "Pierce_Back",  "Pierce #2", Vec3(-14.0f, 0.0f, 2.5f), 15.5f, 60.0f, 0.0f, kColorCyan);

  AddStationMarker(
    ioWorld,
    "cluster_bay",
    "GIB CLUSTER & LASER PIERCE BAY",
    "[4] Rocket / [5] Grenade gibs the 5-dummy cluster. [6] Laser Repeater pierces both cyan dummies.",
    Vec3(-14.0f, 0.5f, 11.0f),
    6.5f);

  // Angled Bank-Shot Wall Bay (x = +22, z = 4..-12)
  AddBoxBrush(ioWorld, ioAssets, "Bank_CoverWall",   Vec3(18.0f, 2.0f,  2.0f), Vec3(7.0f, 4.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Bank_Ricochet45",  Vec3(25.5f, 2.2f, -3.5f), Vec3(8.5f, 4.4f, 0.8f), kColorCyan, 45.0f);
  AddTargetDummy(ioWorld, ioAssets, "Bank_DummyHidden", "Bank-Shot Target", Vec3(17.8f, 0.0f, -3.5f), 21.0f, 80.0f, 0.0f, kColorDummyLight);

  AddStationMarker(
    ioWorld,
    "bank_bay",
    "BOUNCE GRENADE BANK-SHOT BAY",
    "[5] Bounce Grenade off the angled cyan 45 deg wall to detonate behind the cover wall!",
    Vec3(19.0f, 0.5f, 8.5f),
    6.5f);

  // Rocket-Jump Meter Wall (x = -28, z = 14)
  AddBoxBrush(ioWorld, ioAssets, "RJ_Wall",     Vec3(-30.0f, 6.0f, 14.0f), Vec3(1.2f, 12.0f, 12.0f), kColorCyan);
  AddBoxBrush(ioWorld, ioAssets, "RJ_Ledge_3m", Vec3(-28.0f, 2.8f, 11.0f), Vec3(2.8f, 0.4f, 4.0f), kColorAmber);
  AddBoxBrush(ioWorld, ioAssets, "RJ_Ledge_5m", Vec3(-28.0f, 4.8f, 17.0f), Vec3(2.8f, 0.4f, 4.0f), kColorAmber);

  // Pickup, Overcharge, Dual-Pistol & Full-Restock Pedestals along z = +24
  AddPickupPedestal(ioWorld, ioAssets, "Pad_Restock",   "firing_range_restock", Vec3(-8.0f, 0.0f, 23.0f), Vec3(0.98f, 0.62f, 0.15f), 2.0f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_Dual",      "dual_pistol_upgrade",  Vec3(-5.5f, 0.0f, 23.0f), Vec3(1.00f, 0.88f, 0.25f), 4.0f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_Pill",      "vitality_pill",        Vec3(-3.0f, 0.0f, 23.0f), Vec3(0.18f, 0.92f, 0.48f), 2.0f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_Shard",     "scarab_shard",         Vec3(-0.5f, 0.0f, 23.0f), Vec3(0.22f, 0.78f, 0.98f), 2.0f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_Medkit",    "medkit",               Vec3( 2.0f, 0.0f, 23.0f), Vec3(0.14f, 0.78f, 0.35f), 2.5f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_LightVest", "light_vest",           Vec3( 4.5f, 0.0f, 23.0f), Vec3(0.20f, 0.65f, 0.95f), 2.5f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_AnkhOC",    "ankh_heart",           Vec3( 7.0f, 0.0f, 23.0f), Vec3(1.00f, 0.32f, 0.45f), 4.0f);
  AddPickupPedestal(ioWorld, ioAssets, "Pad_TitanOC",   "titan_carapace",       Vec3( 9.5f, 0.0f, 23.0f), Vec3(1.00f, 0.80f, 0.22f), 4.0f);

  ioWorld.UpdateTransformHierarchy();
  return true;
}

// ----------------------------------------------------------------------------
// SaveFiringRangeAsset
// ----------------------------------------------------------------------------
bool SaveFiringRangeAsset( const std::string & iFilePath )
{
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path p(iFilePath);
  if ( p.has_parent_path() )
    fs::create_directories(p.parent_path(), ec);

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  if ( !BuildFiringRangeWorld(world, assets) )
    return false;

  return RTRT::World::Serializer::SaveWorld(iFilePath, world, assets);
}

} // namespace Hal
