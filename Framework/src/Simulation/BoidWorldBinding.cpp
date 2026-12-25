#include <RTRT/Framework/Simulation/BoidWorldBinding.h>

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Framework
{

namespace
{

Vec3 SafeNormalizeBoid( const Vec3 & iVec, const Vec3 & iFallback )
{
  const float len = glm::length(iVec);
  if ( len <= EPSILON )
    return iFallback;
  return iVec / len;
}

} // namespace

// ----------------------------------------------------------------------------
// Reset
// ----------------------------------------------------------------------------
void BoidWorldBinding::Reset()
{
  _MeshHandle     = Core::MeshHandle::Invalid();
  _MaterialHandle = Core::MaterialHandle::Invalid();
  _RootEntity     = Core::EntityHandle::Invalid();
  _BoidEntities.clear();
}

// ----------------------------------------------------------------------------
// ContainsEntity
// ----------------------------------------------------------------------------
bool BoidWorldBinding::ContainsEntity( Core::EntityHandle iEntity ) const noexcept
{
  if ( !iEntity.IsValid() )
    return false;
  if ( iEntity == _RootEntity )
    return true;
  return std::find(_BoidEntities.begin(), _BoidEntities.end(), iEntity) != _BoidEntities.end();
}

// ----------------------------------------------------------------------------
// EnsureAssets
// ----------------------------------------------------------------------------
int BoidWorldBinding::EnsureAssets( Assets::Registry & ioAssets, const BoidSettings & iSettings )
{
  if ( !_MaterialHandle.IsValid() || !ioAssets.GetMaterial(_MaterialHandle) )
  {
    Assets::Material mat;
    mat._Name      = "__BoidMaterial";
    mat._Albedo    = iSettings._Color;
    mat._Roughness = 0.55f;
    mat._Metallic  = 0.0f;
    _MaterialHandle = ioAssets.AddMaterial(std::move(mat), "__BoidMaterial");
  }
  else
  {
    SyncMaterial(ioAssets, iSettings);
  }

  if ( !_MeshHandle.IsValid() || !ioAssets.GetMesh(_MeshHandle) )
  {
    Assets::Mesh mesh;
    mesh._Name = "__BoidArrowMesh";
    mesh._Vertices = {
      Vec3( 0.00f,  0.00f,  0.70f),
      Vec3(-0.22f, -0.12f, -0.45f),
      Vec3( 0.22f, -0.12f, -0.45f),
      Vec3( 0.22f,  0.12f, -0.45f),
      Vec3(-0.22f,  0.12f, -0.45f)
    };
    mesh._UVs = { Vec2(0.0f) };

    auto addTri = [&]( int iA, int iB, int iC )
    {
      const Vec3 normal = SafeNormalizeBoid(
        glm::cross(mesh._Vertices[iB] - mesh._Vertices[iA], mesh._Vertices[iC] - mesh._Vertices[iA]),
        Vec3(0.0f, 1.0f, 0.0f));
      const int normalId = static_cast<int>(mesh._Normals.size());
      mesh._Normals.push_back(normal);
      mesh._Indices.push_back(Vec3i(iA, normalId, 0));
      mesh._Indices.push_back(Vec3i(iB, normalId, 0));
      mesh._Indices.push_back(Vec3i(iC, normalId, 0));
    };

    addTri(0, 1, 2);
    addTri(0, 2, 3);
    addTri(0, 3, 4);
    addTri(0, 4, 1);
    addTri(1, 4, 3);
    addTri(1, 3, 2);

    _MeshHandle = ioAssets.AddMesh(std::move(mesh), "__BoidArrowMesh");
  }

  return ( _MeshHandle.IsValid() && _MaterialHandle.IsValid() ) ? 0 : 1;
}

// ----------------------------------------------------------------------------
// ResizeEntities
// ----------------------------------------------------------------------------
int BoidWorldBinding::ResizeEntities( World::EntityWorld & ioWorld, const BoidSettings & iSettings )
{
  if ( !_MeshHandle.IsValid() || !_MaterialHandle.IsValid() )
    return 1;

  if ( !_RootEntity.IsValid() || !ioWorld.IsAlive(_RootEntity) )
    _RootEntity = ioWorld.CreateEntity("BoidsFlock");

  const size_t targetCount = static_cast<size_t>(std::max(iSettings._Count, 0));

  // Real entity destruction when shrinking (no leaked hidden instance pools).
  while ( _BoidEntities.size() > targetCount )
  {
    ioWorld.DestroyEntity(_BoidEntities.back());
    _BoidEntities.pop_back();
  }

  while ( _BoidEntities.size() < targetCount )
  {
    const Core::EntityHandle entity = ioWorld.CreateEntity("__Boid");
    ioWorld.SetParent(entity, _RootEntity);

    World::RenderableComponent rend;
    rend._Mesh     = _MeshHandle;
    rend._Material = _MaterialHandle;
    rend._Visible  = true;
    ioWorld.AddRenderable(entity, rend);

    _BoidEntities.push_back(entity);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// Attach
// ----------------------------------------------------------------------------
int BoidWorldBinding::Attach( World::EntityWorld & ioWorld, Assets::Registry & ioAssets, const BoidSettings & iSettings )
{
  if ( 0 != EnsureAssets(ioAssets, iSettings) )
    return 1;
  return ResizeEntities(ioWorld, iSettings);
}

// ----------------------------------------------------------------------------
// Detach
// ----------------------------------------------------------------------------
int BoidWorldBinding::Detach( World::EntityWorld & ioWorld )
{
  if ( _RootEntity.IsValid() && ioWorld.IsAlive(_RootEntity) )
    ioWorld.DestroyEntity(_RootEntity);
  _RootEntity = Core::EntityHandle::Invalid();
  _BoidEntities.clear();
  return 0;
}

// ----------------------------------------------------------------------------
// SyncMaterial
// ----------------------------------------------------------------------------
int BoidWorldBinding::SyncMaterial( Assets::Registry & ioAssets, const BoidSettings & iSettings )
{
  Assets::Material * mat = ioAssets.GetMaterial(_MaterialHandle);
  if ( !mat )
    return 1;

  mat->_Albedo = iSettings._Color;
  ioAssets.MarkMaterialDirty(_MaterialHandle);
  return 0;
}

// ----------------------------------------------------------------------------
// ComputeOrientationQuat
// ----------------------------------------------------------------------------
Vec4 BoidWorldBinding::ComputeOrientationQuat( const Vec3 & iVelocity )
{
  const Vec3 forward = SafeNormalizeBoid(iVelocity, Vec3(0.0f, 0.0f, 1.0f));
  const Vec3 worldUp = ( std::fabs(forward.y) > 0.99f ) ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 right   = SafeNormalizeBoid(glm::cross(worldUp, forward), Vec3(1.0f, 0.0f, 0.0f));
  const Vec3 up      = SafeNormalizeBoid(glm::cross(forward, right), Vec3(0.0f, 1.0f, 0.0f));

  glm::mat3 basis(1.0f);
  basis[0] = right;
  basis[1] = up;
  basis[2] = forward;

  const glm::quat q = glm::normalize(glm::quat_cast(basis));
  return Vec4(q.x, q.y, q.z, q.w);
}

// ----------------------------------------------------------------------------
// SyncTransforms
// ----------------------------------------------------------------------------
int BoidWorldBinding::SyncTransforms( World::EntityWorld & ioWorld, const BoidSimulation & iSimulation, const BoidSettings & iSettings )
{
  const std::vector<BoidState> & boids = iSimulation.GetBoids();
  const Vec3 scale(iSettings._Scale);

  for ( size_t i = 0; i < _BoidEntities.size(); ++i )
  {
    const Core::EntityHandle entity = _BoidEntities[i];
    World::TransformComponent  * tr   = ioWorld.GetTransform(entity);
    World::RenderableComponent * rend = ioWorld.GetRenderable(entity);
    if ( !tr || !rend )
      continue;

    const bool visible = ( i < boids.size() );
    if ( rend->_Visible != visible )
    {
      rend->_Visible = visible;
      ioWorld.MarkRenderableDirty(entity);
    }

    if ( visible )
    {
      tr->_LocalPos   = boids[i]._Position;
      tr->_LocalRot   = ComputeOrientationQuat(boids[i]._Velocity);
      tr->_LocalScale = scale;
      ioWorld.MarkTransformDirty(entity);
    }
  }

  return 0;
}

} // namespace RTRT::Framework
