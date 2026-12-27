#ifndef _RTRT_Framework_SceneEditor_
#define _RTRT_Framework_SceneEditor_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace RTRT::Physics
{
class PhysicsWorld;
}

namespace RTRT::AI
{
class FlowField2D;
}

namespace RTRT::Render
{
class DebugDrawPass;
class GpuScene;
}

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
  bool _PhysicsDirty   = false;
  bool _FlowFieldBaked = false;
};

// ----------------------------------------------------------------------------
// SceneEditor
// Reusable ImGui + ImGuizmo hierarchy, multi-select, duplicate, Greybox Brush
// Palette, LodGroup QEM generator, Collider / AudioSource / custom component
// inspectors, Flow-Field baker, and .world.json / .prefab.json persistence.
// ----------------------------------------------------------------------------
class SceneEditor
{
public:
  using CustomInspectorFn = std::function<bool( Core::EntityHandle, World::EntityWorld &, Assets::Registry & )>;

  SceneEditor() = default;
  ~SceneEditor() = default;

  SceneEditorResult DrawPanels( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );
  SceneEditorResult DrawGreyboxPalette( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );

  bool DrawGizmo( World::EntityWorld & ioWorld,
                  const Mat4x4 & iViewMatrix,
                  const Mat4x4 & iProjMatrix,
                  const Vec2 & iViewportPos,
                  const Vec2 & iViewportSize,
                  bool iOrthographic = false );

  void RegisterCustomInspector( const std::string & iPoolName, CustomInspectorFn iFn );

  Core::EntityHandle PickEntityAtScreenPos( const World::EntityWorld & iWorld,
                                            const Assets::Registry & iAssets,
                                            const Vec2 & iScreenPos,
                                            const Vec2 & iViewportPos,
                                            const Vec2 & iViewportSize,
                                            const Mat4x4 & iViewMatrix,
                                            const Mat4x4 & iProjMatrix,
                                            const Vec3 & iCameraPos,
                                            const Vec3 & iCameraForward,
                                            bool iOrthographic = false ) const;

  bool ProcessViewportPicking( const World::EntityWorld & iWorld,
                               const Assets::Registry & iAssets,
                               const Vec2 & iViewportPos,
                               const Vec2 & iViewportSize,
                               const Mat4x4 & iViewMatrix,
                               const Mat4x4 & iProjMatrix,
                               const Vec3 & iCameraPos,
                               const Vec3 & iCameraForward,
                               bool iOrthographic = false );

  void CollectSelectedGpuInstances( const World::EntityWorld & iWorld,
                                    const Render::GpuScene & iGpuScene,
                                    std::vector<uint32_t> & oInstances ) const;

  void BindPhysicsWorld( Physics::PhysicsWorld * iPhysics ) noexcept { _PhysicsWorld = iPhysics; }
  void BindFlowField( AI::FlowField2D * iFlowField ) noexcept { _FlowField = iFlowField; }
  void EmitFlowFieldDebug( Render::DebugDrawPass & ioDebugDraw ) const;

  void               SetSelectedEntity( Core::EntityHandle iEntity );
  Core::EntityHandle GetSelectedEntity() const noexcept { return _SelectedEntity; }
  const std::vector<Core::EntityHandle> & GetSelectedEntities() const noexcept { return _SelectedEntities; }

  Core::EntityHandle DuplicateSelected( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );

  void           SetGizmoEnabled( bool iEnabled ) noexcept { _GizmoEnabled = iEnabled; }
  bool           IsGizmoEnabled() const noexcept { return _GizmoEnabled; }
  void           SetGizmoOperation( GizmoOperation iOp ) noexcept { _GizmoOp = iOp; }
  GizmoOperation GetGizmoOperation() const noexcept { return _GizmoOp; }
  void           SetGizmoSpace( GizmoSpace iSpace ) noexcept { _GizmoSpace = iSpace; }
  GizmoSpace     GetGizmoSpace() const noexcept { return _GizmoSpace; }

  void SetShowHierarchy( bool iShow ) noexcept { _ShowHierarchy = iShow; }
  void SetShowInspector( bool iShow ) noexcept { _ShowInspector = iShow; }
  void SetShowGreyboxPalette( bool iShow ) noexcept { _ShowGreyboxPalette = iShow; }
  bool GetShowHierarchy() const noexcept { return _ShowHierarchy; }
  bool GetShowInspector() const noexcept { return _ShowInspector; }
  bool GetShowGreyboxPalette() const noexcept { return _ShowGreyboxPalette; }

  void SetWorldFilePath( const std::string & iPath ) { _WorldFilePath = iPath; }
  const std::string & GetWorldFilePath() const noexcept { return _WorldFilePath; }

  bool SaveCurrentWorld( const World::EntityWorld & iWorld, const Assets::Registry & iAssets );
  bool SaveWorldAsDialog( const World::EntityWorld & iWorld, const Assets::Registry & iAssets );
  bool OpenWorldDialog( World::EntityWorld & ioWorld, Assets::Registry & ioAssets );

  bool WasGizmoUsingLastFrame() const noexcept { return _GizmoWasUsing; }

private:
  void DrawHierarchyNode( Core::EntityHandle iEntity, World::EntityWorld & ioWorld, Assets::Registry & ioAssets, SceneEditorResult & ioResult );
  void DrawInspectorPanel( World::EntityWorld & ioWorld, Assets::Registry & ioAssets, SceneEditorResult & ioResult );
  void DrawFlowFieldSection( World::EntityWorld & ioWorld, SceneEditorResult & ioResult );
  Core::EntityHandle SpawnGreyboxEntity( World::EntityWorld & ioWorld,
                                         Assets::Registry & ioAssets,
                                         World::GreyboxShapeType iShape,
                                         const char * iLabel );

  Core::EntityHandle                                  _SelectedEntity;
  std::vector<Core::EntityHandle>                     _SelectedEntities;
  std::unordered_map<std::string, CustomInspectorFn>  _CustomInspectors;

  Physics::PhysicsWorld * _PhysicsWorld = nullptr;
  AI::FlowField2D       * _FlowField    = nullptr;
  Vec3                    _FlowBoundsMin = Vec3(-30.0f, -2.0f, -30.0f);
  Vec3                    _FlowBoundsMax = Vec3(30.0f, 12.0f, 30.0f);
  Vec3                    _FlowGoal      = Vec3(0.0f, 0.0f, 0.0f);
  float                   _FlowCellSize  = 1.0f;

  bool               _ShowHierarchy      = true;
  bool               _ShowInspector      = true;
  bool               _ShowGreyboxPalette = false;
  bool               _GizmoEnabled       = true;
  bool               _GizmoWasUsing      = false;
  bool               _LmbPickArmed       = false;
  Vec2               _LmbPickPressPos    = Vec2(0.0f);
  GizmoOperation     _GizmoOp            = GizmoOperation::Translate;
  GizmoSpace         _GizmoSpace         = GizmoSpace::World;
  bool               _SnapEnabled        = false;
  float              _TranslateSnap      = 0.25f;
  float              _RotateSnap         = 15.0f;
  float              _ScaleSnap          = 0.1f;
  Vec3               _BrushSpawnPos      = Vec3(0.0f, 1.0f, 0.0f);
  std::string        _WorldFilePath      = "Assets/Worlds/scene.world.json";
  std::string        _PrefabFilePath     = "Assets/Prefabs/entity.prefab.json";
  std::string        _StatusMessage;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_SceneEditor_ */
