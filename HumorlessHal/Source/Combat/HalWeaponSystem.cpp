#include "Combat/HalWeaponSystem.h"
#include "Combat/HalProjectileSystem.h"

#include <RTRT/Assets/GreyboxPrimitives.h>

#include <algorithm>
#include <cmath>

namespace Hal
{

namespace
{

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

} // namespace

// ----------------------------------------------------------------------------
void HalWeaponSystem::PrepareRocketVisual( const RTRT::World::RenderableComponent * iRound,
                                           RTRT::Assets::Registry & ioAssets )
{
  constexpr const char * key = "Hal/RocketProjectile";
  _RocketMesh = ioAssets.FindMesh(key);
  _RocketMaterial = RTRT::Core::MaterialHandle::Invalid();
  if ( !iRound )
    return;
  _RocketMaterial = iRound->_Material;
  if ( _RocketMesh.IsValid() )
    return;
  const auto * source = ioAssets.GetMesh(iRound->_Mesh);
  if ( !source )
    return;

  // The round is rigid in the bind pose. Center it and convert +Z centimeters
  // to the projectile's -Z forward axis at the launcher's 0.92 scale.
  RTRT::Assets::Mesh rocket;
  rocket._Name = key;
  rocket._SourcePath = source->_SourcePath;
  rocket._Indices = source->_Indices;
  rocket._UVs = source->_UVs;
  const Vec3 center = 0.5f * (source->_LocalBounds._Low + source->_LocalBounds._High);
  const Vec3 turn(-1.0f, 1.0f, -1.0f);
  for ( const Vec3 & v : source->_Vertices )
    rocket._Vertices.push_back((v - center) * turn * 0.0092f);
  for ( const Vec3 & n : source->_Normals )
    rocket._Normals.push_back(n * turn);
  rocket.ComputeBounds();
  _RocketMesh = ioAssets.AddMesh(std::move(rocket), key);
}

// ----------------------------------------------------------------------------
// Inventory Helpers
// ----------------------------------------------------------------------------
void HalWeaponSystem::GrantAllWeaponsAndAmmo( HalWeaponInventoryComponent & ioInv,
                                              const HalCombatDatabase & iDb ) const
{
  ioInv._UnlockedMask = kAllWeaponsMask;
  for ( size_t p = 1u; p < static_cast<size_t>(HalAmmoPool::Count); ++p )
    ioInv._Ammo[p] = iDb.GetAmmoMax(static_cast<HalAmmoPool>(p));
}

void HalWeaponSystem::GrantWeaponWithAmmo( HalWeaponInventoryComponent & ioInv,
                                           HalWeaponId iId,
                                           int32_t iAmmoAmount,
                                           const HalCombatDatabase & iDb ) const
{
  ioInv._UnlockedMask |= WeaponBit(iId);
  const HalWeaponDef & def = iDb.GetWeapon(iId);
  if ( def._AmmoPool != HalAmmoPool::Infinite )
  {
    const size_t idx = static_cast<size_t>(def._AmmoPool);
    ioInv._Ammo[idx] = std::min(iDb.GetAmmoMax(def._AmmoPool), ioInv._Ammo[idx] + iAmmoAmount);
  }
}

void HalWeaponSystem::RequestSwap( HalWeaponInventoryComponent & ioInv,
                                   HalWeaponId iTarget,
                                   const HalCombatDatabase & iDb ) const
{
  if ( ( ioInv._UnlockedMask & WeaponBit(iTarget) ) == 0u )
    return;
  if ( iTarget == ioInv._PendingWeapon )
    return;

  ioInv._PreviousWeapon = ioInv._ActiveWeapon;
  ioInv._PendingWeapon  = iTarget;
  ioInv._SwapTimer       = iDb.GetSwapDurationSec();
  ioInv._MinigunSpinup   = 0.0f;
  ioInv._BarrelSpinSpeed = 0.0f;
  ioInv._MinigunSpinning = false;
}

bool HalWeaponSystem::CanAffordShot( const HalWeaponInventoryComponent & iInv,
                                     const HalWeaponDef & iDef ) const noexcept
{
  if ( iDef._AmmoPool == HalAmmoPool::Infinite )
    return true;
  return iInv._Ammo[static_cast<size_t>(iDef._AmmoPool)] >= iDef._AmmoPerShot;
}

HalWeaponId HalWeaponSystem::FindNextUsableWeapon( const HalWeaponInventoryComponent & iInv,
                                                   const HalCombatDatabase & iDb,
                                                   int32_t iDirection ) const noexcept
{
  const int32_t count = static_cast<int32_t>(HalWeaponId::Count);
  const int32_t start = static_cast<int32_t>(iInv._ActiveWeapon);
  const int32_t step  = ( iDirection >= 0 ) ? 1 : -1;

  for ( int32_t offset = 1; offset <= count; ++offset )
  {
    const int32_t idx = ( start + offset * step + count * 2 ) % count;
    const HalWeaponId cand = static_cast<HalWeaponId>(idx);
    if ( ( ( iInv._UnlockedMask & WeaponBit(cand) ) != 0u ) && CanAffordShot(iInv, iDb.GetWeapon(cand)) )
      return cand;
  }
  return HalWeaponId::Pistol;
}

uint32_t HalWeaponSystem::NextSpreadSeed() noexcept
{
  _SpreadRng = _SpreadRng * 1664525u + 1013904223u;
  return _SpreadRng;
}

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalWeaponSystem::FixedTick( float iFixedDt,
                                 const HalWeaponInput & iInput,
                                 const HalCombatDatabase & iDb,
                                 const HalDamageSystem & iDamageSys,
                                 RTRT::Core::EntityHandle iPlayerEntity,
                                 const Vec3 & iEyePos,
                                 const Vec3 & iLookFwd,
                                 const Vec3 & iLookRight,
                                 const Vec3 & iLookUp,
                                 RTRT::World::EntityWorld & ioWorld,
                                 RTRT::Assets::Registry & ioAssets,
                                 RTRT::Physics::PhysicsWorld & ioPhysics,
                                 HalCombatFeedbackBuffer * ioFeedback )
{
  HalWeaponInventoryComponent * inv = ioWorld.GetComponent<HalWeaponInventoryComponent>(iPlayerEntity);
  if ( !inv )
    return;

  // Decay visual timers
  inv->_FireCooldown     = std::max(0.0f, inv->_FireCooldown - iFixedDt);
  inv->_RecoilKick       = std::max(0.0f, inv->_RecoilKick - iFixedDt * 7.5f);
  inv->_MuzzleFlashTimer = std::max(0.0f, inv->_MuzzleFlashTimer - iFixedDt);

  // 1. Handle weapon switch requests
  if ( ( iInput._SelectSlot >= 0 ) && ( iInput._SelectSlot < static_cast<int32_t>(HalWeaponId::Count) ) )
  {
    const HalWeaponId req = static_cast<HalWeaponId>(iInput._SelectSlot);
    if ( ( inv->_UnlockedMask & WeaponBit(req) ) != 0u )
    {
      if ( req != inv->_PendingWeapon )
      {
        if ( inv->_MinigunSpinning && ( inv->_MinigunSpinup > 0.20f ) && ioFeedback )
          ioFeedback->PushSfx2D("sfx_minigun_spindown", 0.68f, 1.0f);
        RequestSwap(*inv, req, iDb);
        if ( ioFeedback )
          ioFeedback->PushSfx2D("sfx_swap", 0.45f, 1.0f);
      }
    }
  }
  else if ( iInput._CycleDelta != 0 )
  {
    const HalWeaponId nxt = FindNextUsableWeapon(*inv, iDb, iInput._CycleDelta);
    if ( nxt != inv->_PendingWeapon )
    {
      if ( inv->_MinigunSpinning && ( inv->_MinigunSpinup > 0.20f ) && ioFeedback )
        ioFeedback->PushSfx2D("sfx_minigun_spindown", 0.68f, 1.0f);
      RequestSwap(*inv, nxt, iDb);
      if ( ioFeedback )
        ioFeedback->PushSfx2D("sfx_swap", 0.45f, 1.0f);
    }
  }
  else if ( iInput._QuickSwitchPressed )
  {
    const HalWeaponId prev = inv->_PreviousWeapon;
    if ( ( prev != inv->_ActiveWeapon ) && ( ( inv->_UnlockedMask & WeaponBit(prev) ) != 0u ) )
    {
      if ( inv->_MinigunSpinning && ( inv->_MinigunSpinup > 0.20f ) && ioFeedback )
        ioFeedback->PushSfx2D("sfx_minigun_spindown", 0.68f, 1.0f);
      RequestSwap(*inv, prev, iDb);
      if ( ioFeedback )
        ioFeedback->PushSfx2D("sfx_swap", 0.45f, 1.0f);
    }
  }

  // 2. Advance active swap timer
  if ( inv->_SwapTimer > 0.0f )
  {
    inv->_SwapTimer = std::max(0.0f, inv->_SwapTimer - iFixedDt);
    if ( inv->_SwapTimer <= 0.0f )
      inv->_ActiveWeapon = inv->_PendingWeapon;
    return;
  }

  const HalWeaponDef & def = iDb.GetWeapon(inv->_ActiveWeapon);

  // 3. Minigun spin-up / barrel rotation
  const bool wantFire = iInput._FireHeld || iInput._FirePressed;
  if ( def._SpinupTime > 0.0f )
  {
    if ( wantFire && CanAffordShot(*inv, def) )
    {
      if ( !inv->_MinigunSpinning )
      {
        inv->_MinigunSpinning = true;
        if ( ioFeedback )
          ioFeedback->PushSfx2D("sfx_minigun_spinup", 0.72f, 1.0f);
      }
      inv->_MinigunSpinup = std::min(1.0f, inv->_MinigunSpinup + iFixedDt / def._SpinupTime);
    }
    else
    {
      constexpr float spinDownRate = 3.5f;
      constexpr float barrelCoastSec = 4.0f / spinDownRate;
      if ( inv->_MinigunSpinning )
      {
        inv->_MinigunSpinning = false;
        if ( ioFeedback && ( inv->_BarrelSpinSpeed > 0.20f ) )
          ioFeedback->PushSfx2D("sfx_minigun_spindown", 0.68f, 1.0f, inv->_BarrelSpinSpeed * barrelCoastSec);
      }
      inv->_MinigunSpinup = std::max(0.0f, inv->_MinigunSpinup - iFixedDt * spinDownRate);
      inv->_BarrelSpinSpeed = std::max(0.0f, inv->_BarrelSpinSpeed - iFixedDt / barrelCoastSec);
    }

    inv->_BarrelSpinSpeed = std::max(inv->_BarrelSpinSpeed, inv->_MinigunSpinup);
    inv->_BarrelSpinAngle += inv->_BarrelSpinSpeed * 26.0f * iFixedDt;
    if ( wantFire && ( inv->_MinigunSpinup < 0.99f ) )
      return;
  }
  else
  {
    inv->_MinigunSpinup   = 0.0f;
    inv->_BarrelSpinSpeed = 0.0f;
    inv->_MinigunSpinning = false;
  }

  if ( !wantFire || ( inv->_FireCooldown > 0.0f ) )
    return;

  // 4. Direct-reserve ammo check (auto-fallback to Pistol when empty)
  if ( !CanAffordShot(*inv, def) )
  {
    if ( ioFeedback )
    {
      ioFeedback->PushSfx2D("sfx_dry_fire", 0.78f, 1.0f);
      ioFeedback->PushSfx2D("sfx_swap", 0.45f, 1.0f);
    }
    RequestSwap(*inv, HalWeaponId::Pistol, iDb);
    return;
  }

  if ( def._AmmoPool != HalAmmoPool::Infinite )
  {
    int32_t & poolAmt = inv->_Ammo[static_cast<size_t>(def._AmmoPool)];
    poolAmt = std::max(0, poolAmt - def._AmmoPerShot);
  }

  const bool dual = def._Id == HalWeaponId::Pistol && inv->_DualPistols;
  if ( dual )
    inv->_LastDualShot = inv->_LastDualShot == HalPistolHand::Right ? HalPistolHand::Left : HalPistolHand::Right;
  const float cadence = dual ? def._DualFireRate : def._FireRate;
  inv->_FireCooldown     = 1.0f / std::max(0.1f, cadence);
  inv->_RecoilKick       = 1.0f;
  inv->_MuzzleFlashTimer = 0.06f;

  // Mirror the visual origin while keeping the hitscan ray aligned with the crosshair.
  const float muzzleX = ( dual && inv->_LastDualShot == HalPistolHand::Left ) ? -0.22f : 0.22f;
  const Vec3 muzzlePos = iEyePos + iLookFwd * 0.72f + iLookRight * muzzleX - iLookUp * 0.14f;
  if ( ioFeedback )
  {
    ioFeedback->PushSfx2D(def._SfxId, 0.85f, 0.96f + 0.08f * ( static_cast<float>(NextSpreadSeed() & 0xFFu) / 255.0f ));
    ioFeedback->PushVfx("MuzzleFlash", muzzlePos, iLookFwd, ( def._Id == HalWeaponId::Shotgun ) ? 12u : 6u);
  }

  // 5. Hitscan delivery (Pistol / Coach Shotgun / Minigun)
  if ( def._Delivery == HalWeaponDelivery::Hitscan )
  {
    const uint32_t pellets = std::max(1u, def._PelletCount);
    const RTRT::Physics::CollisionLayerMask queryMask = RTRT::Physics::kCollisionMaskCombatQuery;

    for ( uint32_t p = 0u; p < pellets; ++p )
    {
      float yawOffDeg   = 0.0f;
      float pitchOffDeg = 0.0f;

      if ( def._Id == HalWeaponId::Shotgun )
      {
        // Deterministic 2-row horizontal fan matching GDD Coach Shotgun role
        const uint32_t row = p / 7u;
        const uint32_t col = p % 7u;
        const float u = ( static_cast<float>(col) / 6.0f ) * 2.0f - 1.0f;
        const float v = ( row == 0u ) ? -0.45f : 0.45f;
        yawOffDeg   = u * def._SpreadYawDeg + ( ( row == 1u ) ? 0.6f : -0.6f );
        pitchOffDeg = v * def._SpreadPitchDeg;
      }
      else if ( ( def._SpreadYawDeg > 0.0f ) || ( def._SpreadPitchDeg > 0.0f ) )
      {
        const float r1 = ( static_cast<float>(NextSpreadSeed() & 0xFFFFu) / 65535.0f ) * 2.0f - 1.0f;
        const float r2 = ( static_cast<float>(NextSpreadSeed() & 0xFFFFu) / 65535.0f ) * 2.0f - 1.0f;
        yawOffDeg   = r1 * def._SpreadYawDeg;
        pitchOffDeg = r2 * def._SpreadPitchDeg;
      }

      const Vec3 dir = glm::normalize(
        iLookFwd +
        iLookRight * std::tan(yawOffDeg * kDegToRad) +
        iLookUp    * std::tan(pitchOffDeg * kDegToRad));

      RTRT::Physics::RaycastHit hit;
      Vec3 tracerEnd = iEyePos + dir * def._Range;
      if ( ioPhysics.Raycast(iEyePos, dir, def._Range, hit, queryMask, iPlayerEntity) )
      {
        tracerEnd = hit._Position;

        bool hitVital = false;
        if ( hit._Entity.IsValid() && ioWorld.IsAlive(hit._Entity) )
        {
          if ( auto * vit = ioWorld.GetComponent<HalVitalityComponent>(hit._Entity) )
          {
            hitVital = !vit->_Dead;
            if ( hitVital )
            {
              iDamageSys.ApplyDamage(
                ioWorld,
                hit._Entity,
                def._DirectDamage,
                def._DamageType,
                def._StaggerForce,
                hit._Position,
                hit._Normal,
                iPlayerEntity,
                false,
                0.0f,
                ioFeedback,
                &ioPhysics);
            }
          }
        }

        if ( ioFeedback )
        {
          ioFeedback->PushVfx("ImpactSparks", hit._Position, hit._Normal, ( def._Id == HalWeaponId::Shotgun ) ? 4u : 8u);
          if ( !hitVital )
            ioFeedback->PushDecal(hit._Position, hit._Normal, 0.09f, Vec3(0.06f, 0.06f, 0.07f), 0.9f);
        }
      }

      if ( ioFeedback )
        ioFeedback->PushTracer(muzzlePos, tracerEnd, def._TracerColor, ( def._Id == HalWeaponId::Minigun ) ? 0.05f : 0.08f);
    }
    return;
  }

  // 6. Projectile delivery (Rocket / Bounce Grenade / Piercing Laser Bolt)
  const Vec3 spawnPos = iEyePos + iLookFwd * 0.85f - iLookUp * 0.08f;
  const RTRT::Core::EntityHandle projEnt = ioWorld.CreateEntity("HalProj_" + def._Key);
  if ( auto * tag = ioWorld.GetTag(projEnt) )
    tag->_Flags |= RTRT::World::EntityFlag_Transient;
  if ( auto * tr = ioWorld.GetTransform(projEnt) )
  {
    tr->_LocalPos = spawnPos;
    tr->_LocalRot = HalProjectileSystem::FlightRotation(iLookFwd);
    ioWorld.MarkTransformDirty(projEnt);
  }

  HalProjectileComponent proj;
  proj._Owner             = iPlayerEntity;
  proj._Team              = HalTeam::Player;
  proj._WeaponId          = def._Id;
  proj._DamageType        = def._DamageType;
  proj._Velocity          = iLookFwd * def._ProjectileSpeed + ( ( def._Id == HalWeaponId::GrenadeLauncher ) ? iLookUp * 3.5f : Vec3(0.0f) );
  proj._GravityScale      = def._GravityScale;
  proj._Radius            = def._ProjectileRadius;
  proj._DirectDamage      = def._DirectDamage;
  proj._SplashDamage      = def._SplashDamage;
  proj._SplashRadius      = def._SplashRadius;
  proj._SplashImpulse     = def._SplashImpulse;
  proj._SelfDamageScale   = def._SelfDamageScale;
  proj._MaxBounces        = def._MaxBounces;
  proj._BounceRestitution = def._BounceRestitution;
  proj._MaxPierces        = def._MaxPierces;
  proj._MaxLifetime       = def._MaxLifetime;
  ioWorld.AddComponent<HalProjectileComponent>(projEnt, proj);

  RTRT::World::RenderableComponent rend;
  rend._CastShadow     = false;
  rend._ReceivesDecals = false;
  if ( def._Id == HalWeaponId::RocketLauncher && _RocketMesh.IsValid() && _RocketMaterial.IsValid() )
  {
    rend._Mesh = _RocketMesh;
    rend._Material = _RocketMaterial;
    ioWorld.AddRenderable(projEnt, rend);
    return;
  }

  // Greybox slots and fallback when the launcher asset is unavailable.
  Vec3 meshSize(0.22f, 0.22f, 0.55f);
  Vec3 color(1.0f, 0.45f, 0.12f);
  if ( def._Id == HalWeaponId::GrenadeLauncher )
  {
    meshSize = Vec3(0.26f, 0.26f, 0.26f);
    color    = Vec3(0.95f, 0.85f, 0.15f);
  }
  else if ( def._Id == HalWeaponId::LaserRepeater )
  {
    meshSize = Vec3(0.14f, 0.14f, 0.90f);
    color    = Vec3(0.12f, 0.95f, 1.0f);
  }

  rend._Mesh           = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, meshSize);
  rend._Material       = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, color, 0.25f, 1.0f);
  ioWorld.AddRenderable(projEnt, rend);
}

} // namespace Hal
