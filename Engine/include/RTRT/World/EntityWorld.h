#ifndef _RTRT_World_EntityWorld_
#define _RTRT_World_EntityWorld_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Core/SparseSet.h>
#include <RTRT/World/Components.h>

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace RTRT::World
{

// ----------------------------------------------------------------------------
// EntityWorld
// Lightweight handle-based scene graph & component world.
// ----------------------------------------------------------------------------
class EntityWorld
{
public:
  EntityWorld() = default;
  ~EntityWorld() = default;

  void Clear();

  // Entity lifecycle
  Core::EntityHandle CreateEntity( const std::string & iName = "" );
  bool               DestroyEntity( Core::EntityHandle iEntity );
  bool               IsAlive( Core::EntityHandle iEntity ) const noexcept { return _EntityAllocator.IsAlive(iEntity); }
  uint32_t           EntityCount() const noexcept { return _EntityAllocator.AliveCount(); }

  // Hierarchy (Scene Graph)
  bool                            SetParent( Core::EntityHandle iChild, Core::EntityHandle iNewParent );
  bool                            IsDescendantOf( Core::EntityHandle iCandidate, Core::EntityHandle iAncestor ) const noexcept;
  std::vector<Core::EntityHandle> GetChildren( Core::EntityHandle iParent ) const;
  void                            MarkTransformDirty( Core::EntityHandle iEntity );

  // Component Accessors: Tag
  TagComponent       & AddTag( Core::EntityHandle iEntity, TagComponent iTag = {} );
  TagComponent       * GetTag( Core::EntityHandle iEntity ) noexcept { return _Tags.TryGet(iEntity); }
  const TagComponent * GetTag( Core::EntityHandle iEntity ) const noexcept { return _Tags.TryGet(iEntity); }

  // Component Accessors: Transform
  TransformComponent       & AddTransform( Core::EntityHandle iEntity, TransformComponent iTransform = {} );
  TransformComponent       * GetTransform( Core::EntityHandle iEntity ) noexcept { return _Transforms.TryGet(iEntity); }
  const TransformComponent * GetTransform( Core::EntityHandle iEntity ) const noexcept { return _Transforms.TryGet(iEntity); }

  // Component Accessors: Renderable
  RenderableComponent       & AddRenderable( Core::EntityHandle iEntity, RenderableComponent iRenderable = {} );
  bool                        RemoveRenderable( Core::EntityHandle iEntity );
  RenderableComponent       * GetRenderable( Core::EntityHandle iEntity ) noexcept { return _Renderables.TryGet(iEntity); }
  const RenderableComponent * GetRenderable( Core::EntityHandle iEntity ) const noexcept { return _Renderables.TryGet(iEntity); }
  void                        MarkRenderableDirty( Core::EntityHandle iEntity );

  // Component Accessors: SkinInstance
  SkinInstanceComponent       & AddSkinInstance( Core::EntityHandle iEntity, SkinInstanceComponent iSkin = {} );
  SkinInstanceComponent       * GetSkinInstance( Core::EntityHandle iEntity ) noexcept { return _SkinInstances.TryGet(iEntity); }
  const SkinInstanceComponent * GetSkinInstance( Core::EntityHandle iEntity ) const noexcept { return _SkinInstances.TryGet(iEntity); }

  // Component Accessors: Animator
  AnimatorComponent       & AddAnimator( Core::EntityHandle iEntity, AnimatorComponent iAnimator = {} );
  AnimatorComponent       * GetAnimator( Core::EntityHandle iEntity ) noexcept { return _Animators.TryGet(iEntity); }
  const AnimatorComponent * GetAnimator( Core::EntityHandle iEntity ) const noexcept { return _Animators.TryGet(iEntity); }

  // Component Accessors: Light
  LightComponent       & AddLight( Core::EntityHandle iEntity, LightComponent iLight = {} );
  bool                   RemoveLight( Core::EntityHandle iEntity );
  LightComponent       * GetLight( Core::EntityHandle iEntity ) noexcept { return _Lights.TryGet(iEntity); }
  const LightComponent * GetLight( Core::EntityHandle iEntity ) const noexcept { return _Lights.TryGet(iEntity); }

  // Component Accessors: Camera
  CameraComponent       & AddCamera( Core::EntityHandle iEntity, CameraComponent iCamera = {} );
  CameraComponent       * GetCamera( Core::EntityHandle iEntity ) noexcept { return _Cameras.TryGet(iEntity); }
  const CameraComponent * GetCamera( Core::EntityHandle iEntity ) const noexcept { return _Cameras.TryGet(iEntity); }
  Core::EntityHandle      GetActiveCameraEntity() const noexcept;

  // Component Accessors: Terrain & Water
  TerrainComponent            & AddTerrain( Core::EntityHandle iEntity, TerrainComponent iTerrain = {} );
  TerrainComponent            * GetTerrain( Core::EntityHandle iEntity ) noexcept { return _Terrains.TryGet(iEntity); }
  const TerrainComponent      * GetTerrain( Core::EntityHandle iEntity ) const noexcept { return _Terrains.TryGet(iEntity); }

  WaterSurfaceComponent       & AddWaterSurface( Core::EntityHandle iEntity, WaterSurfaceComponent iWater = {} );
  WaterSurfaceComponent       * GetWaterSurface( Core::EntityHandle iEntity ) noexcept { return _WaterSurfaces.TryGet(iEntity); }
  const WaterSurfaceComponent * GetWaterSurface( Core::EntityHandle iEntity ) const noexcept { return _WaterSurfaces.TryGet(iEntity); }

  SkyAtmosphereComponent       & AddSkyAtmosphere( Core::EntityHandle iEntity, SkyAtmosphereComponent iSky = {} );
  SkyAtmosphereComponent       * GetSkyAtmosphere( Core::EntityHandle iEntity ) noexcept { return _SkyAtmospheres.TryGet(iEntity); }
  const SkyAtmosphereComponent * GetSkyAtmosphere( Core::EntityHandle iEntity ) const noexcept { return _SkyAtmospheres.TryGet(iEntity); }

  // Dense Pool Accessors for Systems & Render::Extractor
  const Core::SparseSet<TagComponent>          & Tags()          const noexcept { return _Tags;          }
  const Core::SparseSet<TransformComponent>    & Transforms()    const noexcept { return _Transforms;    }
  const Core::SparseSet<RenderableComponent>   & Renderables()   const noexcept { return _Renderables;   }
  const Core::SparseSet<SkinInstanceComponent> & SkinInstances() const noexcept { return _SkinInstances; }
  const Core::SparseSet<AnimatorComponent>     & Animators()     const noexcept { return _Animators;     }
  const Core::SparseSet<LightComponent>        & Lights()        const noexcept { return _Lights;        }
  const Core::SparseSet<CameraComponent>       & Cameras()       const noexcept { return _Cameras;       }
  const Core::SparseSet<TerrainComponent>      & Terrains()      const noexcept { return _Terrains;      }
  const Core::SparseSet<WaterSurfaceComponent>  & WaterSurfaces()  const noexcept { return _WaterSurfaces;  }
  const Core::SparseSet<SkyAtmosphereComponent> & SkyAtmospheres() const noexcept { return _SkyAtmospheres; }

  // Frame Systems
  void SnapshotPreviousTransforms();
  void UpdateAnimations( float iDeltaTime, const Assets::Registry & iAssets );
  void UpdateTransformHierarchy();
  void UpdateSkinning( const Assets::Registry & iAssets );

  // Dirty Delta Tracking for Render::Extractor
  std::vector<Core::EntityHandle> ConsumeDirtyRenderables();
  std::vector<Core::EntityHandle> ConsumeRemovedRenderables();
  bool                            ConsumeLightsDirty();
  void                            MarkLightsDirty() noexcept { _LightsDirty = true; }

private:
  void UnlinkFromParent( Core::EntityHandle iChild );
  void DestroySubtree( Core::EntityHandle iEntity );
  void UpdateSubtreeTransforms( Core::EntityHandle iEntity, const Mat4x4 & iParentWorld, bool iParentDirty );
  void EvaluateClipOnAnimator( const AnimatorComponent & iAnimator, const Assets::AnimationClip & iClip );

  Core::HandleAllocator<Core::EntityTag>  _EntityAllocator;
  uint64_t                                _NextGuid = 1u;

  Core::SparseSet<TagComponent>           _Tags;
  Core::SparseSet<TransformComponent>     _Transforms;
  Core::SparseSet<RenderableComponent>    _Renderables;
  Core::SparseSet<SkinInstanceComponent>  _SkinInstances;
  Core::SparseSet<AnimatorComponent>      _Animators;
  Core::SparseSet<LightComponent>         _Lights;
  Core::SparseSet<CameraComponent>        _Cameras;
  Core::SparseSet<TerrainComponent>       _Terrains;
  Core::SparseSet<WaterSurfaceComponent>   _WaterSurfaces;
  Core::SparseSet<SkyAtmosphereComponent>  _SkyAtmospheres;

  std::unordered_set<Core::EntityHandle>  _DirtyRenderables;
  std::vector<Core::EntityHandle>         _RemovedRenderables;
  bool                                    _LightsDirty = false;
};

} // namespace RTRT::World

#endif /* _RTRT_World_EntityWorld_ */
