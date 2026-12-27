#include "Levels/HalMovementGymBuilder.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/World/Serializer.h>

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <filesystem>

namespace Hal
{

namespace
{

// GDD 3A.1 Greybox color grammar
const Vec3 kColorFloor(0.329f, 0.345f, 0.376f);      // #545860 neutral dark floor
const Vec3 kColorWall(0.478f, 0.494f, 0.522f);       // #7A7E85 neutral mid-grey wall
const Vec3 kColorTraversable(0.851f, 0.541f, 0.169f);// #D98A2B warm amber stairs/ramps/ledges
const Vec3 kColorSteepWall(0.78f, 0.25f, 0.20f);     // crimson-orange >46 deg slide wall
const Vec3 kColorTrigger(0.169f, 0.769f, 0.851f);    // #2BC4D9 cyan rocket wall/gates
const Vec3 kColorCheckpoint(0.141f, 0.788f, 0.478f); // #24C97A emerald checkpoints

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

RTRT::Core::EntityHandle AddStairsBrush( RTRT::World::EntityWorld & ioWorld,
                                         RTRT::Assets::Registry & ioAssets,
                                         const std::string & iName,
                                         const Vec3 & iCenterPos,
                                         float iWidth,
                                         float iHeight,
                                         float iDepth,
                                         uint32_t iSteps,
                                         const Vec3 & iColor,
                                         float iYawDeg = 0.0f )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iCenterPos;
  tr->_LocalRot = RotYDeg(iYawDeg);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape           = RTRT::World::GreyboxShapeType::Stairs;
  brush._Dimensions      = Vec3(iWidth, iHeight, iDepth);
  brush._StepCount       = iSteps;
  brush._GridColor       = iColor;
  brush._SubGridMeters   = 1.0f;
  brush._MajorGridMeters = 5.0f;
  brush._AutoCollider    = true;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
  return ent;
}

RTRT::Core::EntityHandle AddRampBrush( RTRT::World::EntityWorld & ioWorld,
                                       RTRT::Assets::Registry & ioAssets,
                                       const std::string & iName,
                                       const Vec3 & iCenterPos,
                                       float iWidth,
                                       float iHeight,
                                       float iDepth,
                                       const Vec3 & iColor,
                                       float iYawDeg = 0.0f )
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
  return ent;
}

RTRT::Core::EntityHandle AddCylinderBrush( RTRT::World::EntityWorld & ioWorld,
                                           RTRT::Assets::Registry & ioAssets,
                                           const std::string & iName,
                                           const Vec3 & iCenterPos,
                                           float iRadius,
                                           float iHeight,
                                           const Vec3 & iColor,
                                           uint32_t iSides = 24u )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iCenterPos;
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape           = RTRT::World::GreyboxShapeType::Cylinder;
  brush._Dimensions      = Vec3(iRadius * 2.0f, iHeight, iRadius * 2.0f);
  brush._Sides           = iSides;
  brush._GridColor       = iColor;
  brush._SubGridMeters   = 1.0f;
  brush._MajorGridMeters = 5.0f;
  brush._AutoCollider    = true;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
  return ent;
}

RTRT::Core::EntityHandle AddArchBrush( RTRT::World::EntityWorld & ioWorld,
                                       RTRT::Assets::Registry & ioAssets,
                                       const std::string & iName,
                                       const Vec3 & iCenterPos,
                                       float iWidth,
                                       float iHeight,
                                       float iDepth,
                                       float iOpeningWidth,
                                       float iOpeningHeight,
                                       const Vec3 & iColor,
                                       float iYawDeg = 0.0f )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  auto * tr = ioWorld.GetTransform(ent);
  tr->_LocalPos = iCenterPos;
  tr->_LocalRot = RotYDeg(iYawDeg);
  ioWorld.MarkTransformDirty(ent);

  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape             = RTRT::World::GreyboxShapeType::Arch;
  brush._Dimensions        = Vec3(iWidth, iHeight, iDepth);
  brush._ArchOpeningWidth  = iOpeningWidth;
  brush._ArchOpeningHeight = iOpeningHeight;
  brush._Sides             = 16u;
  brush._GridColor         = iColor;
  brush._SubGridMeters     = 1.0f;
  brush._MajorGridMeters   = 5.0f;
  brush._AutoCollider      = true;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
  return ent;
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

void AddCheckpointMarker( RTRT::World::EntityWorld & ioWorld,
                          RTRT::Assets::Registry & ioAssets,
                          uint32_t iOrderIndex,
                          const Vec3 & iPos,
                          float iRadius )
{
  const std::string name = "KiteCP_" + std::to_string(iOrderIndex);
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(name);
  ioWorld.GetTransform(ent)->_LocalPos = iPos;
  ioWorld.MarkTransformDirty(ent);

  HalKitingCheckpointComponent cp;
  cp._TrackId    = "figure8";
  cp._OrderIndex = iOrderIndex;
  cp._Radius     = iRadius;
  ioWorld.AddComponent<HalKitingCheckpointComponent>(ent, cp);

  // Subtle emerald base pad (non-colliding visual beacon)
  RTRT::World::GreyboxBrushComponent brush;
  brush._Shape           = RTRT::World::GreyboxShapeType::Cylinder;
  brush._Dimensions      = Vec3(1.2f, 0.14f, 1.2f);
  brush._Sides           = 16u;
  brush._GridColor       = kColorCheckpoint;
  brush._SubGridMeters   = 0.5f;
  brush._MajorGridMeters = 1.0f;
  brush._AutoCollider    = false;
  ioWorld.AddComponent<RTRT::World::GreyboxBrushComponent>(ent, brush);
  RTRT::Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, ent);
}

} // namespace

// ----------------------------------------------------------------------------
// BuildMovementGymWorld
// ----------------------------------------------------------------------------
bool BuildMovementGymWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets )
{
  ioWorld.Clear();
  RegisterHalComponentPools(ioWorld);

  // Warm sunlit desert sky atmosphere
  {
    const RTRT::Core::EntityHandle skyEnt = ioWorld.CreateEntity("DesertSky");
    RTRT::World::SkyAtmosphereComponent sky;
    sky._Settings._Mode                  = RTRT::SkyMode::Atmosphere;
    sky._Settings._DriveSunLight         = true;
    sky._Settings._UseDirectSunAngles    = true;
    sky._Settings._DirectSunElevationDeg = 42.0f;
    sky._Settings._DirectSunAzimuthDeg   = 135.0f;
    sky._Settings._SunIlluminance        = 20.0f;
    sky._Settings._SkyLuminanceFactor    = 1.0f;
    ioWorld.AddSkyAtmosphere(skyEnt, sky);
  }

  // Player spawn at origin facing -Z
  {
    const RTRT::Core::EntityHandle spawnEnt = ioWorld.CreateEntity("PlayerSpawn_Default");
    ioWorld.GetTransform(spawnEnt)->_LocalPos = Vec3(0.0f, 0.05f, 0.0f);
    ioWorld.MarkTransformDirty(spawnEnt);

    HalPlayerSpawnComponent spawn;
    spawn._SpawnYawDeg = 0.0f;
    spawn._IsDefault   = true;
    ioWorld.AddComponent<HalPlayerSpawnComponent>(spawnEnt, spawn);
  }

  // 110 m x 110 m floor (top surface at y = 0.0) + 8 m perimeter walls
  AddBoxBrush(ioWorld, ioAssets, "Gym_Floor", Vec3(0.0f, -0.5f, 0.0f), Vec3(110.0f, 1.0f, 110.0f), kColorFloor);
  AddBoxBrush(ioWorld, ioAssets, "Wall_North", Vec3(0.0f, 4.0f, -55.5f), Vec3(112.0f, 8.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_South", Vec3(0.0f, 4.0f,  55.5f), Vec3(112.0f, 8.0f, 1.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_West",  Vec3(-55.5f, 4.0f, 0.0f), Vec3(1.0f, 8.0f, 110.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Wall_East",  Vec3( 55.5f, 4.0f, 0.0f), Vec3(1.0f, 8.0f, 110.0f), kColorWall);

  // Subtle origin guide pad
  AddBoxBrush(ioWorld, ioAssets, "Spawn_Pad", Vec3(0.0f, 0.01f, 0.0f), Vec3(3.0f, 0.02f, 3.0f), kColorTrigger);

  // --------------------------------------------------------------------------
  // Station 1: Step-Height Ladder (x = -26..-8, rising along -Z to z = -22)
  // Flights A (0.15 m), B (0.30 m), C (0.44 m walkable), D (0.55 m blocked)
  // --------------------------------------------------------------------------
  AddStairsBrush(ioWorld, ioAssets, "Stairs_015m", Vec3(-24.0f, 1.20f, -18.8f), 3.2f, 2.40f, 6.4f, 16u, kColorTraversable, 180.0f);
  AddBoxBrush(ioWorld, ioAssets, "Stairs_015m_Deck", Vec3(-24.0f, 1.20f, -24.0f), Vec3(3.2f, 2.40f, 4.0f), kColorWall);

  AddStairsBrush(ioWorld, ioAssets, "Stairs_030m", Vec3(-19.5f, 1.20f, -19.2f), 3.2f, 2.40f, 5.6f, 8u, kColorTraversable, 180.0f);
  AddBoxBrush(ioWorld, ioAssets, "Stairs_030m_Deck", Vec3(-19.5f, 1.20f, -24.0f), Vec3(3.2f, 2.40f, 4.0f), kColorWall);

  AddStairsBrush(ioWorld, ioAssets, "Stairs_044m", Vec3(-15.0f, 1.32f, -19.3f), 3.2f, 2.64f, 5.4f, 6u, kColorTraversable, 180.0f);
  AddBoxBrush(ioWorld, ioAssets, "Stairs_044m_Deck", Vec3(-15.0f, 1.32f, -24.0f), Vec3(3.2f, 2.64f, 4.0f), kColorWall);

  AddStairsBrush(ioWorld, ioAssets, "Stairs_055m_TooTall", Vec3(-10.5f, 1.375f, -19.5f), 3.2f, 2.75f, 5.0f, 5u, kColorSteepWall, 180.0f);
  AddBoxBrush(ioWorld, ioAssets, "Stairs_055m_Deck", Vec3(-10.5f, 1.375f, -24.0f), Vec3(3.2f, 2.75f, 4.0f), kColorWall);

  AddStationMarker(
    ioWorld,
    "stairs",
    "STATION 1: STEP-HEIGHT LADDER",
    "Backpedal blind up stairs: 0.15m / 0.30m / 0.44m (walkable) vs 0.55m (requires jump).",
    Vec3(-17.25f, 0.5f, -14.0f),
    10.0f);

  // --------------------------------------------------------------------------
  // Station 2: Slope Ramp Battery (x = +10..+28, rising along -Z to z = -22)
  // 15°, 30°, 45° walkable (< 46° limit) vs 52° steep slide wall
  // --------------------------------------------------------------------------
  AddRampBrush(ioWorld, ioAssets, "Ramp_15deg", Vec3(11.0f, 1.50f, -16.402f), 3.5f, 3.0f, 11.196f, kColorTraversable, 180.0f);
  AddRampBrush(ioWorld, ioAssets, "Ramp_30deg", Vec3(16.0f, 1.50f, -19.402f), 3.5f, 3.0f,  5.196f, kColorTraversable, 180.0f);
  AddRampBrush(ioWorld, ioAssets, "Ramp_45deg", Vec3(21.0f, 1.50f, -20.500f), 3.5f, 3.0f,  3.000f, kColorTraversable, 180.0f);
  AddRampBrush(ioWorld, ioAssets, "Ramp_52deg_Slide", Vec3(26.0f, 1.50f, -20.828f), 3.5f, 3.0f, 2.344f, kColorSteepWall, 180.0f);

  AddBoxBrush(ioWorld, ioAssets, "Ramp_UpperDeck", Vec3(18.5f, 1.50f, -24.5f), Vec3(19.0f, 3.0f, 5.0f), kColorWall);

  AddStationMarker(
    ioWorld,
    "ramps",
    "STATION 2: SLOPE RAMP BATTERY",
    "Test 15 deg / 30 deg / 45 deg walkable ramps vs crimson 52 deg slide wall (>46 deg limit).",
    Vec3(18.5f, 0.5f, -14.0f),
    10.5f);

  // --------------------------------------------------------------------------
  // Station 3: 12 m Multi-Tier Drop Tower (x = -32, z = +16)
  // --------------------------------------------------------------------------
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Tier4m",  Vec3(-32.0f, 2.0f, 16.0f), Vec3(6.0f, 4.0f, 6.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Tier8m",  Vec3(-32.0f, 6.0f, 22.0f), Vec3(6.0f, 4.0f, 6.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Support8m", Vec3(-32.0f, 2.0f, 22.0f), Vec3(6.0f, 4.0f, 6.0f), kColorFloor);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Tier12m", Vec3(-32.0f, 10.0f, 28.0f), Vec3(6.0f, 4.0f, 6.0f), kColorTraversable);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Support12m", Vec3(-32.0f, 4.0f, 28.0f), Vec3(6.0f, 8.0f, 6.0f), kColorFloor);

  // Wide access ramps up to 4 m -> 8 m -> 12 m
  AddRampBrush(ioWorld, ioAssets, "DropTower_Ramp0to4",  Vec3(-32.0f, 2.0f,  9.0f), 4.0f, 4.0f, 8.0f, kColorTraversable, 0.0f);
  AddRampBrush(ioWorld, ioAssets, "DropTower_Ramp4to8",  Vec3(-27.0f, 6.0f, 19.0f), 3.2f, 4.0f, 7.0f, kColorTraversable, 0.0f);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Bridge4m", Vec3(-27.0f, 3.8f, 15.0f), Vec3(4.0f, 0.4f, 2.5f), kColorWall);
  AddRampBrush(ioWorld, ioAssets, "DropTower_Ramp8to12", Vec3(-27.0f, 10.0f, 25.0f), 3.2f, 4.0f, 7.0f, kColorTraversable, 0.0f);
  AddBoxBrush(ioWorld, ioAssets, "DropTower_Bridge8m", Vec3(-27.0f, 7.8f, 21.0f), Vec3(4.0f, 0.4f, 2.5f), kColorWall);

  AddStationMarker(
    ioWorld,
    "drop_tower",
    "STATION 3: 12M DROP TOWER",
    "Jump off 4m / 8m / 12m ledges — zero fall damage and 65% mid-air steering.",
    Vec3(-25.0f, 0.5f, 14.0f),
    10.0f);

  // --------------------------------------------------------------------------
  // Station 4: Crouch Vent (1.15 m clearance) & Monumental Arch (x = +24, z = +14)
  // --------------------------------------------------------------------------
  AddBoxBrush(ioWorld, ioAssets, "Vent_LeftWall",  Vec3(22.0f, 1.50f, 14.0f), Vec3(1.0f, 3.0f, 10.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Vent_RightWall", Vec3(26.0f, 1.50f, 14.0f), Vec3(1.0f, 3.0f, 10.0f), kColorWall);
  AddBoxBrush(ioWorld, ioAssets, "Vent_Roof_115",  Vec3(24.0f, 1.575f, 14.0f), Vec3(5.0f, 0.85f, 10.0f), kColorTrigger);
  AddArchBrush(ioWorld, ioAssets, "Gym_Arch", Vec3(24.0f, 2.50f, 5.0f), 6.0f, 5.0f, 2.0f, 3.6f, 3.8f, kColorWall, 0.0f);

  AddStationMarker(
    ioWorld,
    "crouch_vent",
    "STATION 4: CROUCH VENT (1.15M)",
    "Hold [Ctrl] or [C] to crouch through the 1.15m tunnel. Uncrouch is blocked until clear.",
    Vec3(24.0f, 0.5f, 8.0f),
    7.5f);

  // --------------------------------------------------------------------------
  // Station 5: Rocket-Jump Vertical Meter Wall (x = 0, z = -36)
  // --------------------------------------------------------------------------
  AddBoxBrush(ioWorld, ioAssets, "RocketWall_Main", Vec3(0.0f, 7.0f, -36.0f), Vec3(18.0f, 14.0f, 1.5f), kColorTrigger);

  // Height meter ledges at 3 m, 5 m, 7 m, 10 m
  AddBoxBrush(ioWorld, ioAssets, "RocketLedge_3m",  Vec3(-6.0f,  2.80f, -33.75f), Vec3(4.0f, 0.40f, 3.0f), kColorTraversable);
  AddBoxBrush(ioWorld, ioAssets, "RocketLedge_5m",  Vec3(-2.0f,  4.80f, -33.75f), Vec3(4.0f, 0.40f, 3.0f), kColorTraversable);
  AddBoxBrush(ioWorld, ioAssets, "RocketLedge_7m",  Vec3( 2.0f,  6.80f, -33.75f), Vec3(4.0f, 0.40f, 3.0f), kColorTraversable);
  AddBoxBrush(ioWorld, ioAssets, "RocketLedge_10m", Vec3( 6.0f,  9.80f, -33.75f), Vec3(4.0f, 0.40f, 3.0f), kColorTraversable);

  for ( int h = 2; h <= 12; h += 2 )
  {
    AddBoxBrush(ioWorld, ioAssets, "RocketStrip_" + std::to_string(h) + "m",
                Vec3(0.0f, static_cast<float>(h), -35.2f),
                Vec3(17.6f, 0.12f, 0.12f),
                kColorTraversable);
  }

  AddStationMarker(
    ioWorld,
    "rocket_wall",
    "STATION 5: ROCKET-JUMP METER WALL",
    "Press [RMB] or [Q] (with Jump) for test rocket-jump impulse. Ledges: 3m / 5m / 7m / 10m.",
    Vec3(0.0f, 0.5f, -30.0f),
    8.5f);

  // --------------------------------------------------------------------------
  // Station 6: Timed Figure-8 Kiting Track (centered at x = 0, z = +24)
  // --------------------------------------------------------------------------
  AddCylinderBrush(ioWorld, ioAssets, "Kite_Obelisk_West", Vec3(-9.0f, 4.0f, 24.0f), 1.6f, 8.0f, kColorWall, 24u);
  AddCylinderBrush(ioWorld, ioAssets, "Kite_Obelisk_East", Vec3( 9.0f, 4.0f, 24.0f), 1.6f, 8.0f, kColorWall, 24u);

  const Vec3 figure8Points[8] = {
    Vec3(  0.0f, 0.07f, 21.5f),
    Vec3( -9.0f, 0.07f, 14.0f),
    Vec3(-18.0f, 0.07f, 24.0f),
    Vec3( -9.0f, 0.07f, 34.0f),
    Vec3(  0.0f, 0.07f, 26.5f),
    Vec3(  9.0f, 0.07f, 34.0f),
    Vec3( 18.0f, 0.07f, 24.0f),
    Vec3(  9.0f, 0.07f, 14.0f)
  };
  for ( uint32_t i = 0u; i < 8u; ++i )
    AddCheckpointMarker(ioWorld, ioAssets, i, figure8Points[i], 2.5f);

  AddStationMarker(
    ioWorld,
    "kiting_track",
    "STATION 6: FIGURE-8 KITING TRACK",
    "Cross emerald checkpoints in order (0 -> 7) at full 10.5 m/s strafe/backpedal speed!",
    Vec3(0.0f, 0.5f, 17.5f),
    8.0f);

  ioWorld.UpdateTransformHierarchy();
  return true;
}

// ----------------------------------------------------------------------------
// SaveMovementGymAsset
// ----------------------------------------------------------------------------
bool SaveMovementGymAsset( const std::string & iFilePath )
{
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path p(iFilePath);
  if ( p.has_parent_path() )
    fs::create_directories(p.parent_path(), ec);

  RTRT::Assets::Registry assets;
  RTRT::World::EntityWorld world;
  if ( !BuildMovementGymWorld(world, assets) )
    return false;

  return RTRT::World::Serializer::SaveWorld(iFilePath, world, assets);
}

} // namespace Hal
