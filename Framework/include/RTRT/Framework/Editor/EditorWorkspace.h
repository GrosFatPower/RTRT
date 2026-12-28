#ifndef _RTRT_Framework_EditorWorkspace_
#define _RTRT_Framework_EditorWorkspace_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/Editor/AnimationEditorPanel.h>
#include <RTRT/Framework/Editor/DebugTelemetryUI.h>
#include <RTRT/Framework/Editor/EditorCommandHistory.h>
#include <RTRT/Framework/Editor/LodEditorPanel.h>
#include <RTRT/Framework/Editor/ParticleEditorPanel.h>
#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

namespace RTRT::Render
{
class ParticleSystem;
}

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// EditorWorkspace
// Unified dockable authoring workspace coordinating SceneEditor, Undo/Redo,
// Play-In-Editor (F5 / Shift+F5), ParticleEditorPanel, AnimationEditorPanel,
// and DebugTelemetryUI (F3). Compiled as no-ops when RTRT_SHIPPING=1.
// ----------------------------------------------------------------------------
class EditorWorkspace
{
public:
  EditorWorkspace() = default;
  ~EditorWorkspace() = default;

  void CaptureBaseline( const World::EntityWorld & iWorld, const Assets::Registry & iAssets );
  void HandleHotkeys( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );

  SceneEditorResult DrawWorkspace( World::EntityWorld & ioWorld,
                                   Assets::Registry & ioAssets,
                                   Render::ParticleSystem * ioParticles,
                                   float iDeltaTime );

  SceneEditor &           SceneEd() noexcept { return _SceneEditor; }
  EditorCommandHistory &  History() noexcept { return _History; }
  ParticleEditorPanel &   ParticleEd() noexcept { return _ParticleEditor; }
  AnimationEditorPanel &  AnimEd() noexcept { return _AnimationEditor; }
  LodEditorPanel &        LodEd() noexcept { return _LodEditor; }
  DebugTelemetryUI &      Telemetry() noexcept { return _Telemetry; }

  const SceneEditor &          SceneEd() const noexcept { return _SceneEditor; }
  const EditorCommandHistory & History() const noexcept { return _History; }
  const LodEditorPanel &       LodEd() const noexcept { return _LodEditor; }
  const DebugTelemetryUI &     Telemetry() const noexcept { return _Telemetry; }

  bool _ShowDockspace     = true;
  bool _ShowSceneEditor   = false;
  bool _ShowParticleEd    = false;
  bool _ShowAnimationEd   = false;
  bool _ShowLodEd         = false;
  bool _ShowTelemetry     = false;

private:
  SceneEditor          _SceneEditor;
  EditorCommandHistory _History;
  ParticleEditorPanel  _ParticleEditor;
  AnimationEditorPanel _AnimationEditor;
  LodEditorPanel       _LodEditor;
  DebugTelemetryUI     _Telemetry;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_EditorWorkspace_ */
