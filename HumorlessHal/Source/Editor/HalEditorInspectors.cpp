#include "Editor/HalEditorInspectors.h"
#include "Core/HalTypes.h"

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
#include "imgui.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// RegisterHalSceneEditorInspectors
// ----------------------------------------------------------------------------
void RegisterHalSceneEditorInspectors( RTRT::Framework::SceneEditor & ioEditor )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  ioEditor.RegisterCustomInspector(
    "HalPlayerSpawn",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * spawn = ioWorld.GetComponent<HalPlayerSpawnComponent>(iEntity);
      if ( !spawn )
        return false;

      bool changed = false;
      changed |= ImGui::DragFloat("Spawn Yaw (deg)", &spawn->_SpawnYawDeg, 1.0f, -180.0f, 180.0f);
      changed |= ImGui::Checkbox("Default Spawn", &spawn->_IsDefault);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalGymStation",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * st = ioWorld.GetComponent<HalGymStationComponent>(iEntity);
      if ( !st )
        return false;

      bool changed = false;
      char idBuf[128] = {};
      std::snprintf(idBuf, sizeof(idBuf), "%s", st->_StationId.c_str());
      if ( ImGui::InputText("Station ID", idBuf, sizeof(idBuf)) )
      {
        st->_StationId = idBuf;
        changed = true;
      }

      char titleBuf[128] = {};
      std::snprintf(titleBuf, sizeof(titleBuf), "%s", st->_Title.c_str());
      if ( ImGui::InputText("Title", titleBuf, sizeof(titleBuf)) )
      {
        st->_Title = titleBuf;
        changed = true;
      }

      char hintBuf[256] = {};
      std::snprintf(hintBuf, sizeof(hintBuf), "%s", st->_Hint.c_str());
      if ( ImGui::InputTextMultiline("Hint", hintBuf, sizeof(hintBuf), ImVec2(0.0f, 52.0f)) )
      {
        st->_Hint = hintBuf;
        changed = true;
      }

      changed |= ImGui::DragFloat("Trigger Radius", &st->_TriggerRadius, 0.25f, 1.0f, 40.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalKitingCheckpoint",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * cp = ioWorld.GetComponent<HalKitingCheckpointComponent>(iEntity);
      if ( !cp )
        return false;

      bool changed = false;
      int order = static_cast<int>(cp->_OrderIndex);
      if ( ImGui::DragInt("Order Index", &order, 1.0f, 0, 64) )
      {
        cp->_OrderIndex = static_cast<uint32_t>(std::max(0, order));
        changed = true;
      }
      changed |= ImGui::DragFloat("Radius", &cp->_Radius, 0.1f, 0.5f, 12.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalVitality",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * vit = ioWorld.GetComponent<HalVitalityComponent>(iEntity);
      if ( !vit )
        return false;

      bool changed = false;
      changed |= ImGui::DragFloat("Health", &vit->_Health, 1.0f, 0.0f, vit->_OverchargeMaxHealth);
      changed |= ImGui::DragFloat("Max Health", &vit->_MaxHealth, 1.0f, 1.0f, 1000.0f);
      changed |= ImGui::DragFloat("Armor", &vit->_Armor, 1.0f, 0.0f, vit->_OverchargeMaxArmor);
      changed |= ImGui::SliderFloat("Armor Absorption", &vit->_ArmorAbsorption, 0.0f, 1.0f);
      changed |= ImGui::DragFloat("Stagger Threshold", &vit->_StaggerThreshold, 1.0f, 1.0f, 500.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalPickup",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * pk = ioWorld.GetComponent<HalPickupComponent>(iEntity);
      if ( !pk )
        return false;

      bool changed = false;
      char idBuf[128] = {};
      std::snprintf(idBuf, sizeof(idBuf), "%s", pk->_PickupId.c_str());
      if ( ImGui::InputText("Pickup ID", idBuf, sizeof(idBuf)) )
      {
        pk->_PickupId = idBuf;
        changed = true;
      }
      changed |= ImGui::DragFloat("Respawn Sec", &pk->_RespawnSeconds, 0.25f, 0.0f, 60.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalTargetDummy",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * dm = ioWorld.GetComponent<HalTargetDummyComponent>(iEntity);
      if ( !dm )
        return false;

      bool changed = false;
      changed |= ImGui::DragFloat("Base Health", &dm->_BaseHealth, 1.0f, 1.0f, 2000.0f);
      changed |= ImGui::DragFloat("Base Armor", &dm->_BaseArmor, 1.0f, 0.0f, 500.0f);
      changed |= ImGui::DragFloat("Respawn Delay", &dm->_RespawnDelaySec, 0.25f, 0.25f, 30.0f);
      ImGui::TextDisabled("Live DPS: %.1f | Last Hit: %.1f", dm->_DisplayDps, dm->_LastHitDamage);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalArenaGate",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * gate = ioWorld.GetComponent<HalArenaGateComponent>(iEntity);
      if ( !gate )
        return false;
      bool changed = false;
      changed |= ImGui::Checkbox("Locked", &gate->_Locked);
      changed |= ImGui::DragFloat("Slide Speed", &gate->_SlideSpeed, 0.25f, 0.5f, 15.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalSpawnAlcove",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * alc = ioWorld.GetComponent<HalSpawnAlcoveComponent>(iEntity);
      if ( !alc )
        return false;
      bool changed = false;
      changed |= ImGui::DragFloat("Spawn Radius", &alc->_SpawnRadius, 0.25f, 1.0f, 15.0f);
      changed |= ImGui::DragFloat("Facing Yaw", &alc->_FacingYawDeg, 1.0f, -180.0f, 180.0f);
      return changed;
    });

  ioEditor.RegisterCustomInspector(
    "HalEncounterTrigger",
    []( RTRT::Core::EntityHandle iEntity, RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ) -> bool {
      auto * trig = ioWorld.GetComponent<HalEncounterTriggerComponent>(iEntity);
      if ( !trig )
        return false;
      bool changed = false;
      changed |= ImGui::DragFloat("Trigger Radius", &trig->_Radius, 0.5f, 2.0f, 50.0f);
      changed |= ImGui::Checkbox("Triggered", &trig->_Triggered);
      return changed;
    });
#else
  (void)ioEditor;
#endif
}

// ----------------------------------------------------------------------------
// EmitHalDebugGizmos
// ----------------------------------------------------------------------------
void EmitHalDebugGizmos( const RTRT::World::EntityWorld & iWorld,
                         RTRT::Render::DebugDrawPass & ioDebugDraw,
                         int32_t iNextCheckpointIdx,
                         bool iLapActive )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  constexpr float kDegToRad = 0.01745329251994329577f;

  // Player spawn arrow
  if ( const auto * spawns = iWorld.TryGetPool<HalPlayerSpawnComponent>() )
  {
    const auto & handles = spawns->Handles();
    const auto & data    = spawns->Data();
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const auto * tr = iWorld.GetTransform(handles[i]);
      if ( !tr )
        continue;
      const Vec3 pos = Vec3(tr->_WorldMatrix[3]);
      const float yaw = data[i]._SpawnYawDeg * kDegToRad;
      const Vec3 fwd(std::sin(yaw), 0.0f, -std::cos(yaw));
      ioDebugDraw.AddArrow(pos + Vec3(0.0f, 0.9f, 0.0f), pos + Vec3(0.0f, 0.9f, 0.0f) + fwd * 2.2f, Vec4(0.15f, 0.95f, 0.35f, 1.0f), 0.35f);
      ioDebugDraw.AddWireBox(pos + Vec3(0.0f, 0.9f, 0.0f), Vec3(0.35f, 0.9f, 0.35f), Vec4(0.15f, 0.95f, 0.35f, 0.85f));
    }
  }

  // Gym station zones
  if ( const auto * stations = iWorld.TryGetPool<HalGymStationComponent>() )
  {
    const auto & handles = stations->Handles();
    const auto & data    = stations->Data();
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const auto * tr = iWorld.GetTransform(handles[i]);
      if ( !tr )
        continue;
      const Vec3 pos = Vec3(tr->_WorldMatrix[3]);
      const float r = data[i]._TriggerRadius;
      ioDebugDraw.AddWireBox(pos + Vec3(0.0f, 0.15f, 0.0f), Vec3(r, 0.15f, r), Vec4(0.17f, 0.77f, 0.85f, 0.55f));
    }
  }

  // Kiting checkpoints + connecting directional loop
  if ( const auto * cps = iWorld.TryGetPool<HalKitingCheckpointComponent>() )
  {
    struct CpNode
    {
      uint32_t _Order = 0u;
      Vec3     _Pos   = Vec3(0.0f);
      float    _Rad   = 2.5f;
    };
    std::vector<CpNode> nodes;
    const auto & handles = cps->Handles();
    const auto & data    = cps->Data();
    nodes.reserve(handles.size());
    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const auto * tr = iWorld.GetTransform(handles[i]);
      if ( !tr )
        continue;
      nodes.push_back(CpNode{ data[i]._OrderIndex, Vec3(tr->_WorldMatrix[3]), data[i]._Radius });
    }
    std::sort(nodes.begin(), nodes.end(), []( const CpNode & iA, const CpNode & iB ) {
      return iA._Order < iB._Order;
    });

    for ( size_t i = 0u; i < nodes.size(); ++i )
    {
      const CpNode & cur = nodes[i];
      const bool isNext = ( iNextCheckpointIdx >= 0 ) && ( static_cast<int32_t>(cur._Order) == iNextCheckpointIdx );
      const bool isPassed = ( iNextCheckpointIdx >= 0 ) && iLapActive &&
        ( ( iNextCheckpointIdx == 0 ) ? ( cur._Order > 0u ) : ( static_cast<int32_t>(cur._Order) < iNextCheckpointIdx ) );

      Vec4 color(0.14f, 0.85f, 0.48f, 0.85f); // Upcoming: Emerald
      float sphereScale = 0.35f;
      if ( isNext )
      {
        color       = Vec4(1.0f, 0.85f, 0.15f, 1.0f); // Next target: Bright Gold
        sphereScale = 0.46f;
      }
      else if ( isPassed )
      {
        color = Vec4(0.18f, 0.85f, 1.0f, 0.95f); // Passed this lap: Cyan
      }

      ioDebugDraw.AddWireSphere(cur._Pos + Vec3(0.0f, 1.0f, 0.0f), cur._Rad * sphereScale, color, 12u);
      if ( nodes.size() >= 2u )
      {
        const CpNode & nxt = nodes[( i + 1u ) % nodes.size()];
        ioDebugDraw.AddArrow(cur._Pos + Vec3(0.0f, 0.6f, 0.0f), nxt._Pos + Vec3(0.0f, 0.6f, 0.0f), color, 0.45f);
      }
    }
  }
#else
  (void)iWorld;
  (void)ioDebugDraw;
  (void)iNextCheckpointIdx;
  (void)iLapActive;
#endif
}

} // namespace Hal
