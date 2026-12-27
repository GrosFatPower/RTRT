#include <RTRT/Framework/Editor/AnimationEditorPanel.h>
#include <RTRT/Assets/AnimMetadata.h>

#include "imgui.h"
#include "ImGuizmo.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// Draw
// ----------------------------------------------------------------------------
bool AnimationEditorPanel::Draw( bool & ioOpen,
                                 World::EntityWorld & ioWorld,
                                 Assets::Registry & ioAssets,
                                 Core::EntityHandle iSelectedEntity )
{
  if ( !ioOpen )
    return false;

  bool modified = false;

  if ( ImGui::Begin("Animation Editor", &ioOpen) )
  {
    Core::EntityHandle animEntity = iSelectedEntity;
    World::AnimatorComponent * anim = animEntity.IsValid() ? ioWorld.GetAnimator(animEntity) : nullptr;

    // Walk ancestors if user clicked a child mesh/joint of a rigged glTF root
    if ( !anim && iSelectedEntity.IsValid() )
    {
      Core::EntityHandle walk = iSelectedEntity;
      while ( walk.IsValid() )
      {
        if ( World::AnimatorComponent * ancestorAnim = ioWorld.GetAnimator(walk) )
        {
          animEntity = walk;
          anim       = ancestorAnim;
          break;
        }
        const World::TransformComponent * tr = ioWorld.GetTransform(walk);
        walk = tr ? tr->_Parent : Core::EntityHandle::Invalid();
      }
    }

    // Auto-target single scene animator when nothing is selected
    if ( !anim && ( ioWorld.Animators().Size() == 1u ) )
    {
      animEntity = ioWorld.Animators().Handles().front();
      anim       = ioWorld.GetAnimator(animEntity);
    }

    Core::EntityHandle skinEntity = iSelectedEntity;
    World::SkinInstanceComponent * skin = skinEntity.IsValid() ? ioWorld.GetSkinInstance(skinEntity) : nullptr;
    if ( !skin )
    {
      const Core::EntityHandle searchRoot = animEntity.IsValid() ? animEntity : iSelectedEntity;
      if ( searchRoot.IsValid() )
      {
        std::vector<Core::EntityHandle> stack = { searchRoot };
        while ( !stack.empty() && !skin )
        {
          const Core::EntityHandle cur = stack.back();
          stack.pop_back();
          if ( World::SkinInstanceComponent * curSkin = ioWorld.GetSkinInstance(cur) )
          {
            skinEntity = cur;
            skin       = curSkin;
            break;
          }
          const std::vector<Core::EntityHandle> children = ioWorld.GetChildren(cur);
          for ( Core::EntityHandle child : children )
            stack.push_back(child);
        }
      }
      if ( !skin && !ioWorld.SkinInstances().Empty() )
      {
        skinEntity = ioWorld.SkinInstances().Handles().front();
        skin       = ioWorld.GetSkinInstance(skinEntity);
      }
    }

    Assets::Skeleton * skel = ( skin && skin->_Skeleton.IsValid() ) ? ioAssets.GetSkeleton(skin->_Skeleton) : nullptr;

    if ( !anim && !skel )
    {
      ImGui::TextDisabled("Select an entity with an AnimatorComponent or SkinInstanceComponent.");
    }

    // Clip Timeline & Crossfade Previewer
    if ( anim )
    {
      if ( ImGui::CollapsingHeader("Timeline & Crossfade", ImGuiTreeNodeFlags_DefaultOpen) )
      {
        Assets::AnimationClip * clip = anim->_Clip.IsValid() ? ioAssets.GetAnimClip(anim->_Clip) : nullptr;
        if ( ImGui::Checkbox("Playing", &anim->_Playing) )
        {
          if ( anim->_Playing && anim->_Finished )
          {
            anim->_Time     = 0.0f;
            anim->_Finished = false;
            ioWorld.EvaluateAnimatorPose(animEntity, ioAssets, true);
          }
          modified = true;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Loop", &anim->_Loop);
        ImGui::DragFloat("Speed", &anim->_Speed, 0.05f, 0.0f, 4.0f);

        if ( clip && ( clip->_Duration > 1e-4f ) )
        {
          if ( ImGui::SliderFloat("Time (s)", &anim->_Time, 0.0f, clip->_Duration) )
          {
            anim->_Finished = false;
            ioWorld.EvaluateAnimatorPose(animEntity, ioAssets, false);
            modified = true;
          }
          ImGui::TextDisabled("Active Clip: %s (%.2fs)", clip->_Name.c_str(), clip->_Duration);
        }

        const auto & clipHandles = ioAssets.AnimClipHandles();
        if ( !clipHandles.empty() )
        {
          _CrossfadeClipIdx = std::clamp(_CrossfadeClipIdx, 0, static_cast<int>(clipHandles.size()) - 1);
          const Assets::AnimationClip * previewClip = ioAssets.GetAnimClip(clipHandles[static_cast<size_t>(_CrossfadeClipIdx)]);
          if ( ImGui::BeginCombo("Target Clip", previewClip ? previewClip->_Name.c_str() : "") )
          {
            for ( int i = 0; i < static_cast<int>(clipHandles.size()); ++i )
            {
              const Assets::AnimationClip * c = ioAssets.GetAnimClip(clipHandles[static_cast<size_t>(i)]);
              if ( c && ImGui::Selectable(c->_Name.c_str(), i == _CrossfadeClipIdx) )
                _CrossfadeClipIdx = i;
            }
            ImGui::EndCombo();
          }
          ImGui::SliderFloat("Blend Duration (s)", &_CrossfadeDuration, 0.0f, 2.0f);
          if ( ImGui::Button("Crossfade A -> B") )
          {
            anim->CrossfadeTo(clipHandles[static_cast<size_t>(_CrossfadeClipIdx)], _CrossfadeDuration, anim->_Loop, anim->_Speed);
            ioWorld.EvaluateAnimatorPose(animEntity, ioAssets, _CrossfadeDuration <= 1e-4f);
            modified = true;
          }
        }

        // AnimEvents authoring
        if ( clip )
        {
          ImGui::Separator();
          ImGui::Text("Events (%zu)", clip->_Events.size());
          for ( size_t i = 0u; i < clip->_Events.size(); ++i )
          {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Text("%.2f : %s", clip->_Events[i]._NormalizedTime, clip->_Events[i]._EventName.c_str());
            ImGui::SameLine();
            if ( ImGui::SmallButton("X") )
            {
              clip->_Events.erase(clip->_Events.begin() + static_cast<ptrdiff_t>(i));
              ImGui::PopID();
              modified = true;
              break;
            }
            ImGui::PopID();
          }

          char evBuf[64] = {};
          std::snprintf(evBuf, sizeof(evBuf), "%s", _NewEventName.c_str());
          if ( ImGui::InputText("Event Name", evBuf, sizeof(evBuf)) )
            _NewEventName = evBuf;
          ImGui::SliderFloat("Event Time (0..1)", &_NewEventNormTime, 0.0f, 1.0f);
          if ( ImGui::Button("+ Add Event") && !_NewEventName.empty() )
          {
            Assets::AnimEvent ev;
            ev._NormalizedTime = _NewEventNormTime;
            ev._EventName      = _NewEventName;
            clip->_Events.push_back(std::move(ev));
            modified = true;
          }
        }
      }
    }

    // Skeleton Joint Tree & Bone Sockets
    if ( skel )
    {
      if ( ImGui::CollapsingHeader("Skeleton Joints & Sockets", ImGuiTreeNodeFlags_DefaultOpen) )
      {
        ImGui::Checkbox("3D Socket Gizmo", &_EnableSocketGizmo);

        const size_t jointCount = skel->_JointNames.size();
        if ( jointCount > 0u )
        {
          ImGui::BeginChild("JointList", ImVec2(0.0f, 120.0f), true);
          for ( size_t i = 0u; i < jointCount; ++i )
          {
            const bool selected = ( _SelectedJointIdx == static_cast<int>(i) );
            if ( ImGui::Selectable(skel->_JointNames[i].c_str(), selected) )
              _SelectedJointIdx = static_cast<int>(i);
          }
          ImGui::EndChild();
        }

        char sockBuf[64] = {};
        std::snprintf(sockBuf, sizeof(sockBuf), "%s", _NewSocketName.c_str());
        if ( ImGui::InputText("Socket Name", sockBuf, sizeof(sockBuf)) )
          _NewSocketName = sockBuf;

        if ( ImGui::Button("+ Add Socket") && !_NewSocketName.empty() && ( _SelectedJointIdx >= 0 ) )
        {
          Assets::SkeletonSocket sock;
          sock._Name       = _NewSocketName;
          sock._JointIndex = _SelectedJointIdx;
          if ( static_cast<size_t>(_SelectedJointIdx) < skel->_JointNames.size() )
            sock._JointName = skel->_JointNames[static_cast<size_t>(_SelectedJointIdx)];
          skel->_Sockets.push_back(std::move(sock));
          _SelectedSocketIdx = static_cast<int>(skel->_Sockets.size()) - 1;
          modified = true;
        }

        for ( size_t i = 0u; i < skel->_Sockets.size(); ++i )
        {
          ImGui::PushID(static_cast<int>(1000u + i));
          Assets::SkeletonSocket & s = skel->_Sockets[i];
          const bool selected = ( _SelectedSocketIdx == static_cast<int>(i) );
          if ( ImGui::Selectable(s._Name.c_str(), selected) )
            _SelectedSocketIdx = static_cast<int>(i);
          if ( selected )
          {
            modified |= ImGui::DragFloat3("Local Pos", &s._LocalPos.x, 0.01f);
            modified |= ImGui::DragFloat3("Local Scale", &s._LocalScale.x, 0.01f, 0.01f, 10.0f);
          }
          ImGui::PopID();
        }
      }
    }

    // Sidecar .animmeta.json Save / Load
    ImGui::Separator();
    char metaBuf[256] = {};
    std::snprintf(metaBuf, sizeof(metaBuf), "%s", _MetaFilePath.c_str());
    if ( ImGui::InputText("Sidecar Path", metaBuf, sizeof(metaBuf)) )
      _MetaFilePath = metaBuf;

    if ( ImGui::Button("Save .animmeta.json") )
    {
      std::error_code ec;
      std::filesystem::create_directories(std::filesystem::path(_MetaFilePath).parent_path(), ec);
      _StatusMessage = Assets::AnimMetadata::SaveSidecarFile(_MetaFilePath, ioAssets, ioAssets.SkeletonHandles(), ioAssets.AnimClipHandles())
        ? ( "Saved " + _MetaFilePath )
        : ( "Failed to save " + _MetaFilePath );
    }
    ImGui::SameLine();
    if ( ImGui::Button("Load .animmeta.json") )
    {
      _StatusMessage = Assets::AnimMetadata::LoadSidecarFile(_MetaFilePath, ioAssets)
        ? ( "Loaded " + _MetaFilePath )
        : ( "Failed to load " + _MetaFilePath );
      modified = true;
    }

    if ( !_StatusMessage.empty() )
      ImGui::TextDisabled("%s", _StatusMessage.c_str());
  }
  ImGui::End();

  return modified;
}

// ----------------------------------------------------------------------------
// DrawSocketGizmo
// ----------------------------------------------------------------------------
bool AnimationEditorPanel::DrawSocketGizmo( World::EntityWorld & ioWorld,
                                            Assets::Registry & ioAssets,
                                            Core::EntityHandle iSelectedEntity,
                                            const Mat4x4 & iViewMatrix,
                                            const Mat4x4 & iProjMatrix,
                                            const Vec2 & iViewportPos,
                                            const Vec2 & iViewportSize )
{
  if ( !_EnableSocketGizmo || ( _SelectedSocketIdx < 0 ) )
    return false;

  const World::SkinInstanceComponent * skin = iSelectedEntity.IsValid() ? ioWorld.GetSkinInstance(iSelectedEntity) : nullptr;
  if ( !skin && iSelectedEntity.IsValid() )
  {
    std::vector<Core::EntityHandle> stack = { iSelectedEntity };
    while ( !stack.empty() && !skin )
    {
      const Core::EntityHandle cur = stack.back();
      stack.pop_back();
      skin = ioWorld.GetSkinInstance(cur);
      if ( !skin )
      {
        for ( Core::EntityHandle child : ioWorld.GetChildren(cur) )
          stack.push_back(child);
      }
    }
  }
  if ( !skin && !ioWorld.SkinInstances().Empty() )
    skin = ioWorld.GetSkinInstance(ioWorld.SkinInstances().Handles().front());

  if ( !skin || !skin->_Skeleton.IsValid() )
    return false;

  Assets::Skeleton * skel = ioAssets.GetSkeleton(skin->_Skeleton);
  if ( !skel || ( static_cast<size_t>(_SelectedSocketIdx) >= skel->_Sockets.size() ) )
    return false;

  Assets::SkeletonSocket & sock = skel->_Sockets[static_cast<size_t>(_SelectedSocketIdx)];
  if ( ( sock._JointIndex < 0 ) || ( static_cast<size_t>(sock._JointIndex) >= skin->_JointEntities.size() ) )
    return false;

  const World::TransformComponent * jointTr = ioWorld.GetTransform(skin->_JointEntities[static_cast<size_t>(sock._JointIndex)]);
  if ( !jointTr )
    return false;

  Mat4x4 socketWorld = jointTr->_WorldMatrix * sock.ComputeLocalMatrix();

  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetRect(iViewportPos.x, iViewportPos.y, iViewportSize.x, iViewportSize.y);

  if ( !ImGuizmo::Manipulate(glm::value_ptr(iViewMatrix),
                             glm::value_ptr(iProjMatrix),
                             ImGuizmo::TRANSLATE,
                             ImGuizmo::LOCAL,
                             glm::value_ptr(socketWorld)) )
  {
    return false;
  }

  const Mat4x4 local = glm::inverse(jointTr->_WorldMatrix) * socketWorld;
  sock._LocalPos = Vec3(local[3]);
  return true;
}

} // namespace RTRT::Framework
