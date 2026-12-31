#include "Combat/HalProjectileSystem.h"
#include "Core/HalTypes.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Hal
{

namespace
{

Vec4 LookDirToQuat( const Vec3 & iDir )
{
  const float len = glm::length(iDir);
  if ( len < 1e-5f )
    return Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  const Vec3 fwd = iDir / len;
  const Vec3 upRef = ( std::fabs(fwd.y) > 0.96f ) ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 right = glm::normalize(glm::cross(fwd, upRef));
  const Vec3 up    = glm::normalize(glm::cross(right, fwd));
  glm::mat3 m(1.0f);
  m[0] = right;
  m[1] = up;
  m[2] = -fwd;
  const glm::quat q = glm::normalize(glm::quat_cast(m));
  return Vec4(q.x, q.y, q.z, q.w);
}

} // namespace

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalProjectileSystem::FixedTick( float iFixedDt,
                                     const HalMovementConfig & iMoveConfig,
                                     const HalDamageSystem & iDamageSys,
                                     RTRT::World::EntityWorld & ioWorld,
                                     RTRT::Physics::PhysicsWorld & ioPhysics,
                                     HalCombatFeedbackBuffer * ioFeedback ) const
{
  auto * pool = ioWorld.TryGetPool<HalProjectileComponent>();
  if ( !pool || pool->Empty() )
    return;

  std::vector<RTRT::Core::EntityHandle> toDestroy;
  const std::vector<RTRT::Core::EntityHandle> handles = pool->Handles();

  for ( RTRT::Core::EntityHandle ent : handles )
  {
    auto * proj = ioWorld.GetComponent<HalProjectileComponent>(ent);
    auto * tr   = ioWorld.GetTransform(ent);
    if ( !proj || !tr || proj->_Detonated )
    {
      toDestroy.push_back(ent);
      continue;
    }

    proj->_Age += iFixedDt;
    proj->_Velocity.y -= iMoveConfig._Gravity * proj->_GravityScale * iFixedDt;

    Vec3 pos = tr->_LocalPos;
    const float speed = glm::length(proj->_Velocity);
    const float stepDist = speed * iFixedDt;

    auto detonate = [&]( const Vec3 & iPos, const Vec3 & iNormal, RTRT::Core::EntityHandle iDirectTarget ) {
      proj->_Detonated = true;

      if ( ( proj->_DirectDamage > 0.0f ) && iDirectTarget.IsValid() && ioWorld.IsAlive(iDirectTarget) )
      {
        iDamageSys.ApplyDamage(
          ioWorld, iDirectTarget, proj->_DirectDamage, proj->_DamageType,
          95.0f, iPos, iNormal, proj->_Owner,
          iDirectTarget == proj->_Owner, proj->_SelfDamageScale, ioFeedback, &ioPhysics);
      }

      if ( proj->_SplashRadius > 0.0f )
      {
        iDamageSys.ApplyRadialSplash(
          ioWorld, ioPhysics, iPos + iNormal * 0.15f,
          proj->_SplashRadius, proj->_SplashDamage, proj->_SplashImpulse,
          proj->_DamageType, 95.0f, proj->_SelfDamageScale,
          proj->_Owner, iMoveConfig, ioFeedback);

        if ( ioFeedback )
        {
          ioFeedback->PushVfx("Explosion", iPos + iNormal * 0.15f, iNormal, 38u);
          ioFeedback->PushVfx("ExplosionRing", iPos + iNormal * 0.25f, iNormal, 4u);
          ioFeedback->PushSfx3D("sfx_explosion", iPos, 1.0f, 0.95f);
          ioFeedback->PushDecal(iPos, iNormal, 1.35f, Vec3(0.85f, 0.80f, 0.75f), 0.92f, HalDecalKind::ScorchCrater);
        }
      }
      toDestroy.push_back(ent);
    };

    if ( proj->_Age >= proj->_MaxLifetime )
    {
      if ( proj->_SplashRadius > 0.0f )
        detonate(pos, Vec3(0.0f, 1.0f, 0.0f), RTRT::Core::EntityHandle::Invalid());
      else
        toDestroy.push_back(ent);
      continue;
    }

    if ( stepDist > 1e-4f )
    {
      const Vec3 dir = proj->_Velocity / speed;
      const RTRT::Core::EntityHandle ignore = proj->_LastPiercedEntity.IsValid()
        ? proj->_LastPiercedEntity
        : proj->_Owner;

      RTRT::Physics::RaycastHit hit;
      if ( ioPhysics.SweepSphere(pos, dir, stepDist, proj->_Radius, hit, RTRT::Physics::kCollisionMaskCombatQuery, ignore) )
      {
        bool hitAliveVital = false;
        bool sameTeamHit   = false;
        if ( hit._Entity.IsValid() && ioWorld.IsAlive(hit._Entity) )
        {
          if ( auto * vit = ioWorld.GetComponent<HalVitalityComponent>(hit._Entity) )
          {
            hitAliveVital = !vit->_Dead;
            sameTeamHit   = ( vit->_Team == proj->_Team );
          }
        }

        // Ignore dead hitboxes or friendly-fire enemy projectiles cleanly
        if ( ( hit._Entity.IsValid() && ioWorld.HasComponent<HalVitalityComponent>(hit._Entity) && !hitAliveVital ) ||
             ( ( proj->_Team == HalTeam::Enemy ) && sameTeamHit ) )
        {
          pos += dir * stepDist;
          proj->_LastPiercedEntity = hit._Entity;
        }
        // Bounce grenades reflect off StaticWorld surfaces
        else if ( ( proj->_MaxBounces > 0u ) && !hitAliveVital && ( proj->_BounceCount < proj->_MaxBounces ) )
        {
          const Vec3 n = glm::normalize(hit._Normal);
          const float vn = glm::dot(proj->_Velocity, n);
          if ( vn < 0.0f )
            proj->_Velocity -= ( 1.0f + proj->_BounceRestitution ) * vn * n;
          proj->_Velocity *= 0.88f;
          ++proj->_BounceCount;
          pos = hit._Position + n * ( proj->_Radius + 0.03f );
          if ( ioFeedback )
            ioFeedback->PushSfx3D("sfx_grenade_bounce", pos, 0.55f, 1.0f + 0.08f * static_cast<float>(proj->_BounceCount));
        }
        // Piercing plasma/laser bolts pierce light targets
        else if ( ( proj->_MaxPierces > 0u ) && hitAliveVital && ( proj->_PierceCount < proj->_MaxPierces ) )
        {
          iDamageSys.ApplyDamage(
            ioWorld, hit._Entity, proj->_DirectDamage, proj->_DamageType,
            28.0f, hit._Position, hit._Normal, proj->_Owner, false, 0.0f, ioFeedback, &ioPhysics);
          if ( ioFeedback )
            ioFeedback->PushVfx("ImpactSparks", hit._Position, hit._Normal, 6u);
          ++proj->_PierceCount;
          proj->_LastPiercedEntity = hit._Entity;
          pos = hit._Position + dir * ( proj->_Radius + 0.16f );
        }
        else if ( proj->_SplashRadius > 0.0f )
        {
          detonate(hit._Position, hit._Normal, hitAliveVital ? hit._Entity : RTRT::Core::EntityHandle::Invalid());
          continue;
        }
        else
        {
          if ( hitAliveVital )
          {
            iDamageSys.ApplyDamage(
              ioWorld, hit._Entity, proj->_DirectDamage, proj->_DamageType,
              28.0f, hit._Position, hit._Normal, proj->_Owner, false, 0.0f, ioFeedback, &ioPhysics);
          }
          if ( ioFeedback )
          {
            ioFeedback->PushVfx("ImpactSparks", hit._Position, hit._Normal, 8u);
            if ( !hitAliveVital )
              ioFeedback->PushDecal(hit._Position, hit._Normal, 0.10f, Vec3(0.04f, 0.10f, 0.14f), 0.9f);
          }
          toDestroy.push_back(ent);
          continue;
        }
      }
      else
      {
        pos += dir * stepDist;
      }

      tr->_LocalPos = pos;
      tr->_LocalRot = LookDirToQuat(proj->_Velocity);
      ioWorld.MarkTransformDirty(ent);

      if ( ioFeedback && ( proj->_WeaponId == HalWeaponId::RocketLauncher ) )
        ioFeedback->PushVfx("MuzzleFlash", pos - dir * 0.35f, -dir, 1u);
    }
  }

  for ( RTRT::Core::EntityHandle ent : toDestroy )
  {
    if ( ioWorld.IsAlive(ent) )
      ioWorld.DestroyEntity(ent);
  }
}

} // namespace Hal
