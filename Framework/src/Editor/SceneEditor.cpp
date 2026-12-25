#include <RTRT/Framework/Editor/SceneEditor.h>

#include <RTRT/World/Serializer.h>

#include "imgui.h"
#include "ImGuizmo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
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

} // namespace

// ----------------------------------------------------------------------------
// DrawHierarchyNode
// ----------------------------------------------------------------------------
void SceneEditor::DrawHierarchyNode( Core::EntityHandle iEntity, World::EntityWorld & ioWorld, SceneEditorResult & ioResult )
{
  const World::TagComponent * tag = ioWorld.GetTag(iEntity);
  const std::string label = ( tag && !tag->_Name.empty() )
    ? ( tag->_Name + "##" + std::to_string(iEntity.ToU64()) )
    : ( "Entity_" + std::to_string(iEntity._Index) + "##" + std::to_string(iEntity.ToU64()) );

  const auto children = ioWorld.GetChildren(iEntity);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
  if ( children.empty() )
    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if ( _SelectedEntity == iEntity )
    flags |= ImGuiTreeNodeFlags_Selected;

  const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
  if ( ImGui::IsItemClicked() )
    _SelectedEntity = iEntity;

  if ( ImGui::BeginPopupContextItem() )
  {
    if ( ImGui::MenuItem("Create Child") )
    {
      const Core::EntityHandle child = ioWorld.CreateEntity("NewChild");
      ioWorld.SetParent(child, iEntity);
      _SelectedEntity         = child;
      ioResult._WorldModified = true;
    }
    if ( ImGui::MenuItem("Delete Entity") )
    {
      if ( _SelectedEntity == iEntity )
        _SelectedEntity = Core::EntityHandle::Invalid();
      ioWorld.DestroyEntity(iEntity);
      ioResult._WorldModified = true;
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
      DrawHierarchyNode(child, ioWorld, ioResult);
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
    ImGui::EndPopup();
  }

  ImGui::End();
}

// ----------------------------------------------------------------------------
// DrawPanels
// ----------------------------------------------------------------------------
SceneEditorResult SceneEditor::DrawPanels( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
  SceneEditorResult result;

  if ( _SelectedEntity.IsValid() && !ioWorld.IsAlive(_SelectedEntity) )
    _SelectedEntity = Core::EntityHandle::Invalid();

  if ( _ShowHierarchy )
  {
    if ( ImGui::Begin("Scene Hierarchy", &_ShowHierarchy) )
    {
      if ( ImGui::Button("+ Entity") )
      {
        _SelectedEntity       = ioWorld.CreateEntity("Entity_" + std::to_string(ioWorld.EntityCount()));
        result._WorldModified = true;
      }
      ImGui::SameLine();
      if ( ImGui::Button("Save World") )
      {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(_WorldFilePath).parent_path(), ec);
        _StatusMessage = World::Serializer::SaveWorld(_WorldFilePath, ioWorld, ioAssets)
          ? ( "Saved " + _WorldFilePath )
          : ( "Failed to save " + _WorldFilePath );
      }
      ImGui::SameLine();
      if ( ImGui::Button("Load World") )
      {
        if ( World::Serializer::LoadWorld(_WorldFilePath, ioWorld, ioAssets) )
        {
          _SelectedEntity       = Core::EntityHandle::Invalid();
          result._WorldLoaded   = true;
          result._WorldModified = true;
          _StatusMessage        = "Loaded " + _WorldFilePath;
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
          _SelectedEntity       = root;
          result._WorldModified = true;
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
      ImGui::TextDisabled("Hold LCtrl: Scale | LShift: Rotate");

      if ( !_StatusMessage.empty() )
        ImGui::TextDisabled("%s", _StatusMessage.c_str());

      ImGui::Separator();

      const auto & handles = ioWorld.Transforms().Handles();
      for ( Core::EntityHandle entity : handles )
      {
        const World::TransformComponent * tr = ioWorld.GetTransform(entity);
        if ( tr && !tr->_Parent.IsValid() )
          DrawHierarchyNode(entity, ioWorld, result);
      }
    }
    ImGui::End();
  }

  if ( _ShowInspector )
    DrawInspectorPanel(ioWorld, ioAssets, result);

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
  // Note: Do not gate on io.WantCaptureMouse because ImGuizmo itself calls
  // ImGui::CaptureMouseFromApp() on hover, which would toggle Enable() on/off
  // every other frame (causing visible blinking and missed clicks).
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
  if ( !ImGuizmo::Manipulate(glm::value_ptr(iViewMatrix),
                             glm::value_ptr(iProjMatrix),
                             op,
                             mode,
                             glm::value_ptr(worldMat),
                             nullptr,
                             _SnapEnabled ? snapValues : nullptr) )
  {
    return false;
  }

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

} // namespace RTRT::Framework
