#ifndef _RTRT_Framework_SceneEditor_
#define _RTRT_Framework_SceneEditor_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// GizmoOperation & GizmoSpace
// ----------------------------------------------------------------------------
enum class GizmoOperation
{
  Translate = 0,
  Rotate,
  Scale
};

enum class GizmoSpace
{
  World = 0,
  Local
};

// ----------------------------------------------------------------------------
// SceneEditorResult
// ----------------------------------------------------------------------------
struct SceneEditorResult
{
  bool _WorldModified  = false;
  bool _AssetsModified = false;
  bool _WorldLoaded    = false;
};

// ----------------------------------------------------------------------------
// SceneEditor
// Reusable ImGui + ImGuizmo hierarchy, component inspector, viewport gizmo,
// and .world.json / .prefab.json persistence panel operating on EntityWorld.
// ----------------------------------------------------------------------------
class SceneEditor
{
public:
  SceneEditor() = default;
  ~SceneEditor() = default;

  SceneEditorResult DrawPanels( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );

  bool DrawGizmo( World::EntityWorld & ioWorld,
                  const Mat4x4 & iViewMatrix,
                  const Mat4x4 & iProjMatrix,
                  const Vec2 & iViewportPos,
                  const Vec2 & iViewportSize,
                  bool iOrthographic = false );

  void               SetSelectedEntity( Core::EntityHandle iEntity ) noexcept { _SelectedEntity = iEntity; }
  Core::EntityHandle GetSelectedEntity() const noexcept { return _SelectedEntity; }

  void           SetGizmoEnabled( bool iEnabled ) noexcept { _GizmoEnabled = iEnabled; }
  bool           IsGizmoEnabled() const noexcept { return _GizmoEnabled; }
  void           SetGizmoOperation( GizmoOperation iOp ) noexcept { _GizmoOp = iOp; }
  GizmoOperation GetGizmoOperation() const noexcept { return _GizmoOp; }
  void           SetGizmoSpace( GizmoSpace iSpace ) noexcept { _GizmoSpace = iSpace; }
  GizmoSpace     GetGizmoSpace() const noexcept { return _GizmoSpace; }

  void SetShowHierarchy( bool iShow ) noexcept { _ShowHierarchy = iShow; }
  void SetShowInspector( bool iShow ) noexcept { _ShowInspector = iShow; }
  bool GetShowHierarchy() const noexcept { return _ShowHierarchy; }
  bool GetShowInspector() const noexcept { return _ShowInspector; }

private:
  void DrawHierarchyNode( Core::EntityHandle iEntity, World::EntityWorld & ioWorld, SceneEditorResult & ioResult );
  void DrawInspectorPanel( World::EntityWorld & ioWorld, Assets::Registry & ioAssets, SceneEditorResult & ioResult );

  Core::EntityHandle _SelectedEntity;
  bool               _ShowHierarchy    = true;
  bool               _ShowInspector    = true;
  bool               _GizmoEnabled     = true;
  GizmoOperation     _GizmoOp          = GizmoOperation::Translate;
  GizmoSpace         _GizmoSpace       = GizmoSpace::World;
  bool               _SnapEnabled      = false;
  float              _TranslateSnap    = 0.25f;
  float              _RotateSnap       = 15.0f;
  float              _ScaleSnap        = 0.1f;
  std::string        _WorldFilePath    = "Assets/Worlds/scene.world.json";
  std::string        _PrefabFilePath   = "Assets/Prefabs/entity.prefab.json";
  std::string        _StatusMessage;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_SceneEditor_ */
