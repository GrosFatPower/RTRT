#include <RTRT/World/EntityWorld.h>
#include <RTRT/Physics/PhysicsComponents.h>

#include <algorithm>
#include <cmath>

namespace RTRT::World
{

namespace
{

// ----------------------------------------------------------------------------
// Animation Sampler Helpers
// ----------------------------------------------------------------------------
void FindKeyframeInterval( const Assets::AnimSampler & iSampler,
                           float iTime,
                           size_t & oIdx0,
                           size_t & oIdx1,
                           float & oT )
{
  const size_t count = iSampler._InputTimes.size();
  if ( count <= 1u )
  {
    oIdx0 = 0u;
    oIdx1 = 0u;
    oT    = 0.0f;
    return;
  }

  if ( iTime <= iSampler._InputTimes.front() )
  {
    oIdx0 = 0u;
    oIdx1 = 0u;
    oT    = 0.0f;
    return;
  }

  if ( iTime >= iSampler._InputTimes.back() )
  {
    oIdx0 = count - 1u;
    oIdx1 = count - 1u;
    oT    = 0.0f;
    return;
  }

  auto upper = std::upper_bound(iSampler._InputTimes.begin(), iSampler._InputTimes.end(), iTime);
  oIdx1 = static_cast<size_t>(std::distance(iSampler._InputTimes.begin(), upper));
  oIdx0 = ( oIdx1 > 0u ) ? ( oIdx1 - 1u ) : 0u;

  const float t0 = iSampler._InputTimes[oIdx0];
  const float t1 = iSampler._InputTimes[oIdx1];
  const float dt = t1 - t0;
  oT = ( dt > 1e-8f ) ? std::clamp(( iTime - t0 ) / dt, 0.0f, 1.0f) : 0.0f;
}

Vec3 SampleSamplerVec3( const Assets::AnimSampler & iSampler, float iTime )
{
  if ( iSampler._InputTimes.empty() || iSampler._OutputValues.empty() )
    return Vec3(0.0f);

  size_t idx0 = 0u;
  size_t idx1 = 0u;
  float t = 0.0f;
  FindKeyframeInterval(iSampler, iTime, idx0, idx1, t);

  if ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation )
  {
    const size_t v0Idx = std::min(idx0 * 3u + 1u, iSampler._OutputValues.size() - 1u);
    const size_t v1Idx = std::min(idx1 * 3u + 1u, iSampler._OutputValues.size() - 1u);
    return glm::mix(Vec3(iSampler._OutputValues[v0Idx]), Vec3(iSampler._OutputValues[v1Idx]), t);
  }

  const size_t v0Idx = std::min(idx0, iSampler._OutputValues.size() - 1u);
  const size_t v1Idx = std::min(idx1, iSampler._OutputValues.size() - 1u);
  if ( ( Assets::AnimInterpolation::Step == iSampler._Interpolation ) || ( idx0 == idx1 ) )
    return Vec3(iSampler._OutputValues[v0Idx]);

  return glm::mix(Vec3(iSampler._OutputValues[v0Idx]), Vec3(iSampler._OutputValues[v1Idx]), t);
}

Vec4 SampleSamplerQuat( const Assets::AnimSampler & iSampler, float iTime )
{
  if ( iSampler._InputTimes.empty() || iSampler._OutputValues.empty() )
    return Vec4(0.0f, 0.0f, 0.0f, 1.0f);

  size_t idx0 = 0u;
  size_t idx1 = 0u;
  float t = 0.0f;
  FindKeyframeInterval(iSampler, iTime, idx0, idx1, t);

  const size_t stride = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 3u : 1u;
  const size_t offset = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 1u : 0u;
  const size_t v0Idx  = std::min(idx0 * stride + offset, iSampler._OutputValues.size() - 1u);
  const size_t v1Idx  = std::min(idx1 * stride + offset, iSampler._OutputValues.size() - 1u);

  const Vec4 a = iSampler._OutputValues[v0Idx];
  if ( ( Assets::AnimInterpolation::Step == iSampler._Interpolation ) || ( idx0 == idx1 ) )
    return a;

  const Vec4 b = iSampler._OutputValues[v1Idx];
  const glm::quat qa = glm::normalize(glm::quat(a.w, a.x, a.y, a.z));
  const glm::quat qb = glm::normalize(glm::quat(b.w, b.x, b.y, b.z));
  const glm::quat qr = glm::normalize(glm::slerp(qa, qb, t));
  return Vec4(qr.x, qr.y, qr.z, qr.w);
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR & Built-in Custom Pools
// ----------------------------------------------------------------------------
EntityWorld::EntityWorld()
{
  RegisterBuiltInPools();
}

void EntityWorld::RegisterBuiltInPools()
{
  ComponentHooks<GreyboxBrushComponent> brushHooks;
  brushHooks._Serialize = []( const GreyboxBrushComponent & iComp, JsonArchiveWriter & ioW )
  {
    ioW.WriteInt("shape", static_cast<int>(iComp._Shape));
    ioW.WriteVec3("dimensions", iComp._Dimensions);
    ioW.WriteUInt32("stepCount", iComp._StepCount);
    ioW.WriteUInt32("sides", iComp._Sides);
    ioW.WriteFloat("archOpeningWidth", iComp._ArchOpeningWidth);
    ioW.WriteFloat("archOpeningHeight", iComp._ArchOpeningHeight);
    ioW.WriteVec3("gridColor", iComp._GridColor);
    ioW.WriteFloat("subGridMeters", iComp._SubGridMeters);
    ioW.WriteFloat("majorGridMeters", iComp._MajorGridMeters);
    ioW.WriteBool("autoCollider", iComp._AutoCollider);
  };
  brushHooks._Deserialize = []( GreyboxBrushComponent & oComp, const JsonArchiveReader & iR )
  {
    oComp._Shape             = static_cast<GreyboxShapeType>(iR.ReadInt("shape", static_cast<int>(oComp._Shape)));
    oComp._Dimensions        = iR.ReadVec3("dimensions", oComp._Dimensions);
    oComp._StepCount         = iR.ReadUInt32("stepCount", oComp._StepCount);
    oComp._Sides             = iR.ReadUInt32("sides", oComp._Sides);
    oComp._ArchOpeningWidth  = iR.ReadFloat("archOpeningWidth", oComp._ArchOpeningWidth);
    oComp._ArchOpeningHeight = iR.ReadFloat("archOpeningHeight", oComp._ArchOpeningHeight);
    oComp._GridColor         = iR.ReadVec3("gridColor", oComp._GridColor);
    oComp._SubGridMeters     = iR.ReadFloat("subGridMeters", oComp._SubGridMeters);
    oComp._MajorGridMeters   = iR.ReadFloat("majorGridMeters", oComp._MajorGridMeters);
    oComp._AutoCollider      = iR.ReadBool("autoCollider", oComp._AutoCollider);
  };
  RegisterComponentPool<GreyboxBrushComponent>("greyboxBrush", std::move(brushHooks));

  ComponentHooks<Physics::ColliderComponent> colliderHooks;
  colliderHooks._Serialize = []( const Physics::ColliderComponent & iComp, JsonArchiveWriter & ioW )
  {
    ioW.WriteInt("motionType", static_cast<int>(iComp._MotionType));
    ioW.WriteInt("shapeType", static_cast<int>(iComp._ShapeType));
    ioW.WriteInt("layer", static_cast<int>(iComp._Layer));
    ioW.WriteBool("isTrigger", iComp._IsTrigger);
    ioW.WriteVec3("localOffset", iComp._LocalOffset);
    ioW.WriteVec3("halfExtents", iComp._HalfExtents);
    ioW.WriteFloat("radius", iComp._Radius);
    ioW.WriteFloat("halfHeight", iComp._HalfHeight);
    ioW.WriteFloat("friction", iComp._Friction);
    ioW.WriteFloat("restitution", iComp._Restitution);
  };
  colliderHooks._Deserialize = []( Physics::ColliderComponent & oComp, const JsonArchiveReader & iR )
  {
    oComp._MotionType  = static_cast<Physics::MotionType>(iR.ReadInt("motionType", static_cast<int>(oComp._MotionType)));
    oComp._ShapeType   = static_cast<Physics::ShapeType>(iR.ReadInt("shapeType", static_cast<int>(oComp._ShapeType)));
    oComp._Layer       = static_cast<Physics::CollisionLayer>(iR.ReadInt("layer", static_cast<int>(oComp._Layer)));
    oComp._IsTrigger   = iR.ReadBool("isTrigger", oComp._IsTrigger);
    oComp._LocalOffset = iR.ReadVec3("localOffset", oComp._LocalOffset);
    oComp._HalfExtents = iR.ReadVec3("halfExtents", oComp._HalfExtents);
    oComp._Radius      = iR.ReadFloat("radius", oComp._Radius);
    oComp._HalfHeight  = iR.ReadFloat("halfHeight", oComp._HalfHeight);
    oComp._Friction    = iR.ReadFloat("friction", oComp._Friction);
    oComp._Restitution = iR.ReadFloat("restitution", oComp._Restitution);
    oComp._RuntimeBody = Physics::BodyId{};
    oComp._Dirty       = true;
  };
  RegisterComponentPool<Physics::ColliderComponent>("collider", std::move(colliderHooks));
}

uint32_t EntityWorld::RegisterDestroyListener( EntityDestroyCallback iCallback )
{
  if ( !iCallback )
    return 0u;
  const uint32_t id = _NextListenerId++;
  _DestroyListeners.push_back(DestroyListenerEntry{ id, std::move(iCallback) });
  return id;
}

bool EntityWorld::UnregisterDestroyListener( uint32_t iListenerId )
{
  auto it = std::find_if(_DestroyListeners.begin(), _DestroyListeners.end(),
    [iListenerId]( const DestroyListenerEntry & iEntry ) { return iEntry._Id == iListenerId; });
  if ( it == _DestroyListeners.end() )
    return false;
  _DestroyListeners.erase(it);
  return true;
}

void EntityWorld::NotifyEntityDestroyed( Core::EntityHandle iEntity )
{
  for ( const DestroyListenerEntry & entry : _DestroyListeners )
  {
    if ( entry._Callback )
      entry._Callback(iEntity);
  }
}

IComponentPool * EntityWorld::FindCustomPoolByName( const std::string & iTypeName ) noexcept
{
  auto it = _PoolByName.find(iTypeName);
  return ( it != _PoolByName.end() ) ? _CustomPools[it->second].get() : nullptr;
}

const IComponentPool * EntityWorld::FindCustomPoolByName( const std::string & iTypeName ) const noexcept
{
  auto it = _PoolByName.find(iTypeName);
  return ( it != _PoolByName.end() ) ? _CustomPools[it->second].get() : nullptr;
}

// ----------------------------------------------------------------------------
// Clear
// ----------------------------------------------------------------------------
void EntityWorld::Clear()
{
  if ( !_DestroyListeners.empty() )
  {
    const std::vector<Core::EntityHandle> aliveHandles = _Tags.Handles();
    for ( Core::EntityHandle entity : aliveHandles )
      NotifyEntityDestroyed(entity);
  }

  const bool hadLights = !_Lights.Empty();
  _EntityAllocator.Clear();
  _NextGuid = 1u;

  _Tags.Clear();
  _Transforms.Clear();
  _Renderables.Clear();
  _SkinInstances.Clear();
  _Animators.Clear();
  _Lights.Clear();
  _Cameras.Clear();
  _Terrains.Clear();
  _WaterSurfaces.Clear();
  _SkyAtmospheres.Clear();

  for ( std::unique_ptr<IComponentPool> & pool : _CustomPools )
  {
    if ( pool )
      pool->Clear();
  }

  _DirtyRenderables.clear();
  _RemovedRenderables.clear();
  _LightsDirty = hadLights;
}

// ----------------------------------------------------------------------------
// CreateEntity
// ----------------------------------------------------------------------------
Core::EntityHandle EntityWorld::CreateEntity( const std::string & iName )
{
  const Core::EntityHandle entity = _EntityAllocator.Allocate();

  TagComponent tag;
  tag._Name = iName;
  tag._Guid = _NextGuid++;
  _Tags.Emplace(entity, std::move(tag));
  _Transforms.Emplace(entity);

  return entity;
}

// ----------------------------------------------------------------------------
// DestroyEntity
// ----------------------------------------------------------------------------
bool EntityWorld::DestroyEntity( Core::EntityHandle iEntity )
{
  if ( !IsAlive(iEntity) )
    return false;

  UnlinkFromParent(iEntity);
  DestroySubtree(iEntity);
  return true;
}

// ----------------------------------------------------------------------------
// DestroySubtree
// ----------------------------------------------------------------------------
void EntityWorld::DestroySubtree( Core::EntityHandle iEntity )
{
  if ( !IsAlive(iEntity) )
    return;

  if ( TransformComponent * transform = _Transforms.TryGet(iEntity) )
  {
    Core::EntityHandle child = transform->_FirstChild;
    while ( child.IsValid() )
    {
      Core::EntityHandle nextSibling;
      if ( const TransformComponent * childTransform = _Transforms.TryGet(child) )
        nextSibling = childTransform->_NextSibling;
      DestroySubtree(child);
      child = nextSibling;
    }
  }

  NotifyEntityDestroyed(iEntity);

  for ( std::unique_ptr<IComponentPool> & pool : _CustomPools )
  {
    if ( pool )
      pool->Remove(iEntity);
  }

  if ( _Renderables.Has(iEntity) )
  {
    _Renderables.Remove(iEntity);
    _DirtyRenderables.erase(iEntity);
    _RemovedRenderables.push_back(iEntity);
  }
  if ( _Lights.Remove(iEntity) )
    _LightsDirty = true;

  _Tags.Remove(iEntity);
  _Transforms.Remove(iEntity);
  _SkinInstances.Remove(iEntity);
  _Animators.Remove(iEntity);
  _Cameras.Remove(iEntity);
  _Terrains.Remove(iEntity);
  _WaterSurfaces.Remove(iEntity);
  _SkyAtmospheres.Remove(iEntity);

  _EntityAllocator.Release(iEntity);
}

// ----------------------------------------------------------------------------
// UnlinkFromParent
// ----------------------------------------------------------------------------
void EntityWorld::UnlinkFromParent( Core::EntityHandle iChild )
{
  TransformComponent * childTransform = _Transforms.TryGet(iChild);
  if ( !childTransform || !childTransform->_Parent.IsValid() )
    return;

  TransformComponent * parentTransform = _Transforms.TryGet(childTransform->_Parent);
  if ( parentTransform )
  {
    if ( parentTransform->_FirstChild == iChild )
    {
      parentTransform->_FirstChild = childTransform->_NextSibling;
    }
    else
    {
      Core::EntityHandle prev = parentTransform->_FirstChild;
      while ( prev.IsValid() )
      {
        TransformComponent * prevTransform = _Transforms.TryGet(prev);
        if ( !prevTransform )
          break;
        if ( prevTransform->_NextSibling == iChild )
        {
          prevTransform->_NextSibling = childTransform->_NextSibling;
          break;
        }
        prev = prevTransform->_NextSibling;
      }
    }
  }

  childTransform->_Parent      = Core::EntityHandle::Invalid();
  childTransform->_NextSibling = Core::EntityHandle::Invalid();
}

// ----------------------------------------------------------------------------
// IsDescendantOf
// ----------------------------------------------------------------------------
bool EntityWorld::IsDescendantOf( Core::EntityHandle iCandidate, Core::EntityHandle iAncestor ) const noexcept
{
  if ( !IsAlive(iCandidate) || !IsAlive(iAncestor) )
    return false;

  Core::EntityHandle current = iCandidate;
  while ( current.IsValid() )
  {
    if ( current == iAncestor )
      return true;
    const TransformComponent * t = _Transforms.TryGet(current);
    if ( !t )
      break;
    current = t->_Parent;
  }
  return false;
}

// ----------------------------------------------------------------------------
// SetParent
// ----------------------------------------------------------------------------
bool EntityWorld::SetParent( Core::EntityHandle iChild, Core::EntityHandle iNewParent )
{
  if ( !IsAlive(iChild) )
    return false;

  if ( iNewParent.IsValid() )
  {
    if ( !IsAlive(iNewParent) )
      return false;
    // Reject self-parenting or cycles.
    if ( ( iChild == iNewParent ) || IsDescendantOf(iNewParent, iChild) )
      return false;
  }

  TransformComponent * childTransform = _Transforms.TryGet(iChild);
  if ( !childTransform )
    return false;
  if ( childTransform->_Parent == iNewParent )
    return true;

  UnlinkFromParent(iChild);

  if ( iNewParent.IsValid() )
  {
    TransformComponent * parentTransform = _Transforms.TryGet(iNewParent);
    if ( !parentTransform )
      return false;

    childTransform->_Parent      = iNewParent;
    childTransform->_NextSibling = parentTransform->_FirstChild;
    parentTransform->_FirstChild = iChild;
  }

  MarkTransformDirty(iChild);
  return true;
}

// ----------------------------------------------------------------------------
// GetChildren
// ----------------------------------------------------------------------------
std::vector<Core::EntityHandle> EntityWorld::GetChildren( Core::EntityHandle iParent ) const
{
  std::vector<Core::EntityHandle> children;
  const TransformComponent * parentTransform = _Transforms.TryGet(iParent);
  if ( !parentTransform )
    return children;

  Core::EntityHandle child = parentTransform->_FirstChild;
  while ( child.IsValid() )
  {
    children.push_back(child);
    const TransformComponent * childTransform = _Transforms.TryGet(child);
    if ( !childTransform )
      break;
    child = childTransform->_NextSibling;
  }
  return children;
}

// ----------------------------------------------------------------------------
// MarkTransformDirty
// ----------------------------------------------------------------------------
void EntityWorld::MarkTransformDirty( Core::EntityHandle iEntity )
{
  TransformComponent * transform = _Transforms.TryGet(iEntity);
  if ( !transform )
    return;

  transform->_Dirty = true;
  if ( _Renderables.Has(iEntity) )
    _DirtyRenderables.insert(iEntity);
  if ( _Lights.Has(iEntity) )
    _LightsDirty = true;

  Core::EntityHandle child = transform->_FirstChild;
  while ( child.IsValid() )
  {
    MarkTransformDirty(child);
    const TransformComponent * childTransform = _Transforms.TryGet(child);
    if ( !childTransform )
      break;
    child = childTransform->_NextSibling;
  }
}

// ----------------------------------------------------------------------------
// Component Accessors
// ----------------------------------------------------------------------------
TagComponent & EntityWorld::AddTag( Core::EntityHandle iEntity, TagComponent iTag )
{
  return _Tags.Emplace(iEntity, std::move(iTag));
}

TransformComponent & EntityWorld::AddTransform( Core::EntityHandle iEntity, TransformComponent iTransform )
{
  iTransform._Dirty = true;
  return _Transforms.Emplace(iEntity, std::move(iTransform));
}

RenderableComponent & EntityWorld::AddRenderable( Core::EntityHandle iEntity, RenderableComponent iRenderable )
{
  _DirtyRenderables.insert(iEntity);
  return _Renderables.Emplace(iEntity, std::move(iRenderable));
}

bool EntityWorld::RemoveRenderable( Core::EntityHandle iEntity )
{
  if ( !_Renderables.Remove(iEntity) )
    return false;
  _DirtyRenderables.erase(iEntity);
  _RemovedRenderables.push_back(iEntity);
  return true;
}

void EntityWorld::MarkRenderableDirty( Core::EntityHandle iEntity )
{
  if ( _Renderables.Has(iEntity) )
    _DirtyRenderables.insert(iEntity);
}

SkinInstanceComponent & EntityWorld::AddSkinInstance( Core::EntityHandle iEntity, SkinInstanceComponent iSkin )
{
  iSkin._SkinningDirty = true;
  if ( RenderableComponent * rend = _Renderables.TryGet(iEntity) )
    rend->_ReceivesDecals = false;
  if ( _Renderables.Has(iEntity) )
    _DirtyRenderables.insert(iEntity);
  return _SkinInstances.Emplace(iEntity, std::move(iSkin));
}

AnimatorComponent & EntityWorld::AddAnimator( Core::EntityHandle iEntity, AnimatorComponent iAnimator )
{
  return _Animators.Emplace(iEntity, std::move(iAnimator));
}

LightComponent & EntityWorld::AddLight( Core::EntityHandle iEntity, LightComponent iLight )
{
  _LightsDirty = true;
  return _Lights.Emplace(iEntity, std::move(iLight));
}

bool EntityWorld::RemoveLight( Core::EntityHandle iEntity )
{
  if ( !_Lights.Remove(iEntity) )
    return false;
  _LightsDirty = true;
  return true;
}

CameraComponent & EntityWorld::AddCamera( Core::EntityHandle iEntity, CameraComponent iCamera )
{
  return _Cameras.Emplace(iEntity, std::move(iCamera));
}

Core::EntityHandle EntityWorld::GetActiveCameraEntity() const noexcept
{
  const auto & handles = _Cameras.Handles();
  const auto & cams    = _Cameras.Data();
  for ( size_t i = 0; i < cams.size(); ++i )
  {
    if ( cams[i]._Active )
      return handles[i];
  }
  return handles.empty() ? Core::EntityHandle::Invalid() : handles.front();
}

TerrainComponent & EntityWorld::AddTerrain( Core::EntityHandle iEntity, TerrainComponent iTerrain )
{
  return _Terrains.Emplace(iEntity, std::move(iTerrain));
}

WaterSurfaceComponent & EntityWorld::AddWaterSurface( Core::EntityHandle iEntity, WaterSurfaceComponent iWater )
{
  return _WaterSurfaces.Emplace(iEntity, std::move(iWater));
}

SkyAtmosphereComponent & EntityWorld::AddSkyAtmosphere( Core::EntityHandle iEntity, SkyAtmosphereComponent iSky )
{
  return _SkyAtmospheres.Emplace(iEntity, std::move(iSky));
}

// ----------------------------------------------------------------------------
// SnapshotPreviousTransforms
// ----------------------------------------------------------------------------
void EntityWorld::SnapshotPreviousTransforms()
{
  for ( TransformComponent & transform : _Transforms.Data() )
  {
    transform._PrevWorldMatrix = transform._WorldMatrix;
    transform._PrevLocalPos    = transform._LocalPos;
    transform._PrevLocalRot    = transform._LocalRot;
    transform._PrevLocalScale  = transform._LocalScale;
    transform._HasPrevLocal    = true;
  }
}

// ----------------------------------------------------------------------------
// EvaluateClipOnAnimator
// ----------------------------------------------------------------------------
void EntityWorld::EvaluateClipOnAnimator( const AnimatorComponent & iAnimator, const Assets::AnimationClip & iClip )
{
  for ( const Assets::AnimChannel & channel : iClip._Channels )
  {
    if ( ( channel._SamplerIndex < 0 ) || ( channel._SamplerIndex >= static_cast<int>(iClip._Samplers.size()) ) )
      continue;
    if ( ( channel._TargetNodeIndex < 0 ) || ( channel._TargetNodeIndex >= static_cast<int>(iAnimator._TargetEntities.size()) ) )
      continue;

    const Core::EntityHandle targetEntity = iAnimator._TargetEntities[channel._TargetNodeIndex];
    TransformComponent * targetTransform  = _Transforms.TryGet(targetEntity);
    if ( !targetTransform )
      continue;

    const Assets::AnimSampler & sampler = iClip._Samplers[channel._SamplerIndex];
    switch ( channel._Path )
    {
    case Assets::AnimTargetPath::Translation:
      targetTransform->_LocalPos = SampleSamplerVec3(sampler, iAnimator._Time);
      break;
    case Assets::AnimTargetPath::Rotation:
      targetTransform->_LocalRot = SampleSamplerQuat(sampler, iAnimator._Time);
      break;
    case Assets::AnimTargetPath::Scale:
      targetTransform->_LocalScale = SampleSamplerVec3(sampler, iAnimator._Time);
      break;
    case Assets::AnimTargetPath::Weights:
    default:
      break;
    }

    MarkTransformDirty(targetEntity);
  }
}

// ----------------------------------------------------------------------------
// UpdateAnimations
// ----------------------------------------------------------------------------
void EntityWorld::UpdateAnimations( float iDeltaTime, const Assets::Registry & iAssets )
{
  auto & animators = _Animators.Data();
  for ( AnimatorComponent & animator : animators )
  {
    if ( !animator._Playing || !animator._Clip.IsValid() )
      continue;

    const Assets::AnimationClip * clip = iAssets.GetAnimClip(animator._Clip);
    if ( !clip )
      continue;

    animator._Time += iDeltaTime * animator._Speed;
    const float duration = clip->_Duration;
    if ( duration > 0.0f )
    {
      if ( animator._Loop )
      {
        animator._Time = std::fmod(animator._Time, duration);
        if ( animator._Time < 0.0f )
          animator._Time += duration;
      }
      else
      {
        if ( animator._Time >= duration )
        {
          animator._Time    = duration;
          animator._Playing = false;
        }
        else if ( animator._Time < 0.0f )
        {
          animator._Time    = 0.0f;
          animator._Playing = false;
        }
      }
    }
    else
    {
      animator._Time = 0.0f;
    }

    EvaluateClipOnAnimator(animator, *clip);
  }
}

// ----------------------------------------------------------------------------
// UpdateSubtreeTransforms
// ----------------------------------------------------------------------------
void EntityWorld::UpdateSubtreeTransforms( Core::EntityHandle iEntity, const Mat4x4 & iParentWorld, bool iParentDirty )
{
  TransformComponent * transform = _Transforms.TryGet(iEntity);
  if ( !transform )
    return;

  const bool dirty = iParentDirty || transform->_Dirty;
  if ( dirty )
  {
    transform->_WorldMatrix = iParentWorld * transform->ComputeLocalMatrix();
    transform->_Dirty       = false;
    if ( _Renderables.Has(iEntity) )
      _DirtyRenderables.insert(iEntity);
    if ( _Lights.Has(iEntity) )
      _LightsDirty = true;
  }

  Core::EntityHandle child = transform->_FirstChild;
  while ( child.IsValid() )
  {
    UpdateSubtreeTransforms(child, transform->_WorldMatrix, dirty);
    const TransformComponent * childTransform = _Transforms.TryGet(child);
    if ( !childTransform )
      break;
    child = childTransform->_NextSibling;
  }
}

// ----------------------------------------------------------------------------
// UpdateTransformHierarchy
// ----------------------------------------------------------------------------
void EntityWorld::UpdateTransformHierarchy()
{
  const auto & handles = _Transforms.Handles();
  for ( Core::EntityHandle entity : handles )
  {
    const TransformComponent * t = _Transforms.TryGet(entity);
    if ( t && !t->_Parent.IsValid() )
      UpdateSubtreeTransforms(entity, Mat4x4(1.0f), false);
  }
}

// ----------------------------------------------------------------------------
// UpdateSubtreeTransformsInterpolated / UpdateTransformHierarchyInterpolated
// ----------------------------------------------------------------------------
void EntityWorld::UpdateSubtreeTransformsInterpolated( Core::EntityHandle iEntity,
                                                       const Mat4x4 & iParentWorld,
                                                       float iAlpha )
{
  TransformComponent * transform = _Transforms.TryGet(iEntity);
  if ( !transform )
    return;

  transform->_WorldMatrix = iParentWorld * transform->ComputeInterpolatedLocalMatrix(iAlpha);
  transform->_Dirty       = false;
  if ( _Renderables.Has(iEntity) )
    _DirtyRenderables.insert(iEntity);
  if ( _Lights.Has(iEntity) )
    _LightsDirty = true;

  Core::EntityHandle child = transform->_FirstChild;
  while ( child.IsValid() )
  {
    UpdateSubtreeTransformsInterpolated(child, transform->_WorldMatrix, iAlpha);
    const TransformComponent * childTransform = _Transforms.TryGet(child);
    if ( !childTransform )
      break;
    child = childTransform->_NextSibling;
  }
}

void EntityWorld::UpdateTransformHierarchyInterpolated( float iAlpha )
{
  const auto & handles = _Transforms.Handles();
  for ( Core::EntityHandle entity : handles )
  {
    const TransformComponent * t = _Transforms.TryGet(entity);
    if ( t && !t->_Parent.IsValid() )
      UpdateSubtreeTransformsInterpolated(entity, Mat4x4(1.0f), iAlpha);
  }
}

// ----------------------------------------------------------------------------
// UpdateSkinning
// Computes per-entity joint matrices and optional CPU LBS posed geometry from
// immutable Assets::Mesh bind-pose vertices/normals.
// ----------------------------------------------------------------------------
void EntityWorld::UpdateSkinning( const Assets::Registry & iAssets, bool iComputeCpuVertices )
{
  const auto & skinHandles = _SkinInstances.Handles();
  auto       & skinData    = _SkinInstances.Data();

  for ( size_t idx = 0; idx < skinHandles.size(); ++idx )
  {
    const Core::EntityHandle entity = skinHandles[idx];
    SkinInstanceComponent  & skin   = skinData[idx];

    const Assets::Skeleton * skeleton = iAssets.GetSkeleton(skin._Skeleton);
    if ( !skeleton )
      continue;

    Mat4x4 invOwnerWorld(1.0f);
    if ( const TransformComponent * ownerTransform = _Transforms.TryGet(entity) )
      invOwnerWorld = glm::inverse(ownerTransform->_WorldMatrix);

    const size_t jointCount = std::min(skin._JointEntities.size(), skeleton->_InverseBindMatrices.size());
    skin._JointMatrices.resize(jointCount, Mat4x4(1.0f));
    for ( size_t j = 0; j < jointCount; ++j )
    {
      Mat4x4 jointWorld(1.0f);
      if ( const TransformComponent * jt = _Transforms.TryGet(skin._JointEntities[j]) )
        jointWorld = jt->_WorldMatrix;
      skin._JointMatrices[j] = invOwnerWorld * jointWorld * skeleton->_InverseBindMatrices[j];
    }

    if ( !iComputeCpuVertices )
    {
      skin._SkinningDirty = false;
      _DirtyRenderables.insert(entity);
      continue;
    }

    const RenderableComponent * renderable = _Renderables.TryGet(entity);
    if ( !renderable || !renderable->_Mesh.IsValid() )
      continue;

    const Assets::Mesh * mesh = iAssets.GetMesh(renderable->_Mesh);
    if ( !mesh || !mesh->HasSkinning() )
      continue;

    const size_t vtxCount = mesh->_Vertices.size();
    skin._PosedVertices.resize(vtxCount);
    const bool hasNormals = ( mesh->_Normals.size() == vtxCount );
    if ( hasNormals )
      skin._PosedNormals.resize(vtxCount);

    for ( size_t v = 0; v < vtxCount; ++v )
    {
      const Vec4i & joints  = mesh->_Joints[v];
      const Vec4  & weights = mesh->_Weights[v];

      Mat4x4 skinMat(0.0f);
      float totalWeight = 0.0f;
      for ( int k = 0; k < 4; ++k )
      {
        const float w = weights[k];
        const int   j = joints[k];
        if ( ( w > 0.0f ) && ( j >= 0 ) && ( j < static_cast<int>(jointCount) ) )
        {
          skinMat     += w * skin._JointMatrices[j];
          totalWeight += w;
        }
      }
      if ( totalWeight <= 1e-6f )
        skinMat = Mat4x4(1.0f);

      const Vec4 pos = skinMat * Vec4(mesh->_Vertices[v], 1.0f);
      skin._PosedVertices[v] = Vec3(pos);

      if ( hasNormals )
      {
        const glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3(skinMat)));
        const Vec3   n         = normalMat * mesh->_Normals[v];
        const float  len       = glm::length(n);
        skin._PosedNormals[v]  = ( len > 1e-6f ) ? ( n / len ) : mesh->_Normals[v];
      }
    }

    skin._SkinningDirty = false;
    _DirtyRenderables.insert(entity);
  }
}

// ----------------------------------------------------------------------------
// Dirty Delta Consumers
// ----------------------------------------------------------------------------
std::vector<Core::EntityHandle> EntityWorld::ConsumeDirtyRenderables()
{
  std::vector<Core::EntityHandle> out(_DirtyRenderables.begin(), _DirtyRenderables.end());
  _DirtyRenderables.clear();
  return out;
}

std::vector<Core::EntityHandle> EntityWorld::ConsumeRemovedRenderables()
{
  std::vector<Core::EntityHandle> out;
  out.swap(_RemovedRenderables);
  return out;
}

bool EntityWorld::ConsumeLightsDirty()
{
  const bool dirty = _LightsDirty;
  _LightsDirty = false;
  return dirty;
}

} // namespace RTRT::World
