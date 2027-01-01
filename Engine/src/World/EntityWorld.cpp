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
                           float & oT,
                           float & oDt )
{
  const size_t count = iSampler._InputTimes.size();
  if ( count <= 1u )
  {
    oIdx0 = 0u;
    oIdx1 = 0u;
    oT    = 0.0f;
    oDt   = 0.0f;
    return;
  }

  if ( iTime <= iSampler._InputTimes.front() )
  {
    oIdx0 = 0u;
    oIdx1 = 0u;
    oT    = 0.0f;
    oDt   = 0.0f;
    return;
  }

  if ( iTime >= iSampler._InputTimes.back() )
  {
    oIdx0 = count - 1u;
    oIdx1 = count - 1u;
    oT    = 0.0f;
    oDt   = 0.0f;
    return;
  }

  auto upper = std::upper_bound(iSampler._InputTimes.begin(), iSampler._InputTimes.end(), iTime);
  oIdx1 = static_cast<size_t>(std::distance(iSampler._InputTimes.begin(), upper));
  if ( oIdx1 == 0u )
    oIdx1 = 1u;
  oIdx0 = oIdx1 - 1u;

  const float t0 = iSampler._InputTimes[oIdx0];
  const float t1 = iSampler._InputTimes[oIdx1];
  oDt = t1 - t0;
  oT  = ( oDt > 1e-8f ) ? std::clamp(( iTime - t0 ) / oDt, 0.0f, 1.0f) : 0.0f;
}

Vec4 EvalCubicHermite( const Vec4 & iP0, const Vec4 & iM0, const Vec4 & iP1, const Vec4 & iM1, float iT, float iDt )
{
  const float t2  = iT * iT;
  const float t3  = t2 * iT;
  const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
  const float h10 = t3 - 2.0f * t2 + iT;
  const float h01 = -2.0f * t3 + 3.0f * t2;
  const float h11 = t3 - t2;
  return h00 * iP0 + ( h10 * iDt ) * iM0 + h01 * iP1 + ( h11 * iDt ) * iM1;
}

Vec3 SampleSamplerVec3( const Assets::AnimSampler & iSampler, float iTime )
{
  if ( iSampler._InputTimes.empty() || iSampler._OutputValues.empty() )
    return Vec3(0.0f);

  const size_t stride = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 3u : 1u;
  const size_t offset = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 1u : 0u;

  size_t idx0 = 0u;
  size_t idx1 = 0u;
  float t  = 0.0f;
  float dt = 0.0f;
  FindKeyframeInterval(iSampler, iTime, idx0, idx1, t, dt);

  const size_t v0Idx = std::min(idx0 * stride + offset, iSampler._OutputValues.size() - 1u);
  if ( ( Assets::AnimInterpolation::Step == iSampler._Interpolation ) || ( idx0 == idx1 ) )
    return Vec3(iSampler._OutputValues[v0Idx]);

  if ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation )
  {
    const size_t base0 = idx0 * 3u;
    const size_t base1 = idx1 * 3u;
    if ( base1 + 2u < iSampler._OutputValues.size() )
    {
      const Vec4 & p0 = iSampler._OutputValues[base0 + 1u];
      const Vec4 & b0 = iSampler._OutputValues[base0 + 2u];
      const Vec4 & a1 = iSampler._OutputValues[base1 + 0u];
      const Vec4 & p1 = iSampler._OutputValues[base1 + 1u];
      return Vec3(EvalCubicHermite(p0, b0, p1, a1, t, dt));
    }
  }

  const size_t v1Idx = std::min(idx1 * stride + offset, iSampler._OutputValues.size() - 1u);
  return glm::mix(Vec3(iSampler._OutputValues[v0Idx]), Vec3(iSampler._OutputValues[v1Idx]), t);
}

Vec4 SampleSamplerQuat( const Assets::AnimSampler & iSampler, float iTime )
{
  if ( iSampler._InputTimes.empty() || iSampler._OutputValues.empty() )
    return Vec4(0.0f, 0.0f, 0.0f, 1.0f);

  const size_t stride = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 3u : 1u;
  const size_t offset = ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation ) ? 1u : 0u;

  size_t idx0 = 0u;
  size_t idx1 = 0u;
  float t  = 0.0f;
  float dt = 0.0f;
  FindKeyframeInterval(iSampler, iTime, idx0, idx1, t, dt);

  const size_t v0Idx = std::min(idx0 * stride + offset, iSampler._OutputValues.size() - 1u);
  const Vec4 a = iSampler._OutputValues[v0Idx];
  if ( ( Assets::AnimInterpolation::Step == iSampler._Interpolation ) || ( idx0 == idx1 ) )
  {
    const float len = glm::length(a);
    return ( len > 1e-8f ) ? ( a / len ) : Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  }

  if ( Assets::AnimInterpolation::CubicSpline == iSampler._Interpolation )
  {
    const size_t base0 = idx0 * 3u;
    const size_t base1 = idx1 * 3u;
    if ( base1 + 2u < iSampler._OutputValues.size() )
    {
      const Vec4 & p0 = iSampler._OutputValues[base0 + 1u];
      const Vec4 & b0 = iSampler._OutputValues[base0 + 2u];
      const Vec4 & a1 = iSampler._OutputValues[base1 + 0u];
      const Vec4 & p1 = iSampler._OutputValues[base1 + 1u];
      const Vec4 q    = EvalCubicHermite(p0, b0, p1, a1, t, dt);
      const float len = glm::length(q);
      return ( len > 1e-8f ) ? ( q / len ) : Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    }
  }

  const size_t v1Idx = std::min(idx1 * stride + offset, iSampler._OutputValues.size() - 1u);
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

  ComponentHooks<ParticleEmitterComponent> emitterHooks;
  emitterHooks._Serialize = []( const ParticleEmitterComponent & iComp, JsonArchiveWriter & ioW )
  {
    ioW.WriteString("presetName", iComp._PresetName);
    ioW.WriteString("presetPath", iComp._PresetPath);
    ioW.WriteBool("enabled", iComp._Enabled);
    ioW.WriteBool("loop", iComp._Loop);
    ioW.WriteFloat("emitRateScale", iComp._EmitRateScale);
  };
  emitterHooks._Deserialize = []( ParticleEmitterComponent & oComp, const JsonArchiveReader & iR )
  {
    oComp._PresetName      = iR.ReadString("presetName", oComp._PresetName);
    oComp._PresetPath      = iR.ReadString("presetPath", oComp._PresetPath);
    oComp._Enabled         = iR.ReadBool("enabled", oComp._Enabled);
    oComp._Loop            = iR.ReadBool("loop", oComp._Loop);
    oComp._EmitRateScale   = iR.ReadFloat("emitRateScale", oComp._EmitRateScale);
    oComp._EmitAccumulator = 0.0f;
    oComp._BurstFired      = false;
  };
  RegisterComponentPool<ParticleEmitterComponent>("particleEmitter", std::move(emitterHooks));

  ComponentHooks<LodGroupComponent> lodHooks;
  lodHooks._Serialize = []( const LodGroupComponent & iComp, JsonArchiveWriter & ioW )
  {
    ioW.WriteUInt32("levelCount", iComp._LevelCount);
    ioW.WriteFloat("maxDrawDistance", iComp._MaxDrawDistance);
    ioW.WriteInt("forcedLevel", iComp._ForcedLevel);
    for ( uint32_t i = 0u; i < LodGroupComponent::kMaxLevels; ++i )
    {
      const std::string uriKey  = "uri" + std::to_string(i);
      const std::string distKey = "dist" + std::to_string(i);
      ioW.WriteString(uriKey.c_str(), iComp._MeshUris[i]);
      ioW.WriteFloat(distKey.c_str(), iComp._MaxDistances[i]);
    }
  };
  lodHooks._Deserialize = []( LodGroupComponent & oComp, const JsonArchiveReader & iR )
  {
    oComp._LevelCount      = std::min(iR.ReadUInt32("levelCount", 0u), LodGroupComponent::kMaxLevels);
    oComp._MaxDrawDistance = iR.ReadFloat("maxDrawDistance", 0.0f);
    oComp._ForcedLevel     = iR.ReadInt("forcedLevel", -1);
    for ( uint32_t i = 0u; i < LodGroupComponent::kMaxLevels; ++i )
    {
      const std::string uriKey  = "uri" + std::to_string(i);
      const std::string distKey = "dist" + std::to_string(i);
      oComp._MeshUris[i]     = iR.ReadString(uriKey.c_str(), "");
      oComp._MaxDistances[i] = iR.ReadFloat(distKey.c_str(), oComp._MaxDistances[i]);
      oComp._Meshes[i]       = Core::MeshHandle::Invalid();
    }
    oComp._ActiveLevel    = 0u;
    oComp._DistanceCulled = false;
  };
  RegisterComponentPool<LodGroupComponent>("lodGroup", std::move(lodHooks));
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
  _PendingAnimEvents.clear();
  _LastAnimLodStats = AnimationLodStats{};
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
// EvaluateClipOnAnimator & Crossfade Pose Blending
// ----------------------------------------------------------------------------
void EntityWorld::EvaluateClipOnAnimator( const AnimatorComponent & iAnimator, const Assets::AnimationClip & iClip )
{
  EvaluateBlendedAnimatorPose(iAnimator, iClip, nullptr, 1.0f);
}

void EntityWorld::EvaluateBlendedAnimatorPose( const AnimatorComponent & iAnimator,
                                               const Assets::AnimationClip & iPrimaryClip,
                                               const Assets::AnimationClip * iPrevClip,
                                               float iBlendAlpha )
{
  const bool doBlend = ( iPrevClip != nullptr ) && ( iBlendAlpha < 0.9999f );
  const float alpha  = std::clamp(iBlendAlpha, 0.0f, 1.0f);

  struct NodePoseOverride
  {
    bool _HasPrevPos = false, _HasCurPos = false;
    Vec3 _PrevPos = Vec3(0.0f), _CurPos = Vec3(0.0f);

    bool _HasPrevRot = false, _HasCurRot = false;
    Vec4 _PrevRot = Vec4(0.0f, 0.0f, 0.0f, 1.0f), _CurRot = Vec4(0.0f, 0.0f, 0.0f, 1.0f);

    bool _HasPrevScale = false, _HasCurScale = false;
    Vec3 _PrevScale = Vec3(1.0f), _CurScale = Vec3(1.0f);
  };

  if ( !doBlend )
  {
    for ( const Assets::AnimChannel & channel : iPrimaryClip._Channels )
    {
      if ( ( channel._SamplerIndex < 0 ) || ( channel._SamplerIndex >= static_cast<int>(iPrimaryClip._Samplers.size()) ) )
        continue;
      if ( ( channel._TargetNodeIndex < 0 ) || ( channel._TargetNodeIndex >= static_cast<int>(iAnimator._TargetEntities.size()) ) )
        continue;

      const Core::EntityHandle targetEntity = iAnimator._TargetEntities[channel._TargetNodeIndex];
      TransformComponent * targetTransform  = _Transforms.TryGet(targetEntity);
      if ( !targetTransform )
        continue;

      const Assets::AnimSampler & sampler = iPrimaryClip._Samplers[channel._SamplerIndex];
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
    return;
  }

  std::vector<NodePoseOverride> poses(iAnimator._TargetEntities.size());

  for ( const Assets::AnimChannel & ch : iPrevClip->_Channels )
  {
    if ( ( ch._SamplerIndex < 0 ) || ( ch._SamplerIndex >= static_cast<int>(iPrevClip->_Samplers.size()) ) )
      continue;
    if ( ( ch._TargetNodeIndex < 0 ) || ( ch._TargetNodeIndex >= static_cast<int>(poses.size()) ) )
      continue;
    NodePoseOverride & p = poses[ch._TargetNodeIndex];
    const Assets::AnimSampler & samp = iPrevClip->_Samplers[ch._SamplerIndex];
    if ( Assets::AnimTargetPath::Translation == ch._Path ) { p._PrevPos   = SampleSamplerVec3(samp, iAnimator._PrevTime); p._HasPrevPos   = true; }
    else if ( Assets::AnimTargetPath::Rotation == ch._Path ) { p._PrevRot   = SampleSamplerQuat(samp, iAnimator._PrevTime); p._HasPrevRot   = true; }
    else if ( Assets::AnimTargetPath::Scale == ch._Path )    { p._PrevScale = SampleSamplerVec3(samp, iAnimator._PrevTime); p._HasPrevScale = true; }
  }

  for ( const Assets::AnimChannel & ch : iPrimaryClip._Channels )
  {
    if ( ( ch._SamplerIndex < 0 ) || ( ch._SamplerIndex >= static_cast<int>(iPrimaryClip._Samplers.size()) ) )
      continue;
    if ( ( ch._TargetNodeIndex < 0 ) || ( ch._TargetNodeIndex >= static_cast<int>(poses.size()) ) )
      continue;
    NodePoseOverride & p = poses[ch._TargetNodeIndex];
    const Assets::AnimSampler & samp = iPrimaryClip._Samplers[ch._SamplerIndex];
    if ( Assets::AnimTargetPath::Translation == ch._Path ) { p._CurPos   = SampleSamplerVec3(samp, iAnimator._Time); p._HasCurPos   = true; }
    else if ( Assets::AnimTargetPath::Rotation == ch._Path ) { p._CurRot   = SampleSamplerQuat(samp, iAnimator._Time); p._HasCurRot   = true; }
    else if ( Assets::AnimTargetPath::Scale == ch._Path )    { p._CurScale = SampleSamplerVec3(samp, iAnimator._Time); p._HasCurScale = true; }
  }

  for ( size_t n = 0u; n < poses.size(); ++n )
  {
    const NodePoseOverride & p = poses[n];
    if ( !p._HasPrevPos && !p._HasCurPos && !p._HasPrevRot && !p._HasCurRot && !p._HasPrevScale && !p._HasCurScale )
      continue;

    const Core::EntityHandle targetEntity = iAnimator._TargetEntities[n];
    TransformComponent * tr = _Transforms.TryGet(targetEntity);
    if ( !tr )
      continue;

    if ( p._HasPrevPos || p._HasCurPos )
    {
      const Vec3 a = p._HasPrevPos ? p._PrevPos : tr->_LocalPos;
      const Vec3 b = p._HasCurPos  ? p._CurPos  : tr->_LocalPos;
      tr->_LocalPos = glm::mix(a, b, alpha);
    }
    if ( p._HasPrevRot || p._HasCurRot )
    {
      const Vec4 a = p._HasPrevRot ? p._PrevRot : tr->_LocalRot;
      const Vec4 b = p._HasCurRot  ? p._CurRot  : tr->_LocalRot;
      const glm::quat qa = glm::normalize(glm::quat(a.w, a.x, a.y, a.z));
      const glm::quat qb = glm::normalize(glm::quat(b.w, b.x, b.y, b.z));
      const glm::quat qr = glm::normalize(glm::slerp(qa, qb, alpha));
      tr->_LocalRot = Vec4(qr.x, qr.y, qr.z, qr.w);
    }
    if ( p._HasPrevScale || p._HasCurScale )
    {
      const Vec3 a = p._HasPrevScale ? p._PrevScale : tr->_LocalScale;
      const Vec3 b = p._HasCurScale  ? p._CurScale  : tr->_LocalScale;
      tr->_LocalScale = glm::mix(a, b, alpha);
    }

    MarkTransformDirty(targetEntity);
  }
}

void EntityWorld::AdvanceAnimatorClockAndEvents( Core::EntityHandle iEntity,
                                                 AnimatorComponent & ioAnimator,
                                                 const Assets::AnimationClip & iClip,
                                                 float iDeltaTime,
                                                 bool & oJustFinished )
{
  oJustFinished = false;
  const float oldTime  = ioAnimator._Time;
  const float duration = iClip._Duration;
  bool wrapped         = false;

  ioAnimator._Time += iDeltaTime * ioAnimator._Speed;
  if ( duration > 0.0f )
  {
    if ( ioAnimator._Loop )
    {
      if ( ioAnimator._Time >= duration )
      {
        ioAnimator._Time = std::fmod(ioAnimator._Time, duration);
        wrapped = true;
      }
      else if ( ioAnimator._Time < 0.0f )
      {
        ioAnimator._Time = std::fmod(ioAnimator._Time, duration) + duration;
        wrapped = true;
      }
    }
    else
    {
      if ( ioAnimator._Time >= duration )
      {
        ioAnimator._Time     = duration;
        ioAnimator._Playing  = false;
        ioAnimator._Finished = true;
        oJustFinished        = true;
      }
      else if ( ioAnimator._Time < 0.0f )
      {
        ioAnimator._Time     = 0.0f;
        ioAnimator._Playing  = false;
        ioAnimator._Finished = true;
        oJustFinished        = true;
      }
    }

    if ( !iClip._Events.empty() && ( iDeltaTime * ioAnimator._Speed > 0.0f ) )
    {
      const float normOld = std::clamp(oldTime / duration, 0.0f, 1.0f);
      const float normNew = std::clamp(ioAnimator._Time / duration, 0.0f, 1.0f);

      for ( const Assets::AnimEvent & ev : iClip._Events )
      {
        const float t = ev._NormalizedTime;
        const bool hit = wrapped
          ? ( ( t > normOld && t <= 1.0f ) || ( t >= 0.0f && t <= normNew ) )
          : ( ( ( oldTime == 0.0f ) && ( t == 0.0f ) ) || ( ( t > normOld ) && ( t <= normNew ) ) );
        if ( hit )
          _PendingAnimEvents.push_back(AnimEventOccurrence{ iEntity, ioAnimator._Clip, ev._EventName, t });
      }
    }
  }
  else
  {
    ioAnimator._Time = 0.0f;
  }

  // Advance crossfade blend clock if active
  if ( ioAnimator.IsCrossfading() )
  {
    ioAnimator._BlendElapsed += std::max(0.0f, iDeltaTime);
    if ( ioAnimator._BlendElapsed >= ioAnimator._BlendDuration )
    {
      ioAnimator._PrevClip      = Core::AnimClipHandle::Invalid();
      ioAnimator._BlendDuration = 0.0f;
      ioAnimator._BlendElapsed  = 0.0f;
    }
  }
}

// ----------------------------------------------------------------------------
// EvaluateAnimatorPose / UpdateAnimations / UpdateAnimationsLod
// ----------------------------------------------------------------------------
void EntityWorld::EvaluateAnimatorPose( Core::EntityHandle iEntity,
                                        const Assets::Registry & iAssets,
                                        bool iResetToRestPose )
{
  AnimatorComponent * animator = _Animators.TryGet(iEntity);
  if ( !animator || !animator->_Clip.IsValid() )
    return;

  const Assets::AnimationClip * clip = iAssets.GetAnimClip(animator->_Clip);
  if ( !clip )
    return;

  if ( iResetToRestPose && ( animator->_TargetRestPoses.size() == animator->_TargetEntities.size() ) )
  {
    for ( size_t n = 0u; n < animator->_TargetEntities.size(); ++n )
    {
      const Core::EntityHandle target = animator->_TargetEntities[n];
      if ( !target.IsValid() || ( target == iEntity ) )
        continue;
      if ( TransformComponent * tr = _Transforms.TryGet(target) )
      {
        const AnimTargetRestPose & rest = animator->_TargetRestPoses[n];
        tr->_LocalPos   = rest._LocalPos;
        tr->_LocalRot   = rest._LocalRot;
        tr->_LocalScale = rest._LocalScale;
        MarkTransformDirty(target);
      }
    }
  }

  const Assets::AnimationClip * prevClip = animator->IsCrossfading() ? iAssets.GetAnimClip(animator->_PrevClip) : nullptr;
  const float blendAlpha = ( prevClip && ( animator->_BlendDuration > 1e-5f ) )
    ? std::clamp(animator->_BlendElapsed / animator->_BlendDuration, 0.0f, 1.0f)
    : 1.0f;
  EvaluateBlendedAnimatorPose(*animator, *clip, prevClip, blendAlpha);
}

void EntityWorld::UpdateAnimations( float iDeltaTime, const Assets::Registry & iAssets )
{
  _LastAnimLodStats = AnimationLodStats{};
  for ( SkinInstanceComponent & skin : _SkinInstances.Data() )
    skin._SkipGpuSkinThisFrame = false;

  const auto & handles = _Animators.Handles();
  auto       & animators = _Animators.Data();

  for ( size_t i = 0u; i < animators.size(); ++i )
  {
    const Core::EntityHandle entity = handles[i];
    AnimatorComponent & animator    = animators[i];
    if ( !animator._Playing || !animator._Clip.IsValid() )
      continue;

    const Assets::AnimationClip * clip = iAssets.GetAnimClip(animator._Clip);
    if ( !clip )
      continue;

    ++_LastAnimLodStats._ActiveAnimators;
    ++_LastAnimLodStats._Tier60HzCount;
    ++_LastAnimLodStats._EvaluatedThisFrame;
    animator._LastEvalPeriod = 1u;
    animator._LastInFrustum  = true;

    const Assets::AnimationClip * prevClip = animator.IsCrossfading() ? iAssets.GetAnimClip(animator._PrevClip) : nullptr;
    if ( prevClip && ( prevClip->_Duration > 0.0f ) )
    {
      animator._PrevTime += iDeltaTime * animator._PrevSpeed;
      if ( animator._PrevLoop )
        animator._PrevTime = std::fmod(std::max(0.0f, animator._PrevTime), prevClip->_Duration);
      else
        animator._PrevTime = std::clamp(animator._PrevTime, 0.0f, prevClip->_Duration);
    }

    bool justFinished = false;
    AdvanceAnimatorClockAndEvents(entity, animator, *clip, iDeltaTime, justFinished);

    const float blendAlpha = ( prevClip && ( animator._BlendDuration > 1e-5f ) )
      ? std::clamp(animator._BlendElapsed / animator._BlendDuration, 0.0f, 1.0f)
      : 1.0f;
    EvaluateBlendedAnimatorPose(animator, *clip, prevClip, blendAlpha);
  }
}

void EntityWorld::UpdateAnimationsLod( float iDeltaTime,
                                       const Assets::Registry & iAssets,
                                       const Vec3 & iViewerPos,
                                       const Mat4x4 * iViewProj,
                                       const AnimationLodSettings & iSettings )
{
  ++_AnimLodFrameCounter;
  _LastAnimLodStats = AnimationLodStats{};
  const float dFullSq = iSettings._FullRateMaxDist * iSettings._FullRateMaxDist;
  const float dHalfSq = iSettings._HalfRateMaxDist * iSettings._HalfRateMaxDist;

  const auto & handles   = _Animators.Handles();
  auto       & animators = _Animators.Data();

  for ( size_t i = 0u; i < animators.size(); ++i )
  {
    const Core::EntityHandle entity = handles[i];
    AnimatorComponent & animator    = animators[i];
    if ( !animator._Playing || !animator._Clip.IsValid() )
      continue;

    const Assets::AnimationClip * clip = iAssets.GetAnimClip(animator._Clip);
    if ( !clip )
      continue;

    ++_LastAnimLodStats._ActiveAnimators;

    const Assets::AnimationClip * prevClip = animator.IsCrossfading() ? iAssets.GetAnimClip(animator._PrevClip) : nullptr;
    if ( prevClip && ( prevClip->_Duration > 0.0f ) )
    {
      animator._PrevTime += iDeltaTime * animator._PrevSpeed;
      if ( animator._PrevLoop )
        animator._PrevTime = std::fmod(std::max(0.0f, animator._PrevTime), prevClip->_Duration);
      else
        animator._PrevTime = std::clamp(animator._PrevTime, 0.0f, prevClip->_Duration);
    }

    // Authoritative clock, completion (_Finished), and AnimEvents ALWAYS advance every tick!
    bool justFinished = false;
    AdvanceAnimatorClockAndEvents(entity, animator, *clip, iDeltaTime, justFinished);

    // Classify LOD tier from distance & optional clip-space frustum check
    Vec3 worldPos(0.0f);
    if ( const TransformComponent * tr = _Transforms.TryGet(entity) )
      worldPos = Vec3(tr->_WorldMatrix[3]);

    const Vec3 toViewer = worldPos - iViewerPos;
    const float distSq  = glm::dot(toViewer, toViewer);

    bool inFrustum = true;
    if ( iViewProj )
    {
      const Vec4 clipPos = (*iViewProj) * Vec4(worldPos, 1.0f);
      const float margin = 2.5f; // Generous world-unit clip margin so limbs entering screen edge never pop
      if ( clipPos.w <= -margin )
      {
        inFrustum = false;
      }
      else if ( clipPos.w > 1e-4f )
      {
        const float limit = clipPos.w + margin;
        if ( ( std::fabs(clipPos.x) > limit ) || ( std::fabs(clipPos.y) > limit ) || ( clipPos.z > limit ) )
          inFrustum = false;
      }
    }

    uint32_t evalPeriod = 1u;
    if ( !inFrustum || ( distSq > dHalfSq ) )
      evalPeriod = 4u; // 15 Hz
    else if ( distSq > dFullSq )
      evalPeriod = 2u; // 30 Hz

    evalPeriod = std::max<uint32_t>(evalPeriod, animator._MinPoseEvalPeriod);
    animator._LastEvalPeriod = static_cast<uint8_t>(evalPeriod);
    animator._LastInFrustum  = inFrustum;
    if ( !inFrustum )
      ++_LastAnimLodStats._OffFrustumCount;
    if ( evalPeriod == 1u )
      ++_LastAnimLodStats._Tier60HzCount;
    else if ( evalPeriod == 2u )
      ++_LastAnimLodStats._Tier30HzCount;
    else
      ++_LastAnimLodStats._Tier15HzCount;

    const bool scheduledThisFrame = ( ( ( _AnimLodFrameCounter + entity._Index ) % evalPeriod ) == 0u );
    const bool evaluatedPose      = scheduledThisFrame || justFinished || ( animator._LastPoseEvalFrame == 0u );
    const bool skipOffFrustum     = ( !inFrustum && iSettings._SkipOffFrustumGpuSkinning && !justFinished );
    const bool skipThisFrame      = skipOffFrustum || !evaluatedPose;

    auto applySkipToSkin = [&]( Core::EntityHandle iEnt )
    {
      if ( SkinInstanceComponent * skin = _SkinInstances.TryGet(iEnt) )
      {
        skin->_SkipGpuSkinThisFrame = ( skipThisFrame && !skin->_SkinningDirty );
        if ( skin->_SkipGpuSkinThisFrame )
          ++_LastAnimLodStats._SkippedGpuSkinCount;
      }
    };

    applySkipToSkin(entity);
    for ( Core::EntityHandle tgt : animator._TargetEntities )
    {
      if ( !tgt.IsValid() || ( tgt == entity ) )
        continue;
      applySkipToSkin(tgt);
      if ( _Renderables.Has(tgt) )
      {
        if ( const TransformComponent * tTr = _Transforms.TryGet(tgt) )
        {
          Core::EntityHandle child = tTr->_FirstChild;
          while ( child.IsValid() )
          {
            applySkipToSkin(child);
            const TransformComponent * cTr = _Transforms.TryGet(child);
            if ( !cTr )
              break;
            child = cTr->_NextSibling;
          }
        }
      }
    }

    if ( evaluatedPose )
    {
      animator._LastPoseEvalFrame = _AnimLodFrameCounter;
      ++_LastAnimLodStats._EvaluatedThisFrame;
      const float blendAlpha = ( prevClip && ( animator._BlendDuration > 1e-5f ) )
        ? std::clamp(animator._BlendElapsed / animator._BlendDuration, 0.0f, 1.0f)
        : 1.0f;
      EvaluateBlendedAnimatorPose(animator, *clip, prevClip, blendAlpha);
    }
  }
}

bool EntityWorld::GetSocketWorldMatrix( Core::EntityHandle iEntity,
                                        const std::string & iSocketName,
                                        const Assets::Registry & iAssets,
                                        Mat4x4 & oWorldMatrix ) const
{
  const SkinInstanceComponent * skin = _SkinInstances.TryGet(iEntity);
  if ( !skin || !skin->_Skeleton.IsValid() )
    return false;

  const Assets::Skeleton * skel = iAssets.GetSkeleton(skin->_Skeleton);
  if ( !skel )
    return false;

  const Assets::SkeletonSocket * sock = skel->FindSocket(iSocketName);
  if ( !sock )
    return false;

  int jointIdx = sock->_JointIndex;
  if ( ( jointIdx < 0 ) && !sock->_JointName.empty() )
    jointIdx = skel->FindJointIndex(sock->_JointName);

  if ( ( jointIdx < 0 ) || ( jointIdx >= static_cast<int>(skin->_JointEntities.size()) ) )
    return false;

  const TransformComponent * jointTr = _Transforms.TryGet(skin->_JointEntities[jointIdx]);
  if ( !jointTr )
    return false;

  oWorldMatrix = jointTr->_WorldMatrix * sock->ComputeLocalMatrix();
  return true;
}

std::vector<AnimEventOccurrence> EntityWorld::ConsumeAnimEvents()
{
  std::vector<AnimEventOccurrence> out;
  out.swap(_PendingAnimEvents);
  return out;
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
  auto matNearEqual = []( const Mat4x4 & iA, const Mat4x4 & iB ) -> bool
  {
    for ( int c = 0; c < 4; ++c )
    {
      for ( int r = 0; r < 4; ++r )
      {
        if ( std::fabs(iA[c][r] - iB[c][r]) > 1e-6f )
          return false;
      }
    }
    return true;
  };

  const auto & skinHandles = _SkinInstances.Handles();
  auto       & skinData    = _SkinInstances.Data();

  for ( size_t idx = 0; idx < skinHandles.size(); ++idx )
  {
    const Core::EntityHandle entity = skinHandles[idx];
    SkinInstanceComponent  & skin   = skinData[idx];

    if ( !iComputeCpuVertices )
    {
      if ( const RenderableComponent * rend = _Renderables.TryGet(entity) )
      {
        if ( !rend->_Visible )
          continue;
      }
      if ( skin._SkipGpuSkinThisFrame && !skin._SkinningDirty && !skin._JointMatrices.empty() )
        continue;
    }

    const Assets::Skeleton * skeleton = iAssets.GetSkeleton(skin._Skeleton);
    if ( !skeleton )
    {
      // Support manually authored _JointMatrices without a Skeleton asset (e.g. unit tests)
      if ( skin._SkinningDirty )
      {
        skin._SkinningDirty    = false;
        skin._CpuVerticesDirty = true;
        _DirtyRenderables.insert(entity);
      }
      continue;
    }

    Mat4x4 invOwnerWorld(1.0f);
    if ( const TransformComponent * ownerTransform = _Transforms.TryGet(entity) )
      invOwnerWorld = glm::inverse(ownerTransform->_WorldMatrix);

    const size_t jointCount = std::min(skin._JointEntities.size(), skeleton->_InverseBindMatrices.size());
    bool jointsChanged = skin._SkinningDirty || ( skin._JointMatrices.size() != jointCount );
    if ( skin._JointMatrices.size() != jointCount )
      skin._JointMatrices.resize(jointCount, Mat4x4(1.0f));

    for ( size_t j = 0; j < jointCount; ++j )
    {
      Mat4x4 jointWorld(1.0f);
      if ( const TransformComponent * jt = _Transforms.TryGet(skin._JointEntities[j]) )
        jointWorld = jt->_WorldMatrix;
      const Mat4x4 newMat = invOwnerWorld * jointWorld * skeleton->_InverseBindMatrices[j];
      if ( !jointsChanged && !matNearEqual(skin._JointMatrices[j], newMat) )
        jointsChanged = true;
      skin._JointMatrices[j] = newMat;
    }

    if ( jointsChanged )
      skin._CpuVerticesDirty = true;

    if ( !iComputeCpuVertices )
    {
      if ( jointsChanged || skin._SkinningDirty )
      {
        skin._SkinningDirty = false;
        _DirtyRenderables.insert(entity);
      }
      continue;
    }

    const RenderableComponent * renderable = _Renderables.TryGet(entity);
    if ( !renderable || !renderable->_Mesh.IsValid() )
      continue;

    // Pose the active LOD mesh so CPU consumers get matching vertex counts.
    Core::MeshHandle posedMeshH = renderable->_Mesh;
    if ( const LodGroupComponent * lod = GetComponent<LodGroupComponent>(entity) )
    {
      if ( ( lod->_LevelCount > 0u ) && ( lod->_ActiveLevel < lod->_LevelCount ) && lod->_Meshes[lod->_ActiveLevel].IsValid() )
        posedMeshH = lod->_Meshes[lod->_ActiveLevel];
    }

    const Assets::Mesh * mesh = iAssets.GetMesh(posedMeshH);
    if ( !mesh || !mesh->HasSkinning() )
      continue;

    const size_t vtxCount = mesh->_Vertices.size();
    const bool needCpuEval = jointsChanged
      || skin._SkinningDirty
      || skin._CpuVerticesDirty
      || ( skin._PosedMesh != posedMeshH )
      || ( skin._PosedVertices.size() != vtxCount );
    if ( !needCpuEval )
      continue;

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
      else if ( std::fabs(totalWeight - 1.0f) > 1e-4f )
        skinMat /= totalWeight;

      const Vec4 pos = skinMat * Vec4(mesh->_Vertices[v], 1.0f);
      skin._PosedVertices[v] = Vec3(pos);

      if ( hasNormals )
      {
        const glm::mat3 m3(skinMat);
        const float det = glm::determinant(m3);
        const glm::mat3 normalMat = ( std::fabs(det) > 1e-8f ) ? glm::transpose(glm::inverse(m3)) : m3;
        const Vec3   n            = normalMat * mesh->_Normals[v];
        const float  len          = glm::length(n);
        skin._PosedNormals[v]     = ( len > 1e-6f ) ? ( n / len ) : mesh->_Normals[v];
      }
    }

    skin._PosedMesh        = posedMeshH;
    skin._SkinningDirty    = false;
    skin._CpuVerticesDirty = false;
    _DirtyRenderables.insert(entity);
  }
}

// ----------------------------------------------------------------------------
// UpdateLodGroups
// Evaluates distance-based LOD transitions with +/- hysteresis band and marks
// renderables dirty strictly when _ActiveLevel or _DistanceCulled changes.
// ----------------------------------------------------------------------------
void EntityWorld::UpdateLodGroups( const Vec3 & iViewerPos,
                                   float iHysteresisRatio,
                                   float iDistanceScale,
                                   int32_t iGlobalForcedLevel,
                                   bool iEnableDistanceCulling )
{
  Core::SparseSet<LodGroupComponent, Core::EntityTag> * pool = TryGetPool<LodGroupComponent>();
  if ( !pool || pool->Empty() )
    return;

  const float hyst      = std::clamp(iHysteresisRatio, 0.0f, 0.45f);
  const float distScale = std::max(0.01f, iDistanceScale);
  const auto & handles  = pool->Handles();
  auto & data           = pool->Data();

  for ( size_t idx = 0u; idx < handles.size(); ++idx )
  {
    const Core::EntityHandle entity = handles[idx];
    LodGroupComponent & lod = data[idx];
    if ( lod._LevelCount == 0u )
      continue;

    const uint32_t levelCount = std::min(lod._LevelCount, LodGroupComponent::kMaxLevels);
    uint32_t nextLevel = std::min(lod._ActiveLevel, levelCount - 1u);
    bool nextCulled = lod._DistanceCulled;

    const int32_t effectiveForced = ( iGlobalForcedLevel >= 0 ) ? iGlobalForcedLevel : lod._ForcedLevel;
    if ( effectiveForced >= 0 )
    {
      nextLevel  = std::min(static_cast<uint32_t>(effectiveForced), levelCount - 1u);
      nextCulled = false;
    }
    else
    {
      const TransformComponent * tr = GetTransform(entity);
      const Vec3 worldPos = tr ? Vec3(tr->_WorldMatrix[3]) : Vec3(0.0f);
      const float dist = glm::length(worldPos - iViewerPos) * distScale;

      // Distance culling with hysteresis band around _MaxDrawDistance
      if ( iEnableDistanceCulling && ( lod._MaxDrawDistance > 0.0f ) )
      {
        const float cullOutDist = lod._MaxDrawDistance * ( nextCulled ? ( 1.0f - hyst ) : ( 1.0f + hyst ) );
        nextCulled = ( dist > cullOutDist );
      }
      else
      {
        nextCulled = false;
      }

      if ( !nextCulled )
      {
        // Step up (coarser) only when exceeding threshold * (1 + hyst)
        while ( ( nextLevel + 1u ) < levelCount )
        {
          const float threshold = lod._MaxDistances[nextLevel] * ( 1.0f + hyst );
          if ( dist > threshold )
            ++nextLevel;
          else
            break;
        }
        // Step down (finer) only when falling below threshold * (1 - hyst)
        while ( nextLevel > 0u )
        {
          const float threshold = lod._MaxDistances[nextLevel - 1u] * ( 1.0f - hyst );
          if ( dist < threshold )
            --nextLevel;
          else
            break;
        }
      }
    }

    if ( ( nextLevel != lod._ActiveLevel ) || ( nextCulled != lod._DistanceCulled ) )
    {
      lod._ActiveLevel    = nextLevel;
      lod._DistanceCulled = nextCulled;
      MarkRenderableDirty(entity);
    }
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
