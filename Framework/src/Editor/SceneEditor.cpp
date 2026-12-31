#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/Framework/Audio/AudioSourceComponent.h>

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Physics/PhysicsComponents.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/World/Serializer.h>

#include "imgui.h"
#include "ImGuizmo.h"
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
#include "NativeFileDialog.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <unordered_set>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace RTRT::Framework
{

namespace
{

void DecomposeLocalMatrix( const Mat4x4 & iMat, Vec3 & oPos, Vec4 & oRot, Vec3 & oScale )
{
  oPos = Vec3(iMat[3]);

  Vec3 c0(iMat[0]);
  Vec3 c1(iMat[1]);
  Vec3 c2(iMat[2]);

  oScale.x = glm::length(c0);
  oScale.y = glm::length(c1);
  oScale.z = glm::length(c2);

  glm::mat3 rotMat(1.0f);
  if ( oScale.x > 1e-6f ) rotMat[0] = c0 / oScale.x;
  if ( oScale.y > 1e-6f ) rotMat[1] = c1 / oScale.y;
  if ( oScale.z > 1e-6f ) rotMat[2] = c2 / oScale.z;

  if ( glm::determinant(rotMat) < 0.0f )
  {
    oScale.x  = -oScale.x;
    rotMat[0] = -rotMat[0];
  }

  const glm::quat q = glm::normalize(glm::quat_cast(rotMat));
  oRot = Vec4(q.x, q.y, q.z, q.w);
}

std::string MeshKeyForLod( const Assets::Mesh & iMesh )
{
  return !iMesh._SourcePath.empty() ? iMesh._SourcePath : iMesh._Name;
}

} // namespace

// ----------------------------------------------------------------------------
// Selection, Custom Inspectors & Duplicate
// ----------------------------------------------------------------------------
void SceneEditor::RegisterCustomInspector( const std::string & iPoolName, CustomInspectorFn iFn )
{
  if ( !iPoolName.empty() && iFn )
    _CustomInspectors[iPoolName] = std::move(iFn);
}

void SceneEditor::SetSelectedEntity( Core::EntityHandle iEntity )
{
  _SelectedEntity = iEntity;
  _SelectedEntities.clear();
  if ( iEntity.IsValid() )
    _SelectedEntities.push_back(iEntity);
}

void SceneEditor::EmitFlowFieldDebug( Render::DebugDrawPass & ioDebugDraw ) const
{
  if ( _FlowField && _FlowField->IsValid() )
    _FlowField->EmitDebugPrimitives(ioDebugDraw, 1u);
}

Core::EntityHandle SceneEditor::DuplicateSelected( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
  if ( !_SelectedEntity.IsValid() || !ioWorld.IsAlive(_SelectedEntity) )
    return Core::EntityHandle::Invalid();

  const World::TagComponent * srcTag = ioWorld.GetTag(_SelectedEntity);
  const std::string baseName = ( srcTag && !srcTag->_Name.empty() ) ? srcTag->_Name : "Entity";
  const Core::EntityHandle dup = ioWorld.CreateEntity(baseName + "_Copy");

  if ( const World::TransformComponent * srcTr = ioWorld.GetTransform(_SelectedEntity) )
  {
    if ( World::TransformComponent * dstTr = ioWorld.GetTransform(dup) )
    {
      dstTr->_LocalPos   = srcTr->_LocalPos + Vec3(1.0f, 0.0f, 0.0f);
      dstTr->_LocalRot   = srcTr->_LocalRot;
      dstTr->_LocalScale = srcTr->_LocalScale;
      dstTr->_Dirty      = true;
    }
    if ( srcTr->_Parent.IsValid() )
      ioWorld.SetParent(dup, srcTr->_Parent);
  }

  if ( const World::RenderableComponent * srcRend = ioWorld.GetRenderable(_SelectedEntity) )
    ioWorld.AddRenderable(dup, *srcRend);
  if ( const World::LightComponent * srcLight = ioWorld.GetLight(_SelectedEntity) )
    ioWorld.AddLight(dup, *srcLight);
  if ( const World::CameraComponent * srcCam = ioWorld.GetCamera(_SelectedEntity) )
    ioWorld.AddCamera(dup, *srcCam);
  if ( const World::WaterSurfaceComponent * srcWater = ioWorld.GetWaterSurface(_SelectedEntity) )
    ioWorld.AddWaterSurface(dup, *srcWater);

  if ( const World::GreyboxBrushComponent * srcBrush = ioWorld.GetComponent<World::GreyboxBrushComponent>(_SelectedEntity) )
  {
    ioWorld.AddComponent<World::GreyboxBrushComponent>(dup, *srcBrush);
    Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, dup);
  }
  if ( const World::LodGroupComponent * srcLod = ioWorld.GetComponent<World::LodGroupComponent>(_SelectedEntity) )
    ioWorld.AddComponent<World::LodGroupComponent>(dup, *srcLod);
  if ( const Physics::ColliderComponent * srcCol = ioWorld.GetComponent<Physics::ColliderComponent>(_SelectedEntity) )
  {
    Physics::ColliderComponent copy = *srcCol;
    copy._RuntimeBody = Physics::BodyId{};
    copy._Dirty       = true;
    ioWorld.AddComponent<Physics::ColliderComponent>(dup, copy);
  }
  if ( const AudioSourceComponent * srcAudio = ioWorld.GetComponent<AudioSourceComponent>(_SelectedEntity) )
    ioWorld.AddComponent<AudioSourceComponent>(dup, *srcAudio);

  ioWorld.UpdateTransformHierarchy();
  SetSelectedEntity(dup);
  return dup;
}

Core::EntityHandle SceneEditor::SpawnGreyboxEntity( World::EntityWorld & ioWorld,
                                                    Assets::Registry & ioAssets,
                                                    World::GreyboxShapeType iShape,
                                                    const char * iLabel )
{
  const Core::EntityHandle entity = ioWorld.CreateEntity(std::string("Greybox_") + iLabel + "_" + std::to_string(ioWorld.EntityCount()));
  if ( World::TransformComponent * tr = ioWorld.GetTransform(entity) )
  {
    tr->_LocalPos = _BrushSpawnPos;
    tr->_Dirty    = true;
  }

  World::GreyboxBrushComponent brush;
  brush._Shape        = iShape;
  brush._AutoCollider = true;
  switch ( iShape )
  {
  case World::GreyboxShapeType::Box:
    brush._Dimensions = Vec3(4.0f, 2.0f, 4.0f);
    break;
  case World::GreyboxShapeType::Ramp:
    brush._Dimensions = Vec3(4.0f, 2.5f, 6.0f);
    break;
  case World::GreyboxShapeType::Stairs:
    brush._Dimensions = Vec3(3.0f, 2.0f, 5.0f);
    brush._StepCount  = 8u;
    break;
  case World::GreyboxShapeType::Cylinder:
    brush._Dimensions = Vec3(2.0f, 4.0f, 2.0f);
    brush._Sides      = 24u;
    break;
  case World::GreyboxShapeType::Arch:
    brush._Dimensions        = Vec3(5.0f, 4.0f, 1.5f);
    brush._ArchOpeningWidth  = 2.6f;
    brush._ArchOpeningHeight = 3.0f;
    brush._Sides             = 16u;
    break;
  case World::GreyboxShapeType::Sphere:
    brush._Dimensions = Vec3(2.0f, 2.0f, 2.0f);
    brush._Sides      = 24u;
    break;
  }

  ioWorld.AddComponent<World::GreyboxBrushComponent>(entity, brush);
  Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, entity);
  ioWorld.UpdateTransformHierarchy();
  SetSelectedEntity(entity);
  return entity;
}

// ----------------------------------------------------------------------------
// DrawGreyboxPalette
// ----------------------------------------------------------------------------
SceneEditorResult SceneEditor::DrawGreyboxPalette( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
  SceneEditorResult result;
  if ( !_ShowGreyboxPalette )
    return result;

  if ( ImGui::Begin("Greybox Brush Palette", &_ShowGreyboxPalette) )
  {
    ImGui::DragFloat3("Spawn Pos", &_BrushSpawnPos.x, 0.25f);
    ImGui::Separator();

    auto spawnBtn = [&]( const char * iLabel, World::GreyboxShapeType iShape )
    {
      if ( ImGui::Button(iLabel, ImVec2(120.0f, 0.0f)) )
      {
        SpawnGreyboxEntity(ioWorld, ioAssets, iShape, iLabel);
        result._WorldModified  = true;
        result._AssetsModified = true;
        result._PhysicsDirty   = true;
      }
    };

    spawnBtn("Box", World::GreyboxShapeType::Box);
    ImGui::SameLine();
    spawnBtn("Ramp", World::GreyboxShapeType::Ramp);

    spawnBtn("Stairs", World::GreyboxShapeType::Stairs);
    ImGui::SameLine();
    spawnBtn("Cylinder", World::GreyboxShapeType::Cylinder);

    spawnBtn("Arch", World::GreyboxShapeType::Arch);

    if ( _FlowField && _PhysicsWorld )
    {
      ImGui::Separator();
      DrawFlowFieldSection(ioWorld, result);
    }
  }
  ImGui::End();
  return result;
}

void SceneEditor::DrawFlowFieldSection( World::EntityWorld & /*ioWorld*/, SceneEditorResult & ioResult )
{
  if ( !_FlowField || !_PhysicsWorld )
    return;

  if ( ImGui::CollapsingHeader("Flow-Field Baker", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    ImGui::DragFloat3("Bounds Min", &_FlowBoundsMin.x, 0.5f);
    ImGui::DragFloat3("Bounds Max", &_FlowBoundsMax.x, 0.5f);
    ImGui::DragFloat3("Goal Pos", &_FlowGoal.x, 0.25f);
    ImGui::SliderFloat("Cell Size (m)", &_FlowCellSize, 0.5f, 4.0f);

    if ( ImGui::Button("Bake & Solve FlowField") )
    {
      AABB<Vec3> bounds;
      bounds.Insert(_FlowBoundsMin);
      bounds.Insert(_FlowBoundsMax);

      AI::FlowBakeSettings settings;
      settings._CellSize = _FlowCellSize;
      if ( _FlowField->BakeFromPhysics(*_PhysicsWorld, bounds, settings) )
      {
        _FlowField->SolveToTarget(_FlowGoal);
        ioResult._FlowFieldBaked = true;
        _StatusMessage = "Baked FlowField " + std::to_string(_FlowField->GetWidth()) + "x" + std::to_string(_FlowField->GetHeight());
      }
      else
      {
        _StatusMessage = "FlowField bake failed.";
      }
    }

    if ( _FlowField->IsValid() )
    {
      ImGui::TextDisabled("Grid: %ux%u | Walkable: %u cells",
                          _FlowField->GetWidth(),
                          _FlowField->GetHeight(),
                          _FlowField->CountWalkableCells());
    }
  }
}

// ----------------------------------------------------------------------------
// DrawHierarchyNode
// ----------------------------------------------------------------------------
void SceneEditor::DrawHierarchyNode( Core::EntityHandle iEntity, World::EntityWorld & ioWorld, Assets::Registry & ioAssets, SceneEditorResult & ioResult )
{
  const World::TagComponent * tag = ioWorld.GetTag(iEntity);
  const std::string label = ( tag && !tag->_Name.empty() )
    ? ( tag->_Name + "##" + std::to_string(iEntity.ToU64()) )
    : ( "Entity_" + std::to_string(iEntity._Index) + "##" + std::to_string(iEntity.ToU64()) );

  const auto children = ioWorld.GetChildren(iEntity);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
  if ( children.empty() )
    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

  const bool isSelected = ( _SelectedEntity == iEntity )
    || ( std::find(_SelectedEntities.begin(), _SelectedEntities.end(), iEntity) != _SelectedEntities.end() );
  if ( isSelected )
    flags |= ImGuiTreeNodeFlags_Selected;

  const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
  if ( ImGui::IsItemClicked() )
  {
    if ( ImGui::GetIO().KeyCtrl )
    {
      auto it = std::find(_SelectedEntities.begin(), _SelectedEntities.end(), iEntity);
      if ( it != _SelectedEntities.end() )
        _SelectedEntities.erase(it);
      else
        _SelectedEntities.push_back(iEntity);
      _SelectedEntity = iEntity;
    }
    else
    {
      SetSelectedEntity(iEntity);
    }
  }

  if ( ImGui::BeginPopupContextItem() )
  {
    if ( ImGui::MenuItem("Create Child") )
    {
      const Core::EntityHandle child = ioWorld.CreateEntity("NewChild");
      ioWorld.SetParent(child, iEntity);
      SetSelectedEntity(child);
      ioResult._WorldModified = true;
    }
    if ( ImGui::MenuItem("Duplicate") )
    {
      SetSelectedEntity(iEntity);
      DuplicateSelected(ioWorld, ioAssets);
      ioResult._WorldModified = true;
      ioResult._PhysicsDirty  = true;
    }
    if ( ImGui::MenuItem("Delete Entity") )
    {
      if ( _SelectedEntity == iEntity )
        SetSelectedEntity(Core::EntityHandle::Invalid());
      ioWorld.DestroyEntity(iEntity);
      ioResult._WorldModified = true;
      ioResult._PhysicsDirty  = true;
      ImGui::EndPopup();
      if ( open && !children.empty() )
        ImGui::TreePop();
      return;
    }
    ImGui::EndPopup();
  }

  if ( open && !children.empty() )
  {
    for ( Core::EntityHandle child : children )
      DrawHierarchyNode(child, ioWorld, ioAssets, ioResult);
    ImGui::TreePop();
  }
}

// ----------------------------------------------------------------------------
// DrawInspectorPanel
// ----------------------------------------------------------------------------
void SceneEditor::DrawInspectorPanel( World::EntityWorld & ioWorld, Assets::Registry & ioAssets, SceneEditorResult & ioResult )
{
  if ( !ImGui::Begin("Scene Inspector", &_ShowInspector) )
  {
    ImGui::End();
    return;
  }

  if ( !_SelectedEntity.IsValid() || !ioWorld.IsAlive(_SelectedEntity) )
  {
    ImGui::TextDisabled("No entity selected.");
    ImGui::End();
    return;
  }

  // Tag
  if ( World::TagComponent * tag = ioWorld.GetTag(_SelectedEntity) )
  {
    char nameBuf[128] = {};
    std::snprintf(nameBuf, sizeof(nameBuf), "%s", tag->_Name.c_str());
    if ( ImGui::InputText("Name", nameBuf, sizeof(nameBuf)) )
    {
      tag->_Name              = nameBuf;
      ioResult._WorldModified = true;
    }
    ImGui::TextDisabled("Handle: idx=%u gen=%u | GUID=%llu",
                        _SelectedEntity._Index,
                        _SelectedEntity._Generation,
                        static_cast<unsigned long long>(tag->_Guid));
  }

  ImGui::Separator();

  // Transform
  if ( World::TransformComponent * tr = ioWorld.GetTransform(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      changed |= ImGui::DragFloat3("Position", &tr->_LocalPos.x, 0.05f);

      const glm::quat curQ = glm::normalize(glm::quat(tr->_LocalRot.w, tr->_LocalRot.x, tr->_LocalRot.y, tr->_LocalRot.z));
      Vec3 eulerDeg = glm::degrees(glm::eulerAngles(curQ));
      if ( ImGui::DragFloat3("Rotation (deg)", &eulerDeg.x, 0.5f) )
      {
        const glm::quat newQ = glm::quat(glm::radians(eulerDeg));
        tr->_LocalRot = Vec4(newQ.x, newQ.y, newQ.z, newQ.w);
        changed = true;
      }

      changed |= ImGui::DragFloat3("Scale", &tr->_LocalScale.x, 0.05f, 0.001f, 1000.0f);

      if ( changed )
      {
        ioWorld.MarkTransformDirty(_SelectedEntity);
        ioWorld.MarkLightsDirty();
        ioResult._WorldModified = true;
        ioResult._PhysicsDirty  = true;
      }
    }
  }

  // Renderable
  if ( World::RenderableComponent * rend = ioWorld.GetRenderable(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Renderable", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      changed |= ImGui::Checkbox("Visible", &rend->_Visible);
      changed |= ImGui::Checkbox("Cast Shadow", &rend->_CastShadow);
      changed |= ImGui::Checkbox("Receives Decals", &rend->_ReceivesDecals);

      if ( const Assets::Mesh * mesh = ioAssets.GetMesh(rend->_Mesh) )
        ImGui::Text("Mesh: %s (%zu tris)", mesh->_Name.c_str(), mesh->TriangleCount());
      else
        ImGui::TextDisabled("Mesh: <none>");

      if ( Assets::Material * mat = ioAssets.GetMaterial(rend->_Material) )
      {
        ImGui::Text("Material: %s", mat->_Name.c_str());
        bool matChanged = false;
        matChanged |= ImGui::ColorEdit3("Albedo", &mat->_Albedo.x);
        matChanged |= ImGui::SliderFloat("Metallic", &mat->_Metallic, 0.0f, 1.0f);
        matChanged |= ImGui::SliderFloat("Roughness", &mat->_Roughness, 0.01f, 1.0f);
        matChanged |= ImGui::ColorEdit3("Emission", &mat->_Emission.x);
        if ( matChanged )
        {
          ioAssets.MarkMaterialDirty(rend->_Material);
          ioResult._AssetsModified = true;
        }
      }

      if ( changed )
      {
        ioWorld.MarkRenderableDirty(_SelectedEntity);
        ioResult._WorldModified = true;
      }
    }
  }

  // Greybox Brush
  if ( World::GreyboxBrushComponent * brush = ioWorld.GetComponent<World::GreyboxBrushComponent>(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Greybox Brush", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      const char * shapeNames[] = { "Box", "Ramp", "Stairs", "Cylinder", "Arch" };
      int shapeIdx = static_cast<int>(brush->_Shape);
      if ( ImGui::Combo("Shape", &shapeIdx, shapeNames, 5) )
      {
        brush->_Shape = static_cast<World::GreyboxShapeType>(shapeIdx);
        changed = true;
      }
      changed |= ImGui::DragFloat3("Dimensions", &brush->_Dimensions.x, 0.1f, 0.1f, 200.0f);
      if ( brush->_Shape == World::GreyboxShapeType::Stairs )
      {
        int steps = static_cast<int>(brush->_StepCount);
        if ( ImGui::SliderInt("Step Count", &steps, 2, 64) )
        {
          brush->_StepCount = static_cast<uint32_t>(steps);
          changed = true;
        }
      }
      if ( ( brush->_Shape == World::GreyboxShapeType::Cylinder ) || ( brush->_Shape == World::GreyboxShapeType::Arch ) )
      {
        int sides = static_cast<int>(brush->_Sides);
        if ( ImGui::SliderInt("Sides", &sides, 6, 64) )
        {
          brush->_Sides = static_cast<uint32_t>(sides);
          changed = true;
        }
      }
      if ( brush->_Shape == World::GreyboxShapeType::Arch )
      {
        changed |= ImGui::DragFloat("Opening Width", &brush->_ArchOpeningWidth, 0.05f, 0.2f, 100.0f);
        changed |= ImGui::DragFloat("Opening Height", &brush->_ArchOpeningHeight, 0.05f, 0.2f, 100.0f);
      }
      changed |= ImGui::ColorEdit3("Grid Color", &brush->_GridColor.x);
      changed |= ImGui::Checkbox("Auto Collider", &brush->_AutoCollider);

      if ( changed )
      {
        Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(ioWorld, ioAssets, _SelectedEntity);
        ioResult._WorldModified  = true;
        ioResult._AssetsModified = true;
        ioResult._PhysicsDirty   = true;
      }
    }
  }

  // LodGroupComponent (with 1-click QEM LOD Chain Generator & Forced Preview)
  if ( World::LodGroupComponent * lod = ioWorld.GetComponent<World::LodGroupComponent>(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("LOD Group", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      if ( ImGui::Button("Generate QEM LOD Chain (50% / 25%)") )
      {
        if ( const World::RenderableComponent * rend = ioWorld.GetRenderable(_SelectedEntity) )
        {
          if ( rend->_Mesh.IsValid() )
          {
            const std::vector<Core::MeshHandle> chain = Assets::MeshSimplifier::GenerateLodChain(
              ioAssets, rend->_Mesh, { 0.5f, 0.25f });
            lod->_LevelCount = static_cast<uint32_t>(std::min<size_t>(chain.size(), World::LodGroupComponent::kMaxLevels));
            for ( uint32_t i = 0u; i < lod->_LevelCount; ++i )
            {
              lod->_Meshes[i] = chain[i];
              if ( const Assets::Mesh * m = ioAssets.GetMesh(chain[i]) )
                lod->_MeshUris[i] = MeshKeyForLod(*m);
            }
            ioAssets.MarkMeshDirty(rend->_Mesh);
            ioWorld.MarkRenderableDirty(_SelectedEntity);
            ioResult._WorldModified  = true;
            ioResult._AssetsModified = true;
          }
        }
      }

      const char * previewLabels[] = { "Auto", "LOD 0", "LOD 1", "LOD 2", "LOD 3" };
      int forcedCombo = std::clamp(lod->_ForcedLevel + 1, 0, 4);
      if ( ImGui::Combo("Preview Override", &forcedCombo, previewLabels, 5) )
      {
        lod->_ForcedLevel = forcedCombo - 1;
        changed = true;
      }
      changed |= ImGui::DragFloat("Max Draw Distance", &lod->_MaxDrawDistance, 1.0f, 0.0f, 5000.0f);

      const uint32_t count = std::min(lod->_LevelCount, World::LodGroupComponent::kMaxLevels);
      for ( uint32_t i = 0u; i < count; ++i )
      {
        ImGui::PushID(static_cast<int>(i));
        const Assets::Mesh * m = ioAssets.GetMesh(lod->_Meshes[i]);
        const size_t tris = m ? m->TriangleCount() : 0u;
        const bool active = ( lod->_ActiveLevel == i ) && !lod->_DistanceCulled;
        ImGui::Text("%sLOD%u: %zu tris", active ? "* " : "  ", i, tris);
        ImGui::SameLine();
        changed |= ImGui::DragFloat("Max Dist", &lod->_MaxDistances[i], 0.5f, 1.0f, 2000.0f);
        ImGui::PopID();
      }

      if ( changed )
      {
        ioWorld.MarkRenderableDirty(_SelectedEntity);
        ioResult._WorldModified = true;
      }
    }
  }

  // ColliderComponent
  if ( Physics::ColliderComponent * col = ioWorld.GetComponent<Physics::ColliderComponent>(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Collider", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      const char * motionNames[] = { "Static", "Kinematic", "Dynamic" };
      int motionIdx = static_cast<int>(col->_MotionType);
      if ( ImGui::Combo("Motion Type", &motionIdx, motionNames, 3) )
      {
        col->_MotionType = static_cast<Physics::MotionType>(motionIdx);
        changed = true;
      }

      const char * shapeNames[] = { "Box", "Sphere", "Capsule", "StaticMesh", "ConvexHull", "AutoStaticMesh" };
      int shapeIdx = static_cast<int>(col->_ShapeType);
      if ( ImGui::Combo("Shape Type", &shapeIdx, shapeNames, 6) )
      {
        col->_ShapeType = static_cast<Physics::ShapeType>(shapeIdx);
        changed = true;
      }

      changed |= ImGui::Checkbox("Is Trigger", &col->_IsTrigger);
      changed |= ImGui::DragFloat3("Local Offset", &col->_LocalOffset.x, 0.05f);
      if ( col->_ShapeType == Physics::ShapeType::Box )
        changed |= ImGui::DragFloat3("Half Extents", &col->_HalfExtents.x, 0.05f, 0.01f, 500.0f);
      if ( ( col->_ShapeType == Physics::ShapeType::Sphere ) || ( col->_ShapeType == Physics::ShapeType::Capsule ) )
        changed |= ImGui::DragFloat("Radius", &col->_Radius, 0.02f, 0.01f, 100.0f);
      if ( col->_ShapeType == Physics::ShapeType::Capsule )
        changed |= ImGui::DragFloat("Half Height", &col->_HalfHeight, 0.02f, 0.01f, 100.0f);
      changed |= ImGui::SliderFloat("Friction", &col->_Friction, 0.0f, 1.0f);
      changed |= ImGui::SliderFloat("Restitution", &col->_Restitution, 0.0f, 1.0f);

      if ( changed )
      {
        col->_Dirty = true;
        ioResult._WorldModified = true;
        ioResult._PhysicsDirty  = true;
      }
    }
  }

  // AudioSourceComponent
  if ( AudioSourceComponent * aud = ioWorld.GetComponent<AudioSourceComponent>(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Audio Source", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      char idBuf[128] = {};
      std::snprintf(idBuf, sizeof(idBuf), "%s", aud->_SoundId.c_str());
      if ( ImGui::InputText("Sound ID", idBuf, sizeof(idBuf)) )
      {
        aud->_SoundId = idBuf;
        changed = true;
      }
      changed |= ImGui::SliderFloat("Volume##Aud", &aud->_Volume, 0.0f, 2.0f);
      changed |= ImGui::SliderFloat("Pitch##Aud", &aud->_Pitch, 0.1f, 4.0f);
      changed |= ImGui::Checkbox("Spatial 3D", &aud->_Spatial3D);
      if ( aud->_Spatial3D )
      {
        changed |= ImGui::DragFloat("Min Dist##Aud", &aud->_MinDistance, 0.1f, 0.1f, 100.0f);
        changed |= ImGui::DragFloat("Max Dist##Aud", &aud->_MaxDistance, 0.5f, 0.5f, 500.0f);
      }
      const char * prioNames[] = { "Low", "Normal", "High", "Critical" };
      int prioIdx = static_cast<int>(aud->_Priority);
      if ( ImGui::Combo("Priority", &prioIdx, prioNames, 4) )
      {
        aud->_Priority = static_cast<AudioPriority>(prioIdx);
        changed = true;
      }
      changed |= ImGui::Checkbox("Loop##Aud", &aud->_Loop);
      changed |= ImGui::Checkbox("Play On Start", &aud->_PlayOnStart);
      if ( changed )
        ioResult._WorldModified = true;
    }
  }

  // Light
  if ( World::LightComponent * light = ioWorld.GetLight(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      int typeIdx = static_cast<int>(light->_Type);
      const char * types[] = { "RectLight", "SphereLight", "DistantLight" };
      if ( ImGui::Combo("Light Type", &typeIdx, types, 3) )
      {
        light->_Type = static_cast<LightType>(typeIdx);
        changed = true;
      }
      changed |= ImGui::ColorEdit3("Emission##Light", &light->_Emission.x);
      changed |= ImGui::DragFloat("Intensity", &light->_Intensity, 0.05f, 0.0f, 1000.0f);
      changed |= ImGui::DragFloat("Radius", &light->_Radius, 0.05f, 0.01f, 100.0f);
      changed |= ImGui::Checkbox("Cast Shadow##Light", &light->_CastShadow);
      if ( changed )
      {
        ioWorld.MarkTransformDirty(_SelectedEntity);
        ioWorld.MarkLightsDirty();
        ioResult._WorldModified = true;
      }
    }
  }

  // Camera
  if ( World::CameraComponent * cam = ioWorld.GetCamera(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      changed |= ImGui::SliderFloat("FOV (deg)", &cam->_FovY, 15.0f, 140.0f);
      changed |= ImGui::DragFloat("Near", &cam->_Near, 0.01f, 0.001f, 100.0f);
      changed |= ImGui::DragFloat("Far", &cam->_Far, 1.0f, 1.0f, 10000.0f);
      changed |= ImGui::Checkbox("Orthographic", &cam->_Orthographic);
      changed |= ImGui::Checkbox("Active Camera", &cam->_Active);
      if ( changed )
        ioResult._WorldModified = true;
    }
  }

  // Water Surface
  if ( World::WaterSurfaceComponent * water = ioWorld.GetWaterSurface(_SelectedEntity) )
  {
    if ( ImGui::CollapsingHeader("Water Surface", ImGuiTreeNodeFlags_DefaultOpen) )
    {
      bool changed = false;
      changed |= ImGui::ColorEdit3("Shallow Color", &water->_ShallowColor.x);
      changed |= ImGui::ColorEdit3("Deep Color", &water->_DeepColor.x);
      changed |= ImGui::SliderFloat("Roughness##Water", &water->_Roughness, 0.01f, 1.0f);
      changed |= ImGui::SliderFloat("IOR##Water", &water->_IOR, 1.0f, 2.0f);
      if ( changed )
        ioResult._WorldModified = true;
    }
  }

  // Extensible Custom Game-Component Inspectors
  for ( const auto & kv : _CustomInspectors )
  {
    const World::IComponentPool * pool = ioWorld.FindCustomPoolByName(kv.first);
    if ( pool && pool->Has(_SelectedEntity) )
    {
      if ( kv.second(_SelectedEntity, ioWorld, ioAssets) )
        ioResult._WorldModified = true;
    }
  }

  ImGui::Separator();

  // Add Component menu
  if ( ImGui::Button("Add Component...") )
    ImGui::OpenPopup("AddComponentPopup");
  if ( ImGui::BeginPopup("AddComponentPopup") )
  {
    if ( !ioWorld.GetLight(_SelectedEntity) && ImGui::MenuItem("Light") )
    {
      ioWorld.AddLight(_SelectedEntity);
      ioResult._WorldModified = true;
    }
    if ( !ioWorld.GetCamera(_SelectedEntity) && ImGui::MenuItem("Camera") )
    {
      ioWorld.AddCamera(_SelectedEntity);
      ioResult._WorldModified = true;
    }
    if ( !ioWorld.GetWaterSurface(_SelectedEntity) && ImGui::MenuItem("Water Surface") )
    {
      ioWorld.AddWaterSurface(_SelectedEntity);
      ioResult._WorldModified = true;
    }
    if ( !ioWorld.HasComponent<World::LodGroupComponent>(_SelectedEntity) && ImGui::MenuItem("LOD Group") )
    {
      ioWorld.AddComponent<World::LodGroupComponent>(_SelectedEntity);
      ioResult._WorldModified = true;
    }
    if ( !ioWorld.HasComponent<Physics::ColliderComponent>(_SelectedEntity) && ImGui::MenuItem("Collider") )
    {
      ioWorld.AddComponent<Physics::ColliderComponent>(_SelectedEntity);
      ioResult._WorldModified = true;
      ioResult._PhysicsDirty  = true;
    }
    if ( !ioWorld.HasComponent<AudioSourceComponent>(_SelectedEntity) && ImGui::MenuItem("Audio Source") )
    {
      if ( !ioWorld.TryGetPool<AudioSourceComponent>() )
        RegisterAudioSourceComponentPool(ioWorld);
      ioWorld.AddComponent<AudioSourceComponent>(_SelectedEntity);
      ioResult._WorldModified = true;
    }
    ImGui::EndPopup();
  }

  ImGui::End();
}

// ----------------------------------------------------------------------------
// World Save / Save As / Open
// ----------------------------------------------------------------------------
bool SceneEditor::SaveCurrentWorld( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
  if ( _WorldFilePath.empty() )
  {
    _StatusMessage = "No world file path set.";
    return false;
  }

  std::error_code ec;
  const std::filesystem::path targetPath(_WorldFilePath);
  if ( targetPath.has_parent_path() )
    std::filesystem::create_directories(targetPath.parent_path(), ec);

  const bool ok = World::Serializer::SaveWorld(_WorldFilePath, iWorld, iAssets);
  _StatusMessage = ok
    ? ( "Saved " + targetPath.filename().string() )
    : ( "Failed to save " + _WorldFilePath );
  return ok;
}

bool SceneEditor::SaveWorldAsDialog( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  const std::filesystem::path curPath(_WorldFilePath);
  const std::filesystem::path initDir = curPath.has_parent_path()
    ? curPath.parent_path()
    : std::filesystem::current_path();

  std::filesystem::path selected;
  std::string err;
  const NativeFileDialogResult res = SaveFileDialog("json", initDir, selected, err);
  if ( res == NativeFileDialogResult::Cancelled )
    return false;
  if ( res != NativeFileDialogResult::Selected )
  {
    _StatusMessage = err.empty() ? "Save dialog failed." : err;
    return false;
  }

  std::string newPath = selected.generic_string();
  if ( ( newPath.size() < 5u ) || ( newPath.compare(newPath.size() - 5u, 5u, ".json") != 0 ) )
    newPath += ".world.json";

  _WorldFilePath = newPath;
  return SaveCurrentWorld(iWorld, iAssets);
#else
  (void)iWorld;
  (void)iAssets;
  return false;
#endif
}

bool SceneEditor::OpenWorldDialog( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  const std::filesystem::path curPath(_WorldFilePath);
  const std::filesystem::path initDir = curPath.has_parent_path()
    ? curPath.parent_path()
    : std::filesystem::current_path();

  std::filesystem::path selected;
  std::string err;
  const NativeFileDialogResult res = OpenFileDialog("json", initDir, selected, err);
  if ( res == NativeFileDialogResult::Cancelled )
    return false;
  if ( res != NativeFileDialogResult::Selected )
  {
    _StatusMessage = err.empty() ? "Open dialog failed." : err;
    return false;
  }

  const std::string newPath = selected.generic_string();
  if ( World::Serializer::LoadWorld(newPath, ioWorld, ioAssets) )
  {
    _WorldFilePath = newPath;
    SetSelectedEntity(Core::EntityHandle::Invalid());
    _StatusMessage = "Loaded " + selected.filename().string();
    return true;
  }

  _StatusMessage = "Failed to load " + newPath;
  return false;
#else
  (void)ioWorld;
  (void)ioAssets;
  return false;
#endif
}

// ----------------------------------------------------------------------------
// DrawPanels
// ----------------------------------------------------------------------------
SceneEditorResult SceneEditor::DrawPanels( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
  SceneEditorResult result;

  if ( _SelectedEntity.IsValid() && !ioWorld.IsAlive(_SelectedEntity) )
    SetSelectedEntity(Core::EntityHandle::Invalid());

  if ( _ShowHierarchy )
  {
    if ( ImGui::Begin("Scene Hierarchy", &_ShowHierarchy) )
    {
      const std::string mapName = _WorldFilePath.empty()
        ? "<unsaved>"
        : std::filesystem::path(_WorldFilePath).filename().string();
      ImGui::TextDisabled("Map: %s", mapName.c_str());

      if ( ImGui::Button("+ Entity") )
      {
        SetSelectedEntity(ioWorld.CreateEntity("Entity_" + std::to_string(ioWorld.EntityCount())));
        result._WorldModified = true;
      }
      ImGui::SameLine();
      if ( _SelectedEntity.IsValid() && ImGui::Button("Duplicate") )
      {
        DuplicateSelected(ioWorld, ioAssets);
        result._WorldModified = true;
        result._PhysicsDirty  = true;
      }

      if ( ImGui::Button("Save") )
        SaveCurrentWorld(ioWorld, ioAssets);
      ImGui::SameLine();
      if ( ImGui::Button("Save As...") )
        SaveWorldAsDialog(ioWorld, ioAssets);
      ImGui::SameLine();
      if ( ImGui::Button("Open...") )
      {
        if ( OpenWorldDialog(ioWorld, ioAssets) )
        {
          result._WorldLoaded   = true;
          result._WorldModified = true;
          result._PhysicsDirty  = true;
        }
      }
      ImGui::SameLine();
      if ( ImGui::Button("Reload") )
      {
        if ( World::Serializer::LoadWorld(_WorldFilePath, ioWorld, ioAssets) )
        {
          SetSelectedEntity(Core::EntityHandle::Invalid());
          result._WorldLoaded   = true;
          result._WorldModified = true;
          result._PhysicsDirty  = true;
          _StatusMessage        = "Reloaded " + mapName;
        }
        else
        {
          _StatusMessage = "Failed to load " + _WorldFilePath;
        }
      }

      if ( _SelectedEntity.IsValid() )
      {
        if ( ImGui::Button("Save Prefab") )
        {
          std::error_code ec;
          std::filesystem::create_directories(std::filesystem::path(_PrefabFilePath).parent_path(), ec);
          _StatusMessage = World::Serializer::SavePrefab(_PrefabFilePath, _SelectedEntity, ioWorld, ioAssets)
            ? ( "Saved prefab " + _PrefabFilePath )
            : ( "Failed to save prefab " + _PrefabFilePath );
        }
        ImGui::SameLine();
      }
      if ( ImGui::Button("Instantiate Prefab") )
      {
        const Core::EntityHandle root = World::Serializer::InstantiatePrefab(_PrefabFilePath, ioWorld, ioAssets);
        if ( root.IsValid() )
        {
          SetSelectedEntity(root);
          result._WorldModified = true;
          result._PhysicsDirty  = true;
          _StatusMessage        = "Instantiated " + _PrefabFilePath;
        }
      }

      // Gizmo controls
      ImGui::Checkbox("Gizmo", &_GizmoEnabled);
      ImGui::SameLine();
      int op = static_cast<int>(_GizmoOp);
      if ( ImGui::RadioButton("T", &op, 0) ) _GizmoOp = GizmoOperation::Translate;
      ImGui::SameLine();
      if ( ImGui::RadioButton("R", &op, 1) ) _GizmoOp = GizmoOperation::Rotate;
      ImGui::SameLine();
      if ( ImGui::RadioButton("S", &op, 2) ) _GizmoOp = GizmoOperation::Scale;
      ImGui::SameLine();
      ImGui::Checkbox("Snap", &_SnapEnabled);
      ImGui::TextDisabled("Ctrl+S: Save | Ctrl+Z/Y: Undo/Redo | Ctrl+D: Duplicate | F5: Play");

      if ( !_StatusMessage.empty() )
        ImGui::TextDisabled("%s", _StatusMessage.c_str());

      ImGui::Separator();

      const auto & handles = ioWorld.Transforms().Handles();
      for ( Core::EntityHandle entity : handles )
      {
        const World::TransformComponent * tr = ioWorld.GetTransform(entity);
        if ( tr && !tr->_Parent.IsValid() )
          DrawHierarchyNode(entity, ioWorld, ioAssets, result);
      }
    }
    ImGui::End();
  }

  if ( _ShowInspector )
    DrawInspectorPanel(ioWorld, ioAssets, result);

  if ( _ShowGreyboxPalette )
  {
    const SceneEditorResult palRes = DrawGreyboxPalette(ioWorld, ioAssets);
    result._WorldModified  = result._WorldModified  || palRes._WorldModified;
    result._AssetsModified = result._AssetsModified || palRes._AssetsModified;
    result._PhysicsDirty   = result._PhysicsDirty   || palRes._PhysicsDirty;
    result._FlowFieldBaked = result._FlowFieldBaked || palRes._FlowFieldBaked;
  }

  return result;
}

// ----------------------------------------------------------------------------
// DrawGizmo
// ----------------------------------------------------------------------------
bool SceneEditor::DrawGizmo( World::EntityWorld & ioWorld,
                             const Mat4x4 & iViewMatrix,
                             const Mat4x4 & iProjMatrix,
                             const Vec2 & iViewportPos,
                             const Vec2 & iViewportSize,
                             bool iOrthographic )
{
  _GizmoWasUsing = false;

  if ( !_GizmoEnabled || !_SelectedEntity.IsValid() || !ioWorld.IsAlive(_SelectedEntity) )
    return false;

  if ( const World::LightComponent * light = ioWorld.GetLight(_SelectedEntity) )
  {
    if ( ( light->_Type == LightType::DistantLight ) && !ioWorld.GetRenderable(_SelectedEntity) )
      return false;
  }

  World::TransformComponent * tr = ioWorld.GetTransform(_SelectedEntity);
  if ( !tr )
    return false;

  if ( tr->_Dirty )
    ioWorld.UpdateTransformHierarchy();

  ImGuizmo::SetOrthographic(iOrthographic);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetRect(iViewportPos.x, iViewportPos.y, iViewportSize.x, iViewportSize.y);
  const bool blockedByImGui =
    ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByPopup) ||
    ImGui::IsAnyItemActive();
  ImGuizmo::Enable(!blockedByImGui || ImGuizmo::IsUsing());

  ImGuizmo::OPERATION op = ImGuizmo::TRANSLATE;
  if ( GizmoOperation::Rotate == _GizmoOp )
    op = ImGuizmo::ROTATE;
  else if ( GizmoOperation::Scale == _GizmoOp )
    op = ImGuizmo::SCALE;

  const ImGuizmo::MODE mode = ( GizmoSpace::Local == _GizmoSpace ) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;

  float snapValues[3] = { _TranslateSnap, _TranslateSnap, _TranslateSnap };
  if ( GizmoOperation::Rotate == _GizmoOp )
    snapValues[0] = snapValues[1] = snapValues[2] = _RotateSnap;
  else if ( GizmoOperation::Scale == _GizmoOp )
    snapValues[0] = snapValues[1] = snapValues[2] = _ScaleSnap;

  Mat4x4 worldMat = tr->_WorldMatrix;
  const bool manipulated = ImGuizmo::Manipulate(glm::value_ptr(iViewMatrix),
                                                glm::value_ptr(iProjMatrix),
                                                op,
                                                mode,
                                                glm::value_ptr(worldMat),
                                                nullptr,
                                                _SnapEnabled ? snapValues : nullptr);
  _GizmoWasUsing = ImGuizmo::IsUsing();
  if ( !manipulated )
    return false;

  Mat4x4 localMat = worldMat;
  if ( tr->_Parent.IsValid() )
  {
    if ( const World::TransformComponent * parentTr = ioWorld.GetTransform(tr->_Parent) )
      localMat = glm::inverse(parentTr->_WorldMatrix) * worldMat;
  }

  DecomposeLocalMatrix(localMat, tr->_LocalPos, tr->_LocalRot, tr->_LocalScale);
  ioWorld.MarkTransformDirty(_SelectedEntity);
  return true;
}

// ----------------------------------------------------------------------------
// Viewport Picking & Selected GPU Instance Collection
// ----------------------------------------------------------------------------
Core::EntityHandle SceneEditor::PickEntityAtScreenPos( const World::EntityWorld & iWorld,
                                                       const Assets::Registry & iAssets,
                                                       const Vec2 & iScreenPos,
                                                       const Vec2 & iViewportPos,
                                                       const Vec2 & iViewportSize,
                                                       const Mat4x4 & iViewMatrix,
                                                       const Mat4x4 & iProjMatrix,
                                                       const Vec3 & iCameraPos,
                                                       const Vec3 & iCameraForward,
                                                       bool iOrthographic ) const
{
  if ( ( iViewportSize.x <= 1.0f ) || ( iViewportSize.y <= 1.0f ) )
    return Core::EntityHandle::Invalid();

  const float u = ( iScreenPos.x - iViewportPos.x ) / iViewportSize.x;
  const float v = ( iScreenPos.y - iViewportPos.y ) / iViewportSize.y;
  if ( ( u < 0.0f ) || ( u > 1.0f ) || ( v < 0.0f ) || ( v > 1.0f ) )
    return Core::EntityHandle::Invalid();

  const float ndcX = 2.0f * u - 1.0f;
  const float ndcY = 1.0f - 2.0f * v;

  const Mat4x4 invViewProj = glm::inverse(iProjMatrix * iViewMatrix);
  Vec3 rayOrigin = iCameraPos;
  Vec3 rayDir    = iCameraForward;

  if ( iOrthographic )
  {
    Vec4 nearPt = invViewProj * Vec4(ndcX, ndcY, 0.0f, 1.0f);
    if ( std::abs(nearPt.w) > 1e-8f )
      nearPt /= nearPt.w;
    rayOrigin = Vec3(nearPt);
    const float dirLen = glm::length(rayDir);
    if ( dirLen <= 1e-8f )
      return Core::EntityHandle::Invalid();
    rayDir /= dirLen;
  }
  else
  {
    Vec4 farPt = invViewProj * Vec4(ndcX, ndcY, 1.0f, 1.0f);
    if ( std::abs(farPt.w) > 1e-8f )
      farPt /= farPt.w;
    const Vec3 dirVec = Vec3(farPt) - rayOrigin;
    const float dirLen = glm::length(dirVec);
    if ( dirLen <= 1e-8f )
      return Core::EntityHandle::Invalid();
    rayDir = dirVec / dirLen;
  }

  Core::EntityHandle bestEntity = Core::EntityHandle::Invalid();
  float nearestDist = std::numeric_limits<float>::max();

  auto testSphere = [&]( Core::EntityHandle iEntity, const Vec3 & iCenter, float iRadius ) {
    const Vec3 oc = rayOrigin - iCenter;
    const float b = glm::dot(oc, rayDir);
    const float c = glm::dot(oc, oc) - iRadius * iRadius;
    const float disc = b * b - c;
    if ( disc < 0.0f )
      return;

    const float sqrtDisc = std::sqrt(disc);
    float t = -b - sqrtDisc;
    if ( t < 0.0f )
      t = -b + sqrtDisc;
    if ( ( t > 0.0f ) && ( t < nearestDist ) )
    {
      nearestDist = t;
      bestEntity  = iEntity;
    }
  };

  // 1. Intersect visible renderable meshes (static or posed skinned vertices)
  const auto & renderHandles = iWorld.Renderables().Handles();
  for ( Core::EntityHandle entity : renderHandles )
  {
    const World::RenderableComponent * rend = iWorld.GetRenderable(entity);
    const World::TransformComponent  * tr   = iWorld.GetTransform(entity);
    if ( !rend || !tr || !rend->_Visible )
      continue;

    const Assets::Mesh * mesh = iAssets.GetMesh(rend->_Mesh);
    if ( !mesh || mesh->_Indices.empty() )
      continue;

    const World::SkinInstanceComponent * skin = iWorld.GetSkinInstance(entity);
    const bool useSkinned = ( skin && !skin->_PosedVertices.empty() );
    const std::vector<Vec3> & vertices = useSkinned ? skin->_PosedVertices : mesh->_Vertices;
    if ( vertices.empty() )
      continue;

    if ( std::abs(glm::determinant(tr->_WorldMatrix)) < 1e-12f )
      continue;

    const Mat4x4 invWorld = glm::inverse(tr->_WorldMatrix);
    const Vec3 localOrigin = Vec3(invWorld * Vec4(rayOrigin, 1.0f));
    const Vec3 localDirRaw = Vec3(invWorld * Vec4(rayDir, 0.0f));
    const float localDirLen = glm::length(localDirRaw);
    if ( localDirLen <= 1e-8f )
      continue;
    const Vec3 localDir = localDirRaw / localDirLen;

    if ( !useSkinned )
    {
      float boxHitT = 0.0f;
      if ( !MathUtil::IntersectRayAABB(localOrigin, localDir, mesh->_LocalBounds, boxHitT) )
        continue;
    }

    const size_t vertCount = vertices.size();
    const auto & indices   = mesh->_Indices;
    for ( size_t i = 0u; i + 2u < indices.size(); i += 3u )
    {
      const int idx0 = indices[i + 0u].x;
      const int idx1 = indices[i + 1u].x;
      const int idx2 = indices[i + 2u].x;
      if ( ( idx0 < 0 ) || ( idx1 < 0 ) || ( idx2 < 0 ) ||
           ( static_cast<size_t>(idx0) >= vertCount ) ||
           ( static_cast<size_t>(idx1) >= vertCount ) ||
           ( static_cast<size_t>(idx2) >= vertCount ) )
      {
        continue;
      }

      float triHitT = 0.0f;
      if ( MathUtil::IntersectRayTriangle(
             localOrigin, localDir,
             vertices[static_cast<size_t>(idx0)],
             vertices[static_cast<size_t>(idx1)],
             vertices[static_cast<size_t>(idx2)],
             triHitT) )
      {
        const Vec3 localHit = localOrigin + localDir * triHitT;
        const Vec3 worldHit = Vec3(tr->_WorldMatrix * Vec4(localHit, 1.0f));
        const float worldDist = glm::length(worldHit - rayOrigin);
        if ( worldDist < nearestDist )
        {
          nearestDist = worldDist;
          bestEntity  = entity;
        }
      }
    }
  }

  // 2. Intersect non-distant lights (sphere proxy around light position)
  const auto & lightHandles = iWorld.Lights().Handles();
  for ( Core::EntityHandle entity : lightHandles )
  {
    const World::LightComponent     * light = iWorld.GetLight(entity);
    const World::TransformComponent * tr    = iWorld.GetTransform(entity);
    if ( !light || !tr || ( light->_Type == LightType::DistantLight ) )
      continue;

    const float radius = std::max(light->_Radius, 0.2f);
    testSphere(entity, Vec3(tr->_WorldMatrix[3]), radius);
  }

  // 3. Intersect non-renderable entities carrying custom component pools (markers/spawns/stations)
  const auto & allTags = iWorld.Tags().Handles();
  for ( Core::EntityHandle entity : allTags )
  {
    if ( !iWorld.IsAlive(entity) || iWorld.GetRenderable(entity) || iWorld.GetLight(entity) )
      continue;

    bool hasCustomPool = false;
    for ( const auto & poolPtr : iWorld.CustomPools() )
    {
      if ( poolPtr && poolPtr->Has(entity) )
      {
        hasCustomPool = true;
        break;
      }
    }
    if ( !hasCustomPool )
      continue;

    if ( const World::TransformComponent * tr = iWorld.GetTransform(entity) )
      testSphere(entity, Vec3(tr->_WorldMatrix[3]), 0.45f);
  }

  return bestEntity;
}

bool SceneEditor::ProcessViewportPicking( const World::EntityWorld & iWorld,
                                          const Assets::Registry & iAssets,
                                          const Vec2 & iViewportPos,
                                          const Vec2 & iViewportSize,
                                          const Mat4x4 & iViewMatrix,
                                          const Mat4x4 & iProjMatrix,
                                          const Vec3 & iCameraPos,
                                          const Vec3 & iCameraForward,
                                          bool iOrthographic )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  ImGuiIO & io = ImGui::GetIO();
  const bool rmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
  const bool mmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);

  if ( ImGui::IsMouseClicked(ImGuiMouseButton_Left) )
  {
    if ( !io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() && !io.KeyAlt && !rmbDown && !mmbDown )
    {
      _LmbPickArmed    = true;
      _LmbPickPressPos = Vec2(io.MousePos.x, io.MousePos.y);
    }
    else
    {
      _LmbPickArmed = false;
    }
  }

  if ( _LmbPickArmed )
  {
    if ( ImGuizmo::IsUsing() || io.WantCaptureMouse || io.KeyAlt || rmbDown || mmbDown )
    {
      _LmbPickArmed = false;
    }
    else
    {
      const Vec2 curPos(io.MousePos.x, io.MousePos.y);
      if ( glm::length(curPos - _LmbPickPressPos) > 5.0f )
        _LmbPickArmed = false;
    }
  }

  if ( _LmbPickArmed && ImGui::IsMouseReleased(ImGuiMouseButton_Left) )
  {
    _LmbPickArmed = false;
    const Vec2 clickPos(io.MousePos.x, io.MousePos.y);
    const Core::EntityHandle picked = PickEntityAtScreenPos(
      iWorld, iAssets, clickPos, iViewportPos, iViewportSize,
      iViewMatrix, iProjMatrix, iCameraPos, iCameraForward, iOrthographic);

    if ( io.KeyCtrl && picked.IsValid() )
    {
      auto it = std::find(_SelectedEntities.begin(), _SelectedEntities.end(), picked);
      if ( it != _SelectedEntities.end() )
      {
        _SelectedEntities.erase(it);
        _SelectedEntity = _SelectedEntities.empty() ? Core::EntityHandle::Invalid() : _SelectedEntities.back();
      }
      else
      {
        _SelectedEntities.push_back(picked);
        _SelectedEntity = picked;
      }
    }
    else
    {
      SetSelectedEntity(picked);
    }
    return true;
  }

  return false;
#else
  (void)iWorld;
  (void)iAssets;
  (void)iViewportPos;
  (void)iViewportSize;
  (void)iViewMatrix;
  (void)iProjMatrix;
  (void)iCameraPos;
  (void)iCameraForward;
  (void)iOrthographic;
  return false;
#endif
}

void SceneEditor::CollectSelectedGpuInstances( const World::EntityWorld & iWorld,
                                               const Render::GpuScene & iGpuScene,
                                               std::vector<uint32_t> & oInstances ) const
{
  oInstances.clear();

  std::vector<Core::EntityHandle> roots;
  if ( !_SelectedEntities.empty() )
    roots = _SelectedEntities;
  else if ( _SelectedEntity.IsValid() )
    roots.push_back(_SelectedEntity);

  if ( roots.empty() )
    return;

  std::unordered_set<uint32_t> seen;
  std::vector<Core::EntityHandle> stack = roots;
  while ( !stack.empty() )
  {
    const Core::EntityHandle cur = stack.back();
    stack.pop_back();
    if ( !cur.IsValid() || !iWorld.IsAlive(cur) )
      continue;

    const uint32_t instIdx = iGpuScene.GetInstanceIndex(cur);
    if ( ( instIdx != 0xFFFFFFFFu ) && seen.insert(instIdx).second )
      oInstances.push_back(instIdx);

    const std::vector<Core::EntityHandle> children = iWorld.GetChildren(cur);
    for ( Core::EntityHandle child : children )
      stack.push_back(child);
  }
}

} // namespace RTRT::Framework
