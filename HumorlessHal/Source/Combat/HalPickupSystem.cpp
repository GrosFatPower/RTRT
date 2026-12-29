#include "Combat/HalPickupSystem.h"
#include "Core/HalTypes.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalPickupSystem::FixedTick( float iFixedDt,
                                 const HalCombatDatabase & iDb,
                                 const HalWeaponSystem & iWeaponSys,
                                 RTRT::Core::EntityHandle iPlayerEntity,
                                 RTRT::World::EntityWorld & ioWorld,
                                 HalCombatFeedbackBuffer * ioFeedback ) const
{
  auto * pool = ioWorld.TryGetPool<HalPickupComponent>();
  if ( !pool || pool->Empty() )
    return;

  auto * player = ioWorld.GetComponent<HalPlayerComponent>(iPlayerEntity);
  auto * vit    = ioWorld.GetComponent<HalVitalityComponent>(iPlayerEntity);
  auto * inv    = ioWorld.GetComponent<HalWeaponInventoryComponent>(iPlayerEntity);
  const Vec3 playerPos = player ? ( player->_Position + Vec3(0.0f, 0.9f, 0.0f) ) : Vec3(0.0f);

  std::vector<RTRT::Core::EntityHandle> toDestroy;
  const std::vector<RTRT::Core::EntityHandle> handles = pool->Handles();

  for ( RTRT::Core::EntityHandle ent : handles )
  {
    auto * pk = ioWorld.GetComponent<HalPickupComponent>(ent);
    auto * tr = ioWorld.GetTransform(ent);
    if ( !pk || !tr )
      continue;

    if ( !pk->_HasBaseY )
    {
      pk->_BaseY    = tr->_LocalPos.y;
      pk->_HasBaseY = true;
    }

    if ( !pk->_Available )
    {
      if ( pk->_RespawnSeconds > 0.0f )
      {
        pk->_RespawnTimer -= iFixedDt;
        if ( pk->_RespawnTimer <= 0.0f )
        {
          pk->_Available = true;
          if ( auto * rend = ioWorld.GetRenderable(ent) )
          {
            rend->_Visible = true;
            ioWorld.MarkRenderableDirty(ent);
          }
        }
      }
      continue;
    }

    // Subtle arcade hover bob
    pk->_BobPhase += iFixedDt * 2.8f;
    tr->_LocalPos.y = pk->_BaseY + std::sin(pk->_BobPhase) * 0.14f;
    ioWorld.MarkTransformDirty(ent);

    if ( !player || !vit || !inv )
      continue;

    const Vec3 delta = tr->_LocalPos - playerPos;
    if ( ( delta.x * delta.x + delta.y * delta.y + delta.z * delta.z ) > ( 1.65f * 1.65f ) )
      continue;

    const HalPickupDef * def = iDb.FindPickup(pk->_PickupId);
    if ( !def )
      continue;

    const float prevHp = vit->_Health;
    const float prevAr = vit->_Armor;
    bool consumed = false;
    switch ( def->_Kind )
    {
    case HalPickupKind::Health:
    {
      const float cap = def->_Overcharge ? vit->_OverchargeMaxHealth : vit->_MaxHealth;
      if ( vit->_Health < cap )
      {
        vit->_Health = std::min(cap, vit->_Health + def->_Amount);
        consumed = true;
      }
      break;
    }
    case HalPickupKind::Armor:
    {
      const float cap = def->_Overcharge ? vit->_OverchargeMaxArmor : vit->_MaxArmor;
      if ( vit->_Armor < cap )
      {
        vit->_Armor = std::min(cap, vit->_Armor + def->_Amount);
        consumed = true;
      }
      break;
    }
    case HalPickupKind::Ammo:
    {
      if ( def->_AmmoPool != HalAmmoPool::Infinite )
      {
        const size_t idx = static_cast<size_t>(def->_AmmoPool);
        const int32_t maxA = iDb.GetAmmoMax(def->_AmmoPool);
        if ( inv->_Ammo[idx] < maxA )
        {
          inv->_Ammo[idx] = std::min(maxA, inv->_Ammo[idx] + static_cast<int32_t>(def->_Amount));
          consumed = true;
        }
      }
      break;
    }
    case HalPickupKind::DualPistol:
    {
      if ( !inv->_DualPistols )
      {
        inv->_DualPistols = true;
        consumed = true;
      }
      break;
    }
    case HalPickupKind::RestockAll:
    {
      iWeaponSys.GrantAllWeaponsAndAmmo(*inv, iDb);
      vit->_Health = std::max(vit->_Health, vit->_MaxHealth);
      vit->_Armor  = std::max(vit->_Armor, vit->_MaxArmor);
      consumed = true;
      break;
    }
    }

    if ( !consumed )
      continue;

    if ( ioFeedback )
    {
      ioFeedback->PushSfx2D("sfx_pickup", 0.72f, 1.0f);
      ioFeedback->_LastPickupToast = def->_DisplayName;
      if ( !pk->_BaitTriggerId.empty() )
        ioFeedback->_TriggeredBaitId = pk->_BaitTriggerId;
      if ( ( ( prevHp < 199.5f ) && ( vit->_Health >= 199.5f ) ) ||
           ( ( prevAr < 199.5f ) && ( vit->_Armor >= 199.5f ) ) )
        ioFeedback->_PlayerOvercharged = true;
      if ( ( def->_Kind == HalPickupKind::DualPistol ) || ( def->_Kind == HalPickupKind::RestockAll ) )
        ioFeedback->_HeavyWeaponAcquired = true;
    }

    if ( pk->_RespawnSeconds > 0.0f )
    {
      pk->_Available    = false;
      pk->_RespawnTimer = pk->_RespawnSeconds;
      if ( auto * rend = ioWorld.GetRenderable(ent) )
      {
        rend->_Visible = false;
        ioWorld.MarkRenderableDirty(ent);
      }
    }
    else
    {
      toDestroy.push_back(ent);
    }
  }

  for ( RTRT::Core::EntityHandle ent : toDestroy )
  {
    if ( ioWorld.IsAlive(ent) )
      ioWorld.DestroyEntity(ent);
  }
}

} // namespace Hal
