#include <RTRT/Physics/PhysicsWorld.h>

// Jolt Physics headers are strictly private to this translation unit.
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <iostream>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace RTRT::Physics
{

namespace
{

// ----------------------------------------------------------------------------
// Jolt Global Lifecycle (ref-counted across PhysicsWorld instances)
// ----------------------------------------------------------------------------
std::mutex g_JoltInitMutex;
int        g_JoltRefCount = 0;

void JoltTraceImpl( const char * iFmt, ... )
{
  (void)iFmt;
}

void AcquireJoltGlobals()
{
  std::lock_guard<std::mutex> lock(g_JoltInitMutex);
  if ( 0 == g_JoltRefCount )
  {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = JoltTraceImpl;
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
  }
  ++g_JoltRefCount;
}

void ReleaseJoltGlobals()
{
  std::lock_guard<std::mutex> lock(g_JoltInitMutex);
  if ( g_JoltRefCount <= 0 )
    return;
  --g_JoltRefCount;
  if ( 0 == g_JoltRefCount )
  {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
  }
}

// ----------------------------------------------------------------------------
// Object & BroadPhase Layers
// ----------------------------------------------------------------------------
namespace Layers
{
  static constexpr JPH::ObjectLayer kNonMoving = 0;
  static constexpr JPH::ObjectLayer kMoving    = 1;
  static constexpr JPH::ObjectLayer kNumLayers = 2;
}

namespace BroadPhaseLayers
{
  static constexpr JPH::BroadPhaseLayer kNonMoving(0);
  static constexpr JPH::BroadPhaseLayer kMoving(1);
  static constexpr JPH::uint kNumLayers = 2;
}

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface
{
public:
  BPLayerInterfaceImpl()
  {
    _ObjectToBroadPhase[Layers::kNonMoving] = BroadPhaseLayers::kNonMoving;
    _ObjectToBroadPhase[Layers::kMoving]    = BroadPhaseLayers::kMoving;
  }

  JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::kNumLayers; }

  JPH::BroadPhaseLayer GetBroadPhaseLayer( JPH::ObjectLayer iLayer ) const override
  {
    return _ObjectToBroadPhase[iLayer];
  }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char * GetBroadPhaseLayerName( JPH::BroadPhaseLayer iLayer ) const override
  {
    switch ( static_cast<JPH::BroadPhaseLayer::Type>(iLayer) )
    {
    case 0:  return "NON_MOVING";
    case 1:  return "MOVING";
    default: return "UNKNOWN";
    }
  }
#endif

private:
  JPH::BroadPhaseLayer _ObjectToBroadPhase[Layers::kNumLayers];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
  bool ShouldCollide( JPH::ObjectLayer iLayer1, JPH::BroadPhaseLayer iLayer2 ) const override
  {
    if ( iLayer1 == Layers::kNonMoving )
      return iLayer2 == BroadPhaseLayers::kMoving;
    return true;
  }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter
{
public:
  bool ShouldCollide( JPH::ObjectLayer iObject1, JPH::ObjectLayer iObject2 ) const override
  {
    if ( iObject1 == Layers::kNonMoving )
      return iObject2 == Layers::kMoving;
    return true;
  }
};

// ----------------------------------------------------------------------------
// Math Conversion Helpers
// ----------------------------------------------------------------------------
JPH::RVec3 ToJoltVec3( const Vec3 & iV ) { return JPH::RVec3(iV.x, iV.y, iV.z); }
Vec3       FromJoltVec3( const JPH::RVec3 & iV ) { return Vec3(static_cast<float>(iV.GetX()), static_cast<float>(iV.GetY()), static_cast<float>(iV.GetZ())); }
Vec3       FromJoltVec3f( const JPH::Vec3 & iV ) { return Vec3(iV.GetX(), iV.GetY(), iV.GetZ()); }

JPH::Quat ToJoltQuat( const Vec4 & iQ )
{
  const JPH::Quat q(iQ.x, iQ.y, iQ.z, iQ.w);
  const float len = q.Length();
  return ( len > 1e-6f ) ? ( q / len ) : JPH::Quat::sIdentity();
}

Vec4 FromJoltQuat( const JPH::Quat & iQ )
{
  return Vec4(iQ.GetX(), iQ.GetY(), iQ.GetZ(), iQ.GetW());
}

JPH::EMotionType ToJoltMotionType( MotionType iType )
{
  switch ( iType )
  {
  case MotionType::Kinematic: return JPH::EMotionType::Kinematic;
  case MotionType::Dynamic:   return JPH::EMotionType::Dynamic;
  case MotionType::Static:
  default:                    return JPH::EMotionType::Static;
  }
}

} // namespace

// ----------------------------------------------------------------------------
// PhysicsWorld::Impl
// ----------------------------------------------------------------------------
struct PhysicsWorld::Impl
{
  bool                                              _Initialized = false;
  std::unique_ptr<JPH::TempAllocatorImpl>           _TempAllocator;
  std::unique_ptr<JPH::JobSystemThreadPool>         _JobSystem;
  BPLayerInterfaceImpl                              _BroadPhaseLayerInterface;
  ObjectVsBroadPhaseLayerFilterImpl                 _ObjectVsBroadPhaseLayerFilter;
  ObjectLayerPairFilterImpl                         _ObjectLayerPairFilter;
  std::unique_ptr<JPH::PhysicsSystem>               _PhysicsSystem;

  std::unordered_map<uint32_t, Core::EntityHandle>  _BodyToEntity;
  std::vector<uint32_t>                             _DynamicBodyIds;
};

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
PhysicsWorld::PhysicsWorld()
  : _Impl(std::make_unique<Impl>())
{
}

PhysicsWorld::~PhysicsWorld()
{
  Shutdown();
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
bool PhysicsWorld::Initialize( const Vec3 & iGravity )
{
  if ( _Impl->_Initialized )
    Shutdown();

  AcquireJoltGlobals();

  constexpr JPH::uint kMaxBodies             = 8192;
  constexpr JPH::uint kNumBodyMutexes        = 0;
  constexpr JPH::uint kMaxBodyPairs          = 16384;
  constexpr JPH::uint kMaxContactConstraints = 8192;

  _Impl->_TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(10u * 1024u * 1024u);
  const unsigned int hwThreads = std::max(1u, std::thread::hardware_concurrency());
  const int workerThreads      = static_cast<int>(std::max(1u, hwThreads - 1u));
  _Impl->_JobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerThreads);

  _Impl->_PhysicsSystem = std::make_unique<JPH::PhysicsSystem>();
  _Impl->_PhysicsSystem->Init(kMaxBodies,
                              kNumBodyMutexes,
                              kMaxBodyPairs,
                              kMaxContactConstraints,
                              _Impl->_BroadPhaseLayerInterface,
                              _Impl->_ObjectVsBroadPhaseLayerFilter,
                              _Impl->_ObjectLayerPairFilter);

  _Impl->_PhysicsSystem->SetGravity(JPH::Vec3(iGravity.x, iGravity.y, iGravity.z));
  _Impl->_Initialized = true;
  return true;
}

// ----------------------------------------------------------------------------
// Shutdown
// ----------------------------------------------------------------------------
void PhysicsWorld::Shutdown()
{
  if ( !_Impl || !_Impl->_Initialized )
    return;

  _Impl->_BodyToEntity.clear();
  _Impl->_DynamicBodyIds.clear();
  _Impl->_PhysicsSystem.reset();
  _Impl->_JobSystem.reset();
  _Impl->_TempAllocator.reset();
  _Impl->_Initialized = false;

  ReleaseJoltGlobals();
}

bool PhysicsWorld::IsInitialized() const noexcept
{
  return _Impl && _Impl->_Initialized;
}

// ----------------------------------------------------------------------------
// Gravity
// ----------------------------------------------------------------------------
void PhysicsWorld::SetGravity( const Vec3 & iGravity )
{
  if ( IsInitialized() )
    _Impl->_PhysicsSystem->SetGravity(JPH::Vec3(iGravity.x, iGravity.y, iGravity.z));
}

Vec3 PhysicsWorld::GetGravity() const
{
  if ( !IsInitialized() )
    return Vec3(0.0f);
  return FromJoltVec3f(_Impl->_PhysicsSystem->GetGravity());
}

// ----------------------------------------------------------------------------
// AddBody
// ----------------------------------------------------------------------------
BodyId PhysicsWorld::AddBody( const BodyDesc & iDesc )
{
  if ( !IsInitialized() )
    return BodyId{};

  JPH::ShapeRefC shape;
  switch ( iDesc._ShapeType )
  {
  case ShapeType::Sphere:
    shape = new JPH::SphereShape(std::max(0.01f, iDesc._Radius));
    break;
  case ShapeType::Capsule:
    shape = new JPH::CapsuleShape(std::max(0.01f, iDesc._HalfHeight), std::max(0.01f, iDesc._Radius));
    break;
  case ShapeType::Box:
  default:
    shape = new JPH::BoxShape(JPH::Vec3(std::max(0.01f, iDesc._HalfExtents.x),
                                        std::max(0.01f, iDesc._HalfExtents.y),
                                        std::max(0.01f, iDesc._HalfExtents.z)));
    break;
  }

  const JPH::EMotionType motion = ToJoltMotionType(iDesc._MotionType);
  const JPH::ObjectLayer layer  = ( MotionType::Static == iDesc._MotionType ) ? Layers::kNonMoving : Layers::kMoving;

  JPH::BodyCreationSettings settings(shape, ToJoltVec3(iDesc._Position), ToJoltQuat(iDesc._Rotation), motion, layer);
  settings.mFriction    = iDesc._Friction;
  settings.mRestitution = iDesc._Restitution;

  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  const JPH::EActivation activation  = ( MotionType::Static == iDesc._MotionType ) ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;
  const JPH::BodyID joltId           = bodyInterface.CreateAndAddBody(settings, activation);
  if ( joltId.IsInvalid() )
    return BodyId{};

  const uint32_t rawId = joltId.GetIndexAndSequenceNumber();
  if ( iDesc._Entity.IsValid() )
    _Impl->_BodyToEntity[rawId] = iDesc._Entity;
  if ( MotionType::Dynamic == iDesc._MotionType )
    _Impl->_DynamicBodyIds.push_back(rawId);

  return BodyId{ rawId };
}

// ----------------------------------------------------------------------------
// AddHeightField
// ----------------------------------------------------------------------------
BodyId PhysicsWorld::AddHeightField( const Vec3 & iOffset,
                                     const Vec3 & iScale,
                                     const std::vector<float> & iHeights,
                                     uint32_t iSampleCount,
                                     Core::EntityHandle iEntity )
{
  if ( !IsInitialized() || ( iSampleCount < 2u ) || ( iHeights.size() < static_cast<size_t>(iSampleCount) * iSampleCount ) )
    return BodyId{};

  JPH::HeightFieldShapeSettings hfSettings(
    iHeights.data(),
    JPH::Vec3(iOffset.x, iOffset.y, iOffset.z),
    JPH::Vec3(iScale.x, iScale.y, iScale.z),
    iSampleCount);

  JPH::ShapeSettings::ShapeResult result = hfSettings.Create();
  if ( result.HasError() )
  {
    std::cerr << "PhysicsWorld : Failed to create HeightFieldShape: " << result.GetError() << std::endl;
    return BodyId{};
  }

  JPH::BodyCreationSettings bodySettings(result.Get(),
                                         JPH::RVec3::sZero(),
                                         JPH::Quat::sIdentity(),
                                         JPH::EMotionType::Static,
                                         Layers::kNonMoving);
  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  const JPH::BodyID joltId           = bodyInterface.CreateAndAddBody(bodySettings, JPH::EActivation::DontActivate);
  if ( joltId.IsInvalid() )
    return BodyId{};

  const uint32_t rawId = joltId.GetIndexAndSequenceNumber();
  if ( iEntity.IsValid() )
    _Impl->_BodyToEntity[rawId] = iEntity;

  return BodyId{ rawId };
}

// ----------------------------------------------------------------------------
// RemoveBody
// ----------------------------------------------------------------------------
bool PhysicsWorld::RemoveBody( BodyId iBody )
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;

  const JPH::BodyID joltId(iBody._Value);
  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  if ( !bodyInterface.IsAdded(joltId) )
    return false;

  bodyInterface.RemoveBody(joltId);
  bodyInterface.DestroyBody(joltId);

  _Impl->_BodyToEntity.erase(iBody._Value);
  auto it = std::find(_Impl->_DynamicBodyIds.begin(), _Impl->_DynamicBodyIds.end(), iBody._Value);
  if ( it != _Impl->_DynamicBodyIds.end() )
    _Impl->_DynamicBodyIds.erase(it);

  return true;
}

// ----------------------------------------------------------------------------
// Transform & Velocity Accessors
// ----------------------------------------------------------------------------
bool PhysicsWorld::SetBodyTransform( BodyId iBody, const Vec3 & iPos, const Vec4 & iRot )
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  const JPH::BodyID joltId(iBody._Value);
  _Impl->_PhysicsSystem->GetBodyInterface().SetPositionAndRotation(joltId, ToJoltVec3(iPos), ToJoltQuat(iRot), JPH::EActivation::Activate);
  return true;
}

bool PhysicsWorld::GetBodyTransform( BodyId iBody, Vec3 & oPos, Vec4 & oRot ) const
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  const JPH::BodyID joltId(iBody._Value);
  JPH::RVec3 pos;
  JPH::Quat  rot;
  _Impl->_PhysicsSystem->GetBodyInterface().GetPositionAndRotation(joltId, pos, rot);
  oPos = FromJoltVec3(pos);
  oRot = FromJoltQuat(rot);
  return true;
}

bool PhysicsWorld::SetLinearVelocity( BodyId iBody, const Vec3 & iVelocity )
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  _Impl->_PhysicsSystem->GetBodyInterface().SetLinearVelocity(JPH::BodyID(iBody._Value), JPH::Vec3(iVelocity.x, iVelocity.y, iVelocity.z));
  return true;
}

Vec3 PhysicsWorld::GetLinearVelocity( BodyId iBody ) const
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return Vec3(0.0f);
  return FromJoltVec3f(_Impl->_PhysicsSystem->GetBodyInterface().GetLinearVelocity(JPH::BodyID(iBody._Value)));
}

// ----------------------------------------------------------------------------
// Step
// ----------------------------------------------------------------------------
void PhysicsWorld::Step( float iDeltaTime, int iCollisionSteps )
{
  if ( !IsInitialized() || ( iDeltaTime <= 0.0f ) )
    return;
  _Impl->_PhysicsSystem->Update(iDeltaTime, std::max(1, iCollisionSteps), _Impl->_TempAllocator.get(), _Impl->_JobSystem.get());
}

// ----------------------------------------------------------------------------
// SyncToEntityWorld
// ----------------------------------------------------------------------------
void PhysicsWorld::SyncToEntityWorld( World::EntityWorld & ioWorld ) const
{
  if ( !IsInitialized() )
    return;

  const JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  for ( uint32_t rawId : _Impl->_DynamicBodyIds )
  {
    auto it = _Impl->_BodyToEntity.find(rawId);
    if ( it == _Impl->_BodyToEntity.end() )
      continue;

    const Core::EntityHandle entity = it->second;
    World::TransformComponent * tr  = ioWorld.GetTransform(entity);
    if ( !tr )
      continue;

    JPH::RVec3 pos;
    JPH::Quat  rot;
    bodyInterface.GetPositionAndRotation(JPH::BodyID(rawId), pos, rot);
    tr->_LocalPos = FromJoltVec3(pos);
    tr->_LocalRot = FromJoltQuat(rot);
    ioWorld.MarkTransformDirty(entity);
  }
}

// ----------------------------------------------------------------------------
// Raycast
// ----------------------------------------------------------------------------
bool PhysicsWorld::Raycast( const Vec3 & iOrigin,
                            const Vec3 & iDirection,
                            float iMaxDistance,
                            RaycastHit & oHit ) const
{
  oHit = RaycastHit{};
  if ( !IsInitialized() || ( iMaxDistance <= 0.0f ) )
    return false;

  const float dirLen = glm::length(iDirection);
  if ( dirLen <= 1e-6f )
    return false;
  const Vec3 dirNorm = iDirection / dirLen;

  const JPH::RRayCast ray(ToJoltVec3(iOrigin), JPH::Vec3(dirNorm.x * iMaxDistance, dirNorm.y * iMaxDistance, dirNorm.z * iMaxDistance));
  JPH::RayCastResult result;
  if ( !_Impl->_PhysicsSystem->GetNarrowPhaseQuery().CastRay(ray, result) )
    return false;

  const JPH::RVec3 hitPos = ray.GetPointOnRay(result.mFraction);
  Vec3 hitNormal(0.0f, 1.0f, 0.0f);
  {
    JPH::BodyLockRead lock(_Impl->_PhysicsSystem->GetBodyLockInterface(), result.mBodyID);
    if ( lock.Succeeded() )
      hitNormal = FromJoltVec3f(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPos));
  }

  const uint32_t rawId = result.mBodyID.GetIndexAndSequenceNumber();
  oHit._Hit      = true;
  oHit._Fraction = result.mFraction;
  oHit._Distance = result.mFraction * iMaxDistance;
  oHit._Position = FromJoltVec3(hitPos);
  oHit._Normal   = hitNormal;
  oHit._BodyId   = BodyId{ rawId };

  auto it = _Impl->_BodyToEntity.find(rawId);
  if ( it != _Impl->_BodyToEntity.end() )
    oHit._Entity = it->second;

  return true;
}

// ----------------------------------------------------------------------------
// BodyCount
// ----------------------------------------------------------------------------
uint32_t PhysicsWorld::BodyCount() const noexcept
{
  if ( !IsInitialized() )
    return 0u;
  return _Impl->_PhysicsSystem->GetNumBodies();
}

} // namespace RTRT::Physics
