#include "Enemies/HalEnemySystem.h"
#include "App/HalGraphics.h"
#include "Core/HalWorld.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Physics/PhysicsComponents.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Hal
{

namespace
{

const Vec4 kEnemyRotY180(0.0f, 1.0f, 0.0f, 0.0f);

Vec4 YawOnlyQuat( const Vec3 & iDirXZ ) noexcept
{
  const float lenSq = iDirXZ.x * iDirXZ.x + iDirXZ.z * iDirXZ.z;
  if ( lenSq < 1e-6f )
    return Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  const float yaw = std::atan2(iDirXZ.x, -iDirXZ.z);
  const glm::quat q = glm::angleAxis(-yaw, Vec3(0.0f, 1.0f, 0.0f));
  return Vec4(q.x, q.y, q.z, q.w);
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR & Cache Management
// ----------------------------------------------------------------------------
HalEnemySystem::HalEnemySystem()
  : _SpatialGrid(4.0f)
{
  _SpatialGrid.Reserve(512u);
  _AgentScratch.reserve(512u);
  _AgentIndexMap.reserve(512u);
  _DestroyScratch.reserve(128u);
}

void HalEnemySystem::ResetCaches() noexcept
{
  for ( auto & m : _CachedMeshes )        m = RTRT::Core::MeshHandle::Invalid();
  for ( auto & m : _CachedMaterials )     m = RTRT::Core::MaterialHandle::Invalid();
  for ( auto & p : _CachedPrefabs )       p = RTRT::Assets::ModelPrefab{};
  _PendingLodMeshes.clear();
  _VisualMeshes.clear();
  _AssetsReady = false;
  _DropMesh = RTRT::Core::MeshHandle::Invalid();
  _DropMaterial = RTRT::Core::MaterialHandle::Invalid();
  _OrbMesh     = RTRT::Core::MeshHandle::Invalid();
  _GreenOrbMat = RTRT::Core::MaterialHandle::Invalid();
  _AmberOrbMat = RTRT::Core::MaterialHandle::Invalid();
}

void HalEnemySystem::PreloadAssets( const HalEnemyDatabase & iDb, RTRT::Assets::Registry & ioAssets )
{
  if ( _AssetsReady )
    return;

  for ( size_t i = 0u; i < static_cast<size_t>(HalEnemyArchetype::Count); ++i )
  {
    const HalEnemyDef & def = iDb.GetEnemy(static_cast<HalEnemyArchetype>(i));
    if ( !def._ModelPath.empty() )
      RTRT::Assets::Loader::LoadModelPrefab(ResolveHalPath(def._ModelPath), ioAssets, _CachedPrefabs[i]);
    for ( const auto & node : _CachedPrefabs[i]._Nodes )
      for ( const auto & prim : node._Prims )
      {
        const auto * mesh = ioAssets.GetMesh(prim._Mesh);
        if ( mesh && mesh->TriangleCount() >= def._MinLodTriangles )
          _PendingLodMeshes.push_back(prim._Mesh);
      }
    if ( !_CachedPrefabs[i].IsValid() )
    {
      _CachedMeshes[i] = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, def._Size);
      _CachedMaterials[i] = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, def._Color, 0.5f, 2.0f);
    }
  }

  _OrbMesh = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, Vec3(0.32f, 0.32f, 0.32f));
  _GreenOrbMat = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, Vec3(0.15f, 1.0f, 0.35f), 0.25f, 1.0f);
  _AmberOrbMat = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, Vec3(1.0f, 0.68f, 0.12f), 0.25f, 1.0f);
  _DropMesh = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, Vec3(0.45f, 0.45f, 0.45f));
  _DropMaterial = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, Vec3(0.18f, 0.92f, 0.48f), 0.25f, 1.0f);
  _AssetsReady = true;
}

// ----------------------------------------------------------------------------
// Shared enemy geometry and pose LOD
// ----------------------------------------------------------------------------
void HalEnemySystem::SetVisualLevel( RTRT::World::EntityWorld & ioWorld,
                                     RTRT::Core::EntityHandle iEntity, uint8_t iLevel ) const
{
  if ( const auto * rend = ioWorld.GetRenderable(iEntity) )
  {
    auto it = _VisualMeshes.find(rend->_Mesh.ToU64());
    if ( it != _VisualMeshes.end() )
    {
      auto * lod = ioWorld.GetComponent<RTRT::World::LodGroupComponent>(iEntity);
      if ( !lod )
      {
        lod = &ioWorld.AddComponent<RTRT::World::LodGroupComponent>(iEntity);
        lod->_LevelCount = static_cast<uint32_t>(it->second.size());
        std::copy(it->second.begin(), it->second.end(), lod->_Meshes);
      }
      lod->_ForcedLevel = iLevel;
    }
  }

  const auto * tr = ioWorld.GetTransform(iEntity);
  if ( !tr )
    return;
  auto child = tr->_FirstChild;
  while ( child.IsValid() )
  {
    const auto * childTr = ioWorld.GetTransform(child);
    if ( !childTr )
      break;
    SetVisualLevel(ioWorld, child, iLevel);
    child = childTr->_NextSibling;
  }
}

void HalEnemySystem::UpdateVisualLod( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets,
                                      const Vec3 & iViewerPos, float iHorizontalFovDeg, Preset iPreset )
{
  const bool enabled = iPreset == Preset::Low || iPreset == Preset::Medium;
  // Build once before the first scene upload, including prefab parts yet to spawn.
  if ( enabled && !_PendingLodMeshes.empty() )
  {
    for ( const auto mesh : _PendingLodMeshes )
    {
      if ( _VisualMeshes.contains(mesh.ToU64()) )
        continue;
      auto chain = RTRT::Assets::MeshSimplifier::GenerateLodChain(ioAssets, mesh, { 0.32f, 0.12f });
      if ( chain.size() == 3u )
        _VisualMeshes.emplace(mesh.ToU64(), std::move(chain));
    }
    _PendingLodMeshes.clear();
  }

  auto * enemies = ioWorld.TryGetPool<HalEnemyComponent>();
  if ( !enemies || _VisualMeshes.empty() )
    return;

  // Estimate the larger hitbox dimension as a fraction of screen width.
  // Select all parts together, with a 10% hysteresis band at each boundary.
  const float focal = 1.0f / std::tan(glm::radians(std::clamp(iHorizontalFovDeg, 50.0f, 130.0f)) * 0.5f);
  for ( size_t i = 0; i < enemies->Handles().size(); ++i )
  {
    const auto entity = enemies->Handles()[i];
    auto & enemy = enemies->Data()[i];
    const auto * tr = ioWorld.GetTransform(entity);
    if ( !tr || !_CachedPrefabs[static_cast<size_t>(enemy._Archetype)].IsValid() )
      continue;

    uint8_t level = 0u;
    const float distance = enabled ? glm::length(tr->_LocalPos - iViewerPos) : 0.0f;
    if ( enabled )
    {
      const float size = focal * std::max(enemy._HalfHeight, enemy._Radius) / std::max(distance, 0.01f);
      if ( size < 0.28f * ( enemy._VisualLevel > 0u ? 1.1f : 0.9f ) )
        level = 1u;
      if ( size < 0.115f * ( enemy._VisualLevel > 1u ? 1.1f : 0.9f ) )
        level = 2u;
    }
    const bool meshChanged = level != enemy._VisualLevel;
    if ( meshChanged )
    {
      enemy._VisualLevel = level;
      SetVisualLevel(ioWorld, entity, level);
    }

    auto * animator = ioWorld.GetAnimator(enemy._AnimatorEntity);
    if ( !animator )
      continue;

    uint8_t period = static_cast<uint8_t>(1u << level);
    if ( iPreset == Preset::Medium )
    {
      // Small attackers can reach the far mesh at melee range. Restore motion
      // independently and allow two meters of hysteresis when moving away.
      const uint8_t previous = animator->_MinPoseEvalPeriod;
      if ( distance <= ( previous == 1u ? 14.0f : 12.0f ) )
        period = 1u;
      else if ( distance <= ( previous <= 2u ? 26.0f : 24.0f ) && period > 2u )
        period = 2u;
    }
    if ( meshChanged || period != animator->_MinPoseEvalPeriod )
    {
      animator->_MinPoseEvalPeriod = period;
      animator->_LastPoseEvalFrame = 0u;
    }
  }
}

void HalEnemySystem::SyncEnemyAnimation( HalEnemyComponent & ioEnemy,
                                         const RTRT::Assets::ModelPrefab & iPrefab,
                                         RTRT::World::EntityWorld & ioWorld ) const
{
  if ( !iPrefab.IsValid() || !ioEnemy._AnimatorEntity.IsValid() || !ioWorld.IsAlive(ioEnemy._AnimatorEntity) )
    return;
  auto * anim = ioWorld.GetAnimator(ioEnemy._AnimatorEntity);
  if ( !anim )
    return;

  const char * clipName = nullptr;
  bool  loop  = true;
  float speed = 1.0f;
  float blend = 0.12f;

  switch ( ioEnemy._Archetype )
  {
  case HalEnemyArchetype::JackalSwarmer:
    if ( ioEnemy._State == HalEnemyState::Dead )         { clipName = "Death";  loop = false; speed = 1.15f; blend = 0.08f; }
    else if ( ioEnemy._State == HalEnemyState::Windup )  { clipName = "Attack"; loop = false; speed = 1.55f; blend = 0.08f; }
    else if ( ioEnemy._State == HalEnemyState::Stunned ) { clipName = "Snarl";  loop = false; speed = 1.30f; blend = 0.08f; }
    else                                                 { clipName = "Run";    loop = true;  speed = 1.18f; blend = 0.12f; }
    break;

  case HalEnemyArchetype::SolarCaster:
    if ( ioEnemy._State == HalEnemyState::Dead )         { clipName = "Death";  loop = false; speed = 1.10f; blend = 0.08f; }
    else if ( ioEnemy._State == HalEnemyState::Windup )  { clipName = "Windup"; loop = false; speed = 1.35f; blend = 0.10f; }
    else if ( ioEnemy._AttackAnimTimer > 0.0f )          { clipName = "Attack"; loop = false; speed = 1.60f; blend = 0.08f; }
    else if ( ioEnemy._State == HalEnemyState::Stunned ) { clipName = "Idle";   loop = true;  speed = 1.50f; blend = 0.08f; }
    else                                                 { clipName = "Walk";   loop = true;  speed = 1.10f; blend = 0.12f; }
    break;

  case HalEnemyArchetype::OverloadZealot:
    if ( ioEnemy._State == HalEnemyState::Dead )         { clipName = "Death";  loop = false; speed = 1.25f; blend = 0.06f; }
    else                                                 { clipName = "Sprint"; loop = true;  speed = 1.25f; blend = 0.12f; }
    break;

  case HalEnemyArchetype::BronzeMinotaur:
    if ( ioEnemy._State == HalEnemyState::Dead )         { clipName = "Death";   loop = false; speed = 1.35f; blend = 0.08f; }
    else if ( ioEnemy._State == HalEnemyState::Windup )  { clipName = "Roar";    loop = false; speed = 2.40f; blend = 0.10f; }
    else if ( ioEnemy._State == HalEnemyState::Charge )  { clipName = "Charge";  loop = true;  speed = 1.35f; blend = 0.10f; }
    else if ( ioEnemy._State == HalEnemyState::Recover ) { clipName = "Recover"; loop = false; speed = 1.30f; blend = 0.12f; }
    else if ( ioEnemy._State == HalEnemyState::Stunned ) { clipName = "Hit";     loop = false; speed = 1.35f; blend = 0.08f; }
    else                                                 { clipName = "Walk";    loop = true;  speed = 1.20f; blend = 0.14f; }
    break;

  default:
    return;
  }

  if ( !clipName )
    return;

  const RTRT::Core::AnimClipHandle want = iPrefab.FindClip(clipName);
  if ( !want.IsValid() )
    return;

  if ( anim->_Clip != want )
  {
    anim->CrossfadeTo(want, blend, loop, speed);
    anim->_Playing = true;
  }
  else
  {
    anim->_Loop    = loop;
    anim->_Speed   = speed;
    anim->_Playing = true;
  }
}

// ----------------------------------------------------------------------------
// SpawnEnemy / CountAliveEnemies / ClearAllEnemies
// ----------------------------------------------------------------------------
RTRT::Core::EntityHandle HalEnemySystem::SpawnEnemy( HalEnemyArchetype iArchetype,
                                                     const Vec3 & iFeetPos,
                                                     uint32_t iWaveId,
                                                     const HalEnemyDatabase & iDb,
                                                     RTRT::World::EntityWorld & ioWorld,
                                                     RTRT::Assets::Registry & ioAssets,
                                                     RTRT::Physics::PhysicsWorld & ioPhysics )
{
  PreloadAssets(iDb, ioAssets);
  const HalEnemyDef & def = iDb.GetEnemy(iArchetype);
  const size_t archIdx = static_cast<size_t>(iArchetype);
  const float halfH = 0.5f * def._Size.y;

  _SpawnRng = _SpawnRng * 1664525u + 1013904223u;
  const float rng01 = static_cast<float>(_SpawnRng & 0xFFFFu) / 65535.0f;

  Vec3 spawnCenter = iFeetPos + Vec3(0.0f, halfH, 0.0f);
  if ( def._Flying )
  {
    const float alt = def._MinAltitude + ( def._MaxAltitude - def._MinAltitude ) * rng01;
    spawnCenter.y = alt;
  }

  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity("HalEnemy_" + def._Id);
  if ( auto * tag = ioWorld.GetTag(ent) )
    tag->_Flags |= RTRT::World::EntityFlag_Transient;
  if ( auto * tr = ioWorld.GetTransform(ent) )
  {
    tr->_LocalPos = spawnCenter;
    ioWorld.MarkTransformDirty(ent);
  }

  RTRT::Core::EntityHandle animEnt;
  if ( _CachedPrefabs[archIdx].IsValid() )
  {
    RTRT::Assets::ModelInstantiateDesc desc;
    desc._Parent         = ent;
    desc._RootName       = "HalEnemyVisual_" + def._Id;
    desc._LocalPos       = Vec3(0.0f, -halfH, 0.0f);
    desc._LocalRot       = kEnemyRotY180;
    desc._LocalScale     = Vec3(def._ModelScale);
    desc._EntityFlags    = RTRT::World::EntityFlag_Transient;
    desc._Visible        = true;
    desc._CastShadow     = true;
    desc._ReceivesDecals = false;
    const RTRT::Assets::ModelInstance inst =
      RTRT::Assets::Loader::InstantiateModelPrefab(_CachedPrefabs[archIdx], ioWorld, ioAssets, desc);
    animEnt = inst._AnimatorEntity;
  }
  else
  {
    RTRT::World::RenderableComponent rend;
    rend._Mesh           = _CachedMeshes[archIdx];
    rend._Material       = _CachedMaterials[archIdx];
    rend._CastShadow     = true;
    rend._ReceivesDecals = false;
    ioWorld.AddRenderable(ent, rend);
  }

  RTRT::Physics::ColliderComponent col;
  col._MotionType  = RTRT::Physics::MotionType::Kinematic;
  col._ShapeType   = RTRT::Physics::ShapeType::Box;
  col._Layer       = RTRT::Physics::CollisionLayer::KinematicHitbox;
  col._HalfExtents = def._Size * 0.5f;
  col._Dirty       = false;

  RTRT::Physics::BodyDesc bd;
  bd._MotionType   = RTRT::Physics::MotionType::Kinematic;
  bd._ShapeType    = RTRT::Physics::ShapeType::Box;
  bd._Layer        = RTRT::Physics::CollisionLayer::KinematicHitbox;
  bd._Position     = spawnCenter;
  bd._HalfExtents  = def._Size * 0.5f;
  bd._Entity       = ent;
  col._RuntimeBody = ioPhysics.AddBody(bd);
  ioWorld.AddComponent<RTRT::Physics::ColliderComponent>(ent, col);

  HalVitalityComponent vit;
  vit._Health           = def._MaxHealth;
  vit._MaxHealth        = def._MaxHealth;
  vit._Armor            = 0.0f;
  vit._Team             = HalTeam::Enemy;
  vit._StaggerThreshold = def._StaggerThreshold;
  vit._OverkillGibRatio = 0.35f;
  ioWorld.AddComponent<HalVitalityComponent>(ent, vit);

  HalEnemyComponent enemy;
  enemy._Archetype      = iArchetype;
  enemy._State          = HalEnemyState::Approach;
  enemy._AttackCooldown = 1.4f + rng01 * 1.1f;
  enemy._ScreamTimer    = ( iArchetype == HalEnemyArchetype::SandGargoyle )
    ? ( 0.8f + rng01 * 2.5f )
    : ( rng01 * 1.4f );
  enemy._Radius         = def._Radius;
  enemy._HalfHeight     = halfH;
  enemy._StrafeSign     = ( rng01 >= 0.5f ) ? 1.0f : -1.0f;
  enemy._WaveId         = iWaveId;
  enemy._ScoreValue     = def._ScoreValue;
  enemy._AnimatorEntity = animEnt;
  enemy._AnimState      = HalEnemyState::Approach;

  if ( animEnt.IsValid() )
  {
    SyncEnemyAnimation(enemy, _CachedPrefabs[archIdx], ioWorld);
    if ( auto * anim = ioWorld.GetAnimator(animEnt) )
    {
      if ( const auto * clip = ioAssets.GetAnimClip(anim->_Clip) )
      {
        if ( anim->_Loop && ( clip->_Duration > 0.05f ) )
        {
          anim->_Time          = rng01 * clip->_Duration;
          anim->_PrevClip      = RTRT::Core::AnimClipHandle::Invalid();
          anim->_BlendDuration = 0.0f;
          anim->_BlendElapsed  = 0.0f;
          ioWorld.EvaluateAnimatorPose(animEnt, ioAssets, false);
        }
      }
    }
  }
  ioWorld.AddComponent<HalEnemyComponent>(ent, enemy);

  if ( def._Flying )
  {
    HalFlyingComponent fly;
    fly._CruiseAltitude = spawnCenter.y;
    fly._OrbitAngle     = rng01 * 6.2831853f;
    fly._OrbitRadius    = 18.0f + rng01 * 14.0f;
    fly._OrbitDirection = ( rng01 >= 0.5f ) ? 1.0f : -1.0f;
    ioWorld.AddComponent<HalFlyingComponent>(ent, fly);
  }

  return ent;
}

uint32_t HalEnemySystem::CountAliveEnemies( const RTRT::World::EntityWorld & iWorld,
                                            uint32_t iWaveIdFilter ) const noexcept
{
  const auto * pool = iWorld.TryGetPool<HalEnemyComponent>();
  if ( !pool )
    return 0u;

  uint32_t count = 0u;
  const auto & handles = pool->Handles();
  const auto & data    = pool->Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    if ( ( iWaveIdFilter != 0u ) && ( data[i]._WaveId != iWaveIdFilter ) )
      continue;
    const auto * vit = iWorld.GetComponent<HalVitalityComponent>(handles[i]);
    if ( vit && !vit->_Dead )
      ++count;
  }
  return count;
}

void HalEnemySystem::ClearAllEnemies( RTRT::World::EntityWorld & ioWorld,
                                      RTRT::Physics::PhysicsWorld & ioPhysics )
{
  auto * pool = ioWorld.TryGetPool<HalEnemyComponent>();
  if ( !pool )
    return;

  _DestroyScratch.clear();
  for ( RTRT::Core::EntityHandle ent : pool->Handles() )
    _DestroyScratch.push_back(ent);

  for ( RTRT::Core::EntityHandle ent : _DestroyScratch )
  {
    if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
    {
      if ( col->_RuntimeBody.IsValid() )
        ioPhysics.RemoveBody(col->_RuntimeBody);
    }
    if ( ioWorld.IsAlive(ent) )
      ioWorld.DestroyEntity(ent);
  }
  _DestroyScratch.clear();
}

void HalEnemySystem::SpawnEnemyProjectile( RTRT::Core::EntityHandle iOwner,
                                           const Vec3 & iOrigin,
                                           const Vec3 & iDir,
                                           float iSpeed,
                                           float iDamage,
                                           const Vec3 & iColor,
                                           RTRT::World::EntityWorld & ioWorld,
                                           RTRT::Assets::Registry & ioAssets ) const
{
  (void)ioAssets;
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity("HalEnemyProj");
  if ( auto * tag = ioWorld.GetTag(ent) )
    tag->_Flags |= RTRT::World::EntityFlag_Transient;
  if ( auto * tr = ioWorld.GetTransform(ent) )
  {
    tr->_LocalPos = iOrigin;
    ioWorld.MarkTransformDirty(ent);
  }

  RTRT::World::RenderableComponent rend;
  rend._Mesh           = _OrbMesh;
  rend._Material       = ( iColor.g > iColor.r ) ? _GreenOrbMat : _AmberOrbMat;
  rend._CastShadow     = false;
  rend._ReceivesDecals = false;
  ioWorld.AddRenderable(ent, rend);

  HalProjectileComponent proj;
  proj._Owner        = iOwner;
  proj._Team         = HalTeam::Enemy;
  proj._DamageType   = HalDamageType::Energy;
  proj._Velocity     = glm::normalize(iDir) * iSpeed;
  proj._GravityScale = 0.0f;
  proj._Radius       = 0.22f;
  proj._DirectDamage = iDamage;
  proj._MaxLifetime  = 5.0f;
  ioWorld.AddComponent<HalProjectileComponent>(ent, proj);
}

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalEnemySystem::FixedTick( float iFixedDt,
                                const HalEnemyDatabase & iDb,
                                const HalMovementConfig & iMoveConfig,
                                const HalDamageSystem & iDamageSys,
                                RTRT::Core::EntityHandle iPlayerEntity,
                                const RTRT::AI::FlowField2D & iFlowField,
                                RTRT::World::EntityWorld & ioWorld,
                                RTRT::Assets::Registry & ioAssets,
                                RTRT::Physics::PhysicsWorld & ioPhysics,
                                HalCombatFeedbackBuffer * ioFeedback )
{
  auto * pool = ioWorld.TryGetPool<HalEnemyComponent>();
  if ( !pool || pool->Empty() )
    return;

  PreloadAssets(iDb, ioAssets);

  Vec3 playerPos(0.0f);
  Vec3 playerCenter(0.0f, 1.0f, 0.0f);
  if ( const auto * player = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity) )
  {
    playerPos    = player->_Position;
    playerCenter = player->_Position + Vec3(0.0f, 0.5f * player->_CurrentHeight, 0.0f);
  }

  // 1. Build zero-allocation SpatialHashGrid over alive ground enemies
  _AgentScratch.clear();
  _AgentIndexMap.clear();
  _DestroyScratch.clear();

  const auto & handles = pool->Handles();
  auto & data          = pool->Data();

  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    const RTRT::Core::EntityHandle ent = handles[i];
    auto * vit   = ioWorld.GetComponent<HalVitalityComponent>(ent);
    auto * tr    = ioWorld.GetTransform(ent);
    auto & enemy = data[i];
    if ( !vit || !tr )
    {
      _DestroyScratch.push_back(ent);
      continue;
    }

    if ( vit->_Dead )
    {
      if ( enemy._State != HalEnemyState::Dead )
      {
        // Overload Zealot chain-explosion! (Shooting it detonates nearby enemies for 90 dmg!)
        if ( ( enemy._Archetype == HalEnemyArchetype::OverloadZealot ) && !enemy._ChainDetonated )
        {
          enemy._ChainDetonated = true;
          const HalEnemyDef & zDef = iDb.GetEnemy(HalEnemyArchetype::OverloadZealot);
          iDamageSys.ApplyRadialSplash(
            ioWorld, ioPhysics, tr->_LocalPos,
            zDef._ChainRadius, zDef._ChainDamage, 10.0f,
            HalDamageType::Explosive, 95.0f, 0.35f,
            iPlayerEntity, iMoveConfig, ioFeedback,
            0.5f * zDef._ChainRadius);
          if ( ioFeedback )
          {
            ioFeedback->PushVfx("Explosion", tr->_LocalPos, Vec3(0.0f, 1.0f, 0.0f), 32u);
            ioFeedback->PushVfx("ExplosionRing", tr->_LocalPos + Vec3(0.0f, 0.15f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), 4u);
            ioFeedback->PushSfx3D("sfx_explosion", tr->_LocalPos, 0.95f, 1.05f);
            float floorY = 0.0f;
            if ( iFlowField.IsValid() )
              iFlowField.SampleFlow(tr->_LocalPos, &floorY, nullptr);
            ioFeedback->PushDecal(Vec3(tr->_LocalPos.x, floorY + 0.02f, tr->_LocalPos.z),
                                  Vec3(0.0f, 1.0f, 0.0f), 1.45f, Vec3(0.85f, 0.80f, 0.75f), 0.92f, HalDecalKind::ScorchCrater);
          }
        }

        // Bronze Minotaur bonus pickup drop
        if ( ( enemy._Archetype == HalEnemyArchetype::BronzeMinotaur ) && !enemy._DropSpawned )
        {
          enemy._DropSpawned = true;
          const RTRT::Core::EntityHandle drop = ioWorld.CreateEntity("HalMinotaurDrop");
          if ( auto * tag = ioWorld.GetTag(drop) )
            tag->_Flags |= RTRT::World::EntityFlag_Transient;
          ioWorld.GetTransform(drop)->_LocalPos = Vec3(tr->_LocalPos.x, 0.75f, tr->_LocalPos.z);
          HalPickupComponent pk;
          pk._PickupId       = "vitality_pill";
          pk._RespawnSeconds = 0.0f;
          pk._Available      = true;
          ioWorld.AddComponent<HalPickupComponent>(drop, pk);
          RTRT::World::RenderableComponent dr;
          dr._Mesh           = _DropMesh;
          dr._Material       = _DropMaterial;
          dr._CastShadow     = false;
          dr._ReceivesDecals = false;
          ioWorld.AddRenderable(drop, dr);
        }

        if ( ioFeedback )
        {
          ioFeedback->_EnemiesKilled += 1u;
          ioFeedback->_ScoreEarned   += enemy._ScoreValue;
        }

        if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
        {
          if ( col->_RuntimeBody.IsValid() )
          {
            ioPhysics.RemoveBody(col->_RuntimeBody);
            col->_RuntimeBody = RTRT::Physics::BodyId{};
          }
        }

        const bool destroyImmediately =
          vit->_Gibbed ||
          ( enemy._Archetype == HalEnemyArchetype::OverloadZealot ) ||
          !enemy._AnimatorEntity.IsValid();

        if ( destroyImmediately )
        {
          _DestroyScratch.push_back(ent);
        }
        else
        {
          enemy._State      = HalEnemyState::Dead;
          enemy._StateTimer = 2.0f;
          SyncEnemyAnimation(enemy, _CachedPrefabs[static_cast<size_t>(enemy._Archetype)], ioWorld);
        }
      }
      else
      {
        enemy._StateTimer -= iFixedDt;
        if ( enemy._StateTimer <= 0.0f )
          _DestroyScratch.push_back(ent);
      }
      continue;
    }

    if ( enemy._Archetype != HalEnemyArchetype::SandGargoyle )
    {
      RTRT::AI::SpatialAgent ag;
      ag._Entity    = ent;
      ag._Position  = tr->_LocalPos;
      ag._Radius    = enemy._Radius;
      ag._GroupMask = 1u;
      _AgentIndexMap.push_back(static_cast<uint32_t>(i));
      _AgentScratch.push_back(ag);
    }
  }

  if ( !_AgentScratch.empty() )
    _SpatialGrid.Rebuild(_AgentScratch);

  // Build quick reverse lookup: pool index -> spatial agent index (optional per-enemy pass)
  std::vector<int32_t> poolToAgent(handles.size(), -1);
  for ( uint32_t ai = 0u; ai < static_cast<uint32_t>(_AgentIndexMap.size()); ++ai )
    poolToAgent[_AgentIndexMap[ai]] = static_cast<int32_t>(ai);

  // 2. Step alive enemy FSMs
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    const RTRT::Core::EntityHandle ent = handles[i];
    auto * vit   = ioWorld.GetComponent<HalVitalityComponent>(ent);
    auto * tr    = ioWorld.GetTransform(ent);
    auto & enemy = data[i];
    if ( !vit || vit->_Dead || !tr )
      continue;

    const HalEnemyDef & def = iDb.GetEnemy(enemy._Archetype);
    enemy._AttackCooldown  = std::max(0.0f, enemy._AttackCooldown - iFixedDt);
    enemy._AttackAnimTimer = std::max(0.0f, enemy._AttackAnimTimer - iFixedDt);

    if ( vit->_StaggerTimer > 0.0f )
    {
      enemy._State = HalEnemyState::Stunned;
      SyncEnemyAnimation(enemy, _CachedPrefabs[static_cast<size_t>(enemy._Archetype)], ioWorld);
      continue;
    }
    if ( enemy._State == HalEnemyState::Stunned )
      enemy._State = HalEnemyState::Approach;

    const Vec3 pos      = tr->_LocalPos;
    const Vec3 toPlayer = playerCenter - pos;
    const Vec3 toPlXZ(toPlayer.x, 0.0f, toPlayer.z);
    const float distXZ  = std::sqrt(toPlXZ.x * toPlXZ.x + toPlXZ.z * toPlXZ.z);
    const Vec3 dirToPlXZ = ( distXZ > 1e-4f ) ? ( toPlXZ / distXZ ) : Vec3(0.0f, 0.0f, -1.0f);

    // Sample FlowField + separation vector for ground units
    Vec3 moveDir = dirToPlXZ;
    float floorY = 0.0f;
    if ( !def._Flying && iFlowField.IsValid() )
    {
      bool walkable = false;
      const Vec3 ff = iFlowField.SampleFlow(pos, &floorY, &walkable);
      if ( walkable && ( ( ff.x * ff.x + ff.z * ff.z ) > 0.01f ) )
        moveDir = glm::normalize(Vec3(ff.x, 0.0f, ff.z));
    }

    Vec3 sep(0.0f);
    const int32_t agentIdx = poolToAgent[i];
    if ( agentIdx >= 0 )
      sep = _SpatialGrid.ComputeSeparation(static_cast<uint32_t>(agentIdx), 1.15f, 8u);

    Vec3 nextPos = pos;

    // ------------------------------------------------------------------------
    // Archetype FSM Logic
    // ------------------------------------------------------------------------
    switch ( enemy._Archetype )
    {
    case HalEnemyArchetype::JackalSwarmer:
    {
      if ( enemy._State == HalEnemyState::Windup )
      {
        enemy._StateTimer -= iFixedDt;
        if ( enemy._StateTimer <= 0.0f )
        {
          if ( distXZ <= def._AttackRange + 0.8f )
            iDamageSys.ApplyDamage(ioWorld, iPlayerEntity, def._Damage, HalDamageType::Melee, 0.0f, pos, -dirToPlXZ, ent, false, 0.0f, ioFeedback, &ioPhysics);
          enemy._AttackCooldown = def._CooldownSec;
          enemy._State          = HalEnemyState::Approach;
        }
      }
      else if ( ( distXZ <= def._AttackRange ) && ( enemy._AttackCooldown <= 0.0f ) )
      {
        enemy._State      = HalEnemyState::Windup;
        enemy._StateTimer = def._WindupSec;
        if ( ioFeedback )
          ioFeedback->PushSfx3D("sfx_jackal_lunge", pos, 0.68f, 0.95f + 0.08f * enemy._StrafeSign);
      }
      else
      {
        const Vec3 steer = moveDir + sep * 1.35f;
        const float sl = std::sqrt(steer.x * steer.x + steer.z * steer.z);
        if ( sl > 1e-4f )
        {
          nextPos.x += ( steer.x / sl ) * def._MoveSpeed * iFixedDt;
          nextPos.z += ( steer.z / sl ) * def._MoveSpeed * iFixedDt;
        }
        nextPos.y = floorY + enemy._HalfHeight;
      }
      tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      break;
    }

    case HalEnemyArchetype::SolarCaster:
    {
      if ( enemy._State == HalEnemyState::Windup )
      {
        enemy._StateTimer -= iFixedDt;
        if ( enemy._StateTimer <= 0.0f )
        {
          const Vec3 muzzle = pos + Vec3(0.0f, 0.45f * enemy._HalfHeight, 0.0f) + dirToPlXZ * ( enemy._Radius + 0.35f );
          const Vec3 baseDir = glm::normalize(playerCenter - muzzle);
          const Vec3 right = glm::normalize(glm::cross(baseDir, Vec3(0.0f, 1.0f, 0.0f)));
          for ( uint32_t b = 0u; b < def._BurstCount; ++b )
          {
            const float spread = ( def._BurstCount > 1u ) ? ( ( static_cast<float>(b) - 0.5f ) * 0.08f ) : 0.0f;
            SpawnEnemyProjectile(ent, muzzle, baseDir + right * spread, def._ProjectileSpeed, def._Damage, def._Color, ioWorld, ioAssets);
          }
          if ( ioFeedback )
            ioFeedback->PushSfx3D("sfx_enemy_fire", pos, 0.45f, 1.0f);
          enemy._AttackAnimTimer = 0.50f;
          enemy._AttackCooldown  = def._CooldownSec;
          enemy._State           = HalEnemyState::Approach;
        }
      }
      else
      {
        Vec3 steer = sep * 1.1f;
        if ( distXZ > def._PreferredMaxRange )
          steer += moveDir;
        else if ( distXZ < def._PreferredMinRange )
          steer -= dirToPlXZ * 0.7f;
        else
          steer += Vec3(-dirToPlXZ.z, 0.0f, dirToPlXZ.x) * enemy._StrafeSign * 0.65f;

        const float sl = std::sqrt(steer.x * steer.x + steer.z * steer.z);
        if ( sl > 1e-4f )
        {
          nextPos.x += ( steer.x / sl ) * def._MoveSpeed * iFixedDt;
          nextPos.z += ( steer.z / sl ) * def._MoveSpeed * iFixedDt;
        }
        nextPos.y = floorY + enemy._HalfHeight;

        if ( ( distXZ <= def._AttackRange ) && ( enemy._AttackCooldown <= 0.0f ) )
        {
          enemy._State      = HalEnemyState::Windup;
          enemy._StateTimer = def._WindupSec;
          if ( ioFeedback )
            ioFeedback->PushSfx3D("sfx_caster_windup", pos, 0.62f, 1.0f);
        }
      }
      tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      break;
    }

    case HalEnemyArchetype::OverloadZealot:
    {
      enemy._ScreamTimer -= iFixedDt;
      if ( ( enemy._ScreamTimer <= 0.0f ) && ioFeedback && ( distXZ < 55.0f ) )
      {
        ioFeedback->PushSfx3D("sfx_zealot_scream", pos, 0.45f, 0.96f + 0.08f * enemy._StrafeSign);
        enemy._ScreamTimer = 1.9f;
      }

      if ( distXZ <= def._AttackRange )
      {
        enemy._ChainDetonated = true;
        vit->_Dead = true;
        iDamageSys.ApplyDamage(ioWorld, iPlayerEntity, def._Damage, HalDamageType::Explosive, 0.0f, pos, -dirToPlXZ, ent, false, 0.0f, ioFeedback, &ioPhysics);
        iDamageSys.ApplyRadialSplash(
          ioWorld, ioPhysics, pos,
          def._ChainRadius, def._ChainDamage, 6.0f,
          HalDamageType::Explosive, 95.0f, 0.0f,
          iPlayerEntity, iMoveConfig, ioFeedback,
          0.5f * def._ChainRadius);
        if ( ioFeedback )
        {
          ioFeedback->PushVfx("Explosion", pos, Vec3(0.0f, 1.0f, 0.0f), 32u);
          ioFeedback->PushVfx("ExplosionRing", pos + Vec3(0.0f, 0.15f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), 4u);
          ioFeedback->PushSfx3D("sfx_explosion", pos, 0.95f, 1.0f);
          ioFeedback->PushDecal(Vec3(pos.x, floorY + 0.02f, pos.z),
                                Vec3(0.0f, 1.0f, 0.0f), 1.45f, Vec3(0.85f, 0.80f, 0.75f), 0.92f, HalDecalKind::ScorchCrater);
        }
        continue;
      }

      const Vec3 steer = moveDir + sep * 1.2f;
      const float sl = std::sqrt(steer.x * steer.x + steer.z * steer.z);
      if ( sl > 1e-4f )
      {
        nextPos.x += ( steer.x / sl ) * def._MoveSpeed * iFixedDt;
        nextPos.z += ( steer.z / sl ) * def._MoveSpeed * iFixedDt;
      }
      nextPos.y = floorY + enemy._HalfHeight;
      tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      break;
    }

    case HalEnemyArchetype::BronzeMinotaur:
    {
      if ( enemy._State == HalEnemyState::Windup )
      {
        enemy._StateTimer -= iFixedDt;
        if ( enemy._StateTimer <= 0.0f )
        {
          enemy._ChargeDir  = dirToPlXZ;
          enemy._StateTimer = 1.65f;
          enemy._State      = HalEnemyState::Charge;
        }
        tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      }
      else if ( enemy._State == HalEnemyState::Charge )
      {
        enemy._StateTimer -= iFixedDt;
        const float step = def._ChargeSpeed * iFixedDt;

        // Check static pillar/wall slam -> Recover pause
        RTRT::Physics::RaycastHit wallHit;
        if ( ioPhysics.Raycast(pos, enemy._ChargeDir, step + enemy._Radius, wallHit,
                               RTRT::Physics::LayerBit(RTRT::Physics::CollisionLayer::StaticWorld)) )
        {
          enemy._State      = HalEnemyState::Recover;
          enemy._StateTimer = def._RecoverSec;
          if ( ioFeedback )
          {
            ioFeedback->PushSfx3D("sfx_boss_shockwave", pos, 0.82f, 1.08f);
            ioFeedback->PushVfx("ImpactSparks", wallHit._Position, wallHit._Normal, 14u);
          }
        }
        else
        {
          nextPos.x += enemy._ChargeDir.x * step;
          nextPos.z += enemy._ChargeDir.z * step;
          nextPos.y  = floorY + enemy._HalfHeight;

          if ( distXZ <= std::max(2.35f, enemy._Radius + 1.45f) )
          {
            iDamageSys.ApplyDamage(ioWorld, iPlayerEntity, def._Damage, HalDamageType::Melee, 0.0f, pos, -dirToPlXZ, ent, false, 0.0f, ioFeedback, &ioPhysics);
            if ( auto * pl = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity) )
              pl->_PendingImpulse += enemy._ChargeDir * 10.0f + Vec3(0.0f, 4.5f, 0.0f);
            if ( ioFeedback )
              ioFeedback->PushSfx3D("sfx_boss_shockwave", pos, 0.82f, 1.08f);
            enemy._State          = HalEnemyState::Recover;
            enemy._StateTimer     = def._RecoverSec;
            enemy._AttackCooldown = def._CooldownSec;
          }
          else if ( enemy._StateTimer <= 0.0f )
          {
            enemy._State          = HalEnemyState::Recover;
            enemy._StateTimer     = def._RecoverSec;
            enemy._AttackCooldown = def._CooldownSec;
          }
        }
        tr->_LocalRot = YawOnlyQuat(enemy._ChargeDir);
      }
      else if ( enemy._State == HalEnemyState::Recover )
      {
        enemy._StateTimer -= iFixedDt;
        if ( enemy._StateTimer <= 0.0f )
        {
          enemy._AttackCooldown = def._CooldownSec;
          enemy._State          = HalEnemyState::Approach;
        }
      }
      else
      {
        const Vec3 steer = moveDir + sep * 0.9f;
        const float sl = std::sqrt(steer.x * steer.x + steer.z * steer.z);
        if ( sl > 1e-4f )
        {
          nextPos.x += ( steer.x / sl ) * def._MoveSpeed * iFixedDt;
          nextPos.z += ( steer.z / sl ) * def._MoveSpeed * iFixedDt;
        }
        nextPos.y = floorY + enemy._HalfHeight;

        if ( ( distXZ >= def._PreferredMinRange ) && ( distXZ <= def._PreferredMaxRange ) && ( enemy._AttackCooldown <= 0.0f ) )
        {
          RTRT::Physics::RaycastHit losHit;
          if ( !ioPhysics.Raycast(pos, dirToPlXZ, distXZ - 1.0f, losHit,
                                  RTRT::Physics::LayerBit(RTRT::Physics::CollisionLayer::StaticWorld)) )
          {
            enemy._State      = HalEnemyState::Windup;
            enemy._StateTimer = def._WindupSec;
            if ( ioFeedback )
              ioFeedback->PushSfx3D("sfx_minotaur_roar", pos, 0.85f, 0.95f);
          }
        }
        tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      }
      break;
    }

    case HalEnemyArchetype::SandGargoyle:
    {
      if ( auto * fly = ioWorld.GetComponent<HalFlyingComponent>(ent) )
      {
        enemy._ScreamTimer -= iFixedDt;
        if ( ( enemy._ScreamTimer <= 0.0f ) && ( distXZ < 65.0f ) )
        {
          if ( ioFeedback )
            ioFeedback->PushSfx3D("sfx_gargoyle_screech", pos, 0.68f, 0.96f + 0.08f * fly->_OrbitDirection);
          enemy._ScreamTimer = 5.5f;
        }

        fly->_OrbitAngle += fly->_OrbitDirection * ( def._MoveSpeed / std::max(8.0f, fly->_OrbitRadius) ) * iFixedDt;
        const Vec3 targetOrbit(
          playerPos.x + std::cos(fly->_OrbitAngle) * fly->_OrbitRadius,
          fly->_CruiseAltitude + std::sin(fly->_OrbitAngle * 2.0f) * 1.4f,
          playerPos.z + std::sin(fly->_OrbitAngle) * fly->_OrbitRadius);
        const Vec3 toOrbit = targetOrbit - pos;
        const float dO = glm::length(toOrbit);
        if ( dO > 0.25f )
          nextPos = pos + ( toOrbit / dO ) * std::min(dO, def._MoveSpeed * iFixedDt);

        if ( ( distXZ <= def._AttackRange ) && ( enemy._AttackCooldown <= 0.0f ) )
        {
          const Vec3 baseDir = glm::normalize(playerCenter - pos);
          const Vec3 right = glm::normalize(glm::cross(baseDir, Vec3(0.0f, 1.0f, 0.0f)));
          SpawnEnemyProjectile(ent, pos + baseDir * 0.8f, baseDir - right * 0.05f, def._ProjectileSpeed, def._Damage, def._Color, ioWorld, ioAssets);
          SpawnEnemyProjectile(ent, pos + baseDir * 0.8f, baseDir + right * 0.05f, def._ProjectileSpeed, def._Damage, def._Color, ioWorld, ioAssets);
          if ( ioFeedback )
            ioFeedback->PushSfx3D("sfx_enemy_fire", pos, 0.42f, 1.25f);
          enemy._AttackCooldown = def._CooldownSec;
        }
        tr->_LocalRot = YawOnlyQuat(dirToPlXZ);
      }
      break;
    }

    default:
      break;
    }

    SyncEnemyAnimation(enemy, _CachedPrefabs[static_cast<size_t>(enemy._Archetype)], ioWorld);

    // Clamp to arena interior bounds so crowd separation never pushes agents outside walls
    if ( iFlowField.IsValid() )
    {
      const Vec2 lo = iFlowField.GetOriginXZ();
      const Vec2 hi = lo + Vec2(iFlowField.GetWidth(), iFlowField.GetHeight()) * iFlowField.GetCellSize();
      const float margin = std::min(2.0f, 0.5f * std::min(hi.x - lo.x, hi.y - lo.y));
      nextPos.x = std::clamp(nextPos.x, lo.x + margin, hi.x - margin);
      nextPos.z = std::clamp(nextPos.z, lo.y + margin, hi.y - margin);
    }
    else
    {
      nextPos.x = std::clamp(nextPos.x, -56.0f, 56.0f);
      nextPos.z = std::clamp(nextPos.z, -56.0f, 56.0f);
    }

    tr->_LocalPos = nextPos;
    ioWorld.MarkTransformDirty(ent);

    if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
    {
      if ( col->_RuntimeBody.IsValid() )
        ioPhysics.SetBodyTransform(col->_RuntimeBody, nextPos, tr->_LocalRot, false);
    }
  }

  for ( RTRT::Core::EntityHandle ent : _DestroyScratch )
  {
    if ( ioWorld.IsAlive(ent) )
      ioWorld.DestroyEntity(ent);
  }
}

} // namespace Hal
