#include "Combat/HalPickupSystem.h"
#include "Core/HalTypes.h"
#include "Core/HalWorld.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Hal
{

namespace
{

enum class PickupKitKind : uint8_t
{
  Health = 0,
  Armor,
  Ammo
};

struct PickupMeshMapping
{
  const char *  _PickupId;
  PickupKitKind _Kit;
  const char *  _NodeName;
};

const PickupMeshMapping kPickupMappings[] = {
  { "vitality_pill",   PickupKitKind::Health, "Health_VitalityPill"  },
  { "field_stim",      PickupKitKind::Health, "Health_FieldStim"     },
  { "medkit",          PickupKitKind::Health, "Health_Medkit"        },
  { "large_field_kit", PickupKitKind::Health, "Health_LargeFieldKit" },
  { "ankh_heart",      PickupKitKind::Health, "Health_AnkhHeart"     },

  { "scarab_shard",    PickupKitKind::Armor,  "Armor_ScarabShard"     },
  { "light_vest",      PickupKitKind::Armor,  "Armor_LightVest"       },
  { "heavy_plate",     PickupKitKind::Armor,  "Armor_HeavyPlate"      },
  { "pharaonic_aegis", PickupKitKind::Armor,  "Armor_PharaonicAegis"  },
  { "titan_carapace",  PickupKitKind::Armor,  "Armor_TitanCarapace"   },

  { "shell_box",       PickupKitKind::Ammo,   "Ammo_ShellBox"      },
  { "bullet_belt",     PickupKitKind::Ammo,   "Ammo_BulletBelt"    },
  { "rocket_pack",     PickupKitKind::Ammo,   "Ammo_RocketPack"    },
  { "grenade_pack",    PickupKitKind::Ammo,   "Ammo_GrenadePack"   },
  { "energy_battery",  PickupKitKind::Ammo,   "Ammo_EnergyBattery" }
};

const PickupMeshMapping * FindPickupMapping( const std::string & iPickupId ) noexcept
{
  for ( const PickupMeshMapping & m : kPickupMappings )
  {
    if ( iPickupId == m._PickupId )
      return &m;
  }
  return nullptr;
}

} // namespace

// ----------------------------------------------------------------------------
// Cache Management & 3D Kit Visual Binding
// ----------------------------------------------------------------------------
void HalPickupSystem::ResetCaches() noexcept
{
  _HealthKitPrefab   = RTRT::Assets::ModelPrefab{};
  _ArmorKitPrefab    = RTRT::Assets::ModelPrefab{};
  _AmmoKitPrefab     = RTRT::Assets::ModelPrefab{};
  _KitsLoadAttempted = false;
}

void HalPickupSystem::EnsureKitsLoaded( RTRT::Assets::Registry & ioAssets )
{
  if ( _KitsLoadAttempted )
    return;
  _KitsLoadAttempted = true;

  RTRT::Assets::Loader::LoadModelPrefab(ResolveHalPath("Assets/Pickups/Pickup_HealthPack_Kit.glb"), ioAssets, _HealthKitPrefab);
  RTRT::Assets::Loader::LoadModelPrefab(ResolveHalPath("Assets/Pickups/Pickup_Armor_Kit.glb"),      ioAssets, _ArmorKitPrefab);
  RTRT::Assets::Loader::LoadModelPrefab(ResolveHalPath("Assets/Pickups/Pickup_Ammo_Kit.glb"),       ioAssets, _AmmoKitPrefab);
}

bool HalPickupSystem::BindSinglePickup( RTRT::Core::EntityHandle iEnt,
                                        HalPickupComponent & ioPickup,
                                        RTRT::World::EntityWorld & ioWorld,
                                        RTRT::Assets::Registry & ioAssets )
{
  if ( ioPickup._VisualBound )
    return true;
  ioPickup._VisualBound = true;

  const PickupMeshMapping * mapping = FindPickupMapping(ioPickup._PickupId);
  if ( !mapping )
    return false;

  const RTRT::Assets::ModelPrefab * prefab = nullptr;
  switch ( mapping->_Kit )
  {
  case PickupKitKind::Health: prefab = &_HealthKitPrefab; break;
  case PickupKitKind::Armor:  prefab = &_ArmorKitPrefab;  break;
  case PickupKitKind::Ammo:   prefab = &_AmmoKitPrefab;   break;
  }
  if ( !prefab || !prefab->IsValid() )
    return false;

  const int nodeIdx = prefab->FindNodeIndex(mapping->_NodeName);
  if ( nodeIdx < 0 )
    return false;

  ioWorld.RemoveRenderable(iEnt);

  RTRT::Assets::ModelInstantiateDesc desc;
  desc._Parent                     = iEnt;
  desc._RootName                   = std::string("PickupVisual_") + mapping->_NodeName;
  desc._LocalPos                   = Vec3(0.0f, -0.22f, 0.0f);
  desc._LocalScale                 = Vec3(1.25f);
  desc._EntityFlags                = RTRT::World::EntityFlag_Transient;
  desc._Visible                    = ioPickup._Available;
  desc._CastShadow                 = true;
  desc._ReceivesDecals             = false;
  desc._OnlySubtreeNodeIndex       = nodeIdx;
  desc._ZeroSubtreeRootTranslation = true;
  RTRT::Assets::Loader::InstantiateModelPrefab(*prefab, ioWorld, ioAssets, desc);
  return true;
}

void HalPickupSystem::BindPickupVisuals( RTRT::World::EntityWorld & ioWorld,
                                         RTRT::Assets::Registry & ioAssets )
{
  auto * pool = ioWorld.TryGetPool<HalPickupComponent>();
  if ( !pool || pool->Empty() )
    return;

  EnsureKitsLoaded(ioAssets);
  const auto & handles = pool->Handles();
  auto & data          = pool->Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
    BindSinglePickup(handles[i], data[i], ioWorld, ioAssets);
}

// ----------------------------------------------------------------------------
// FixedTick
// ----------------------------------------------------------------------------
void HalPickupSystem::FixedTick( float iFixedDt,
                                 const HalCombatDatabase & iDb,
                                 const HalWeaponSystem & iWeaponSys,
                                 RTRT::Core::EntityHandle iPlayerEntity,
                                 RTRT::World::EntityWorld & ioWorld,
                                 RTRT::Assets::Registry & ioAssets,
                                 HalCombatFeedbackBuffer * ioFeedback )
{
  auto * pool = ioWorld.TryGetPool<HalPickupComponent>();
  if ( !pool || pool->Empty() )
    return;

  EnsureKitsLoaded(ioAssets);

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

    if ( !pk->_VisualBound )
      BindSinglePickup(ent, *pk, ioWorld, ioAssets);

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
          RTRT::Assets::Loader::SetSubtreeVisible(ioWorld, ent, true);
        }
      }
      continue;
    }

    // Subtle arcade hover bob + Y spin
    pk->_BobPhase += iFixedDt * 2.8f;
    tr->_LocalPos.y = pk->_BaseY + std::sin(pk->_BobPhase) * 0.14f;
    const glm::quat qSpin = glm::angleAxis(pk->_BobPhase * 0.65f, Vec3(0.0f, 1.0f, 0.0f));
    tr->_LocalRot = Vec4(qSpin.x, qSpin.y, qSpin.z, qSpin.w);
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
      RTRT::Assets::Loader::SetSubtreeVisible(ioWorld, ent, false);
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
