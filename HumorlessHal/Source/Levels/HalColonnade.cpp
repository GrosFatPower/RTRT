#include "Levels/HalColonnade.h"
#include "Core/HalWorld.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Physics/PhysicsComponents.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <span>

namespace Hal
{
namespace
{
using namespace RTRT;
constexpr float kSpacing = 96.0f;

struct Piece
{
  Core::MeshHandle _Mesh;
  Core::MaterialHandle _Material;
};

struct PieceSpec
{
  const char * _Prefix;
  Piece * _Output;
  std::span<const char * const> _Companions = {};
};

// Keep related parts in sheet space until the entire assembly can be centered and scaled.
bool ReadPiece( const Assets::ModelPrefab & iPrefab, const Assets::ModelInstance & iInstance,
                const World::EntityWorld & iSheet, Assets::Registry & ioAssets, const PieceSpec & iSpec )
{
  Assets::Mesh mesh;
  auto append = [&]( const char * prefix ) {
    for ( size_t i = 0; i < iPrefab._Nodes.size(); ++i )
    {
      const auto & node = iPrefab._Nodes[i];
      if ( !node._Name.starts_with(prefix) || node._Prims.empty() )
        continue;
      const auto & prim = node._Prims.front();
      const auto * src = ioAssets.GetMesh(prim._Mesh);
      const auto * tr = iSheet.GetTransform(iInstance._NodeEntities[i]);
      if ( !src || !tr || ( !mesh._Vertices.empty() && iSpec._Output->_Material != prim._Material ) )
        return false;
      iSpec._Output->_Material = prim._Material;
      const Vec3i offsets(static_cast<int>(mesh._Vertices.size()), static_cast<int>(mesh._Normals.size()),
                          static_cast<int>(mesh._UVs.size()));
      const auto normalMatrix = glm::transpose(glm::inverse(glm::mat3(tr->_WorldMatrix)));
      for ( const auto & v : src->_Vertices )
        mesh._Vertices.emplace_back(tr->_WorldMatrix * Vec4(v, 1));
      for ( const auto & n : src->_Normals )
        mesh._Normals.push_back(glm::normalize(normalMatrix * n));
      mesh._UVs.insert(mesh._UVs.end(), src->_UVs.begin(), src->_UVs.end());
      for ( auto idx : src->_Indices )
      {
        for ( int axis = 0; axis < 3; ++axis )
          if ( idx[axis] >= 0 )
            idx[axis] += offsets[axis];
        mesh._Indices.push_back(idx);
      }
      return true;
    }
    std::cerr << "Missing Colonnade part " << prefix << std::endl;
    return false;
  };
  if ( !append(iSpec._Prefix) )
    return false;
  for ( const char * companion : iSpec._Companions )
    if ( !append(companion) )
      return false;

  mesh.ComputeBounds();
  const Vec3 center = 0.5f * (mesh._LocalBounds._Low + mesh._LocalBounds._High);
  Vec3 size = mesh._LocalBounds._High - mesh._LocalBounds._Low;
  for ( int axis = 0; axis < 3; ++axis )
    if ( size[axis] < 0.001f )
      size[axis] = 1.0f;
  for ( auto & v : mesh._Vertices )
    v = (v - center) / size;
  mesh.ComputeBounds();
  mesh._Name = std::string("Colonnade/") + iSpec._Prefix;
  iSpec._Output->_Mesh = ioAssets.AddMesh(std::move(mesh), std::string("Colonnade/") + iSpec._Prefix);
  return true;
}

Core::MaterialHandle GroundMaterial( Assets::Registry & ioAssets, const std::string & iName )
{
  const std::string folder = "Assets/Environments/Materials/PBR_" + iName + "/";
  Assets::Material mat;
  mat._Name = iName;
  mat._Albedo = Vec3(0.78f, 0.69f, 0.55f);
  mat._Roughness = 1.0f;
  mat._BaseColorTex = Assets::Loader::LoadTextureFromFile(ResolveHalPath(folder + "Albedo.png"), ioAssets);
  mat._NormalMapTex = Assets::Loader::LoadTextureFromFile(ResolveHalPath(folder + "Normal.png"), ioAssets);
  mat._MetallicRoughnessTex = Assets::Loader::LoadTextureFromFile(ResolveHalPath(folder + "ORM.png"), ioAssets);
  mat._UseOrmOcclusion = true;
  return ioAssets.AddMaterial(std::move(mat), folder);
}

Piece Obelisk( Assets::Registry & ioAssets, Core::MaterialHandle iMaterial )
{
  Assets::Mesh mesh;
  mesh._Name = "Sun needle";
  auto triangle = [&]( Vec3 a, Vec3 b, Vec3 c, Vec2 uvA, Vec2 uvB, Vec2 uvC ) {
    const int first = static_cast<int>(mesh._Vertices.size());
    mesh._Vertices.insert(mesh._Vertices.end(), { a, b, c });
    mesh._UVs.insert(mesh._UVs.end(), { uvA, uvB, uvC });
    mesh._Normals.insert(mesh._Normals.end(), 3, glm::normalize(glm::cross(b-a, c-a)));
    for ( int i = 0; i < 3; ++i )
      mesh._Indices.emplace_back(first+i);
  };
  const Vec3 corners[] = { {-1,0,1}, {1,0,1}, {1,0,-1}, {-1,0,-1} };
  for ( int i = 0; i < 4; ++i )
  {
    const Vec3 a = corners[i], b = corners[(i+1)%4];
    const Vec3 c = b*0.68f + Vec3(0, 10, 0), d = a*0.68f + Vec3(0, 10, 0);
    triangle(a, b, c, {0,2}, {0.5f,2}, {0.5f,0});
    triangle(a, c, d, {0,2}, {0.5f,0}, {0,0});
    triangle(d, c, Vec3(0, 12, 0), {0,0.5f}, {0.5f,0.5f}, {0.25f,0});
  }
  mesh.ComputeBounds();
  return { ioAssets.AddMesh(std::move(mesh), "Colonnade/Obelisk"), iMaterial };
}

bool LoadSheet( const char * iFile, Assets::Registry & ioAssets,
                std::initializer_list<PieceSpec> iParts )
{
  Assets::ModelPrefab prefab;
  if ( !Assets::Loader::LoadModelPrefab(ResolveHalPath(std::string("Assets/Environments/") + iFile), ioAssets, prefab) )
    return false;
  World::EntityWorld sheet;
  auto inst = Assets::Loader::InstantiateModelPrefab(prefab, sheet, ioAssets, Assets::ModelInstantiateDesc{});
  sheet.UpdateTransformHierarchy();
  for ( const auto & part : iParts )
    if ( !ReadPiece(prefab, inst, sheet, ioAssets, part) )
      return false;
  return true;
}

HalWaveDef Wave( uint32_t iJackals, uint32_t iCasters, uint32_t iZealots, uint32_t iBulls, uint32_t iCap )
{
  HalWaveDef wave;
  wave._Composition = { { HalEnemyArchetype::JackalSwarmer, iJackals }, { HalEnemyArchetype::SolarCaster, iCasters },
                        { HalEnemyArchetype::OverloadZealot, iZealots }, { HalEnemyArchetype::BronzeMinotaur, iBulls } };
  wave._MaxConcurrentAlive = iCap;
  wave._OpeningBurst = iCap / 3;
  wave._SpawnIntervalSec = 0.8f - 0.014f * iCap;
  return wave;
}

std::vector<HalWaveDef> CourtWaves( uint32_t iCourt )
{
  if ( iCourt == 0 )
    return { Wave(16, 4, 0, 0, 9) };
  if ( iCourt == 1 )
    return { Wave(14, 4, 6, 0, 12), Wave(20, 7, 8, 1, 16) };
  return { Wave(18, 5, 6, 1, 16), Wave(22, 8, 8, 2, 20), Wave(26, 10, 10, 4, 24) };
}
} // namespace

// ----------------------------------------------------------------------------
bool HalColonnade::Build( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
  *this = HalColonnade{};
  _Inventory._UnlockedMask = WeaponBit(HalWeaponId::Pistol);
  _Inventory._Ammo[static_cast<size_t>(HalAmmoPool::Rockets)] = 0;
  Piece tile, slab, pillar, beam, wall, tower, portal, statue, cliff;
  static constexpr const char * statueParts[] = {
    "pilono_estatua_01_", "pilono_estatua_02_", "pilono_estatua_06_", "pilono_estatua_07_", "pilono_estatua_09_"
  };
  if ( !LoadSheet("Colonnade/Colonnade_Floor.glb", ioAssets, {
         { "Plane_Floor", &tile }, { "DesertTemple_Platform_01", &slab },
         { "DesertTemple_Fortress_Portal_04_Pillar", &pillar }, { "DesertTemple_RailBlock_01", &beam } }) ||
       !LoadSheet("Colonnade/Colonnade_Walls.glb", ioAssets, {
         { "DesertTemple_Wall_Tall_01", &wall }, { "DesertTemple_Wall_Tall_02", &tower } }) ||
       !LoadSheet("Colonnade/Colonnade_Gates.glb", ioAssets, { { "DesertTemple_Portal_02", &portal } }) ||
       !LoadSheet("Temple/Temple_PharaohStatues.glb", ioAssets, {
         { "pilono_estatua_00_", &statue, statueParts } }) ||
       !LoadSheet("Desert/Desert_Cliff.glb", ioAssets, { { "Des_Cliff_low", &cliff } }) )
    return false;

  auto place = [&]( const std::string & name, const Vec3 & pos ) {
    auto ent = ioWorld.CreateEntity(name);
    ioWorld.GetTransform(ent)->_LocalPos = pos;
    ioWorld.MarkTransformDirty(ent);
    return ent;
  };
  auto solid = [&]( Core::EntityHandle ent, const Vec3 & size ) {
    Physics::ColliderComponent col;
    col._ShapeType = Physics::ShapeType::Box;
    col._HalfExtents = size * 0.5f;
    ioWorld.AddComponent<Physics::ColliderComponent>(ent, col);
  };
  auto part = [&]( const char * name, const Piece & piece, Vec3 pos, Vec3 size, bool collide = true, int turns = 0 ) {
    auto ent = place(name, pos);
    auto * tr = ioWorld.GetTransform(ent);
    tr->_LocalScale = size;
    const float h = turns * 0.7853981634f;
    tr->_LocalRot = Vec4(0, std::sin(h), 0, std::cos(h));
    World::RenderableComponent rend;
    rend._Mesh = piece._Mesh;
    rend._Material = piece._Material;
    ioWorld.AddRenderable(ent, rend);
    if ( collide )
      solid(ent, Vec3(1));
    return ent;
  };
  auto seatedKing = [&]( const char * name, Vec3 feet, Vec3 size, int turns ) {
    const Vec3 forward = turns == 0 ? Vec3(0, 0, 1) : Vec3(turns, 0, 0);
    part(name, statue, feet + Vec3(0, size.y * 0.5f, 0), size, true, turns);
    // The kit supplies the figure only. Fit a stone throne inside its collision footprint.
    part("Throne seat", slab, feet + Vec3(0, size.y * 0.17f, 0) - forward * (size.z * 0.18f),
         size * Vec3(0.96f, 0.34f, 0.64f), false, turns);
    part("Throne back", slab, feet + Vec3(0, size.y * 0.55f, 0) - forward * (size.z * 0.43f),
         size * Vec3(0.94f, 0.46f, 0.14f), false, turns);
  };
  auto supply = [&]( const char * id, Vec3 pos ) {
    HalPickupComponent pickup;
    pickup._PickupId = id;
    pickup._RespawnSeconds = 35.0f;
    ioWorld.AddComponent<HalPickupComponent>(place(id, pos + Vec3(0, 0.9f, 0)), pickup);
  };
  auto seal = [&]( float z, const std::string & id, bool locked ) {
    HalArenaGateComponent gate;
    gate._GateId = id;
    gate._ClosedPos = Vec3(0, 5, z);
    gate._OpenPos = Vec3(0, -5.2f, z);
    gate._HasPositions = true;
    gate._Locked = locked;
    gate._SlideProgress = locked ? 1.0f : 0.0f;
    gate._SlideSpeed = 1.5f;
    auto door = part("Sun seal", wall, locked ? gate._ClosedPos : gate._OpenPos, Vec3(8, 10, 1));
    ioWorld.GetComponent<Physics::ColliderComponent>(door)->_MotionType = Physics::MotionType::Kinematic;
    ioWorld.AddComponent<HalArenaGateComponent>(door, gate);
    return door;
  };

  World::SkyAtmosphereComponent sky;
  sky._Settings._Mode = SkyMode::Atmosphere;
  sky._Settings._DriveSunLight = true;
  sky._Settings._UseDirectSunAngles = true;
  sky._Settings._DirectSunElevationDeg = 32.0f;
  sky._Settings._DirectSunAzimuthDeg = 125.0f;
  sky._Settings._SunIlluminance = 22.0f;
  ioWorld.AddSkyAtmosphere(ioWorld.CreateEntity("High desert sun"), sky);
  ioWorld.AddComponent<HalPlayerSpawnComponent>(place("PlayerSpawn_Default", SpawnPosition()), HalPlayerSpawnComponent{ 0, true });

  const Piece sand{ tile._Mesh, GroundMaterial(ioAssets, "DesertSand") };
  const Piece paving{ tile._Mesh, GroundMaterial(ioAssets, "WeatheredSandstone_Slabs") };
  const Piece needle = Obelisk(ioAssets, GroundMaterial(ioAssets, "TarnishedBronze"));
  // One continuous collision floor avoids seams under fast strafing.
  solid(place("Foundation", Vec3(0, -1, -104)), Vec3(80, 2, 288));
  for ( int z = 36; z >= -244; z -= 8 )
    for ( int x = -36; x <= 36; x += 8 )
    {
      const int row = std::abs(z) % 96;
      const bool road = std::abs(x) == 4 || row == 4 || row == 92;
      part("Paving", road ? paving : sand, Vec3(x, 0, z), Vec3(8, 1, 8), false);
    }

  for ( int court = 0; court < 3; ++court )
  {
    const float z = -kSpacing * court;
    for ( int side : { -1, 1 } )
    {
      const float s = static_cast<float>(side);
      part("Escarpment", cliff, Vec3(106*s, 9, z), Vec3(114, 55, 119), false, side);
      for ( int i = -3; i <= 3; ++i )
        part("Curtain wall", wall, Vec3(41*s, 5.5f, z + i*12), Vec3(12, 11, 2), true, -side);

      for ( int end : { -1, 1 } )
      {
        const float edge = z + 40*end;
        for ( int i = 0; i < 3; ++i )
          part("Cross wall", wall, Vec3(s*(10 + i*12), 5.5f, edge), Vec3(12, 11, 2), true, -1-end);
        part("Pylon", tower, Vec3(6*s, 8, edge), Vec3(4, 16, 4));
      }
      part("Processional passage", wall, Vec3(5*s, 5.5f, z-48), Vec3(16, 11, 2), true, -side);
      seatedKing("Guardian", Vec3(9*s, 0.72f, z-36), Vec3(3, 10, 4), 0);
      part("Guardian plinth", slab, Vec3(9*s, 0.4f, z-36), Vec3(4, 0.8f, 5));
      const float aisle = (court == 0 ? 9.0f : court == 1 ? 17.0f : 23.0f);
      for ( int i = -1; i <= 1; ++i )
        part("Lotus column", pillar, Vec3(aisle*s, 5, z+14*i), Vec3(3, 10, 3));
      part("Architrave", beam, Vec3(aisle*s, 11, z), Vec3(32, 2, 3), false, side);

      supply("medkit", Vec3(32*s, 0, z+12));
      supply("light_vest", Vec3(32*s, 0, z-12));
      supply("shell_box", Vec3(9*s, 0, z+24));
      if ( court > 0 )
        supply("rocket_pack", Vec3(12*s, 0, z-22));
      if ( court == 2 )
        supply("bullet_belt", Vec3(27*s, 0, z));
    }

    // The central lane stays open from the spawn to the final seal.
    for ( int s : { -1, 1 } )
    {
      const Vec3 base(s*(5.0f+court*3), 0, z - 8 + s*court*5);
      const float scale = 1.0f + 0.45f*court;
      part("Needle base", slab, base + Vec3(0, 0.6f, 0), Vec3(4.5f, 1.2f, 4.5f));
      const Vec3 shaftBase = base + Vec3(0, 1.10f, 0);
      part("Sun needle", needle, shaftBase, Vec3(scale), false);
      solid(place("Needle shaft", shaftBase + Vec3(0, 5*scale, 0)), Vec3(1.8f, 10, 1.8f)*scale);
    }
    if ( court == 1 )
      for ( int s : { -1, 1 } )
        for ( int i : { -1, 1 } )
          seatedKing("Seated king", Vec3(27*s, 0, z+9*i), Vec3(4, 12, 5), -s);

    // One crouch cache and one climbing route per court, alternating sides.
    const float side = court == 1 ? -1.0f : 1.0f;
    const float cacheZ = z + (court-1)*6;
    for ( int end : { -1, 1 } )
      part("Cache wall", tower, Vec3(36*side, 2, cacheZ + 3*end), Vec3(8, 4, 1));
    part("Low lintel", beam, Vec3(33*side, 2.7f, cacheZ), Vec3(5, 2.7f, 2), true, 1);
    _Secrets[2*court] = Vec3(37*side, 0, cacheZ);
    supply("vitality_pill", Vec3(31*side, 0, cacheZ));
    for ( int i = 0; i < 4; ++i )
    {
      const float height = (i+1)*0.95f;
      part("Broken stair", slab, Vec3(-36*side, height*0.5f, cacheZ+6-4*i), Vec3(5, height, 4));
    }
    _Secrets[2*court+1] = Vec3(-36*side, 3.8f, cacheZ-6);
    supply("scarab_shard", Vec3(-36*side, 0.95f, cacheZ+6));

    part("Sun gate", portal, Vec3(0, 6, z-40), Vec3(14, 12, 3), false);
    for ( int s : { -1, 1 } )
      solid(place("Portal jamb", Vec3(3.5f*s, 4, z-40)), Vec3(1, 8, 3));
    _Gates[court] = seal(z-40, "Exit" + std::to_string(court), true);
    if ( court > 0 )
      _Entrances[court-1] = seal(z+40, "Entrance" + std::to_string(court), false);
    supply("heavy_plate", Vec3(0, 0, z+28));
    supply("large_field_kit", Vec3(0, 0, z-30));
  }
  part("South seal", wall, Vec3(0, 5.5f, 40), Vec3(8, 11, 2));
  part("Sanctum", wall, Vec3(0, 6, -247), Vec3(10, 12, 2));
  part("Horizon", cliff, Vec3(0, 8, -325), Vec3(200, 80, 140), false);
  ioWorld.UpdateTransformHierarchy();
  return true;
}

// ----------------------------------------------------------------------------
bool HalColonnade::BakeNavigation( const Physics::PhysicsWorld & iPhysics, AI::FlowField2D & oFlow ) const
{
  AABB<Vec3> bounds;
  bounds.Insert(Vec3(-40, -1, -248));
  bounds.Insert(Vec3(40, 6, 40));
  return oFlow.BakeFromPhysics(iPhysics, bounds);
}

Vec3 HalColonnade::SpawnPosition() const
{
  return Vec3(0, 0.05f, _Cleared == 0 ? 35.0f : 48.0f - kSpacing * _Cleared);
}

uint32_t HalColonnade::Secrets() const
{
  return std::popcount(_Found);
}

const char * HalColonnade::Objective() const
{
  if ( _Complete )
    return "THE SUNLIT COLONNADE CLEARED";
  if ( _Cleared == 0 )
    return "Enter the Court of Dawn";
  if ( _Cleared == 1 )
    return "Through the sun gate to the Hall of Kings";
  if ( _Cleared == 2 )
    return "Advance to the Great Courtyard";
  return "Pass through the final sun gate";
}

void HalColonnade::UpdateGates( World::EntityWorld & ioWorld, bool iInCombat )
{
  for ( size_t i = 0; i < _Gates.size(); ++i )
    if ( auto * gate = ioWorld.GetComponent<HalArenaGateComponent>(_Gates[i]) )
      gate->_Locked = i >= _Cleared;
  for ( size_t i = 0; i < _Entrances.size(); ++i )
    if ( auto * gate = ioWorld.GetComponent<HalArenaGateComponent>(_Entrances[i]) )
      gate->_Locked = iInCombat && i + 1 == _Cleared;
}

void HalColonnade::Restore( World::EntityWorld & ioWorld, HalWeaponInventoryComponent & oInventory,
                            uint32_t & oKills, uint32_t & oScore )
{
  _Complete = false;
  _Found = _CheckpointSecrets;
  oInventory = _Inventory;
  oInventory._FireCooldown = oInventory._SwapTimer = oInventory._RecoilKick = oInventory._MuzzleFlashTimer = 0;
  oInventory._MinigunSpinning = false;
  oInventory._MinigunSpinup = oInventory._BarrelSpinSpeed = 0;
  oInventory._PendingWeapon = oInventory._ActiveWeapon;
  oKills = _CheckpointKills;
  oScore = _CheckpointScore;
  UpdateGates(ioWorld, false);
  if ( auto * pool = ioWorld.TryGetPool<HalProjectileComponent>() )
    while ( !pool->Empty() )
      ioWorld.DestroyEntity(pool->Handles().back());
  if ( auto * supplies = ioWorld.TryGetPool<HalPickupComponent>() )
    for ( auto & pickup : supplies->Data() )
      pickup._RespawnTimer = 0;
}

void HalColonnade::Tick( Core::EntityHandle iPlayer, World::EntityWorld & ioWorld,
                         HalWaveDirector & ioDirector, const HalWeaponSystem & iWeapons,
                         const HalCombatDatabase & iDb, HalCombatFeedbackBuffer & ioFeedback,
                         uint32_t iKills, uint32_t iScore )
{
  const auto * player = ioWorld.GetComponent<HalPlayerComponent>(iPlayer);
  auto * vit = ioWorld.GetComponent<HalVitalityComponent>(iPlayer);
  auto * inv = ioWorld.GetComponent<HalWeaponInventoryComponent>(iPlayer);
  if ( !player || !vit || vit->_Dead || !inv || _Complete )
    return;
  const Vec3 pos = player->_Position;
  for ( size_t i = 0; i < _Secrets.size(); ++i )
  {
    const uint32_t bit = 1u << i;
    if ( (_Found & bit) || glm::distance(pos, _Secrets[i]) > 1.8f )
      continue;
    _Found |= bit;
    if ( i % 2 == 0 )
      vit->_Health = std::min(vit->_OverchargeMaxHealth, vit->_Health + 100);
    else
      vit->_Armor = std::min(vit->_OverchargeMaxArmor, vit->_Armor + 100);
    ioFeedback._SecretFound = true;
    ioFeedback._ScoreEarned += 1000;
    ioFeedback._LastPickupToast = "Secret " + std::to_string(Secrets()) + "/6   " +
      (i % 2 == 0 ? "Ankh Heart" : "Titan Carapace");
  }

  if ( _Cleared == 3 )
  {
    if ( pos.z < -237 )
    {
      _Complete = true;
      ioFeedback.PushSfx2D("sfx_victory_sting");
    }
    return;
  }

  const float center = -kSpacing * _Cleared;
  if ( ioDirector.IsVictory() )
  {
    ++_Cleared;
    ioDirector.Reset();
    UpdateGates(ioWorld, false);
    std::string reward;
    if ( _Cleared == 1 )
    {
      iWeapons.GrantWeaponWithAmmo(*inv, HalWeaponId::Shotgun, 40, iDb);
      reward = "Coach Shotgun [2]";
    }
    else if ( _Cleared == 2 )
    {
      iWeapons.GrantWeaponWithAmmo(*inv, HalWeaponId::RocketLauncher, 24, iDb);
      reward = "Goliath Rocket Launcher [4]";
    }
    else
      reward = "Exit open";
    _Inventory = *inv;
    _CheckpointKills = iKills + ioFeedback._EnemiesKilled;
    _CheckpointScore = iScore + ioFeedback._ScoreEarned;
    _CheckpointSecrets = _Found;
    ioFeedback._LastPickupToast = "Checkpoint reached   " + reward;
  }
  else if ( !ioDirector.IsActive() && pos.z < center + 24 )
  {
    if ( _Cleared == 0 )
    {
      inv->_DualPistols = true;
      ioFeedback._LastPickupToast = "Dual Heavy Pistols";
    }
    if ( _Cleared == 2 )
    {
      iWeapons.GrantWeaponWithAmmo(*inv, HalWeaponId::Minigun, 300, iDb);
      ioFeedback._LastPickupToast = "M-600 Minigun [3]";
    }
    ioDirector.StartCourt(CourtWaves(_Cleared), Vec3(0, 0, center));
    UpdateGates(ioWorld, true);
    ioFeedback._EncounterLockedIn = true;
    ioFeedback.PushSfx2D("sfx_gate_slam");
  }
}

} // namespace Hal
