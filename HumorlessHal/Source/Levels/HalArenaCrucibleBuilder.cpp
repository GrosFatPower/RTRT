#include "Levels/HalArenaCrucibleBuilder.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/Serializer.h>

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <filesystem>

namespace Hal
{

namespace
{

const Vec3 kColorFloor(0.329f, 0.345f, 0.376f); // #545860
const Vec3 kColorWall(0.478f, 0.494f, 0.522f);  // #7A7E85
const Vec3 kColorAmber(0.851f, 0.541f, 0.169f); // #D98A2B
const Vec3 kColorCyan(0.169f, 0.769f, 0.851f);  // #2BC4D9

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

void AddRampBrush( RTRT::World::EntityWorld & ioWorld,
                   RTRT::Assets::Registry & ioAssets,
                   const std::string & iName,
                   const Vec3 & iCenterPos,
                   float iWidth,
                   float iHeight,
                   float iDepth,
                   const Vec3 & iColor,
                   float iYawDeg )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iCenterPos;
  tr->_LocalRot = RotYDeg(iYawDeg);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape           = RTRT::World::GreyboxShapeType::Ramp;
  brush._Dimensions      = Vec3(iWidth, iHeight, iDepth);
  brush._GridColor       = iColor;
  brush._SubGridMeters   = 1.0f;
  brush._MajorGridMeters = 5.0f;
  brush._AutoCollider    = true;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
}

void AddGate( RTRT::World::EntityWorld & ioWorld,
              RTRT::Assets::Registry & ioAssets,
              const std::string & iId,
              const Vec3 & iClosedPos,
              const Vec3 & iSize )
{
  const RTRT::Core::EntityHandle ent = AddBoxBrush(ioWorld, ioAssets, "Gate_" + iId, iClosedPos + Vec3(0.0f, -6.5f, 0.0f), iSize, kColorCyan);
  HalArenaGateComponent gate;
  gate._GateId        = iId;
  gate._ClosedPos     = iClosedPos;
  gate._OpenPos       = iClosedPos + Vec3(0.0f, -6.5f, 0.0f);
  gate._HasPositions  = true;
  gate._Locked        = false;
  gate._SlideProgress = 0.0f;
  gate._SlideSpeed    = 3.0f;
  ioWorld.AddComponent<HalArenaGateComponent>(ent, gate);
}

void AddAlcove( RTRT::World::EntityWorld & ioWorld,
                const std::string & iId,
                const Vec3 & iPos,
                float iYawDeg )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity("SpawnAlcove_" + iId);
  ioWorld.GetTransform(ent)->_LocalPos = iPos;
  ioWorld.MarkTransformDirty(ent);

  HalSpawnAlcoveComponent alcove;
  alcove._AlcoveId     = iId;
  alcove._SpawnRadius  = 5.0f;
  alcove._FacingYawDeg = iYawDeg;
  ioWorld.AddComponent<HalSpawnAlcoveComponent>(ent, alcove);
}

void AddDepotPickup( RTRT::World::EntityWorld & ioWorld,
                     RTRT::Assets::Registry & ioAssets,
                     const std::string & iName,
                     const std::string & iPickupId,
                     const Vec3 & iPos,
                     const Vec3 & iColor,
                     float iRespawnSec = 18.0f,
                     const std::string & iBaitId = "" )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  ioWorld.GetTransform(ent)->_LocalPos = iPos + Vec3(0.0f, 0.9f, 0.0f);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::RenderableComponent rend;
  rend._Mesh           = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, Vec3(0.60f, 0.60f, 0.60f));
  rend._Material       = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, iColor, 0.25f, 1.0f);
  rend._CastShadow     = true;
  rend._ReceivesDecals = false;
  ioWorld.AddRenderable(ent, rend);

  HalPickupComponent pk;
  pk._PickupId       = iPickupId;
  pk._RespawnSeconds = iRespawnSec;
  pk._Available      = true;
  pk._BaitTriggerId  = iBaitId;
  ioWorld.AddComponent<HalPickupComponent>(ent, pk);
}

} // namespace

// ----------------------------------------------------------------------------
// BuildArenaCrucibleWorld (120 m x 120 m)
// ----------------------------------------------------------------------------
bool BuildArenaCrucibleWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets )
{
  ioWorld.Clear();
  RegisterHalComponentPools(ioWorld);

  // Sunlit monumental desert sky
  {
    const RTRT::Core::EntityHandle skyEnt = ioWorld.CreateEntity("DesertSky");
    RTRT::World::SkyAtmosphereComponent sky;
    sky._Settings._Mode                  = RTRT::SkyMode::Atmosphere;
    sky._Settings._DriveSunLight         = true;
    sky._Settings._UseDirectSunAngles    = true;
    sky._Settings._DirectSunElevationDeg = 38.0f;
    sky._Settings._DirectSunAzimuthDeg   = 130.0f;
    sky._Settings._SunIlluminance        = 22.0f;
    sky._Settings._SkyLuminanceFactor    = 1.0f;
    ioWorld.AddSkyAtmosphere(skyEnt, sky);
  }

  // Player spawn facing -Z toward the central obelisk
  {
    const RTRT::Core::EntityHandle spawnEnt = ioWorld.CreateEntity("PlayerSpawn_Default");
    ioWorld.GetTransform(spawnEnt)->_LocalPos = Vec3(0.0f, 0.05f, 44.0f);
    ioWorld.MarkTransformDirty(spawnEnt);
    ioWorld.AddComponent<HalPlayerSpawnComponent>(spawnEnt, HalPlayerSpawnComponent{ 0.0f, true });
  }

  // 120 m x 120 m floor + 10 m perimeter walls
  AddBoxBrush(ioWorld, ioAssets, "Arena_Floor", Vec3(0.0f, -0.5f, 0.0f), Vec3(120.0f, 1.0f, 120.0f), kColorFloor);
  AddBoxBrush(ioWorld, ioAssets, "Wall_North", Vec3(0.0f, 5.0f, -60.5f), Vec3(122.0f, 10.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_South", Vec3(0.0f, 5.0f,  60.5f), Vec3(122.0f, 10.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_West",  Vec3(-60.5f, 5.0f, 0.0f), Vec3(1.0f, 10.0f, 120.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_East",  Vec3( 60.5f, 5.0f, 0.0f), Vec3(1.0f, 10.0f, 120.0f), kColorWall);

  // Central stepped obelisk plinth + encounter start trigger
  AddBoxBrush(ioWorld, ioAssets, "Obelisk_Tier1", Vec3(0.0f, 0.35f, 0.0f), Vec3(12.0f, 0.70f, 12.0f), kColorAmber);
  AddBoxBrush(ioWorld, ioAssets, "Obelisk_Tier2", Vec3(0.0f, 1.05f, 0.0f), Vec3( 8.0f, 0.70f,  8.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Obelisk_Tier3", Vec3(0.0f, 1.75f, 0.0f), Vec3( 5.0f, 0.70f,  5.0f), kColorAmber);
  AddBoxBrush(ioWorld, ioAssets, "Obelisk_Shaft", Vec3(0.0f, 9.00f, 0.0f), Vec3( 2.6f, 14.0f, 2.6f), kColorWall);

  {
    const RTRT::Core::EntityHandle trig = ioWorld.CreateEntity("Trigger_CrucibleStart");
    ioWorld.GetTransform(trig)->_LocalPos = Vec3(0.0f, 0.5f, 12.0f);
    ioWorld.MarkTransformDirty(trig);
    HalEncounterTriggerComponent tc;
    tc._TriggerId  = "crucible_start";
    tc._Radius     = 14.0f;
    tc._WavePreset = "crucible";
    ioWorld.AddComponent<HalEncounterTriggerComponent>(trig, tc);
  }

  // 12 Colonnade pillars (ring around center court for sightline breaking & bullfighting)
  const float ringRadius = 24.0f;
  for ( int i = 0; i < 12; ++i )
  {
    const float ang = static_cast<float>(i) * ( 6.2831853f / 12.0f );
    const Vec3 p(std::cos(ang) * ringRadius, 5.0f, std::sin(ang) * ringRadius);
    AddBoxBrush(ioWorld, ioAssets, "Colonnade_Pillar_" + std::to_string(i), p, Vec3(2.2f, 10.0f, 2.2f), kColorWall);
  }

  // West & East elevated side terraces (y = 4.0 m) connected by wide 30° ramps
  AddBoxBrush(ioWorld, ioAssets, "Terrace_West", Vec3(-45.0f, 2.0f, 0.0f), Vec3(12.0f, 4.0f, 44.0f), kColorWall);
  AddRampBrush(ioWorld, ioAssets, "Terrace_West_RampN", Vec3(-45.0f, 2.0f, -25.46f), 6.0f, 4.0f, 6.93f, kColorAmber, 0.0f);
  AddRampBrush(ioWorld, ioAssets, "Terrace_West_RampS", Vec3(-45.0f, 2.0f,  25.46f), 6.0f, 4.0f, 6.93f, kColorAmber, 180.0f);

  AddBoxBrush(ioWorld, ioAssets, "Terrace_East", Vec3(45.0f, 2.0f, 0.0f), Vec3(12.0f, 4.0f, 44.0f), kColorWall);
  AddRampBrush(ioWorld, ioAssets, "Terrace_East_RampN", Vec3(45.0f, 2.0f, -25.46f), 6.0f, 4.0f, 6.93f, kColorAmber, 0.0f);
  AddRampBrush(ioWorld, ioAssets, "Terrace_East_RampS", Vec3(45.0f, 2.0f,  25.46f), 6.0f, 4.0f, 6.93f, kColorAmber, 180.0f);

  // 4 Perimeter spawn alcoves + cyan sliding lock-in gates
  AddAlcove(ioWorld, "North", Vec3(  0.0f, 0.0f, -49.0f),   0.0f);
  AddAlcove(ioWorld, "South", Vec3(  0.0f, 0.0f,  49.0f), 180.0f);
  AddAlcove(ioWorld, "West",  Vec3(-33.0f, 0.0f,   0.0f),  90.0f);
  AddAlcove(ioWorld, "East",  Vec3( 33.0f, 0.0f,   0.0f), -90.0f);

  AddGate(ioWorld, ioAssets, "North", Vec3(  0.0f, 3.0f, -59.0f), Vec3(16.0f, 6.0f, 1.0f));
  AddGate(ioWorld, ioAssets, "South", Vec3(  0.0f, 3.0f,  59.0f), Vec3(16.0f, 6.0f, 1.0f));
  AddGate(ioWorld, ioAssets, "West",  Vec3(-59.0f, 3.0f,   0.0f), Vec3(1.0f, 6.0f, 16.0f));
  AddGate(ioWorld, ioAssets, "East",  Vec3( 59.0f, 3.0f,   0.0f), Vec3(1.0f, 6.0f, 16.0f));

  // Perimeter ammo, health & armor depots
  AddDepotPickup(ioWorld, ioAssets, "Depot_Shells_NW",  "shell_box",     Vec3(-28.0f, 0.0f, -32.0f), Vec3(0.88f, 0.26f, 0.20f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Bullets_NE", "bullet_belt",   Vec3( 28.0f, 0.0f, -32.0f), Vec3(0.95f, 0.78f, 0.20f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Rockets_SW", "rocket_pack",   Vec3(-28.0f, 0.0f,  32.0f), Vec3(0.95f, 0.46f, 0.14f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Gren_SE",    "grenade_pack",  Vec3( 28.0f, 0.0f,  32.0f), Vec3(0.75f, 0.82f, 0.18f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Energy_W",   "energy_battery",Vec3(-45.0f, 4.0f,   0.0f), Vec3(0.16f, 0.90f, 1.00f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Ankh_E",     "ankh_heart",    Vec3( 45.0f, 4.0f,   0.0f), Vec3(1.00f, 0.32f, 0.45f), 25.0f);
  AddDepotPickup(ioWorld, ioAssets, "Depot_Med_N",      "medkit",        Vec3(-10.0f, 0.0f, -38.0f), Vec3(0.14f, 0.78f, 0.35f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Plate_S",    "heavy_plate",   Vec3( 10.0f, 0.0f,  38.0f), Vec3(0.16f, 0.52f, 0.92f));
  AddDepotPickup(ioWorld, ioAssets, "Depot_Dual",       "dual_pistol_upgrade", Vec3(0.0f, 0.0f, 34.0f), Vec3(1.00f, 0.88f, 0.25f), 0.0f);

  // Deadpan Bait Trap Alcove: lonely "+2 HP" pill flanked by a Rocket Pack!
  AddDepotPickup(ioWorld, ioAssets, "Bait_VitalityPill", "vitality_pill", Vec3(0.0f, 0.0f, -49.0f), Vec3(0.18f, 0.92f, 0.48f), 0.0f, "bait_ambush");
  AddDepotPickup(ioWorld, ioAssets, "Bait_RocketCrate",  "rocket_pack",   Vec3(3.5f, 0.0f, -49.0f), Vec3(0.95f, 0.46f, 0.14f), 15.0f);

  // Gym station callout at spawn
  {
    const RTRT::Core::EntityHandle st = ioWorld.CreateEntity("Station_crucible");
    ioWorld.GetTransform(st)->_LocalPos = Vec3(0.0f, 0.5f, 44.0f);
    HalGymStationComponent sc;
    sc._StationId     = "crucible";
    sc._Title         = "ARENA CRUCIBLE (120m x 120m)";
    sc._Hint          = "Advance toward the central obelisk to trigger the 3-wave 92-enemy horde onslaught!";
    sc._TriggerRadius = 10.0f;
    ioWorld.AddComponent<HalGymStationComponent>(st, sc);
  }

  ioWorld.UpdateTransformHierarchy();
  return true;
}

// ----------------------------------------------------------------------------
// BakeAndSaveArenaCrucible
// ----------------------------------------------------------------------------
bool BakeAndSaveArenaCrucible( const std::string & iWorldPath, const std::string & iFlowPath )
{
  namespace fs = std::filesystem;
  std::error_code ec;
  if ( fs::path(iWorldPath).has_parent_path() )
    fs::create_directories(fs::path(iWorldPath).parent_path(), ec);
  if ( fs::path(iFlowPath).has_parent_path() )
    fs::create_directories(fs::path(iFlowPath).parent_path(), ec);

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  if ( !BuildArenaCrucibleWorld(world, assets) )
    return false;

  if ( !RTRT::World::Serializer::SaveWorld(iWorldPath, world, assets) )
    return false;

  RTRT::Physics::PhysicsWorld physics;
  if ( !physics.Initialize(Vec3(0.0f, -22.0f, 0.0f)) )
    return false;
  world.UpdateTransformHierarchy();
  physics.SyncCollidersFromWorld(world, assets);

  RTRT::AABB<Vec3> bounds;
  bounds.Insert(Vec3(-58.0f, -1.0f, -58.0f));
  bounds.Insert(Vec3( 58.0f, 12.0f,  58.0f));

  RTRT::AI::FlowBakeSettings settings;
  settings._CellSize    = 1.0f;
  settings._MaxSlopeDeg = 46.0f;
  settings._MaxStepUp   = 0.50f;
  settings._MaxSafeDrop = 14.0f;

  RTRT::AI::FlowField2D flow;
  if ( !flow.BakeFromPhysics(physics, bounds, settings) )
    return false;
  flow.SolveToTarget(Vec3(0.0f, 0.0f, 0.0f));

  return flow.SaveToFile(iFlowPath);
}

} // namespace Hal
