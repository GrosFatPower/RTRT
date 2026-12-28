#ifndef _RTRT_Framework_LodEditorPanel_
#define _RTRT_Framework_LodEditorPanel_

#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Render
{
class DebugDrawPass;
}

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// SkinnedBlasPolicy & LodGenerationTarget
// ----------------------------------------------------------------------------
enum class SkinnedBlasPolicy : uint8_t
{
  Auto = 0,          // ExactPosedBlas up to _AutoCrowdThreshold skinned instances, FastBindPoseProxy above
  ExactPosedBlas,
  FastBindPoseProxy
};

enum class LodGenerationTarget : uint8_t
{
  SelectedSubtree = 0,
  EntireScene
};

// ----------------------------------------------------------------------------
// LodRuntimeSettings
// Non-destructive global evaluation, frozen reference viewer, animation LOD,
// skinned RT BLAS policy, and 3D viewport overlay toggles.
// ----------------------------------------------------------------------------
struct LodRuntimeSettings
{
  // Geometry LOD global evaluation
  int32_t                     _GlobalForcedLevel     = -1;    // -1 = Auto, 0..3 = Force LOD 0..3
  float                       _GlobalDistanceScale   = 1.0f;  // [0.1, 10.0] multiplier on effective viewer distance
  float                       _HysteresisRatio       = 0.10f; // [0.0, 0.45] +/- transition band
  bool                        _EnableDistanceCulling = true;

  // Frozen reference viewer & frustum
  bool                        _FreezeReferenceCamera = false;
  Vec3                        _FrozenViewerPos       = Vec3(0.0f);
  Vec3                        _FrozenViewerForward   = Vec3(0.0f, 0.0f, -1.0f);
  Mat4x4                      _FrozenViewProj        = Mat4x4(1.0f);

  // Animation LOD & Skinned RT BLAS policy
  bool                        _EnableAnimationLod    = false;
  World::AnimationLodSettings _AnimLodSettings       = {};
  SkinnedBlasPolicy           _SkinnedBlasPolicy     = SkinnedBlasPolicy::Auto;
  uint32_t                    _AutoCrowdThreshold    = 4u;

  // 3D viewport non-destructive debug overlays
  bool                        _Show3dBounds          = false;
  bool                        _ShowViewportBadges    = false;
  bool                        _ShowDistanceRings     = true;
};

// ----------------------------------------------------------------------------
// LodAuthoringSettings & LodGridSpawnSettings
// ----------------------------------------------------------------------------
struct LodAuthoringSettings
{
  LodGenerationTarget     _Target             = LodGenerationTarget::EntireScene;
  uint32_t                _LevelCount         = 3u;
  float                   _TargetRatios[3]    = { 0.50f, 0.25f, 0.125f };
  uint32_t                _MinBaseTriangles   = 32u;
  Assets::SimplifyOptions _QemOptions         = {};
  bool                    _AutoScaleDistances = true;
  float                   _ManualDistances[4] = { 15.0f, 35.0f, 70.0f, 150.0f };
  bool                    _EnableMaxDrawCull  = false;
  float                   _ManualMaxDrawDist  = 180.0f;
};

struct LodGridSpawnSettings
{
  int   _Columns           = 3;
  int   _Rows              = 5;
  bool  _AutoSpacing       = true;
  float _SpacingMeters     = 4.0f;
  bool  _StaggerAnimPhases = true;
};

// ----------------------------------------------------------------------------
// LodTelemetrySnapshot
// ----------------------------------------------------------------------------
struct LodTelemetrySnapshot
{
  uint32_t _LodEntityCount      = 0u;
  uint32_t _StaticEntityCount   = 0u;
  uint32_t _TierCounts[4]       = {};
  uint32_t _DistanceCulledCount = 0u;
  uint64_t _BaseTriangles       = 0u;
  uint64_t _ActiveTriangles     = 0u;
};

// ----------------------------------------------------------------------------
// LodEditorPanel
// Dedicated dockable LOD Manager panel for QEM Geometry LOD generation,
// global distance/hysteresis/override controls, Animation LOD throttling &
// telemetry, Skinned RT BLAS crowd auto-switching, N x M transient test grid
// spawning, and DebugDrawPass 3D viewport overlays.
// ----------------------------------------------------------------------------
class LodEditorPanel
{
public:
  LodEditorPanel() = default;
  ~LodEditorPanel() = default;

  bool Draw( bool & ioOpen,
             World::EntityWorld & ioWorld,
             Assets::Registry & ioAssets,
             Core::EntityHandle & ioSelectedEntity,
             const Vec3 & iLiveCameraPos,
             const Vec3 & iLiveCameraForward,
             const Mat4x4 & iLiveViewProj );

  void EmitDebugOverlays( const World::EntityWorld & iWorld,
                          const Assets::Registry & iAssets,
                          Render::DebugDrawPass & ioDebugDraw,
                          const Vec3 & iEvalViewerPos,
                          const Mat4x4 & iLiveViewProj,
                          const Vec2 & iViewportPos,
                          const Vec2 & iViewportSize ) const;

  void OnSceneLoaded() noexcept;

  uint32_t GenerateQemLodChains( World::EntityWorld & ioWorld,
                                 Assets::Registry & ioAssets,
                                 Core::EntityHandle iSelectedEntity );

  uint32_t RemoveLodGroups( World::EntityWorld & ioWorld,
                            Core::EntityHandle iSelectedEntity );

  uint32_t SpawnTestGrid( World::EntityWorld & ioWorld,
                          Assets::Registry & ioAssets,
                          Core::EntityHandle iSelectedEntity,
                          const Vec3 & iCameraPos,
                          const Vec3 & iCameraForward );

  uint32_t ClearSpawnedClones( World::EntityWorld & ioWorld );

  static LodTelemetrySnapshot ComputeTelemetry( const World::EntityWorld & iWorld,
                                                const Assets::Registry & iAssets );

  LodRuntimeSettings &         Settings() noexcept { return _Runtime; }
  const LodRuntimeSettings &   Settings() const noexcept { return _Runtime; }
  LodAuthoringSettings &       Authoring() noexcept { return _Authoring; }
  const LodAuthoringSettings & Authoring() const noexcept { return _Authoring; }
  LodGridSpawnSettings &       GridSettings() noexcept { return _Grid; }
  const LodGridSpawnSettings & GridSettings() const noexcept { return _Grid; }

  uint32_t SpawnedCloneCount() const noexcept { return static_cast<uint32_t>(_SpawnedCloneRoots.size()); }

private:
  LodRuntimeSettings              _Runtime;
  LodAuthoringSettings            _Authoring;
  LodGridSpawnSettings            _Grid;
  std::vector<Core::EntityHandle> _SpawnedCloneRoots;
  std::string                     _StatusMessage;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_LodEditorPanel_ */
