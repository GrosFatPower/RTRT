#include <RTRT/Framework/Editor/EditorWorkspace.h>

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
#include "imgui.h"
#endif

namespace RTRT::Framework
{

void EditorWorkspace::CaptureBaseline( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  _History.CaptureBaseline(iWorld, iAssets);
#else
  (void)iWorld;
  (void)iAssets;
#endif
}

void EditorWorkspace::HandleHotkeys( World::EntityWorld & ioWorld, Assets::Registry & ioAssets )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  const ImGuiIO & io = ImGui::GetIO();
  if ( io.WantTextInput )
    return;

  Core::EntityHandle selected = _SceneEditor.GetSelectedEntity();

  if ( io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) )
  {
    if ( _History.Undo(ioWorld, ioAssets, &selected) )
      _SceneEditor.SetSelectedEntity(selected);
  }
  else if ( io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false) )
  {
    if ( _History.Redo(ioWorld, ioAssets, &selected) )
      _SceneEditor.SetSelectedEntity(selected);
  }
  else if ( io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false) && !_History.IsPlaying() )
  {
    if ( _SceneEditor.DuplicateSelected(ioWorld, ioAssets).IsValid() )
      _History.RecordSnapshot("Duplicate", ioWorld, ioAssets);
  }
  else if ( io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false) && !_History.IsPlaying() )
  {
    _SceneEditor.SaveCurrentWorld(ioWorld, ioAssets);
  }

  if ( ImGui::IsKeyPressed(ImGuiKey_F3, false) )
    _ShowTelemetry = !_ShowTelemetry;

  if ( ImGui::IsKeyPressed(ImGuiKey_F5, false) )
  {
    if ( io.KeyShift || _History.IsPlaying() )
    {
      if ( _History.ExitPlayMode(ioWorld, ioAssets, &selected) )
        _SceneEditor.SetSelectedEntity(selected);
    }
    else
    {
      _History.EnterPlayMode(ioWorld, ioAssets);
    }
  }
#else
  (void)ioWorld;
  (void)ioAssets;
#endif
}

SceneEditorResult EditorWorkspace::DrawWorkspace( World::EntityWorld & ioWorld,
                                                  Assets::Registry & ioAssets,
                                                  Render::ParticleSystem * ioParticles,
                                                  float iDeltaTime )
{
  SceneEditorResult result;

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  HandleHotkeys(ioWorld, ioAssets);

  if ( _ShowDockspace )
  {
    ImGui::DockSpaceOverViewport(0u, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
  }

  if ( _ShowSceneEditor )
  {
    result = _SceneEditor.DrawPanels(ioWorld, ioAssets);
  }
  else if ( _SceneEditor.GetShowGreyboxPalette() )
  {
    result = _SceneEditor.DrawGreyboxPalette(ioWorld, ioAssets);
  }

  if ( result._WorldLoaded )
    _History.CaptureBaseline(ioWorld, ioAssets);
  else if ( result._WorldModified && !_History.IsPlaying() )
    _History.RecordSnapshot("SceneEdit", ioWorld, ioAssets);

  if ( _ShowParticleEd )
    _ParticleEditor.Draw(_ShowParticleEd, ioParticles, &ioAssets, iDeltaTime);

  if ( _ShowAnimationEd )
  {
    if ( _AnimationEditor.Draw(_ShowAnimationEd, ioWorld, ioAssets, _SceneEditor.GetSelectedEntity()) )
      result._WorldModified = true;
  }

  if ( _ShowTelemetry )
    _Telemetry.Draw(_ShowTelemetry);
#else
  (void)ioWorld;
  (void)ioAssets;
  (void)ioParticles;
  (void)iDeltaTime;
#endif

  return result;
}

} // namespace RTRT::Framework
