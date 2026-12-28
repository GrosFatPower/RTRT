#ifndef _RTRT_World_EntityWorld_
#define _RTRT_World_EntityWorld_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Core/SparseSet.h>
#include <RTRT/World/ComponentPool.h>
#include <RTRT/World/Components.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace RTRT::World
{

// ----------------------------------------------------------------------------
// EntityWorld
// Lightweight handle-based scene graph & extensible sparse-set component world.
// ----------------------------------------------------------------------------
class EntityWorld
{
public:
  using EntityDestroyCallback = std::function<void( Core::EntityHandle )>;

  EntityWorld();
  ~EntityWorld() = default;

  EntityWorld( const EntityWorld & ) = delete;
  EntityWorld & operator=( const EntityWorld & ) = delete;
  EntityWorld( EntityWorld && ) noexcept = default;
  EntityWorld & operator=( EntityWorld && ) noexcept = default;

  void Clear();

  // Entity lifecycle
  Core::EntityHandle CreateEntity( const std::string & iName = "" );
  bool               DestroyEntity( Core::EntityHandle iEntity );
  bool               IsAlive( Core::EntityHandle iEntity ) const noexcept { return _EntityAllocator.IsAlive(iEntity); }
  uint32_t           EntityCount() const noexcept { return _EntityAllocator.AliveCount(); }
  void               EnsureMinNextGuid( uint64_t iMinNextGuid ) noexcept { if ( iMinNextGuid > _NextGuid ) _NextGuid = iMinNextGuid; }

  // Entity destruction listeners (for external caches such as PhysicsWorld runtime bodies)
  uint32_t RegisterDestroyListener( EntityDestroyCallback iCallback );
  bool     UnregisterDestroyListener( uint32_t iListenerId );

  // Hierarchy (Scene Graph)
  bool                            SetParent( Core::EntityHandle iChild, Core::EntityHandle iNewParent );
  bool                            IsDescendantOf( Core::EntityHandle iCandidate, Core::EntityHandle iAncestor ) const noexcept;
  std::vector<Core::EntityHandle> GetChildren( Core::EntityHandle iParent ) const;
  void                            MarkTransformDirty( Core::EntityHandle iEntity );

  // Extensible Custom Component Pools (backed by Core::SparseSet<T, Core::EntityTag>)
  template <typename T>
  Core::SparseSet<T, Core::EntityTag> & RegisterComponentPool( const std::string & iTypeName,
                                                               ComponentHooks<T> iHooks = {} )
  {
    const std::type_index ti(typeid(T));
    auto it = _PoolByType.find(ti);
    if ( it != _PoolByType.end() )
    {
      auto * typed = static_cast<SparseComponentPool<T> *>(_CustomPools[it->second].get());
      typed->SetHooks(std::move(iHooks));
      return typed->Storage();
    }

    const size_t poolIdx = _CustomPools.size();
    auto pool = std::make_unique<SparseComponentPool<T>>(iTypeName, std::move(iHooks));
    Core::SparseSet<T, Core::EntityTag> & storageRef = pool->Storage();
    if ( !iTypeName.empty() )
      _PoolByName[iTypeName] = poolIdx;
    _PoolByType[ti] = poolIdx;
    _CustomPools.push_back(std::move(pool));
    return storageRef;
  }

  template <typename T, typename... Args>
  T & AddComponent( Core::EntityHandle iEntity, Args &&... iArgs )
  {
    Core::SparseSet<T, Core::EntityTag> * pool = TryGetPool<T>();
    if ( !pool )
      pool = &RegisterComponentPool<T>(typeid(T).name());
    return pool->Emplace(iEntity, std::forward<Args>(iArgs)...);
  }

  template <typename T>
  T * GetComponent( Core::EntityHandle iEntity ) noexcept
  {
    Core::SparseSet<T, Core::EntityTag> * pool = TryGetPool<T>();
    return pool ? pool->TryGet(iEntity) : nullptr;
  }

  template <typename T>
  const T * GetComponent( Core::EntityHandle iEntity ) const noexcept
  {
    const Core::SparseSet<T, Core::EntityTag> * pool = TryGetPool<T>();
    return pool ? pool->TryGet(iEntity) : nullptr;
  }

  template <typename T>
  bool HasComponent( Core::EntityHandle iEntity ) const noexcept
  {
    const Core::SparseSet<T, Core::EntityTag> * pool = TryGetPool<T>();
    return pool ? pool->Has(iEntity) : false;
  }

  template <typename T>
  bool RemoveComponent( Core::EntityHandle iEntity )
  {
    Core::SparseSet<T, Core::EntityTag> * pool = TryGetPool<T>();
    return pool ? pool->Remove(iEntity) : false;
  }

  template <typename T>
  Core::SparseSet<T, Core::EntityTag> * TryGetPool() noexcept
  {
    auto it = _PoolByType.find(std::type_index(typeid(T)));
    if ( it == _PoolByType.end() )
      return nullptr;
    return &static_cast<SparseComponentPool<T> *>(_CustomPools[it->second].get())->Storage();
  }

  template <typename T>
  const Core::SparseSet<T, Core::EntityTag> * TryGetPool() const noexcept
  {
    auto it = _PoolByType.find(std::type_index(typeid(T)));
    if ( it == _PoolByType.end() )
      return nullptr;
    return &static_cast<const SparseComponentPool<T> *>(_CustomPools[it->second].get())->Storage();
  }

  const std::vector<std::unique_ptr<IComponentPool>> & CustomPools() const noexcept { return _CustomPools; }
  IComponentPool       * FindCustomPoolByName( const std::string & iTypeName ) noexcept;
  const IComponentPool * FindCustomPoolByName( const std::string & iTypeName ) const noexcept;

  // Built-in Component Accessors: Tag
  TagComponent       & AddTag( Core::EntityHandle iEntity, TagComponent iTag = {} );
  TagComponent       * GetTag( Core::EntityHandle iEntity ) noexcept { return _Tags.TryGet(iEntity); }
  const TagComponent * GetTag( Core::EntityHandle iEntity ) const noexcept { return _Tags.TryGet(iEntity); }

  // Built-in Component Accessors: Transform
  TransformComponent       & AddTransform( Core::EntityHandle iEntity, TransformComponent iTransform = {} );
  TransformComponent       * GetTransform( Core::EntityHandle iEntity ) noexcept { return _Transforms.TryGet(iEntity); }
  const TransformComponent * GetTransform( Core::EntityHandle iEntity ) const noexcept { return _Transforms.TryGet(iEntity); }

  // Built-in Component Accessors: Renderable
  RenderableComponent       & AddRenderable( Core::EntityHandle iEntity, RenderableComponent iRenderable = {} );
  bool                        RemoveRenderable( Core::EntityHandle iEntity );
  RenderableComponent       * GetRenderable( Core::EntityHandle iEntity ) noexcept { return _Renderables.TryGet(iEntity); }
  const RenderableComponent * GetRenderable( Core::EntityHandle iEntity ) const noexcept { return _Renderables.TryGet(iEntity); }
  void                        MarkRenderableDirty( Core::EntityHandle iEntity );

  // Built-in Component Accessors: SkinInstance
  SkinInstanceComponent       & AddSkinInstance( Core::EntityHandle iEntity, SkinInstanceComponent iSkin = {} );
  SkinInstanceComponent       * GetSkinInstance( Core::EntityHandle iEntity ) noexcept { return _SkinInstances.TryGet(iEntity); }
  const SkinInstanceComponent * GetSkinInstance( Core::EntityHandle iEntity ) const noexcept { return _SkinInstances.TryGet(iEntity); }

  // Built-in Component Accessors: Animator
  AnimatorComponent       & AddAnimator( Core::EntityHandle iEntity, AnimatorComponent iAnimator = {} );
  AnimatorComponent       * GetAnimator( Core::EntityHandle iEntity ) noexcept { return _Animators.TryGet(iEntity); }
  const AnimatorComponent * GetAnimator( Core::EntityHandle iEntity ) const noexcept { return _Animators.TryGet(iEntity); }

  // Built-in Component Accessors: Light
  LightComponent       & AddLight( Core::EntityHandle iEntity, LightComponent iLight = {} );
  bool                   RemoveLight( Core::EntityHandle iEntity );
  LightComponent       * GetLight( Core::EntityHandle iEntity ) noexcept { return _Lights.TryGet(iEntity); }
  const LightComponent * GetLight( Core::EntityHandle iEntity ) const noexcept { return _Lights.TryGet(iEntity); }

  // Built-in Component Accessors: Camera
  CameraComponent       & AddCamera( Core::EntityHandle iEntity, CameraComponent iCamera = {} );
  CameraComponent       * GetCamera( Core::EntityHandle iEntity ) noexcept { return _Cameras.TryGet(iEntity); }
  const CameraComponent * GetCamera( Core::EntityHandle iEntity ) const noexcept { return _Cameras.TryGet(iEntity); }
  Core::EntityHandle      GetActiveCameraEntity() const noexcept;

  // Built-in Component Accessors: Terrain & Water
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
  void EvaluateAnimatorPose( Core::EntityHandle iEntity,
                             const Assets::Registry & iAssets,
                             bool iResetToRestPose = false );
  void UpdateAnimations( float iDeltaTime, const Assets::Registry & iAssets );
  void UpdateAnimationsLod( float iDeltaTime,
                            const Assets::Registry & iAssets,
                            const Vec3 & iViewerPos,
                            const Mat4x4 * iViewProj = nullptr,
                            const AnimationLodSettings & iSettings = {} );
  void UpdateLodGroups( const Vec3 & iViewerPos,
                        float iHysteresisRatio = 0.10f,
                        float iDistanceScale = 1.0f,
                        int32_t iGlobalForcedLevel = -1,
                        bool iEnableDistanceCulling = true );
  const AnimationLodStats & GetLastAnimLodStats() const noexcept { return _LastAnimLodStats; }
  void UpdateTransformHierarchy();
  void UpdateTransformHierarchyInterpolated( float iAlpha );
  void UpdateSkinning( const Assets::Registry & iAssets, bool iComputeCpuVertices = true );

  // Bone Socket & Animation Event Queries
  bool GetSocketWorldMatrix( Core::EntityHandle iEntity,
                             const std::string & iSocketName,
                             const Assets::Registry & iAssets,
                             Mat4x4 & oWorldMatrix ) const;
  std::vector<AnimEventOccurrence> ConsumeAnimEvents();

  // Dirty Delta Tracking for Render::Extractor
  std::vector<Core::EntityHandle> ConsumeDirtyRenderables();
  std::vector<Core::EntityHandle> ConsumeRemovedRenderables();
  bool                            ConsumeLightsDirty();
  void                            MarkLightsDirty() noexcept { _LightsDirty = true; }

private:
  struct DestroyListenerEntry
  {
    uint32_t              _Id = 0u;
    EntityDestroyCallback _Callback;
  };

  void RegisterBuiltInPools();
  void NotifyEntityDestroyed( Core::EntityHandle iEntity );
  void UnlinkFromParent( Core::EntityHandle iChild );
  void DestroySubtree( Core::EntityHandle iEntity );
  void UpdateSubtreeTransforms( Core::EntityHandle iEntity, const Mat4x4 & iParentWorld, bool iParentDirty );
  void UpdateSubtreeTransformsInterpolated( Core::EntityHandle iEntity, const Mat4x4 & iParentWorld, float iAlpha );
  void EvaluateClipOnAnimator( const AnimatorComponent & iAnimator, const Assets::AnimationClip & iClip );
  void EvaluateBlendedAnimatorPose( const AnimatorComponent & iAnimator,
                                    const Assets::AnimationClip & iPrimaryClip,
                                    const Assets::AnimationClip * iPrevClip,
                                    float iBlendAlpha );
  void AdvanceAnimatorClockAndEvents( Core::EntityHandle iEntity,
                                      AnimatorComponent & ioAnimator,
                                      const Assets::AnimationClip & iClip,
                                      float iDeltaTime,
                                      bool & oJustFinished );

  Core::HandleAllocator<Core::EntityTag>  _EntityAllocator;
  uint64_t                                _NextGuid       = 1u;
  uint32_t                                _NextListenerId = 1u;
  std::vector<DestroyListenerEntry>       _DestroyListeners;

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

  std::vector<std::unique_ptr<IComponentPool>>      _CustomPools;
  std::unordered_map<std::type_index, size_t>       _PoolByType;
  std::unordered_map<std::string, size_t>           _PoolByName;

  std::unordered_set<Core::EntityHandle>  _DirtyRenderables;
  std::vector<Core::EntityHandle>         _RemovedRenderables;
  std::vector<AnimEventOccurrence>        _PendingAnimEvents;
  AnimationLodStats                       _LastAnimLodStats;
  uint32_t                                _AnimLodFrameCounter = 0u;
  bool                                    _LightsDirty         = false;
};

} // namespace RTRT::World

#endif /* _RTRT_World_EntityWorld_ */
