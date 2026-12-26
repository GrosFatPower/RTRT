#include <RTRT/Framework/Editor/ParticleEditorPanel.h>

#include "imgui.h"

#include <cstdio>
#include <filesystem>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// Draw
// ----------------------------------------------------------------------------
bool ParticleEditorPanel::Draw( bool & ioOpen,
                                Render::ParticleSystem * ioParticles,
                                const Assets::Registry * iRegistry,
                                float iDeltaTime )
{
  if ( !ioOpen )
    return false;

  bool modified = false;

  if ( ImGui::Begin("Particle Editor (.vfx.json)", &ioOpen) )
  {
    char nameBuf[128] = {};
    std::snprintf(nameBuf, sizeof(nameBuf), "%s", _Preset._Name.c_str());
    if ( ImGui::InputText("Preset Name", nameBuf, sizeof(nameBuf)) )
    {
      _Preset._Name = nameBuf;
      modified = true;
    }

    const char * renderModes[] = { "Billboard", "VelocityStretched", "Mesh3D" };
    int rm = static_cast<int>(_Preset._RenderMode);
    if ( ImGui::Combo("Render Mode", &rm, renderModes, 3) )
    {
      _Preset._RenderMode = static_cast<Render::ParticleRenderMode>(rm);
      modified = true;
    }

    const char * blendModes[] = { "PremultipliedAlpha", "Additive" };
    int bm = static_cast<int>(_Preset._BlendMode);
    if ( ImGui::Combo("Blend Mode", &bm, blendModes, 2) )
    {
      _Preset._BlendMode = static_cast<Render::ParticleBlendMode>(bm);
      modified = true;
    }

    int burstCount = static_cast<int>(_Preset._BurstCount);
    if ( ImGui::SliderInt("Burst Count", &burstCount, 1, 256) )
    {
      _Preset._BurstCount = static_cast<uint32_t>(burstCount);
      modified = true;
    }

    modified |= ImGui::DragFloat("Emit Rate", &_Preset._EmitRate, 1.0f, 0.0f, 1000.0f);
    modified |= ImGui::DragFloat2("Lifetime Range", &_Preset._LifetimeRange.x, 0.05f, 0.05f, 20.0f);
    modified |= ImGui::DragFloat2("Speed Range", &_Preset._SpeedRange.x, 0.1f, 0.0f, 80.0f);
    modified |= ImGui::SliderFloat("Spread Cone (deg)", &_Preset._SpreadConeDegrees, 0.0f, 180.0f);
    modified |= ImGui::DragFloat3("Gravity", &_Preset._Gravity.x, 0.1f, -50.0f, 50.0f);
    modified |= ImGui::SliderFloat("Linear Drag", &_Preset._LinearDrag, 0.0f, 10.0f);
    modified |= ImGui::DragFloat2("Start Size Range", &_Preset._StartSizeRange.x, 0.01f, 0.01f, 10.0f);
    modified |= ImGui::SliderFloat("End Size Scale", &_Preset._EndSizeScale, 0.0f, 4.0f);
    modified |= ImGui::ColorEdit4("Start HDR Color", &_Preset._StartColorHdr.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
    modified |= ImGui::ColorEdit4("End HDR Color", &_Preset._EndColorHdr.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
    modified |= ImGui::Checkbox("Floor Bounce", &_Preset._FloorBounceEnabled);
    if ( _Preset._FloorBounceEnabled )
    {
      modified |= ImGui::DragFloat("Floor Y", &_Preset._FloorBounceY, 0.05f);
      modified |= ImGui::SliderFloat("Restitution", &_Preset._BounceRestitution, 0.0f, 1.0f);
      modified |= ImGui::SliderFloat("Friction", &_Preset._BounceFriction, 0.0f, 1.0f);
    }

    if ( _Preset._RenderMode == Render::ParticleRenderMode::Mesh3D )
    {
      if ( iRegistry )
      {
        const auto & meshHandles = iRegistry->MeshHandles();
        if ( !iRegistry->GetMesh(_Preset._MeshHandle) )
        {
          if ( !_Preset._MeshAssetKey.empty() )
            _Preset._MeshHandle = iRegistry->FindMesh(_Preset._MeshAssetKey);

          if ( !iRegistry->GetMesh(_Preset._MeshHandle) )
          {
            for ( Core::MeshHandle mh : meshHandles )
            {
              if ( const Assets::Mesh * m = iRegistry->GetMesh(mh); m && !m->_Indices.empty() )
              {
                _Preset._MeshHandle   = mh;
                _Preset._MeshAssetKey = !m->_SourcePath.empty() ? m->_SourcePath : m->_Name;
                modified              = true;
                break;
              }
            }
          }
        }

        const Assets::Mesh * curMesh = iRegistry->GetMesh(_Preset._MeshHandle);
        const std::string curLabel = curMesh
          ? ( ( !curMesh->_Name.empty() ? curMesh->_Name : curMesh->_SourcePath ) + " (" + std::to_string(curMesh->_Indices.size() / 3u) + " tris)" )
          : std::string("(none)");

        if ( ImGui::BeginCombo("Mesh Asset", curLabel.c_str()) )
        {
          for ( size_t i = 0u; i < meshHandles.size(); ++i )
          {
            const Core::MeshHandle mh = meshHandles[i];
            const Assets::Mesh * m = iRegistry->GetMesh(mh);
            if ( !m || m->_Indices.empty() )
              continue;

            const bool isSelected = ( mh == _Preset._MeshHandle );
            const std::string itemLabel = ( !m->_Name.empty() ? m->_Name : m->_SourcePath )
              + " (" + std::to_string(m->_Indices.size() / 3u) + " tris)";
            ImGui::PushID(static_cast<int>(i));
            if ( ImGui::Selectable(itemLabel.c_str(), isSelected) )
            {
              _Preset._MeshHandle   = mh;
              _Preset._MeshAssetKey = !m->_SourcePath.empty() ? m->_SourcePath : m->_Name;
              modified              = true;
            }
            if ( isSelected )
              ImGui::SetItemDefaultFocus();
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
      }

      char meshKeyBuf[128] = {};
      std::snprintf(meshKeyBuf, sizeof(meshKeyBuf), "%s", _Preset._MeshAssetKey.c_str());
      if ( ImGui::InputText("Mesh Asset Key", meshKeyBuf, sizeof(meshKeyBuf)) )
      {
        _Preset._MeshAssetKey = meshKeyBuf;
        _Preset._MeshHandle   = Core::MeshHandle::Invalid();
        modified              = true;
      }
      modified |= ImGui::SliderFloat("Mesh Roughness", &_Preset._MeshRoughness, 0.02f, 1.0f);
    }

    ImGui::Separator();
    ImGui::DragFloat3("Burst Origin", &_BurstOrigin.x, 0.1f);
    if ( ioParticles )
    {
      if ( ImGui::Button("Spawn Test Burst") )
      {
        ioParticles->RegisterPreset(_Preset);
        ioParticles->SpawnBurst(_Preset, _BurstOrigin, Vec3(0.0f, 1.0f, 0.0f), 0u, iRegistry);
      }
      ImGui::SameLine();
      ImGui::Checkbox("Auto Repeat", &_AutoRepeatBurst);
      if ( _AutoRepeatBurst )
      {
        ImGui::DragFloat("Repeat Interval (s)", &_RepeatIntervalSec, 0.05f, 0.1f, 10.0f);
        _RepeatTimer += iDeltaTime;
        if ( _RepeatTimer >= _RepeatIntervalSec )
        {
          _RepeatTimer = 0.0f;
          ioParticles->RegisterPreset(_Preset);
          ioParticles->SpawnBurst(_Preset, _BurstOrigin, Vec3(0.0f, 1.0f, 0.0f), 0u, iRegistry);
        }
      }
      ImGui::TextDisabled("Active: %u / %u | Billboards: %u | Meshes: %u",
                          ioParticles->ActiveParticleCount(),
                          ioParticles->GetMaxParticles(),
                          ioParticles->LastRenderedBillboardCount(),
                          ioParticles->LastRenderedMeshParticleCount());
    }
    else
    {
      ImGui::TextDisabled("No active ParticleSystem bound to editor.");
    }

    ImGui::Separator();
    char pathBuf[256] = {};
    std::snprintf(pathBuf, sizeof(pathBuf), "%s", _PresetFilePath.c_str());
    if ( ImGui::InputText("VFX Path", pathBuf, sizeof(pathBuf)) )
      _PresetFilePath = pathBuf;

    if ( ImGui::Button("Save .vfx.json") )
    {
      std::error_code ec;
      std::filesystem::create_directories(std::filesystem::path(_PresetFilePath).parent_path(), ec);
      std::string err;
      _StatusMessage = Render::ParticlePresetDesc::SaveToFile(_Preset, _PresetFilePath, &err)
        ? ( "Saved " + _PresetFilePath )
        : ( "Save failed: " + err );
    }
    ImGui::SameLine();
    if ( ImGui::Button("Load .vfx.json") )
    {
      std::string err;
      if ( Render::ParticlePresetDesc::LoadFromFile(_PresetFilePath, _Preset, &err) )
      {
        _StatusMessage = "Loaded " + _PresetFilePath;
        modified = true;
      }
      else
      {
        _StatusMessage = "Load failed: " + err;
      }
    }

    if ( !_StatusMessage.empty() )
      ImGui::TextDisabled("%s", _StatusMessage.c_str());
  }
  ImGui::End();

  return modified;
}

} // namespace RTRT::Framework
