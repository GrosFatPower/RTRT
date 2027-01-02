#include "Combat/HalDamageSystem.h"
#include "Player/HalPlayerController.h"

#include <RTRT/Physics/PhysicsComponents.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// ApplyDamage (66% flat armor absorption, stagger, overkill gibbing)
// ----------------------------------------------------------------------------
HalDamageResult HalDamageSystem::ApplyDamage( RTRT::World::EntityWorld & ioWorld,
                                              RTRT::Core::EntityHandle iTarget,
                                              float iRawDamage,
                                              HalDamageType iType,
                                              float iStaggerForce,
                                              const Vec3 & iHitPos,
                                              const Vec3 & iHitNormal,
                                              RTRT::Core::EntityHandle iInstigator,
                                              bool iIsSelfDamage,
                                              float iSelfDamageScale,
                                              HalCombatFeedbackBuffer * ioFeedback,
                                              RTRT::Physics::PhysicsWorld * ioPhysics ) const
{
  HalDamageResult res;
  if ( !iTarget.IsValid() || !ioWorld.IsAlive(iTarget) || ( iRawDamage <= 0.0f ) )
    return res;

  HalVitalityComponent * vit = ioWorld.GetComponent<HalVitalityComponent>(iTarget);
  if ( !vit || vit->_Dead )
    return res;

  float dmg = iRawDamage;
  if ( iIsSelfDamage )
    dmg *= std::max(0.0f, iSelfDamageScale);
  if ( dmg <= 0.0f )
    return res;

  // Flat 66% armor absorption: ArmorDamage = ceil(D * 0.66), HealthDamage = D - min(Armor, ArmorDamage)
  float armorDmg  = 0.0f;
  float healthDmg = dmg;
  if ( vit->_Armor > 0.0f )
  {
    const float desiredArmorDmg = std::ceil(dmg * std::clamp(vit->_ArmorAbsorption, 0.0f, 1.0f));
    armorDmg  = std::min(vit->_Armor, desiredArmorDmg);
    healthDmg = std::max(0.0f, dmg - armorDmg);
    vit->_Armor = std::max(0.0f, vit->_Armor - armorDmg);
  }
  vit->_Health -= healthDmg;

  res._Applied      = true;
  res._TotalDamage  = dmg;
  res._ArmorDamage  = armorDmg;
  res._HealthDamage = healthDmg;

  // Stagger accumulation & cooldown gating
  if ( ( iStaggerForce > 0.0f ) && ( vit->_StaggerCooldown <= 0.0f ) && ( vit->_Health > 0.0f ) )
  {
    vit->_StaggerAccum += iStaggerForce;
    if ( vit->_StaggerAccum >= vit->_StaggerThreshold )
    {
      vit->_StaggerTimer    = 0.35f;
      vit->_StaggerCooldown = 1.00f;
      vit->_StaggerAccum    = 0.0f;
      res._Staggered        = true;
    }
  }

  // Death & Overkill Gibbing
  if ( vit->_Health <= 0.0f )
  {
    vit->_Dead = true;
    res._Killed = true;

    const float gibThreshold = -vit->_MaxHealth * std::max(0.0f, vit->_OverkillGibRatio);
    if ( ( vit->_Health <= gibThreshold ) || ( iType == HalDamageType::Explosive ) )
    {
      vit->_Gibbed = true;
      res._Gibbed  = true;
      if ( ioFeedback )
      {
        ioFeedback->PushVfx("GibBurst", iHitPos, glm::length(iHitNormal) > 0.1f ? iHitNormal : Vec3(0.0f, 1.0f, 0.0f), 14u);
        ioFeedback->PushSfx3D("sfx_gib", iHitPos, 0.90f, 1.0f);
      }
    }

    if ( auto * rend = ioWorld.GetRenderable(iTarget) )
    {
      rend->_Visible = false;
      ioWorld.MarkRenderableDirty(iTarget);
    }

    // Remove Jolt hitbox immediately so subsequent shots pass through cleanly.
    if ( ioPhysics )
    {
      if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(iTarget) )
      {
        if ( col->_RuntimeBody.IsValid() )
        {
          ioPhysics->RemoveBody(col->_RuntimeBody);
          col->_RuntimeBody = RTRT::Physics::BodyId{};
        }
        col->_Dirty = false;
      }
    }
  }

  // Update Firing Range target dummy telemetry
  if ( auto * dummy = ioWorld.GetComponent<HalTargetDummyComponent>(iTarget) )
  {
    if ( !dummy->_HasBasePos )
    {
      if ( const auto * tr = ioWorld.GetTransform(iTarget) )
      {
        dummy->_BasePos    = Vec3(tr->_WorldMatrix[3]);
        dummy->_HasBasePos = true;
      }
    }

    dummy->_DpsAccumDamage += dmg;
    dummy->_DpsWindowTimer  = 2.5f;
    dummy->_LastHitDamage   = dmg;
    dummy->_LastHitAge      = 0.0f;
    dummy->_LastHitStaggered = res._Staggered;
    if ( res._Killed )
    {
      dummy->_LastHitGibbed = res._Gibbed;
      dummy->_RespawnTimer  = dummy->_RespawnDelaySec;
    }
  }

  // Player damage feedback vs hit/kill confirm
  if ( ioFeedback )
  {
    if ( ioWorld.HasComponent<HalPlayerComponent>(iTarget) )
    {
      ioFeedback->_PlayerDamageTaken += dmg;
      if ( !iIsSelfDamage )
      {
        ioFeedback->_LastDamageOrigin = iHitPos;
        if ( iInstigator.IsValid() && ioWorld.IsAlive(iInstigator) )
        {
          if ( const auto * source = ioWorld.GetTransform(iInstigator) )
            ioFeedback->_LastDamageOrigin = Vec3(source->_WorldMatrix[3]);
        }
        ioFeedback->_HasDamageOrigin  = true;
      }
    }
    else if ( iTarget != iInstigator )
    {
      ioFeedback->_HitConfirmed = true;
      if ( res._Killed )
        ioFeedback->_KillConfirmed = true;
      if ( res._Gibbed )
        ioFeedback->_GibConfirmed = true;
    }
  }

  return res;
}

// ----------------------------------------------------------------------------
// ApplyRadialSplash (OverlapSphere + StaticWorld LOS check + Rocket-Jump impulse)
// ----------------------------------------------------------------------------
uint32_t HalDamageSystem::ApplyRadialSplash( RTRT::World::EntityWorld & ioWorld,
                                             RTRT::Physics::PhysicsWorld & ioPhysics,
                                             const Vec3 & iCenter,
                                             float iRadius,
                                             float iMaxDamage,
                                             float iBaseImpulse,
                                             HalDamageType iType,
                                             float iStaggerForce,
                                             float iSelfDamageScale,
                                             RTRT::Core::EntityHandle iInstigator,
                                             const HalMovementConfig & iMoveConfig,
                                             HalCombatFeedbackBuffer * ioFeedback,
                                             float iInnerFullDamageRadius ) const
{
  const float safeRadius = std::max(0.1f, iRadius);
  std::vector<RTRT::Core::EntityHandle> entities;
  ioPhysics.OverlapSphere(
    iCenter,
    safeRadius,
    entities,
    RTRT::Physics::LayerBit(RTRT::Physics::CollisionLayer::Character) |
    RTRT::Physics::LayerBit(RTRT::Physics::CollisionLayer::KinematicHitbox));

  // Ensure instigator player can always rocket-jump smoothly even if overlap misses an inner body edge.
  if ( iInstigator.IsValid() && ioWorld.HasComponent<HalPlayerComponent>(iInstigator) )
  {
    if ( std::find(entities.begin(), entities.end(), iInstigator) == entities.end() )
      entities.push_back(iInstigator);
  }

  uint32_t hitsApplied = 0u;
  HalPlayerController playerCtrl;

  for ( RTRT::Core::EntityHandle target : entities )
  {
    if ( !target.IsValid() || !ioWorld.IsAlive(target) )
      continue;

    const bool isPlayer = ioWorld.HasComponent<HalPlayerComponent>(target);
    const bool isSelf   = ( target == iInstigator );

    Vec3 targetCenter = iCenter;
    if ( const auto * player = ioWorld.GetComponent<HalPlayerComponent>(target) )
    {
      targetCenter = player->_Position + Vec3(0.0f, 0.5f * player->_CurrentHeight, 0.0f);
    }
    else if ( const auto * tr = ioWorld.GetTransform(target) )
    {
      targetCenter = Vec3(tr->_WorldMatrix[3]);
    }

    const Vec3 delta = targetCenter - iCenter;
    const float dist = glm::length(delta);
    if ( dist >= safeRadius )
      continue;

    // StaticWorld LOS check prevents splash leaking cleanly through thick concrete walls.
    if ( dist > 0.25f )
    {
      RTRT::Physics::RaycastHit losHit;
      const Vec3 dir = delta / dist;
      if ( ioPhysics.Raycast(
             iCenter,
             dir,
             dist - 0.15f,
             losHit,
             RTRT::Physics::LayerBit(RTRT::Physics::CollisionLayer::StaticWorld),
             target) )
      {
        continue;
      }
    }

    float falloff = 1.0f;
    if ( dist > iInnerFullDamageRadius )
    {
      const float outerSpan = std::max(0.01f, safeRadius - iInnerFullDamageRadius);
      falloff = std::clamp(1.0f - ( dist - iInnerFullDamageRadius ) / outerSpan, 0.0f, 1.0f);
    }
    if ( falloff <= 0.0f )
      continue;

    // Rocket-jump / self-knockback impulse
    if ( isPlayer && ( iBaseImpulse > 0.0f ) )
    {
      if ( auto * player = ioWorld.GetComponent<HalPlayerComponent>(target) )
        playerCtrl.ApplyExplosionImpulse(*player, iCenter, safeRadius, iBaseImpulse, iMoveConfig);
    }

    const Vec3 normal = ( dist > 1e-4f ) ? ( delta / dist ) : Vec3(0.0f, 1.0f, 0.0f);
    const HalDamageResult dmgRes = ApplyDamage(
      ioWorld,
      target,
      iMaxDamage * falloff,
      iType,
      iStaggerForce * falloff,
      targetCenter,
      normal,
      iInstigator,
      isSelf,
      iSelfDamageScale,
      ioFeedback,
      &ioPhysics);

    if ( dmgRes._Applied )
    {
      if ( ioFeedback && isPlayer && !isSelf )
        ioFeedback->_LastDamageOrigin = iCenter;
      ++hitsApplied;
    }
  }

  return hitsApplied;
}

// ----------------------------------------------------------------------------
// TickVitalityAndDummies
// ----------------------------------------------------------------------------
void HalDamageSystem::TickVitalityAndDummies( float iFixedDt,
                                              RTRT::World::EntityWorld & ioWorld,
                                              RTRT::Physics::PhysicsWorld * ioPhysics ) const
{
  if ( auto * vitPool = ioWorld.TryGetPool<HalVitalityComponent>() )
  {
    auto & data = vitPool->Data();
    for ( size_t i = 0u; i < data.size(); ++i )
    {
      HalVitalityComponent & vit = data[i];
      if ( vit._StaggerTimer > 0.0f )
        vit._StaggerTimer = std::max(0.0f, vit._StaggerTimer - iFixedDt);
      if ( vit._StaggerCooldown > 0.0f )
        vit._StaggerCooldown = std::max(0.0f, vit._StaggerCooldown - iFixedDt);
      if ( vit._StaggerAccum > 0.0f )
        vit._StaggerAccum = std::max(0.0f, vit._StaggerAccum - 35.0f * iFixedDt);
    }
  }

  if ( auto * dummyPool = ioWorld.TryGetPool<HalTargetDummyComponent>() )
  {
    const auto & handles = dummyPool->Handles();
    auto & data          = dummyPool->Data();
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const RTRT::Core::EntityHandle ent = handles[i];
      HalTargetDummyComponent & dummy    = data[i];

      dummy._LastHitAge = std::min(99.0f, dummy._LastHitAge + iFixedDt);
      if ( dummy._DpsWindowTimer > 0.0f )
      {
        dummy._DpsWindowTimer = std::max(0.0f, dummy._DpsWindowTimer - iFixedDt);
        const float elapsed = std::max(0.25f, 2.5f - dummy._DpsWindowTimer);
        dummy._DisplayDps = dummy._DpsAccumDamage / elapsed;
        if ( dummy._DpsWindowTimer <= 0.0f )
          dummy._DpsAccumDamage = 0.0f;
      }
      else
      {
        dummy._DisplayDps = 0.0f;
      }

      if ( auto * vit = ioWorld.GetComponent<HalVitalityComponent>(ent) )
      {
        if ( vit->_Dead )
        {
          if ( ioPhysics )
          {
            if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
            {
              if ( col->_RuntimeBody.IsValid() )
              {
                ioPhysics->RemoveBody(col->_RuntimeBody);
                col->_RuntimeBody = RTRT::Physics::BodyId{};
                col->_Dirty       = false;
              }
            }
          }

          dummy._RespawnTimer -= iFixedDt;
          if ( dummy._RespawnTimer <= 0.0f )
          {
            vit->_Health       = dummy._BaseHealth;
            vit->_Armor        = dummy._BaseArmor;
            vit->_Dead         = false;
            vit->_Gibbed       = false;
            vit->_StaggerAccum = 0.0f;
            vit->_StaggerTimer = 0.0f;

            dummy._LastHitGibbed    = false;
            dummy._LastHitStaggered = false;

            if ( auto * rend = ioWorld.GetRenderable(ent) )
            {
              rend->_Visible = true;
              ioWorld.MarkRenderableDirty(ent);
            }

            if ( ioPhysics )
            {
              if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
              {
                if ( !col->_RuntimeBody.IsValid() )
                {
                  Vec3 pos = dummy._BasePos;
                  Vec4 rot(0.0f, 0.0f, 0.0f, 1.0f);
                  if ( const auto * tr = ioWorld.GetTransform(ent) )
                  {
                    pos = Vec3(tr->_WorldMatrix[3]) + col->_LocalOffset;
                    rot = tr->_LocalRot;
                  }
                  RTRT::Physics::BodyDesc desc;
                  desc._MotionType  = col->_MotionType;
                  desc._ShapeType   = col->_ShapeType;
                  desc._Layer       = col->_Layer;
                  desc._IsSensor    = col->_IsTrigger;
                  desc._Position    = pos;
                  desc._Rotation    = rot;
                  desc._HalfExtents = col->_HalfExtents;
                  desc._Radius      = col->_Radius;
                  desc._HalfHeight  = col->_HalfHeight;
                  desc._Friction    = col->_Friction;
                  desc._Restitution = col->_Restitution;
                  desc._Entity      = ent;
                  col->_RuntimeBody = ioPhysics->AddBody(desc);
                  col->_Dirty       = false;
                }
              }
            }
          }
        }
      }
    }
  }
}

} // namespace Hal
