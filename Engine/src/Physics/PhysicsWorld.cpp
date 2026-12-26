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
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <iostream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/quaternion.hpp>

namespace RTRT::Physics
{

namespace
{

constexpr float kPi = 3.14159265358979323846f;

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
// BroadPhase tree 2 (kQueryOnly) isolates 300+ KinematicHitbox & TriggerVolume
// bodies from PhysicsSystem::Update contact generation while remaining fast to
// query in narrowphase raycasts, sweeps, and overlaps.
// ----------------------------------------------------------------------------
namespace BroadPhaseLayers
{
  static constexpr JPH::BroadPhaseLayer kNonMoving(0);
  static constexpr JPH::BroadPhaseLayer kMoving(1);
  static constexpr JPH::BroadPhaseLayer kQueryOnly(2);
  static constexpr JPH::uint            kNumLayers = 3;
}

JPH::ObjectLayer ToJoltLayer( CollisionLayer iLayer ) noexcept
{
  const uint8_t idx = static_cast<uint8_t>(iLayer);
  return ( idx < static_cast<uint8_t>(CollisionLayer::Count) )
    ? static_cast<JPH::ObjectLayer>(idx)
    : static_cast<JPH::ObjectLayer>(CollisionLayer::StaticWorld);
}

CollisionLayer FromJoltLayer( JPH::ObjectLayer iLayer ) noexcept
{
  return ( iLayer < static_cast<JPH::ObjectLayer>(CollisionLayer::Count) )
    ? static_cast<CollisionLayer>(iLayer)
    : CollisionLayer::StaticWorld;
}

CollisionLayer ResolveBodyLayer( CollisionLayer iRequested, MotionType iMotion, bool iIsSensor ) noexcept
{
  if ( iRequested < CollisionLayer::Count )
    return iRequested;
  if ( iIsSensor )
    return CollisionLayer::TriggerVolume;
  return ( MotionType::Static == iMotion ) ? CollisionLayer::StaticWorld : CollisionLayer::DynamicProp;
}

bool IsQueryOnlyLayer( JPH::ObjectLayer iLayer ) noexcept
{
  const CollisionLayer cl = FromJoltLayer(iLayer);
  return ( CollisionLayer::KinematicHitbox == cl ) || ( CollisionLayer::TriggerVolume == cl );
}

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface
{
public:
  BPLayerInterfaceImpl()
  {
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::StaticWorld)]     = BroadPhaseLayers::kNonMoving;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::Character)]       = BroadPhaseLayers::kMoving;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::KinematicHitbox)] = BroadPhaseLayers::kQueryOnly;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::DynamicProp)]     = BroadPhaseLayers::kMoving;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::Projectile)]      = BroadPhaseLayers::kMoving;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::TriggerVolume)]   = BroadPhaseLayers::kQueryOnly;
    _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::Debris)]          = BroadPhaseLayers::kMoving;
  }

  JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::kNumLayers; }

  JPH::BroadPhaseLayer GetBroadPhaseLayer( JPH::ObjectLayer iLayer ) const override
  {
    if ( iLayer < static_cast<JPH::ObjectLayer>(CollisionLayer::Count) )
      return _ObjectToBroadPhase[iLayer];
    return BroadPhaseLayers::kNonMoving;
  }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char * GetBroadPhaseLayerName( JPH::BroadPhaseLayer iLayer ) const override
  {
    switch ( static_cast<JPH::BroadPhaseLayer::Type>(iLayer) )
    {
    case 0:  return "NON_MOVING";
    case 1:  return "MOVING";
    case 2:  return "QUERY_ONLY";
    default: return "UNKNOWN";
    }
  }
#endif

private:
  JPH::BroadPhaseLayer _ObjectToBroadPhase[static_cast<size_t>(CollisionLayer::Count)];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
  bool ShouldCollide( JPH::ObjectLayer iLayer1, JPH::BroadPhaseLayer iLayer2 ) const override
  {
    if ( IsQueryOnlyLayer(iLayer1) || ( iLayer2 == BroadPhaseLayers::kQueryOnly ) )
      return false;
    if ( FromJoltLayer(iLayer1) == CollisionLayer::StaticWorld )
      return ( iLayer2 == BroadPhaseLayers::kMoving );
    return true;
  }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter
{
public:
  bool ShouldCollide( JPH::ObjectLayer iObject1, JPH::ObjectLayer iObject2 ) const override
  {
    if ( IsQueryOnlyLayer(iObject1) || IsQueryOnlyLayer(iObject2) )
      return false;
    const CollisionLayer c1 = FromJoltLayer(iObject1);
    const CollisionLayer c2 = FromJoltLayer(iObject2);
    if ( ( CollisionLayer::StaticWorld == c1 ) && ( CollisionLayer::StaticWorld == c2 ) )
      return false;
    return true;
  }
};

// ----------------------------------------------------------------------------
// Query Layer & Ignore Filters
// ----------------------------------------------------------------------------
class MaskBroadPhaseLayerFilter final : public JPH::BroadPhaseLayerFilter
{
public:
  explicit MaskBroadPhaseLayerFilter( CollisionLayerMask iMask ) noexcept : _Mask(iMask) {}

  bool ShouldCollide( JPH::BroadPhaseLayer iLayer ) const override
  {
    if ( iLayer == BroadPhaseLayers::kNonMoving )
      return ( _Mask & LayerBit(CollisionLayer::StaticWorld) ) != 0u;
    if ( iLayer == BroadPhaseLayers::kQueryOnly )
    {
      constexpr CollisionLayerMask queryMask =
        LayerBit(CollisionLayer::KinematicHitbox) | LayerBit(CollisionLayer::TriggerVolume);
      return ( _Mask & queryMask ) != 0u;
    }
    constexpr CollisionLayerMask movingMask =
      LayerBit(CollisionLayer::Character) |
      LayerBit(CollisionLayer::DynamicProp) |
      LayerBit(CollisionLayer::Projectile) |
      LayerBit(CollisionLayer::Debris);
    return ( _Mask & movingMask ) != 0u;
  }

private:
  CollisionLayerMask _Mask = kCollisionMaskAll;
};

class MaskObjectLayerFilter final : public JPH::ObjectLayerFilter
{
public:
  explicit MaskObjectLayerFilter( CollisionLayerMask iMask ) noexcept : _Mask(iMask) {}

  bool ShouldCollide( JPH::ObjectLayer iLayer ) const override
  {
    return ( _Mask & LayerBit(FromJoltLayer(iLayer)) ) != 0u;
  }

private:
  CollisionLayerMask _Mask = kCollisionMaskAll;
};

class IgnoreBodySetFilter final : public JPH::BodyFilter
{
public:
  explicit IgnoreBodySetFilter( const std::vector<JPH::BodyID> & iIgnored ) noexcept
    : _Ignored(iIgnored)
  {
  }

  bool ShouldCollide( const JPH::BodyID & iBodyID ) const override
  {
    for ( const JPH::BodyID & id : _Ignored )
    {
      if ( id == iBodyID )
        return false;
    }
    return true;
  }

  bool ShouldCollideLocked( const JPH::Body & iBody ) const override
  {
    return ShouldCollide(iBody.GetID());
  }

private:
  const std::vector<JPH::BodyID> & _Ignored;
};

// ----------------------------------------------------------------------------
// Math Conversion Helpers
// ----------------------------------------------------------------------------
JPH::RVec3 ToJoltVec3( const Vec3 & iV ) { return JPH::RVec3(iV.x, iV.y, iV.z); }
JPH::Vec3  ToJoltVec3f( const Vec3 & iV ) { return JPH::Vec3(iV.x, iV.y, iV.z); }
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

void DecomposeWorldMatrix( const Mat4x4 & iMat, Vec3 & oPos, Vec4 & oRot, Vec3 & oScale )
{
  oPos = Vec3(iMat[3]);
  const Vec3 c0(iMat[0]);
  const Vec3 c1(iMat[1]);
  const Vec3 c2(iMat[2]);
  oScale = Vec3(glm::length(c0), glm::length(c1), glm::length(c2));

  glm::mat3 rotM(1.0f);
  if ( oScale.x > 1e-6f ) rotM[0] = c0 / oScale.x;
  if ( oScale.y > 1e-6f ) rotM[1] = c1 / oScale.y;
  if ( oScale.z > 1e-6f ) rotM[2] = c2 / oScale.z;
  if ( glm::determinant(rotM) < 0.0f )
  {
    oScale.x = -oScale.x;
    rotM[0]  = -rotM[0];
  }
  const glm::quat q = glm::normalize(glm::quat_cast(rotM));
  oRot = Vec4(q.x, q.y, q.z, q.w);
}

// Standing/crouching capsule with origin at character feet (y = 0) and top at y = iTotalHeight.
JPH::RefConst<JPH::Shape> MakeFeetOriginCapsule( float iRadius, float iTotalHeight )
{
  const float r       = std::max(0.05f, iRadius);
  const float h       = std::max(2.0f * r + 0.02f, iTotalHeight);
  const float halfCyl = std::max(0.01f, 0.5f * h - r);

  JPH::RotatedTranslatedShapeSettings rtSettings(
    JPH::Vec3(0.0f, 0.5f * h, 0.0f),
    JPH::Quat::sIdentity(),
    new JPH::CapsuleShape(halfCyl, r));
  JPH::ShapeSettings::ShapeResult res = rtSettings.Create();
  return res.IsValid() ? res.Get() : JPH::RefConst<JPH::Shape>(new JPH::CapsuleShape(halfCyl, r));
}

JPH::RefConst<JPH::Shape> MakeStaticMeshShape( const Assets::Mesh & iMesh, const Vec3 & iScale )
{
  if ( iMesh._Vertices.empty() || ( iMesh._Indices.size() < 3u ) )
    return nullptr;

  JPH::VertexList joltVerts;
  joltVerts.reserve(iMesh._Vertices.size());
  for ( const Vec3 & v : iMesh._Vertices )
    joltVerts.push_back(JPH::Float3(v.x * iScale.x, v.y * iScale.y, v.z * iScale.z));

  const size_t triCount = iMesh.TriangleCount();
  JPH::IndexedTriangleList joltTris;
  joltTris.reserve(triCount);

  const bool flipWinding = ( iScale.x * iScale.y * iScale.z ) < 0.0f;
  const int vtxCount     = static_cast<int>(iMesh._Vertices.size());

  for ( size_t t = 0u; t < triCount; ++t )
  {
    const int i0 = iMesh._Indices[t * 3u + 0u].x;
    const int i1 = iMesh._Indices[t * 3u + 1u].x;
    const int i2 = iMesh._Indices[t * 3u + 2u].x;
    if ( ( i0 < 0 ) || ( i1 < 0 ) || ( i2 < 0 ) || ( i0 >= vtxCount ) || ( i1 >= vtxCount ) || ( i2 >= vtxCount ) )
      continue;
    if ( flipWinding )
      joltTris.push_back(JPH::IndexedTriangle(static_cast<JPH::uint32>(i0), static_cast<JPH::uint32>(i2), static_cast<JPH::uint32>(i1)));
    else
      joltTris.push_back(JPH::IndexedTriangle(static_cast<JPH::uint32>(i0), static_cast<JPH::uint32>(i1), static_cast<JPH::uint32>(i2)));
  }

  if ( joltTris.empty() )
    return nullptr;

  JPH::MeshShapeSettings meshSettings(std::move(joltVerts), std::move(joltTris));
  JPH::ShapeSettings::ShapeResult res = meshSettings.Create();
  if ( res.HasError() )
  {
    std::cerr << "PhysicsWorld : Failed to create MeshShape: " << res.GetError() << std::endl;
    return nullptr;
  }
  return res.Get();
}

Vec4 LayerDebugColor( CollisionLayer iLayer )
{
  switch ( iLayer )
  {
  case CollisionLayer::StaticWorld:     return Vec4(0.25f, 0.85f, 0.45f, 0.85f);
  case CollisionLayer::Character:       return Vec4(0.30f, 1.00f, 0.20f, 1.00f);
  case CollisionLayer::KinematicHitbox: return Vec4(1.00f, 0.55f, 0.12f, 0.95f);
  case CollisionLayer::DynamicProp:     return Vec4(0.95f, 0.88f, 0.20f, 0.95f);
  case CollisionLayer::Projectile:      return Vec4(1.00f, 0.25f, 0.25f, 1.00f);
  case CollisionLayer::TriggerVolume:   return Vec4(0.18f, 0.85f, 1.00f, 0.90f);
  case CollisionLayer::Debris:          return Vec4(0.70f, 0.70f, 0.70f, 0.70f);
  default:                              return Vec4(0.80f, 0.80f, 0.80f, 0.80f);
  }
}

void AppendBoxWireframe( std::vector<PhysicsDebugLine> & ioLines,
                         const Vec3 & iCenter,
                         const JPH::Quat & iRot,
                         const Vec3 & iHalfExtents,
                         const Vec4 & iColor )
{
  Vec3 corners[8];
  for ( int i = 0; i < 8; ++i )
  {
    const JPH::Vec3 local(
      ( i & 1 ) ? iHalfExtents.x : -iHalfExtents.x,
      ( i & 2 ) ? iHalfExtents.y : -iHalfExtents.y,
      ( i & 4 ) ? iHalfExtents.z : -iHalfExtents.z);
    corners[i] = iCenter + FromJoltVec3f(iRot * local);
  }
  constexpr int edges[12][2] = {
    {0,1},{2,3},{4,5},{6,7},
    {0,2},{1,3},{4,6},{5,7},
    {0,4},{1,5},{2,6},{3,7}
  };
  for ( const auto & e : edges )
    ioLines.push_back(PhysicsDebugLine{ corners[e[0]], corners[e[1]], iColor });
}

void AppendCircleWireframe( std::vector<PhysicsDebugLine> & ioLines,
                            const Vec3 & iCenter,
                            const Vec3 & iAxisU,
                            const Vec3 & iAxisV,
                            float iRadius,
                            const Vec4 & iColor,
                            int iSegs = 16 )
{
  for ( int i = 0; i < iSegs; ++i )
  {
    const float a0 = ( 2.0f * kPi * static_cast<float>(i) ) / static_cast<float>(iSegs);
    const float a1 = ( 2.0f * kPi * static_cast<float>(i + 1) ) / static_cast<float>(iSegs);
    const Vec3 p0 = iCenter + iRadius * ( std::cos(a0) * iAxisU + std::sin(a0) * iAxisV );
    const Vec3 p1 = iCenter + iRadius * ( std::cos(a1) * iAxisU + std::sin(a1) * iAxisV );
    ioLines.push_back(PhysicsDebugLine{ p0, p1, iColor });
  }
}

void AppendCapsuleWireframe( std::vector<PhysicsDebugLine> & ioLines,
                             const Vec3 & iCenter,
                             const JPH::Quat & iRot,
                             float iHalfCylHeight,
                             float iRadius,
                             const Vec4 & iColor )
{
  const Vec3 ax = FromJoltVec3f(iRot * JPH::Vec3::sAxisX());
  const Vec3 ay = FromJoltVec3f(iRot * JPH::Vec3::sAxisY());
  const Vec3 az = FromJoltVec3f(iRot * JPH::Vec3::sAxisZ());
  const Vec3 top = iCenter + ay * iHalfCylHeight;
  const Vec3 bot = iCenter - ay * iHalfCylHeight;

  AppendCircleWireframe(ioLines, top, ax, az, iRadius, iColor);
  AppendCircleWireframe(ioLines, bot, ax, az, iRadius, iColor);
  AppendCircleWireframe(ioLines, top, ax, ay, iRadius, iColor);
  AppendCircleWireframe(ioLines, bot, az, ay, iRadius, iColor);

  ioLines.push_back(PhysicsDebugLine{ bot + ax * iRadius, top + ax * iRadius, iColor });
  ioLines.push_back(PhysicsDebugLine{ bot - ax * iRadius, top - ax * iRadius, iColor });
  ioLines.push_back(PhysicsDebugLine{ bot + az * iRadius, top + az * iRadius, iColor });
  ioLines.push_back(PhysicsDebugLine{ bot - az * iRadius, top - az * iRadius, iColor });
}

} // namespace

// ----------------------------------------------------------------------------
// PhysicsWorld::Impl
// ----------------------------------------------------------------------------
struct PhysicsWorld::Impl
{
  struct BodyRecord
  {
    Core::EntityHandle _Entity;
    CollisionLayer     _Layer      = CollisionLayer::StaticWorld;
    MotionType         _Motion     = MotionType::Static;
    ShapeType          _ShapeType  = ShapeType::Box;
    Vec3               _HalfExtents = Vec3(0.5f);
    float              _Radius      = 0.5f;
    float              _HalfHeight  = 0.5f;
  };

  struct CharacterRecord
  {
    CharacterDesc                    _Desc;
    JPH::Ref<JPH::CharacterVirtual>  _Character;
    float                            _CurrentHeight = 1.80f;
    bool                             _CeilingHit    = false;
  };

  bool                                              _Initialized = false;
  std::unique_ptr<JPH::TempAllocatorImpl>           _TempAllocator;
  std::unique_ptr<JPH::JobSystemThreadPool>         _JobSystem;
  BPLayerInterfaceImpl                              _BroadPhaseLayerInterface;
  ObjectVsBroadPhaseLayerFilterImpl                 _ObjectVsBroadPhaseLayerFilter;
  ObjectLayerPairFilterImpl                         _ObjectLayerPairFilter;
  std::unique_ptr<JPH::PhysicsSystem>               _PhysicsSystem;

  std::unordered_map<uint32_t, BodyRecord>          _BodyRecords;
  std::vector<uint32_t>                             _DynamicBodyIds;

  // Declarative ColliderComponent tracking (EntityHandle::ToU64() -> BodyId)
  std::unordered_map<uint64_t, BodyId>              _SyncedColliderBodies;

  uint32_t                                          _NextCharacterId = 1u;
  std::unordered_map<uint32_t, CharacterRecord>     _Characters;

  void CollectIgnoredBodies( Core::EntityHandle iIgnoreEntity, std::vector<JPH::BodyID> & oIgnored ) const
  {
    oIgnored.clear();
    if ( !iIgnoreEntity.IsValid() )
      return;

    for ( const auto & [rawId, rec] : _BodyRecords )
    {
      if ( rec._Entity == iIgnoreEntity )
        oIgnored.push_back(JPH::BodyID(rawId));
    }
    for ( const auto & [charId, crec] : _Characters )
    {
      if ( ( crec._Desc._Entity == iIgnoreEntity ) && crec._Character )
      {
        const JPH::BodyID innerId = crec._Character->GetInnerBodyID();
        if ( !innerId.IsInvalid() )
          oIgnored.push_back(innerId);
      }
    }
  }

  void PopulateCharacterState( const CharacterRecord & iRec, CharacterState & oState ) const
  {
    oState = CharacterState{};
    if ( !iRec._Character )
      return;

    const JPH::CharacterVirtual & ch = *iRec._Character;
    const JPH::CharacterBase::EGroundState gs = ch.GetGroundState();

    oState._Position          = FromJoltVec3(ch.GetPosition());
    oState._LinearVelocity    = FromJoltVec3f(ch.GetLinearVelocity());
    oState._Grounded          = ( JPH::CharacterBase::EGroundState::OnGround == gs );
    oState._SlidingSteepSlope = ( JPH::CharacterBase::EGroundState::OnSteepGround == gs );
    oState._CeilingHit        = iRec._CeilingHit;
    oState._GroundNormal      = ( oState._Grounded || oState._SlidingSteepSlope )
      ? FromJoltVec3f(ch.GetGroundNormal())
      : Vec3(0.0f, 1.0f, 0.0f);
    oState._GroundVelocity    = FromJoltVec3f(ch.GetGroundVelocity());

    const JPH::BodyID groundBody = ch.GetGroundBodyID();
    if ( !groundBody.IsInvalid() )
    {
      auto it = _BodyRecords.find(groundBody.GetIndexAndSequenceNumber());
      if ( it != _BodyRecords.end() )
        oState._GroundEntity = it->second._Entity;
    }
  }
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
// Initialize / Shutdown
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

  _Impl->_TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(12u * 1024u * 1024u);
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

  _Impl->_PhysicsSystem->SetGravity(ToJoltVec3f(iGravity));
  _Impl->_Initialized = true;
  return true;
}

void PhysicsWorld::Shutdown()
{
  if ( !_Impl || !_Impl->_Initialized )
    return;

  _Impl->_Characters.clear();
  _Impl->_SyncedColliderBodies.clear();
  _Impl->_BodyRecords.clear();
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

void PhysicsWorld::SetGravity( const Vec3 & iGravity )
{
  if ( IsInitialized() )
    _Impl->_PhysicsSystem->SetGravity(ToJoltVec3f(iGravity));
}

Vec3 PhysicsWorld::GetGravity() const
{
  if ( !IsInitialized() )
    return Vec3(0.0f);
  return FromJoltVec3f(_Impl->_PhysicsSystem->GetGravity());
}

// ----------------------------------------------------------------------------
// AddBody / AddStaticMesh / AddHeightField / RemoveBody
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
  case ShapeType::ConvexHull:
  {
    JPH::Array<JPH::Vec3> pts;
    pts.reserve(iDesc._HullPoints.size());
    for ( const Vec3 & p : iDesc._HullPoints )
      pts.push_back(ToJoltVec3f(p));
    if ( pts.size() >= 4u )
    {
      JPH::ConvexHullShapeSettings hullSettings(pts);
      JPH::ShapeSettings::ShapeResult res = hullSettings.Create();
      if ( res.IsValid() )
        shape = res.Get();
    }
    if ( !shape )
      shape = new JPH::BoxShape(JPH::Vec3(std::max(0.01f, iDesc._HalfExtents.x),
                                          std::max(0.01f, iDesc._HalfExtents.y),
                                          std::max(0.01f, iDesc._HalfExtents.z)));
    break;
  }
  case ShapeType::Box:
  default:
    shape = new JPH::BoxShape(JPH::Vec3(std::max(0.01f, iDesc._HalfExtents.x),
                                        std::max(0.01f, iDesc._HalfExtents.y),
                                        std::max(0.01f, iDesc._HalfExtents.z)));
    break;
  }

  const CollisionLayer resolvedLayer = ResolveBodyLayer(iDesc._Layer, iDesc._MotionType, iDesc._IsSensor);
  const JPH::EMotionType motion      = ToJoltMotionType(iDesc._MotionType);
  const JPH::ObjectLayer joltLayer   = ToJoltLayer(resolvedLayer);

  JPH::BodyCreationSettings settings(shape, ToJoltVec3(iDesc._Position), ToJoltQuat(iDesc._Rotation), motion, joltLayer);
  settings.mFriction    = iDesc._Friction;
  settings.mRestitution = iDesc._Restitution;
  settings.mIsSensor    = iDesc._IsSensor || ( CollisionLayer::TriggerVolume == resolvedLayer );

  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  const bool shouldActivate = ( MotionType::Dynamic == iDesc._MotionType ) && !IsQueryOnlyLayer(joltLayer);
  const JPH::EActivation activation = shouldActivate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
  const JPH::BodyID joltId = bodyInterface.CreateAndAddBody(settings, activation);
  if ( joltId.IsInvalid() )
    return BodyId{};

  const uint32_t rawId = joltId.GetIndexAndSequenceNumber();
  Impl::BodyRecord rec;
  rec._Entity      = iDesc._Entity;
  rec._Layer       = resolvedLayer;
  rec._Motion      = iDesc._MotionType;
  rec._ShapeType   = iDesc._ShapeType;
  rec._HalfExtents = iDesc._HalfExtents;
  rec._Radius      = iDesc._Radius;
  rec._HalfHeight  = iDesc._HalfHeight;
  _Impl->_BodyRecords[rawId] = rec;

  if ( MotionType::Dynamic == iDesc._MotionType )
    _Impl->_DynamicBodyIds.push_back(rawId);

  return BodyId{ rawId };
}

BodyId PhysicsWorld::AddStaticMesh( const Assets::Mesh & iMesh,
                                    const Vec3 & iPosition,
                                    const Vec4 & iRotation,
                                    const Vec3 & iScale,
                                    Core::EntityHandle iEntity,
                                    CollisionLayer iLayer,
                                    bool iIsSensor )
{
  if ( !IsInitialized() )
    return BodyId{};

  JPH::RefConst<JPH::Shape> meshShape = MakeStaticMeshShape(iMesh, iScale);
  if ( !meshShape )
    return BodyId{};

  const CollisionLayer resolvedLayer = ( iLayer < CollisionLayer::Count ) ? iLayer : CollisionLayer::StaticWorld;
  const JPH::ObjectLayer joltLayer   = ToJoltLayer(resolvedLayer);

  JPH::BodyCreationSettings settings(
    meshShape,
    ToJoltVec3(iPosition),
    ToJoltQuat(iRotation),
    JPH::EMotionType::Static,
    joltLayer);
  settings.mIsSensor = iIsSensor || ( CollisionLayer::TriggerVolume == resolvedLayer );

  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  const JPH::BodyID joltId = bodyInterface.CreateAndAddBody(settings, JPH::EActivation::DontActivate);
  if ( joltId.IsInvalid() )
    return BodyId{};

  const uint32_t rawId = joltId.GetIndexAndSequenceNumber();
  Impl::BodyRecord rec;
  rec._Entity    = iEntity;
  rec._Layer     = resolvedLayer;
  rec._Motion    = MotionType::Static;
  rec._ShapeType = ShapeType::StaticMesh;
  _Impl->_BodyRecords[rawId] = rec;

  return BodyId{ rawId };
}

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
    ToJoltVec3f(iOffset),
    ToJoltVec3f(iScale),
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
                                         ToJoltLayer(CollisionLayer::StaticWorld));
  JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  const JPH::BodyID joltId           = bodyInterface.CreateAndAddBody(bodySettings, JPH::EActivation::DontActivate);
  if ( joltId.IsInvalid() )
    return BodyId{};

  const uint32_t rawId = joltId.GetIndexAndSequenceNumber();
  Impl::BodyRecord rec;
  rec._Entity    = iEntity;
  rec._Layer     = CollisionLayer::StaticWorld;
  rec._Motion    = MotionType::Static;
  rec._ShapeType = ShapeType::HeightField;
  _Impl->_BodyRecords[rawId] = rec;

  return BodyId{ rawId };
}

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

  _Impl->_BodyRecords.erase(iBody._Value);
  auto it = std::find(_Impl->_DynamicBodyIds.begin(), _Impl->_DynamicBodyIds.end(), iBody._Value);
  if ( it != _Impl->_DynamicBodyIds.end() )
    _Impl->_DynamicBodyIds.erase(it);

  return true;
}

bool PhysicsWorld::SetBodyTransform( BodyId iBody, const Vec3 & iPos, const Vec4 & iRot, bool iActivate )
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  auto recIt = _Impl->_BodyRecords.find(iBody._Value);
  const bool queryOnly = ( recIt != _Impl->_BodyRecords.end() ) && IsQueryOnlyLayer(ToJoltLayer(recIt->second._Layer));
  const JPH::EActivation act = ( iActivate && !queryOnly ) ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
  _Impl->_PhysicsSystem->GetBodyInterface().SetPositionAndRotation(JPH::BodyID(iBody._Value), ToJoltVec3(iPos), ToJoltQuat(iRot), act);
  return true;
}

bool PhysicsWorld::GetBodyTransform( BodyId iBody, Vec3 & oPos, Vec4 & oRot ) const
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  JPH::RVec3 pos;
  JPH::Quat  rot;
  _Impl->_PhysicsSystem->GetBodyInterface().GetPositionAndRotation(JPH::BodyID(iBody._Value), pos, rot);
  oPos = FromJoltVec3(pos);
  oRot = FromJoltQuat(rot);
  return true;
}

bool PhysicsWorld::SetLinearVelocity( BodyId iBody, const Vec3 & iVelocity )
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return false;
  _Impl->_PhysicsSystem->GetBodyInterface().SetLinearVelocity(JPH::BodyID(iBody._Value), ToJoltVec3f(iVelocity));
  return true;
}

Vec3 PhysicsWorld::GetLinearVelocity( BodyId iBody ) const
{
  if ( !IsInitialized() || !iBody.IsValid() )
    return Vec3(0.0f);
  return FromJoltVec3f(_Impl->_PhysicsSystem->GetBodyInterface().GetLinearVelocity(JPH::BodyID(iBody._Value)));
}

// ----------------------------------------------------------------------------
// Declarative ECS Collider Synchronization
// ----------------------------------------------------------------------------
void PhysicsWorld::SyncCollidersFromWorld( World::EntityWorld & ioWorld, const Assets::Registry & iAssets )
{
  if ( !IsInitialized() )
    return;

  ioWorld.UpdateTransformHierarchy();

  Core::SparseSet<ColliderComponent> * pool = ioWorld.TryGetPool<ColliderComponent>();

  // 1. Remove orphaned synced bodies (entity destroyed or ColliderComponent removed)
  for ( auto it = _Impl->_SyncedColliderBodies.begin(); it != _Impl->_SyncedColliderBodies.end(); )
  {
    const Core::EntityHandle entity = Core::EntityHandle::FromU64(it->first);
    if ( !ioWorld.IsAlive(entity) || !pool || !pool->Has(entity) )
    {
      RemoveBody(it->second);
      it = _Impl->_SyncedColliderBodies.erase(it);
    }
    else
    {
      ++it;
    }
  }

  if ( !pool )
    return;

  // 2. Create or rebuild dirty ColliderComponents
  const auto & handles = pool->Handles();
  auto       & comps   = pool->Data();

  for ( size_t i = 0; i < handles.size(); ++i )
  {
    const Core::EntityHandle entity = handles[i];
    ColliderComponent & col         = comps[i];
    const World::TransformComponent * tr = ioWorld.GetTransform(entity);
    if ( !tr )
      continue;

    Vec3 worldPos(0.0f), worldScale(1.0f);
    Vec4 worldRot(0.0f, 0.0f, 0.0f, 1.0f);
    DecomposeWorldMatrix(tr->_WorldMatrix, worldPos, worldRot, worldScale);

    const glm::quat q = glm::normalize(glm::quat(worldRot.w, worldRot.x, worldRot.y, worldRot.z));
    const Vec3 offsetPos = worldPos + ( q * ( col._LocalOffset * worldScale ) );

    if ( !col._Dirty && col._RuntimeBody.IsValid() &&
         ( _Impl->_BodyRecords.find(col._RuntimeBody._Value) != _Impl->_BodyRecords.end() ) )
    {
      continue;
    }

    if ( col._RuntimeBody.IsValid() )
    {
      RemoveBody(col._RuntimeBody);
      col._RuntimeBody = BodyId{};
    }

    const CollisionLayer layer = col._IsTrigger ? CollisionLayer::TriggerVolume : col._Layer;

    if ( ( ShapeType::AutoStaticMesh == col._ShapeType ) || ( ShapeType::StaticMesh == col._ShapeType ) )
    {
      const World::RenderableComponent * rend = ioWorld.GetRenderable(entity);
      const Assets::Mesh * mesh = ( rend && rend->_Mesh.IsValid() ) ? iAssets.GetMesh(rend->_Mesh) : nullptr;
      if ( mesh && ( mesh->TriangleCount() > 0u ) )
      {
        col._RuntimeBody = AddStaticMesh(*mesh, offsetPos, worldRot, worldScale, entity, layer, col._IsTrigger);
      }
      else
      {
        BodyDesc fallback;
        fallback._MotionType  = MotionType::Static;
        fallback._ShapeType   = ShapeType::Box;
        fallback._Layer       = layer;
        fallback._IsSensor    = col._IsTrigger;
        fallback._Position    = offsetPos;
        fallback._Rotation    = worldRot;
        fallback._HalfExtents = glm::abs(col._HalfExtents * worldScale);
        fallback._Entity      = entity;
        col._RuntimeBody      = AddBody(fallback);
      }
    }
    else
    {
      BodyDesc desc;
      desc._MotionType  = col._MotionType;
      desc._ShapeType   = col._ShapeType;
      desc._Layer       = layer;
      desc._IsSensor    = col._IsTrigger;
      desc._Position    = offsetPos;
      desc._Rotation    = worldRot;
      desc._HalfExtents = glm::abs(col._HalfExtents * worldScale);
      desc._Radius      = col._Radius * std::max(std::fabs(worldScale.x), std::fabs(worldScale.z));
      desc._HalfHeight  = col._HalfHeight * std::fabs(worldScale.y);
      desc._Friction    = col._Friction;
      desc._Restitution = col._Restitution;
      desc._Entity      = entity;
      col._RuntimeBody  = AddBody(desc);
    }

    if ( col._RuntimeBody.IsValid() )
    {
      _Impl->_SyncedColliderBodies[entity.ToU64()] = col._RuntimeBody;
      col._Dirty = false;
    }
  }

  _Impl->_PhysicsSystem->OptimizeBroadPhase();
}

// ----------------------------------------------------------------------------
// Virtual Character Controller (JPH::CharacterVirtual)
// ----------------------------------------------------------------------------
CharacterId PhysicsWorld::CreateCharacter( const CharacterDesc & iDesc )
{
  if ( !IsInitialized() )
    return CharacterId{};

  const float radius = std::max(0.05f, iDesc._Radius);
  const float height = std::max(2.0f * radius + 0.02f, iDesc._Height);

  JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
  settings->mShape                      = MakeFeetOriginCapsule(radius, height);
  settings->mMaxSlopeAngle              = JPH::DegreesToRadians(std::clamp(iDesc._MaxSlopeDeg, 5.0f, 85.0f));
  settings->mMass                       = std::max(1.0f, iDesc._Mass);
  settings->mMaxStrength                = std::max(0.0f, iDesc._MaxPushStrength);
  settings->mBackFaceMode               = JPH::EBackFaceMode::CollideWithBackFaces;
  settings->mCharacterPadding           = 0.02f;
  settings->mPenetrationRecoverySpeed   = 1.0f;
  settings->mPredictiveContactDistance  = 0.1f;
  settings->mSupportingVolume           = JPH::Plane(JPH::Vec3::sAxisY(), -radius);
  settings->mEnhancedInternalEdgeRemoval = true;

  if ( iDesc._CreateInnerBody )
  {
    settings->mInnerBodyShape = settings->mShape;
    settings->mInnerBodyLayer = ToJoltLayer(iDesc._Layer);
  }

  JPH::Ref<JPH::CharacterVirtual> ch = new JPH::CharacterVirtual(
    settings,
    ToJoltVec3(iDesc._Position),
    JPH::Quat::sIdentity(),
    0u,
    _Impl->_PhysicsSystem.get());

  if ( iDesc._CreateInnerBody && !ch->GetInnerBodyID().IsInvalid() )
  {
    const uint32_t rawInner = ch->GetInnerBodyID().GetIndexAndSequenceNumber();
    Impl::BodyRecord rec;
    rec._Entity     = iDesc._Entity;
    rec._Layer      = iDesc._Layer;
    rec._Motion     = MotionType::Kinematic;
    rec._ShapeType  = ShapeType::Capsule;
    rec._Radius     = radius;
    rec._HalfHeight = std::max(0.01f, 0.5f * height - radius);
    _Impl->_BodyRecords[rawInner] = rec;
  }

  const uint32_t id = _Impl->_NextCharacterId++;
  Impl::CharacterRecord crec;
  crec._Desc          = iDesc;
  crec._Desc._Radius  = radius;
  crec._Desc._Height  = height;
  crec._Character     = ch;
  crec._CurrentHeight = height;
  _Impl->_Characters[id] = std::move(crec);

  return CharacterId{ id };
}

bool PhysicsWorld::DestroyCharacter( CharacterId iCharacter )
{
  if ( !IsInitialized() || !iCharacter.IsValid() )
    return false;

  auto it = _Impl->_Characters.find(iCharacter._Value);
  if ( it == _Impl->_Characters.end() )
    return false;

  if ( it->second._Character )
  {
    const JPH::BodyID innerId = it->second._Character->GetInnerBodyID();
    if ( !innerId.IsInvalid() )
      _Impl->_BodyRecords.erase(innerId.GetIndexAndSequenceNumber());
  }

  _Impl->_Characters.erase(it);
  return true;
}

bool PhysicsWorld::MoveCharacter( CharacterId iCharacter,
                                  const Vec3 & iLinearVelocity,
                                  const Vec3 & iGravity,
                                  float iDeltaTime,
                                  CharacterState & oState )
{
  if ( !IsInitialized() || !iCharacter.IsValid() || ( iDeltaTime <= 0.0f ) )
    return false;

  auto it = _Impl->_Characters.find(iCharacter._Value);
  if ( ( it == _Impl->_Characters.end() ) || !it->second._Character )
    return false;

  Impl::CharacterRecord & rec = it->second;
  JPH::CharacterVirtual & ch  = *rec._Character;

  JPH::Vec3 desiredVel = ToJoltVec3f(iLinearVelocity);
  if ( ch.GetGroundState() == JPH::CharacterBase::EGroundState::OnSteepGround )
    desiredVel = ch.CancelVelocityTowardsSteepSlopes(desiredVel);
  ch.SetLinearVelocity(desiredVel);

  JPH::CharacterVirtual::ExtendedUpdateSettings extSettings;
  extSettings.mStickToFloorStepDown = ( iLinearVelocity.y <= 0.05f )
    ? JPH::Vec3(0.0f, -std::max(0.0f, rec._Desc._StepDownHeight), 0.0f)
    : JPH::Vec3::sZero();
  extSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, std::max(0.0f, rec._Desc._StepUpHeight), 0.0f);
  extSettings.mWalkStairsMinStepForward  = 0.02f;
  extSettings.mWalkStairsStepForwardTest = 0.15f;

  std::vector<JPH::BodyID> ignored;
  if ( !ch.GetInnerBodyID().IsInvalid() )
    ignored.push_back(ch.GetInnerBodyID());

  const MaskBroadPhaseLayerFilter bpFilter(rec._Desc._CollisionMask);
  const MaskObjectLayerFilter     objFilter(rec._Desc._CollisionMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);
  const JPH::ShapeFilter          shapeFilter;

  ch.ExtendedUpdate(
    iDeltaTime,
    ToJoltVec3f(iGravity),
    extSettings,
    bpFilter,
    objFilter,
    bodyFilter,
    shapeFilter,
    *_Impl->_TempAllocator);

  rec._CeilingHit = false;
  for ( const JPH::CharacterVirtual::Contact & c : ch.GetActiveContacts() )
  {
    if ( !c.mWasDiscarded && c.mHadCollision && !c.mIsSensorB && ( c.mContactNormal.GetY() < -0.55f ) )
    {
      rec._CeilingHit = true;
      break;
    }
  }

  _Impl->PopulateCharacterState(rec, oState);
  return true;
}

bool PhysicsWorld::SetCharacterPosition( CharacterId iCharacter, const Vec3 & iPosition )
{
  if ( !IsInitialized() || !iCharacter.IsValid() )
    return false;

  auto it = _Impl->_Characters.find(iCharacter._Value);
  if ( ( it == _Impl->_Characters.end() ) || !it->second._Character )
    return false;

  Impl::CharacterRecord & rec = it->second;
  rec._Character->SetPosition(ToJoltVec3(iPosition));

  std::vector<JPH::BodyID> ignored;
  if ( !rec._Character->GetInnerBodyID().IsInvalid() )
    ignored.push_back(rec._Character->GetInnerBodyID());

  const MaskBroadPhaseLayerFilter bpFilter(rec._Desc._CollisionMask);
  const MaskObjectLayerFilter     objFilter(rec._Desc._CollisionMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);
  const JPH::ShapeFilter          shapeFilter;

  rec._Character->RefreshContacts(bpFilter, objFilter, bodyFilter, shapeFilter, *_Impl->_TempAllocator);
  return true;
}

bool PhysicsWorld::SetCharacterHeight( CharacterId iCharacter, float iNewHeight )
{
  if ( !IsInitialized() || !iCharacter.IsValid() )
    return false;

  auto it = _Impl->_Characters.find(iCharacter._Value);
  if ( ( it == _Impl->_Characters.end() ) || !it->second._Character )
    return false;

  Impl::CharacterRecord & rec = it->second;
  const float clampedH = std::max(2.0f * rec._Desc._Radius + 0.02f, iNewHeight);
  if ( std::fabs(clampedH - rec._CurrentHeight) <= 1e-4f )
    return true;

  JPH::RefConst<JPH::Shape> newShape = MakeFeetOriginCapsule(rec._Desc._Radius, clampedH);

  std::vector<JPH::BodyID> ignored;
  if ( !rec._Character->GetInnerBodyID().IsInvalid() )
    ignored.push_back(rec._Character->GetInnerBodyID());

  const MaskBroadPhaseLayerFilter bpFilter(rec._Desc._CollisionMask);
  const MaskObjectLayerFilter     objFilter(rec._Desc._CollisionMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);
  const JPH::ShapeFilter          shapeFilter;

  const float maxPenetration = 1.5f * rec._Character->GetCharacterPadding();
  if ( !rec._Character->SetShape(newShape, maxPenetration, bpFilter, objFilter, bodyFilter, shapeFilter, *_Impl->_TempAllocator) )
    return false;

  if ( !rec._Character->GetInnerBodyID().IsInvalid() )
  {
    rec._Character->SetInnerBodyShape(newShape);
    auto bIt = _Impl->_BodyRecords.find(rec._Character->GetInnerBodyID().GetIndexAndSequenceNumber());
    if ( bIt != _Impl->_BodyRecords.end() )
      bIt->second._HalfHeight = std::max(0.01f, 0.5f * clampedH - rec._Desc._Radius);
  }

  rec._CurrentHeight = clampedH;
  return true;
}

bool PhysicsWorld::GetCharacterState( CharacterId iCharacter, CharacterState & oState ) const
{
  if ( !IsInitialized() || !iCharacter.IsValid() )
    return false;
  auto it = _Impl->_Characters.find(iCharacter._Value);
  if ( ( it == _Impl->_Characters.end() ) || !it->second._Character )
    return false;
  _Impl->PopulateCharacterState(it->second, oState);
  return true;
}

// ----------------------------------------------------------------------------
// Step & SyncToEntityWorld
// ----------------------------------------------------------------------------
void PhysicsWorld::Step( float iDeltaTime, int iCollisionSteps )
{
  if ( !IsInitialized() || ( iDeltaTime <= 0.0f ) )
    return;
  _Impl->_PhysicsSystem->Update(iDeltaTime, std::max(1, iCollisionSteps), _Impl->_TempAllocator.get(), _Impl->_JobSystem.get());
}

void PhysicsWorld::SyncToEntityWorld( World::EntityWorld & ioWorld ) const
{
  if ( !IsInitialized() )
    return;

  const JPH::BodyInterface & bodyInterface = _Impl->_PhysicsSystem->GetBodyInterface();
  for ( uint32_t rawId : _Impl->_DynamicBodyIds )
  {
    auto it = _Impl->_BodyRecords.find(rawId);
    if ( ( it == _Impl->_BodyRecords.end() ) || !it->second._Entity.IsValid() )
      continue;

    World::TransformComponent * tr = ioWorld.GetTransform(it->second._Entity);
    if ( !tr )
      continue;

    JPH::RVec3 pos;
    JPH::Quat  rot;
    bodyInterface.GetPositionAndRotation(JPH::BodyID(rawId), pos, rot);
    tr->_LocalPos = FromJoltVec3(pos);
    tr->_LocalRot = FromJoltQuat(rot);
    ioWorld.MarkTransformDirty(it->second._Entity);
  }
}

// ----------------------------------------------------------------------------
// Raycast / RaycastAll / SweepSphere / SweepCapsule / OverlapSphere / OverlapBox
// ----------------------------------------------------------------------------
bool PhysicsWorld::Raycast( const Vec3 & iOrigin,
                            const Vec3 & iDirection,
                            float iMaxDistance,
                            RaycastHit & oHit,
                            CollisionLayerMask iLayerMask,
                            Core::EntityHandle iIgnoreEntity ) const
{
  oHit = RaycastHit{};
  if ( !IsInitialized() || ( iMaxDistance <= 0.0f ) || ( iLayerMask == 0u ) )
    return false;

  const float dirLen = glm::length(iDirection);
  if ( dirLen <= 1e-6f )
    return false;
  const Vec3 dirNorm = iDirection / dirLen;

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  const JPH::RRayCast ray(ToJoltVec3(iOrigin), ToJoltVec3f(dirNorm * iMaxDistance));
  JPH::RayCastResult result;
  if ( !_Impl->_PhysicsSystem->GetNarrowPhaseQuery().CastRay(ray, result, bpFilter, objFilter, bodyFilter) )
    return false;

  const JPH::RVec3 hitPos = ray.GetPointOnRay(result.mFraction);
  Vec3 hitNormal(0.0f, 1.0f, 0.0f);
  CollisionLayer hitLayer = CollisionLayer::StaticWorld;
  {
    JPH::BodyLockRead lock(_Impl->_PhysicsSystem->GetBodyLockInterface(), result.mBodyID);
    if ( lock.Succeeded() )
    {
      hitNormal = FromJoltVec3f(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPos));
      hitLayer  = FromJoltLayer(lock.GetBody().GetObjectLayer());
    }
  }

  const uint32_t rawId = result.mBodyID.GetIndexAndSequenceNumber();
  oHit._Hit      = true;
  oHit._Fraction = result.mFraction;
  oHit._Distance = result.mFraction * iMaxDistance;
  oHit._Position = FromJoltVec3(hitPos);
  oHit._Normal   = hitNormal;
  oHit._BodyId   = BodyId{ rawId };
  oHit._Layer    = hitLayer;

  auto it = _Impl->_BodyRecords.find(rawId);
  if ( it != _Impl->_BodyRecords.end() )
    oHit._Entity = it->second._Entity;

  return true;
}

uint32_t PhysicsWorld::RaycastAll( const Vec3 & iOrigin,
                                   const Vec3 & iDirection,
                                   float iMaxDistance,
                                   std::vector<RaycastHit> & oHits,
                                   CollisionLayerMask iLayerMask,
                                   Core::EntityHandle iIgnoreEntity ) const
{
  oHits.clear();
  if ( !IsInitialized() || ( iMaxDistance <= 0.0f ) || ( iLayerMask == 0u ) )
    return 0u;

  const float dirLen = glm::length(iDirection);
  if ( dirLen <= 1e-6f )
    return 0u;
  const Vec3 dirNorm = iDirection / dirLen;

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  const JPH::RRayCast ray(ToJoltVec3(iOrigin), ToJoltVec3f(dirNorm * iMaxDistance));
  JPH::RayCastSettings settings;
  settings.mBackFaceModeTriangles = JPH::EBackFaceMode::IgnoreBackFaces;
  settings.mBackFaceModeConvex    = JPH::EBackFaceMode::IgnoreBackFaces;

  JPH::AllHitCollisionCollector<JPH::CastRayCollector> collector;
  _Impl->_PhysicsSystem->GetNarrowPhaseQuery().CastRay(ray, settings, collector, bpFilter, objFilter, bodyFilter);
  if ( !collector.HadHit() )
    return 0u;

  collector.Sort();
  oHits.reserve(collector.mHits.size());

  for ( const JPH::RayCastResult & r : collector.mHits )
  {
    const JPH::RVec3 hitPos = ray.GetPointOnRay(r.mFraction);
    RaycastHit hit;
    hit._Hit      = true;
    hit._Fraction = r.mFraction;
    hit._Distance = r.mFraction * iMaxDistance;
    hit._Position = FromJoltVec3(hitPos);
    hit._BodyId   = BodyId{ r.mBodyID.GetIndexAndSequenceNumber() };

    {
      JPH::BodyLockRead lock(_Impl->_PhysicsSystem->GetBodyLockInterface(), r.mBodyID);
      if ( lock.Succeeded() )
      {
        hit._Normal = FromJoltVec3f(lock.GetBody().GetWorldSpaceSurfaceNormal(r.mSubShapeID2, hitPos));
        hit._Layer  = FromJoltLayer(lock.GetBody().GetObjectLayer());
      }
    }

    auto it = _Impl->_BodyRecords.find(hit._BodyId._Value);
    if ( it != _Impl->_BodyRecords.end() )
      hit._Entity = it->second._Entity;

    oHits.push_back(hit);
  }

  return static_cast<uint32_t>(oHits.size());
}

bool PhysicsWorld::SweepSphere( const Vec3 & iOrigin,
                                const Vec3 & iDirection,
                                float iMaxDistance,
                                float iRadius,
                                RaycastHit & oHit,
                                CollisionLayerMask iLayerMask,
                                Core::EntityHandle iIgnoreEntity ) const
{
  oHit = RaycastHit{};
  if ( !IsInitialized() || ( iMaxDistance <= 0.0f ) || ( iLayerMask == 0u ) )
    return false;

  const float dirLen = glm::length(iDirection);
  if ( dirLen <= 1e-6f )
    return false;
  const Vec3 dirNorm = iDirection / dirLen;

  JPH::SphereShape sphere(std::max(0.01f, iRadius));
  sphere.SetEmbedded();

  const JPH::RMat44 startXf = JPH::RMat44::sTranslation(ToJoltVec3(iOrigin));
  const JPH::RShapeCast shapeCast = JPH::RShapeCast::sFromWorldTransform(
    &sphere, JPH::Vec3::sReplicate(1.0f), startXf, ToJoltVec3f(dirNorm * iMaxDistance));

  JPH::ShapeCastSettings castSettings;
  castSettings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
  _Impl->_PhysicsSystem->GetNarrowPhaseQuery().CastShape(
    shapeCast, castSettings, ToJoltVec3(iOrigin), collector, bpFilter, objFilter, bodyFilter);

  if ( !collector.HadHit() )
    return false;

  const JPH::ShapeCastResult & res = collector.mHit;
  const uint32_t rawId = res.mBodyID2.GetIndexAndSequenceNumber();
  const float axisLen = res.mPenetrationAxis.Length();

  oHit._Hit      = true;
  oHit._Fraction = res.mFraction;
  oHit._Distance = res.mFraction * iMaxDistance;
  oHit._Position = iOrigin + FromJoltVec3f(res.mContactPointOn2);
  oHit._Normal   = ( axisLen > 1e-6f ) ? FromJoltVec3f(-res.mPenetrationAxis / axisLen) : -dirNorm;
  oHit._BodyId   = BodyId{ rawId };

  auto it = _Impl->_BodyRecords.find(rawId);
  if ( it != _Impl->_BodyRecords.end() )
  {
    oHit._Entity = it->second._Entity;
    oHit._Layer  = it->second._Layer;
  }

  return true;
}

bool PhysicsWorld::SweepCapsule( const Vec3 & iOrigin,
                                 const Vec3 & iDirection,
                                 float iMaxDistance,
                                 float iHalfHeight,
                                 float iRadius,
                                 const Vec4 & iRotation,
                                 RaycastHit & oHit,
                                 CollisionLayerMask iLayerMask,
                                 Core::EntityHandle iIgnoreEntity ) const
{
  oHit = RaycastHit{};
  if ( !IsInitialized() || ( iMaxDistance <= 0.0f ) || ( iLayerMask == 0u ) )
    return false;

  const float dirLen = glm::length(iDirection);
  if ( dirLen <= 1e-6f )
    return false;
  const Vec3 dirNorm = iDirection / dirLen;

  JPH::CapsuleShape capsule(std::max(0.01f, iHalfHeight), std::max(0.01f, iRadius));
  capsule.SetEmbedded();

  const JPH::RMat44 startXf = JPH::RMat44::sRotationTranslation(ToJoltQuat(iRotation), ToJoltVec3(iOrigin));
  const JPH::RShapeCast shapeCast = JPH::RShapeCast::sFromWorldTransform(
    &capsule, JPH::Vec3::sReplicate(1.0f), startXf, ToJoltVec3f(dirNorm * iMaxDistance));

  JPH::ShapeCastSettings castSettings;
  castSettings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
  _Impl->_PhysicsSystem->GetNarrowPhaseQuery().CastShape(
    shapeCast, castSettings, ToJoltVec3(iOrigin), collector, bpFilter, objFilter, bodyFilter);

  if ( !collector.HadHit() )
    return false;

  const JPH::ShapeCastResult & res = collector.mHit;
  const uint32_t rawId = res.mBodyID2.GetIndexAndSequenceNumber();
  const float axisLen = res.mPenetrationAxis.Length();

  oHit._Hit      = true;
  oHit._Fraction = res.mFraction;
  oHit._Distance = res.mFraction * iMaxDistance;
  oHit._Position = iOrigin + FromJoltVec3f(res.mContactPointOn2);
  oHit._Normal   = ( axisLen > 1e-6f ) ? FromJoltVec3f(-res.mPenetrationAxis / axisLen) : -dirNorm;
  oHit._BodyId   = BodyId{ rawId };

  auto it = _Impl->_BodyRecords.find(rawId);
  if ( it != _Impl->_BodyRecords.end() )
  {
    oHit._Entity = it->second._Entity;
    oHit._Layer  = it->second._Layer;
  }

  return true;
}

uint32_t PhysicsWorld::OverlapSphere( const Vec3 & iCenter,
                                      float iRadius,
                                      std::vector<Core::EntityHandle> & oEntities,
                                      CollisionLayerMask iLayerMask,
                                      Core::EntityHandle iIgnoreEntity ) const
{
  oEntities.clear();
  if ( !IsInitialized() || ( iRadius <= 0.0f ) || ( iLayerMask == 0u ) )
    return 0u;

  JPH::SphereShape sphere(iRadius);
  sphere.SetEmbedded();

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  JPH::CollideShapeSettings settings;
  JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
  _Impl->_PhysicsSystem->GetNarrowPhaseQuery().CollideShape(
    &sphere,
    JPH::Vec3::sReplicate(1.0f),
    JPH::RMat44::sTranslation(ToJoltVec3(iCenter)),
    settings,
    ToJoltVec3(iCenter),
    collector,
    bpFilter,
    objFilter,
    bodyFilter);

  std::unordered_set<uint64_t> seen;
  for ( const JPH::CollideShapeResult & hit : collector.mHits )
  {
    auto it = _Impl->_BodyRecords.find(hit.mBodyID2.GetIndexAndSequenceNumber());
    if ( ( it != _Impl->_BodyRecords.end() ) && it->second._Entity.IsValid() )
    {
      if ( seen.insert(it->second._Entity.ToU64()).second )
        oEntities.push_back(it->second._Entity);
    }
  }

  return static_cast<uint32_t>(oEntities.size());
}

uint32_t PhysicsWorld::OverlapBox( const Vec3 & iCenter,
                                   const Vec3 & iHalfExtents,
                                   const Vec4 & iRotation,
                                   std::vector<Core::EntityHandle> & oEntities,
                                   CollisionLayerMask iLayerMask,
                                   Core::EntityHandle iIgnoreEntity ) const
{
  oEntities.clear();
  if ( !IsInitialized() || ( iLayerMask == 0u ) )
    return 0u;

  JPH::BoxShape box(JPH::Vec3(std::max(0.01f, iHalfExtents.x),
                              std::max(0.01f, iHalfExtents.y),
                              std::max(0.01f, iHalfExtents.z)));
  box.SetEmbedded();

  std::vector<JPH::BodyID> ignored;
  _Impl->CollectIgnoredBodies(iIgnoreEntity, ignored);

  const MaskBroadPhaseLayerFilter bpFilter(iLayerMask);
  const MaskObjectLayerFilter     objFilter(iLayerMask);
  const IgnoreBodySetFilter       bodyFilter(ignored);

  JPH::CollideShapeSettings settings;
  JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
  _Impl->_PhysicsSystem->GetNarrowPhaseQuery().CollideShape(
    &box,
    JPH::Vec3::sReplicate(1.0f),
    JPH::RMat44::sRotationTranslation(ToJoltQuat(iRotation), ToJoltVec3(iCenter)),
    settings,
    ToJoltVec3(iCenter),
    collector,
    bpFilter,
    objFilter,
    bodyFilter);

  std::unordered_set<uint64_t> seen;
  for ( const JPH::CollideShapeResult & hit : collector.mHits )
  {
    auto it = _Impl->_BodyRecords.find(hit.mBodyID2.GetIndexAndSequenceNumber());
    if ( ( it != _Impl->_BodyRecords.end() ) && it->second._Entity.IsValid() )
    {
      if ( seen.insert(it->second._Entity.ToU64()).second )
        oEntities.push_back(it->second._Entity);
    }
  }

  return static_cast<uint32_t>(oEntities.size());
}

// ----------------------------------------------------------------------------
// CollectDebugLines
// ----------------------------------------------------------------------------
void PhysicsWorld::CollectDebugLines( std::vector<PhysicsDebugLine> & ioLines,
                                      CollisionLayerMask iLayerMask ) const
{
  if ( !IsInitialized() )
    return;

  for ( const auto & [rawId, rec] : _Impl->_BodyRecords )
  {
    if ( ( iLayerMask & LayerBit(rec._Layer) ) == 0u )
      continue;

    JPH::BodyLockRead lock(_Impl->_PhysicsSystem->GetBodyLockInterface(), JPH::BodyID(rawId));
    if ( !lock.Succeeded() )
      continue;

    const JPH::Body & body = lock.GetBody();
    const Vec3 pos         = FromJoltVec3(body.GetPosition());
    const JPH::Quat rot    = body.GetRotation();
    const Vec4 color       = LayerDebugColor(rec._Layer);

    if ( ShapeType::Box == rec._ShapeType )
    {
      AppendBoxWireframe(ioLines, pos, rot, rec._HalfExtents, color);
    }
    else if ( ShapeType::Sphere == rec._ShapeType )
    {
      AppendCircleWireframe(ioLines, pos, Vec3(1, 0, 0), Vec3(0, 1, 0), rec._Radius, color);
      AppendCircleWireframe(ioLines, pos, Vec3(1, 0, 0), Vec3(0, 0, 1), rec._Radius, color);
      AppendCircleWireframe(ioLines, pos, Vec3(0, 1, 0), Vec3(0, 0, 1), rec._Radius, color);
    }
    else if ( ShapeType::Capsule == rec._ShapeType )
    {
      AppendCapsuleWireframe(ioLines, pos, rot, rec._HalfHeight, rec._Radius, color);
    }
    else
    {
      const JPH::AABox worldBounds = body.GetWorldSpaceBounds();
      const Vec3 bMin = FromJoltVec3f(worldBounds.mMin);
      const Vec3 bMax = FromJoltVec3f(worldBounds.mMax);
      AppendBoxWireframe(ioLines, 0.5f * ( bMin + bMax ), JPH::Quat::sIdentity(), 0.5f * ( bMax - bMin ), color);
    }
  }

  if ( ( iLayerMask & LayerBit(CollisionLayer::Character) ) != 0u )
  {
    for ( const auto & [charId, crec] : _Impl->_Characters )
    {
      if ( !crec._Character )
        continue;
      const Vec3 feet   = FromJoltVec3(crec._Character->GetPosition());
      const float r     = crec._Desc._Radius;
      const float halfC = std::max(0.01f, 0.5f * crec._CurrentHeight - r);
      const Vec3 center = feet + Vec3(0.0f, 0.5f * crec._CurrentHeight, 0.0f);
      AppendCapsuleWireframe(ioLines, center, JPH::Quat::sIdentity(), halfC, r, LayerDebugColor(CollisionLayer::Character));
    }
  }
}

uint32_t PhysicsWorld::BodyCount() const noexcept
{
  if ( !IsInitialized() )
    return 0u;
  return _Impl->_PhysicsSystem->GetNumBodies();
}

uint32_t PhysicsWorld::CharacterCount() const noexcept
{
  return _Impl ? static_cast<uint32_t>(_Impl->_Characters.size()) : 0u;
}

} // namespace RTRT::Physics
