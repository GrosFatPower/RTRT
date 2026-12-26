#include "Unit/Phase0E1Tests.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/World/EntityWorld.h>
#include <RTRT/World/Serializer.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Tests
{

namespace
{

bool NearF( float iA, float iB, float iEps = 1e-3f )
{
  return std::fabs(iA - iB) <= iEps;
}

bool NearV3( const Vec3 & iA, const Vec3 & iB, float iEps = 1e-3f )
{
  return NearF(iA.x, iB.x, iEps) && NearF(iA.y, iB.y, iEps) && NearF(iA.z, iB.z, iEps);
}

struct TestEncounterZoneComponent
{
  std::string _ArenaId     = "default";
  int         _MaxEnemies  = 100;
  Vec3        _SpawnExtent = Vec3(10.0f, 2.0f, 10.0f);
  bool        _LockGates   = true;
};

void RegisterTestEncounterPool( World::EntityWorld & ioWorld )
{
  World::ComponentHooks<TestEncounterZoneComponent> hooks;
  hooks._Serialize = []( const TestEncounterZoneComponent & iC, World::JsonArchiveWriter & ioW )
  {
    ioW.WriteString("arenaId", iC._ArenaId);
    ioW.WriteInt("maxEnemies", iC._MaxEnemies);
    ioW.WriteVec3("spawnExtent", iC._SpawnExtent);
    ioW.WriteBool("lockGates", iC._LockGates);
  };
  hooks._Deserialize = []( TestEncounterZoneComponent & oC, const World::JsonArchiveReader & iR )
  {
    oC._ArenaId     = iR.ReadString("arenaId", oC._ArenaId);
    oC._MaxEnemies  = iR.ReadInt("maxEnemies", oC._MaxEnemies);
    oC._SpawnExtent = iR.ReadVec3("spawnExtent", oC._SpawnExtent);
    oC._LockGates   = iR.ReadBool("lockGates", oC._LockGates);
  };
  ioWorld.RegisterComponentPool<TestEncounterZoneComponent>("testEncounterZone", std::move(hooks));
}

bool ValidateManifoldGreyboxMesh( const Assets::Mesh & iMesh, const char * iLabel )
{
  if ( iMesh._Vertices.empty() || ( iMesh.TriangleCount() == 0u ) ||
       ( iMesh._Indices.size() != iMesh.TriangleCount() * 3u ) ||
       ( iMesh._Normals.size() != iMesh._Vertices.size() ) ||
       ( iMesh._UVs.size() != iMesh._Vertices.size() ) )
  {
    std::cerr << "Unit test failed: Greybox " << iLabel << " invalid buffer counts." << std::endl;
    return false;
  }

  const int vCount = static_cast<int>(iMesh._Vertices.size());
  for ( size_t t = 0u; t < iMesh.TriangleCount(); ++t )
  {
    const Vec3i c0 = iMesh._Indices[t * 3u + 0u];
    const Vec3i c1 = iMesh._Indices[t * 3u + 1u];
    const Vec3i c2 = iMesh._Indices[t * 3u + 2u];
    if ( ( c0.x < 0 ) || ( c1.x < 0 ) || ( c2.x < 0 ) ||
         ( c0.x >= vCount ) || ( c1.x >= vCount ) || ( c2.x >= vCount ) )
    {
      std::cerr << "Unit test failed: Greybox " << iLabel << " index out of bounds." << std::endl;
      return false;
    }

    const Vec3 & p0 = iMesh._Vertices[c0.x];
    const Vec3 & p1 = iMesh._Vertices[c1.x];
    const Vec3 & p2 = iMesh._Vertices[c2.x];
    const Vec3 & n  = iMesh._Normals[c0.y];
    const Vec3 faceCross = glm::cross(p1 - p0, p2 - p0);
    if ( ( glm::length(faceCross) > 1e-6f ) && ( glm::dot(faceCross, n) <= 0.0f ) )
    {
      std::cerr << "Unit test failed: Greybox " << iLabel << " inverted winding on triangle " << t << std::endl;
      return false;
    }
  }

  return true;
}

} // namespace

// ----------------------------------------------------------------------------
// 1. TestEntityWorldExtensiblePoolsSerializationAndInterp
// ----------------------------------------------------------------------------
bool TestEntityWorldExtensiblePoolsSerializationAndInterp()
{
  Assets::Registry assets;
  World::EntityWorld world;
  RegisterTestEncounterPool(world);

  std::vector<Core::EntityHandle> destroyedOrder;
  const uint32_t listenerId = world.RegisterDestroyListener([&destroyedOrder]( Core::EntityHandle iEnt ) {
    destroyedOrder.push_back(iEnt);
  });

  const Core::EntityHandle parent = world.CreateEntity("ArenaRoot");
  const Core::EntityHandle child  = world.CreateEntity("SpawnChild");
  world.SetParent(child, parent);

  world.GetTag(parent)->_Guid = 5000u;
  world.EnsureMinNextGuid(5001u);

  TestEncounterZoneComponent & zone = world.AddComponent<TestEncounterZoneComponent>(parent);
  zone._ArenaId     = "colonnade_court_01";
  zone._MaxEnemies  = 180;
  zone._SpawnExtent = Vec3(40.0f, 4.0f, 55.0f);
  zone._LockGates   = true;

  TestEncounterZoneComponent & childZone = world.AddComponent<TestEncounterZoneComponent>(child);
  childZone._ArenaId    = "alcove_east";
  childZone._MaxEnemies = 32;

  // Test transform interpolation (0 -> 0.5 -> 1.0)
  world.GetTransform(parent)->_LocalPos = Vec3(0.0f, 2.0f, 0.0f);
  const glm::quat q0(1.0f, 0.0f, 0.0f, 0.0f);
  world.GetTransform(parent)->_LocalRot = Vec4(q0.x, q0.y, q0.z, q0.w);
  world.GetTransform(child)->_LocalPos  = Vec3(4.0f, 0.0f, 0.0f);
  world.MarkTransformDirty(parent);
  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();

  const glm::quat q90 = glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f));
  world.GetTransform(parent)->_LocalPos = Vec3(10.0f, 6.0f, 0.0f);
  world.GetTransform(parent)->_LocalRot = Vec4(q90.x, q90.y, q90.z, q90.w);
  world.MarkTransformDirty(parent);

  world.UpdateTransformHierarchyInterpolated(0.5f);
  const Vec3 interpParentPos = Vec3(world.GetTransform(parent)->_WorldMatrix[3]);
  const Vec3 interpChildPos  = Vec3(world.GetTransform(child)->_WorldMatrix[3]);
  if ( !NearV3(interpParentPos, Vec3(5.0f, 4.0f, 0.0f), 1e-2f) )
  {
    std::cerr << "Unit test failed: interpolated parent position mismatch." << std::endl;
    return false;
  }
  // At 45 deg Y rotation, local child (+4, 0, 0) rotates to (+2.8284, 0, -2.8284)
  if ( !NearV3(interpChildPos, Vec3(5.0f + 2.828427f, 4.0f, -2.828427f), 2e-2f) )
  {
    std::cerr << "Unit test failed: interpolated child world position mismatch." << std::endl;
    return false;
  }

  world.UpdateTransformHierarchy();

  // Save in-memory PIE snapshot (SaveWorldToString) & prefab before destroying subtree
  std::string pieSnapshot;
  if ( !World::Serializer::SaveWorldToString(world, assets, pieSnapshot) )
  {
    std::cerr << "Unit test failed: SaveWorldToString failed." << std::endl;
    return false;
  }

  const std::filesystem::path prefabPath = std::filesystem::temp_directory_path() / "rtrt_e1_custom_prefab.prefab.json";
  if ( !World::Serializer::SavePrefab(prefabPath.string(), parent, world, assets) )
  {
    std::cerr << "Unit test failed: SavePrefab with custom pool failed." << std::endl;
    return false;
  }

  // Destroy parent -> must destroy child + parent, fire destroy callbacks, and purge custom pools
  world.DestroyEntity(parent);
  if ( ( destroyedOrder.size() != 2u ) || ( destroyedOrder[0] != child ) || ( destroyedOrder[1] != parent ) )
  {
    std::cerr << "Unit test failed: destroy listener subtree order mismatch." << std::endl;
    return false;
  }
  if ( world.TryGetPool<TestEncounterZoneComponent>()->Size() != 0u )
  {
    std::cerr << "Unit test failed: custom component pool was not cleaned on DestroyEntity." << std::endl;
    return false;
  }
  world.UnregisterDestroyListener(listenerId);

  // Restore PIE snapshot into fresh world (preserving custom pool registration across Clear)
  if ( !World::Serializer::LoadWorldFromString(pieSnapshot, world, assets) || ( world.EntityCount() != 2u ) )
  {
    std::cerr << "Unit test failed: LoadWorldFromString PIE restore failed." << std::endl;
    return false;
  }

  // Verify custom component restored and GUID counter bumped past 5000
  const auto * pool = world.TryGetPool<TestEncounterZoneComponent>();
  if ( !pool || ( pool->Size() != 2u ) )
  {
    std::cerr << "Unit test failed: custom component pool not restored from PIE snapshot." << std::endl;
    return false;
  }

  const Core::EntityHandle postLoadEnt = world.CreateEntity("PostLoad");
  if ( world.GetTag(postLoadEnt)->_Guid <= 5000u )
  {
    std::cerr << "Unit test failed: EnsureMinNextGuid did not advance past restored GUID 5000." << std::endl;
    return false;
  }

  // Instantiate prefab and verify cloned custom components
  const Core::EntityHandle instRoot = World::Serializer::InstantiatePrefab(prefabPath.string(), world, assets);
  std::error_code ec;
  std::filesystem::remove(prefabPath, ec);
  if ( !instRoot.IsValid() || !world.GetComponent<TestEncounterZoneComponent>(instRoot) ||
       ( world.GetComponent<TestEncounterZoneComponent>(instRoot)->_MaxEnemies != 180 ) )
  {
    std::cerr << "Unit test failed: InstantiatePrefab did not restore custom component." << std::endl;
    return false;
  }

  // Verify GPU-only UpdateSkinning(assets, false) computes _JointMatrices while skipping CPU _PosedVertices
  Assets::Mesh skinnedMesh;
  skinnedMesh._Name     = "GpuSkinTest";
  skinnedMesh._Vertices = { Vec3(0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  skinnedMesh._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  skinnedMesh._Indices  = { Vec3i(0, 0, 0), Vec3i(1, 1, 0), Vec3i(2, 2, 0) };
  skinnedMesh._Joints   = { Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0) };
  skinnedMesh._Weights  = { Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f) };
  const Core::MeshHandle skMeshH = assets.AddMesh(std::move(skinnedMesh));

  Assets::Skeleton skel;
  skel._Name = "OneBone";
  skel._InverseBindMatrices = { Mat4x4(1.0f) };
  const Core::SkeletonHandle skelH = assets.AddSkeleton(std::move(skel));

  const Core::EntityHandle actor = world.CreateEntity("SkinnedActor");
  const Core::EntityHandle bone  = world.CreateEntity("Bone0");
  world.SetParent(bone, actor);
  world.GetTransform(bone)->_LocalPos = Vec3(0.0f, 3.0f, 0.0f);
  world.MarkTransformDirty(bone);

  World::RenderableComponent actorRend;
  actorRend._Mesh = skMeshH;
  world.AddRenderable(actor, actorRend);

  World::SkinInstanceComponent skinInst;
  skinInst._Skeleton      = skelH;
  skinInst._JointEntities = { bone };
  world.AddSkinInstance(actor, std::move(skinInst));

  // AddSkinInstance must default _ReceivesDecals = false on dynamic characters
  if ( world.GetRenderable(actor)->_ReceivesDecals )
  {
    std::cerr << "Unit test failed: AddSkinInstance should default _ReceivesDecals to false." << std::endl;
    return false;
  }

  world.UpdateTransformHierarchy();
  world.UpdateSkinning(assets, false);
  const World::SkinInstanceComponent * outSkin = world.GetSkinInstance(actor);
  if ( !outSkin || ( outSkin->_JointMatrices.size() != 1u ) || !outSkin->_PosedVertices.empty() ||
       !NearV3(Vec3(outSkin->_JointMatrices[0][3]), Vec3(0.0f, 3.0f, 0.0f)) )
  {
    std::cerr << "Unit test failed: GPU-only UpdateSkinning(false) contract violated." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// 2. TestGreyboxBrushesAndUriPersistence
// ----------------------------------------------------------------------------
bool TestGreyboxBrushesAndUriPersistence()
{
  Assets::Registry assets;

  const Core::MeshHandle boxH    = Assets::GreyboxPrimitives::GetOrCreateBox(assets, Vec3(4.0f, 2.0f, 6.0f));
  const Core::MeshHandle rampH   = Assets::GreyboxPrimitives::GetOrCreateRamp(assets, 3.0f, 2.0f, 5.0f);
  const Core::MeshHandle stairsH = Assets::GreyboxPrimitives::GetOrCreateStairs(assets, 3.0f, 2.4f, 4.8f, 8u);
  const Core::MeshHandle cylH    = Assets::GreyboxPrimitives::GetOrCreateCylinder(assets, 1.5f, 4.0f, 20u);
  const Core::MeshHandle archH   = Assets::GreyboxPrimitives::GetOrCreateArch(assets, 5.0f, 4.5f, 1.2f, 2.6f, 3.4f, 16u);

  if ( !boxH.IsValid() || !rampH.IsValid() || !stairsH.IsValid() || !cylH.IsValid() || !archH.IsValid() )
    return false;

  if ( !ValidateManifoldGreyboxMesh(*assets.GetMesh(boxH), "Box") ||
       !ValidateManifoldGreyboxMesh(*assets.GetMesh(rampH), "Ramp") ||
       !ValidateManifoldGreyboxMesh(*assets.GetMesh(stairsH), "Stairs") ||
       !ValidateManifoldGreyboxMesh(*assets.GetMesh(cylH), "Cylinder") ||
       !ValidateManifoldGreyboxMesh(*assets.GetMesh(archH), "Arch") )
  {
    return false;
  }

  // Verify Arch front (+Z) and back (-Z) faces have zero overlapping/missing corner triangles
  {
    const Assets::Mesh & archMesh = *assets.GetMesh(archH);
    float frontArea = 0.0f;
    float backArea  = 0.0f;
    for ( size_t i = 0u; ( i + 2u ) < archMesh._Indices.size(); i += 3u )
    {
      const Vec3 & n = archMesh._Normals[archMesh._Indices[i].y];
      const Vec3 & p0 = archMesh._Vertices[archMesh._Indices[i].x];
      const Vec3 & p1 = archMesh._Vertices[archMesh._Indices[i + 1u].x];
      const Vec3 & p2 = archMesh._Vertices[archMesh._Indices[i + 2u].x];
      const float triArea2d = 0.5f * std::fabs((p1.x - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (p1.y - p0.y));
      if ( n.z > 0.9f )
        frontArea += triArea2d;
      else if ( n.z < -0.9f )
        backArea += triArea2d;
    }

    const float archR        = 1.3f;
    const float jambH        = 3.4f - archR;
    const uint32_t totalSegs = 16u;
    const float polySemiArea = 0.5f * static_cast<float>(totalSegs) * archR * archR * std::sin(3.14159265358979323846f / static_cast<float>(totalSegs));
    const float expectedArea = ( 5.0f * 4.5f ) - ( 2.0f * archR * jambH ) - polySemiArea;

    if ( ( std::fabs(frontArea - expectedArea) > 1e-3f ) || ( std::fabs(backArea - expectedArea) > 1e-3f ) )
    {
      std::cerr << "Unit test failed: Arch front/back area mismatch (front=" << frontArea
                << ", back=" << backArea << ", expected=" << expectedArea << ")." << std::endl;
      return false;
    }
  }

  // Verify metric UV span on 4m x 6m top face of box equals 4m and 6m
  const Assets::Mesh & boxMesh = *assets.GetMesh(boxH);
  float maxDu = 0.0f;
  float maxDv = 0.0f;
  for ( const Vec2 & uv : boxMesh._UVs )
  {
    maxDu = std::max(maxDu, std::fabs(uv.x));
    maxDv = std::max(maxDv, std::fabs(uv.y));
  }
  if ( ( maxDu < 1.99f ) || ( maxDv < 2.99f ) )
  {
    std::cerr << "Unit test failed: Greybox metric UV projection scale incorrect." << std::endl;
    return false;
  }

  // Author a greybox world using GreyboxBrushComponent, serialize to disk, clear BOTH World & Assets, reload!
  World::EntityWorld world;
  const Core::EntityHandle stairsEnt = world.CreateEntity("TempleStairs");
  World::GreyboxBrushComponent & stairsBrush = world.AddComponent<World::GreyboxBrushComponent>(stairsEnt);
  stairsBrush._Shape      = World::GreyboxShapeType::Stairs;
  stairsBrush._Dimensions = Vec3(4.0f, 2.0f, 5.0f);
  stairsBrush._StepCount  = 10u;
  stairsBrush._GridColor  = Vec3(0.85f, 0.54f, 0.17f);
  Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(world, assets, stairsEnt);

  const Core::EntityHandle archEnt = world.CreateEntity("TempleArch");
  World::GreyboxBrushComponent & archBrush = world.AddComponent<World::GreyboxBrushComponent>(archEnt);
  archBrush._Shape             = World::GreyboxShapeType::Arch;
  archBrush._Dimensions        = Vec3(6.0f, 5.0f, 1.5f);
  archBrush._ArchOpeningWidth  = 3.0f;
  archBrush._ArchOpeningHeight = 3.8f;
  Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(world, assets, archEnt);

  const std::filesystem::path worldPath = std::filesystem::temp_directory_path() / "rtrt_e1_greybox_test.world.json";
  if ( !World::Serializer::SaveWorld(worldPath.string(), world, assets) )
  {
    std::cerr << "Unit test failed: SaveWorld for greybox scene failed." << std::endl;
    return false;
  }

  Assets::Registry coldAssets;
  World::EntityWorld coldWorld;
  const bool loaded = World::Serializer::LoadWorld(worldPath.string(), coldWorld, coldAssets);
  std::error_code ec;
  std::filesystem::remove(worldPath, ec);

  if ( !loaded || ( coldWorld.EntityCount() != 2u ) )
  {
    std::cerr << "Unit test failed: LoadWorld for greybox scene failed." << std::endl;
    return false;
  }

  for ( Core::EntityHandle ent : coldWorld.Tags().Handles() )
  {
    const World::RenderableComponent   * r = coldWorld.GetRenderable(ent);
    const World::GreyboxBrushComponent * b = coldWorld.GetComponent<World::GreyboxBrushComponent>(ent);
    const Physics::ColliderComponent   * c = coldWorld.GetComponent<Physics::ColliderComponent>(ent);
    if ( !r || !b || !c || !r->_Mesh.IsValid() || !r->_Material.IsValid() )
    {
      std::cerr << "Unit test failed: greybox entity missing reconstructed components on cold load." << std::endl;
      return false;
    }
    const Assets::Mesh * m = coldAssets.GetMesh(r->_Mesh);
    const Assets::Material * mat = coldAssets.GetMaterial(r->_Material);
    const Assets::Texture * tex = mat ? coldAssets.GetTexture(mat->_BaseColorTex) : nullptr;
    if ( !m || ( m->TriangleCount() == 0u ) || !tex || !tex->IsValid() )
    {
      std::cerr << "Unit test failed: greybox:// URI did not regenerate valid Mesh/Texture pixels." << std::endl;
      return false;
    }
  }

  return true;
}

// ----------------------------------------------------------------------------
// 3. TestPhysicsCharacterVirtualStairsSlopesCrouch
// ----------------------------------------------------------------------------
bool TestPhysicsCharacterVirtualStairsSlopesCrouch()
{
  Assets::Registry assets;
  World::EntityWorld world;
  Physics::PhysicsWorld physics;
  if ( !physics.Initialize(Vec3(0.0f, -22.0f, 0.0f)) )
    return false;

  auto makeBrush = [&]( const std::string & iName,
                        World::GreyboxShapeType iShape,
                        const Vec3 & iPos,
                        const Vec3 & iDims,
                        uint32_t iSteps = 8u ) -> Core::EntityHandle
  {
    const Core::EntityHandle e = world.CreateEntity(iName);
    world.GetTransform(e)->_LocalPos = iPos;
    world.MarkTransformDirty(e);
    World::GreyboxBrushComponent & b = world.AddComponent<World::GreyboxBrushComponent>(e);
    b._Shape        = iShape;
    b._Dimensions   = iDims;
    b._StepCount    = iSteps;
    b._AutoCollider = true;
    Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(world, assets, e);
    return e;
  };

  // Floor top at y = 0.0 (height 1.0 centered at y = -0.5)
  makeBrush("Floor", World::GreyboxShapeType::Box, Vec3(0.0f, -0.5f, 0.0f), Vec3(80.0f, 1.0f, 80.0f));
  // Stairs rising along +Z from z = 2.0 -> z = 6.0, y = 0.0 -> y = 2.0 (8 steps = 0.25m/step)
  makeBrush("Stairs", World::GreyboxShapeType::Stairs, Vec3(0.0f, 1.0f, 4.0f), Vec3(4.0f, 2.0f, 4.0f), 8u);
  // Top landing platform from z = 6.0 -> z = 10.0, top at y = 2.0
  makeBrush("Landing", World::GreyboxShapeType::Box, Vec3(0.0f, 1.0f, 8.0f), Vec3(4.0f, 2.0f, 4.0f));
  // Walkable 30-deg ramp at x = +8.0: length 4.0, height 2.0 (~26.6 deg < 46 deg)
  makeBrush("WalkRamp", World::GreyboxShapeType::Ramp, Vec3(8.0f, 1.0f, 4.0f), Vec3(4.0f, 2.0f, 4.0f));
  // Steep 63-deg unwalkable ramp at x = -8.0: length 2.0, height 4.0 (~63.4 deg > 46 deg)
  makeBrush("SteepRamp", World::GreyboxShapeType::Ramp, Vec3(-8.0f, 2.0f, 3.0f), Vec3(4.0f, 4.0f, 2.0f));
  // Crouch tunnel ceiling at x = +16.0, z in [2.0..6.0], bottom face at y = 1.15m (height 1.0 centered at y = 1.65)
  const Core::EntityHandle ceilingEnt = makeBrush("CrouchCeiling", World::GreyboxShapeType::Box, Vec3(16.0f, 1.65f, 4.0f), Vec3(4.0f, 1.0f, 4.0f));

  physics.SyncCollidersFromWorld(world, assets);
  if ( physics.BodyCount() != 6u )
  {
    std::cerr << "Unit test failed: SyncCollidersFromWorld expected 6 bodies, got " << physics.BodyCount() << std::endl;
    return false;
  }

  Physics::CharacterDesc cDesc;
  cDesc._Position       = Vec3(0.0f, 0.2f, 0.0f);
  cDesc._Radius         = 0.35f;
  cDesc._Height         = 1.80f;
  cDesc._MaxSlopeDeg    = 46.0f;
  cDesc._StepUpHeight   = 0.45f;
  cDesc._StepDownHeight = 0.45f;
  const Physics::CharacterId ch = physics.CreateCharacter(cDesc);
  if ( !ch.IsValid() )
    return false;

  const Vec3 gravity(0.0f, -22.0f, 0.0f);
  constexpr float kDt = 1.0f / 60.0f;
  Physics::CharacterState state;

  auto stepCharacter = [&]( const Vec3 & iHorizVel, int iTicks )
  {
    Vec3 vertVel(0.0f);
    for ( int i = 0; i < iTicks; ++i )
    {
      physics.GetCharacterState(ch, state);
      if ( state._Grounded )
        vertVel.y = 0.0f;
      else
        vertVel.y += gravity.y * kDt;
      physics.MoveCharacter(ch, Vec3(iHorizVel.x, vertVel.y, iHorizVel.z), gravity, kDt, state);
    }
  };

  // Settle on floor & climb stairs forward (+Z at 8 m/s for 1.0s -> z ~ 7.5, y ~ 2.0)
  stepCharacter(Vec3(0.0f), 15);
  if ( !state._Grounded || ( std::fabs(state._Position.y) > 0.06f ) )
  {
    std::cerr << "Unit test failed: CharacterVirtual did not ground on floor (y=" << state._Position.y << ")." << std::endl;
    return false;
  }

  stepCharacter(Vec3(0.0f, 0.0f, 8.0f), 65);
  if ( ( state._Position.y < 1.92f ) || ( state._Position.z < 6.2f ) )
  {
    std::cerr << "Unit test failed: CharacterVirtual forward stair climb failed (pos="
              << state._Position.x << "," << state._Position.y << "," << state._Position.z << ")." << std::endl;
    return false;
  }

  // Serious Sam blind backward stair climb test (reset to z=0, move +Z while "facing" -Z — omnidirectional velocity)
  physics.SetCharacterPosition(ch, Vec3(0.0f, 0.05f, 0.5f));
  stepCharacter(Vec3(0.0f, 0.0f, 10.5f), 55);
  if ( state._Position.y < 1.92f )
  {
    std::cerr << "Unit test failed: high-speed 10.5 m/s stair climb snagged (y=" << state._Position.y << ")." << std::endl;
    return false;
  }

  // Walkable 26.6-deg ramp test
  physics.SetCharacterPosition(ch, Vec3(8.0f, 0.05f, 0.5f));
  stepCharacter(Vec3(0.0f), 10);
  stepCharacter(Vec3(0.0f, 0.0f, 6.0f), 55);
  if ( !state._Grounded || ( state._Position.y < 0.8f ) )
  {
    std::cerr << "Unit test failed: CharacterVirtual walkable ramp climb failed (y=" << state._Position.y << ")." << std::endl;
    return false;
  }

  // Steep 63.4-deg unwalkable slope test (must NOT climb up to y = 2.0)
  physics.SetCharacterPosition(ch, Vec3(-8.0f, 0.05f, 0.5f));
  stepCharacter(Vec3(0.0f), 10);
  stepCharacter(Vec3(0.0f, 0.0f, 6.0f), 60);
  if ( state._Position.y > 0.65f )
  {
    std::cerr << "Unit test failed: CharacterVirtual climbed unwalkable 63-deg slope (y=" << state._Position.y << ")." << std::endl;
    return false;
  }

  // Crouch tunnel test at x = 16.0 (ceiling bottom at y = 1.15m)
  physics.SetCharacterPosition(ch, Vec3(16.0f, 0.05f, 0.5f));
  stepCharacter(Vec3(0.0f), 10);
  stepCharacter(Vec3(0.0f, 0.0f, 6.0f), 40);
  if ( state._Position.z > 2.1f )
  {
    std::cerr << "Unit test failed: standing 1.80m character passed under 1.15m ceiling." << std::endl;
    return false;
  }

  // Crouch to 1.00m -> enters tunnel cleanly -> trying to stand up at z=4.0 MUST fail safely!
  if ( !physics.SetCharacterHeight(ch, 1.00f) )
  {
    std::cerr << "Unit test failed: SetCharacterHeight(1.00f) failed in open air." << std::endl;
    return false;
  }
  stepCharacter(Vec3(0.0f, 0.0f, 6.0f), 45);
  if ( state._Position.z < 3.2f )
  {
    std::cerr << "Unit test failed: crouched 1.00m character blocked by 1.15m tunnel (z=" << state._Position.z << ")." << std::endl;
    return false;
  }
  if ( physics.SetCharacterHeight(ch, 1.80f) )
  {
    std::cerr << "Unit test failed: SetCharacterHeight(1.80f) succeeded underneath 1.15m ceiling!" << std::endl;
    return false;
  }

  // Exit tunnel past z = 6.5 -> standing back up to 1.80m MUST succeed!
  stepCharacter(Vec3(0.0f, 0.0f, 8.0f), 45);
  if ( !physics.SetCharacterHeight(ch, 1.80f) )
  {
    std::cerr << "Unit test failed: SetCharacterHeight(1.80f) failed after clearing tunnel." << std::endl;
    return false;
  }

  // Destroying a synced entity must clean up its Jolt body on SyncCollidersFromWorld
  const uint32_t bodiesBefore = physics.BodyCount();
  world.DestroyEntity(ceilingEnt);
  physics.SyncCollidersFromWorld(world, assets);
  if ( physics.BodyCount() != bodiesBefore - 1u )
  {
    std::cerr << "Unit test failed: SyncCollidersFromWorld did not remove destroyed entity's body." << std::endl;
    return false;
  }

  physics.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// 4. TestPhysicsQueryLayersSweepsAnd300Hitboxes
// ----------------------------------------------------------------------------
bool TestPhysicsQueryLayersSweepsAnd300Hitboxes()
{
  World::EntityWorld world;
  Physics::PhysicsWorld physics;
  if ( !physics.Initialize() )
    return false;

  // Shooter entity (to verify iIgnoreEntity filtering)
  const Core::EntityHandle shooterEnt = world.CreateEntity("HalShooter");
  Physics::BodyDesc shooterDesc;
  shooterDesc._MotionType = Physics::MotionType::Kinematic;
  shooterDesc._ShapeType  = Physics::ShapeType::Capsule;
  shooterDesc._Layer      = Physics::CollisionLayer::Character;
  shooterDesc._Position   = Vec3(0.0f, 1.0f, 0.0f);
  shooterDesc._Radius     = 0.35f;
  shooterDesc._HalfHeight = 0.55f;
  shooterDesc._Entity     = shooterEnt;
  physics.AddBody(shooterDesc);

  // Trigger volume right in front of shooter at z = 3.0 (must be ignored by combat raycast mask!)
  const Core::EntityHandle triggerEnt = world.CreateEntity("ArenaTrigger");
  Physics::BodyDesc trigDesc;
  trigDesc._MotionType  = Physics::MotionType::Static;
  trigDesc._ShapeType   = Physics::ShapeType::Box;
  trigDesc._Layer       = Physics::CollisionLayer::TriggerVolume;
  trigDesc._IsSensor    = true;
  trigDesc._Position    = Vec3(0.0f, 1.0f, 3.0f);
  trigDesc._HalfExtents = Vec3(4.0f, 2.0f, 0.5f);
  trigDesc._Entity      = triggerEnt;
  physics.AddBody(trigDesc);

  // Spawn 300 overlapping/clustered KinematicHitbox enemy capsules in a 15x20 horde grid starting at z = 8.0
  std::vector<Core::EntityHandle> hordeEntities;
  hordeEntities.reserve(300u);
  for ( int row = 0; row < 20; ++row )
  {
    for ( int col = 0; col < 15; ++col )
    {
      const Core::EntityHandle enemy = world.CreateEntity("Jackal");
      Physics::BodyDesc hb;
      hb._MotionType = Physics::MotionType::Kinematic;
      hb._ShapeType  = Physics::ShapeType::Capsule;
      hb._Layer      = Physics::CollisionLayer::KinematicHitbox;
      hb._Position   = Vec3(static_cast<float>(col - 7) * 0.6f, 1.0f, 8.0f + static_cast<float>(row) * 0.7f);
      hb._Radius     = 0.45f; // Intentionally overlapping neighbors to prove zero kQueryOnly contact pairs!
      hb._HalfHeight = 0.55f;
      hb._Entity     = enemy;
      physics.AddBody(hb);
      hordeEntities.push_back(enemy);
    }
  }

  // Benchmark 10 Step() ticks with 300 overlapping KinematicHitboxes
  const auto t0 = std::chrono::steady_clock::now();
  for ( int i = 0; i < 10; ++i )
    physics.Step(1.0f / 60.0f);
  const double avgStepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10.0;
  if ( avgStepMs > 4.0 )
  {
    std::cerr << "Unit test failed: 300 kQueryOnly hitboxes caused slow Step() (" << avgStepMs << " ms)." << std::endl;
    return false;
  }

  // 1. Combat Raycast from inside shooter origin (0, 1, 0) along +Z must ignore shooter AND trigger volume, hitting row 0 col 7 at z ~ 7.55
  Physics::RaycastHit hit;
  if ( !physics.Raycast(Vec3(0.0f, 1.0f, 0.0f),
                        Vec3(0.0f, 0.0f, 1.0f),
                        100.0f,
                        hit,
                        Physics::kCollisionMaskCombatQuery,
                        shooterEnt) )
  {
    std::cerr << "Unit test failed: Combat raycast missed 300-enemy horde." << std::endl;
    return false;
  }
  if ( ( hit._Entity == shooterEnt ) || ( hit._Entity == triggerEnt ) ||
       ( hit._Layer != Physics::CollisionLayer::KinematicHitbox ) ||
       ( std::fabs(hit._Distance - 7.55f) > 0.15f ) )
  {
    std::cerr << "Unit test failed: Combat raycast filtering mismatch (dist=" << hit._Distance << ")." << std::endl;
    return false;
  }

  // 2. Piercing RaycastAll down center column (x = 0) must hit all 20 lined-up enemies in ascending distance order
  std::vector<Physics::RaycastHit> allHits;
  const uint32_t pierceCount = physics.RaycastAll(
    Vec3(0.0f, 1.0f, 0.0f),
    Vec3(0.0f, 0.0f, 1.0f),
    100.0f,
    allHits,
    Physics::LayerBit(Physics::CollisionLayer::KinematicHitbox),
    shooterEnt);
  if ( pierceCount != 20u )
  {
    std::cerr << "Unit test failed: RaycastAll expected 20 pierced enemies, got " << pierceCount << std::endl;
    return false;
  }
  for ( size_t i = 1u; i < allHits.size(); ++i )
  {
    if ( allHits[i]._Distance < allHits[i - 1u]._Distance )
    {
      std::cerr << "Unit test failed: RaycastAll results not sorted by distance." << std::endl;
      return false;
    }
  }

  // 3. SweepSphere (rocket of radius 0.30m fired at x = +4.65, just outside rightmost column center x = 4.2 + 0.45 = 4.65)
  // A thin ray at x = 4.80 misses (4.80 > 4.65), whereas a 0.30m radius rocket at x = 4.80 grazes and hits!
  Physics::RaycastHit thinMiss;
  if ( physics.Raycast(Vec3(4.80f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), 30.0f, thinMiss, Physics::kCollisionMaskCombatQuery, shooterEnt) )
  {
    std::cerr << "Unit test failed: Thin ray unexpectedly hit outside capsule radius." << std::endl;
    return false;
  }
  Physics::RaycastHit thickHit;
  if ( !physics.SweepSphere(Vec3(4.80f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), 30.0f, 0.30f, thickHit, Physics::kCollisionMaskCombatQuery, shooterEnt) )
  {
    std::cerr << "Unit test failed: SweepSphere missed grazing hitbox." << std::endl;
    return false;
  }

  // 4. OverlapSphere explosion query at (0, 1, 10.0) radius 2.5m
  std::vector<Core::EntityHandle> blasted;
  const uint32_t blastCount = physics.OverlapSphere(
    Vec3(0.0f, 1.0f, 10.0f),
    2.5f,
    blasted,
    Physics::LayerBit(Physics::CollisionLayer::KinematicHitbox));
  if ( ( blastCount < 25u ) || ( blastCount > 90u ) )
  {
    std::cerr << "Unit test failed: OverlapSphere returned unexpected count: " << blastCount << std::endl;
    return false;
  }

  // 5. CollectDebugLines
  std::vector<Physics::PhysicsDebugLine> debugLines;
  physics.CollectDebugLines(debugLines);
  if ( debugLines.size() < 300u * 4u )
  {
    std::cerr << "Unit test failed: CollectDebugLines returned too few segments." << std::endl;
    return false;
  }

  physics.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// 5. TestVulkanDebugDrawPassHeadless
// ----------------------------------------------------------------------------
bool TestVulkanDebugDrawPassHeadless()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "RTRT_Phase0E1_DebugDrawTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::DeferredPipeline deferred;
  Render::DebugDrawPass debugDraw;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err) ||
       !deferred.Initialize(device, &compiler, &err, Gpu::Format::RGBA8Unorm) ||
       !debugDraw.Initialize(device, &compiler, Gpu::Format::RGBA8Unorm, &err) )
  {
    std::cerr << "Unit test failed: Vulkan DebugDraw init error: " << err << std::endl;
    return false;
  }

  Assets::Registry assets;
  World::EntityWorld world;
  Render::Extractor extractor;

  // Dark neutral occluding wall at z = 0.0 spanning [-3, 3] x [-3, 3]
  const Core::MeshHandle wallMesh = Assets::GreyboxPrimitives::GetOrCreateBox(assets, Vec3(6.0f, 6.0f, 0.4f));
  Assets::Material darkMat;
  darkMat._Name      = "DarkWall";
  darkMat._Albedo    = Vec3(0.05f, 0.05f, 0.06f);
  darkMat._Roughness = 0.9f;
  const Core::MaterialHandle darkMatH = assets.AddMaterial(std::move(darkMat), "dark_wall");

  const Core::EntityHandle wallEnt = world.CreateEntity("OccluderWall");
  World::RenderableComponent rend;
  rend._Mesh     = wallMesh;
  rend._Material = darkMatH;
  world.AddRenderable(wallEnt, rend);

  const Core::EntityHandle lightEnt = world.CreateEntity("DimLight");
  world.GetTransform(lightEnt)->_LocalPos = Vec3(0.0f, 0.0f, 5.0f);
  world.MarkTransformDirty(lightEnt);
  World::LightComponent lc;
  lc._Emission  = Vec3(2.0f);
  lc._Intensity = 1.0f;
  world.AddLight(lightEnt, lc);

  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  extractor.Extract(world, assets, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, assets, &world) )
    return false;

  const Vec3 camPos(0.0f, 0.0f, 4.0f);
  const Mat4x4 view = glm::lookAt(camPos, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, 0.1f, 50.0f);
  proj[1][1] *= -1.0f;

  Render::DeferredCameraData cam;
  cam._ViewProj        = proj * view;
  cam._InvViewProj     = glm::inverse(cam._ViewProj);
  cam._PrevViewProj    = cam._ViewProj;
  cam._CameraPos       = camPos;
  cam._Near            = 0.1f;
  cam._Far             = 50.0f;
  cam._BackgroundColor = Vec3(0.02f, 0.02f, 0.03f);
  cam._EnableSkybox    = false;

  constexpr uint32_t kW = 128u;
  constexpr uint32_t kH = 128u;

  Gpu::TextureDesc outDesc;
  outDesc._Width     = kW;
  outDesc._Height    = kH;
  outDesc._Format    = Gpu::Format::RGBA8Unorm;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  outDesc._DebugName = "DebugDrawTestOut";
  Gpu::TextureHandle outTex = device.CreateTexture(outDesc);

  const size_t byteSize = static_cast<size_t>(kW) * kH * 4u;
  Gpu::BufferDesc rbDesc;
  rbDesc._Size        = byteSize;
  rbDesc._Usage       = Gpu::BufferUsage::TransferDst;
  rbDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle rbBuf = device.CreateBuffer(rbDesc);

  // 1) Foreground bright green line at z = +2.0 (y = +0.5, upper half of image -> py ~ 42)
  debugDraw.AddLine(Vec3(-2.0f, 0.5f, 2.0f), Vec3(2.0f, 0.5f, 2.0f), Vec4(0.0f, 1.0f, 0.0f, 1.0f), 8.0f, 0.0f);
  // 2) Occluded bright red line at z = -2.0 (y = 0.0, exact center py = 64) with strict depth clip (xray = 0.0)
  debugDraw.AddLine(Vec3(-2.0f, 0.0f, -2.0f), Vec3(2.0f, 0.0f, -2.0f), Vec4(1.0f, 0.0f, 0.0f, 1.0f), 8.0f, 0.0f);
  // 3) Occluded bright blue-red/magenta line at z = -2.0 (y = -1.0, lower half) with 60% X-ray ghost opacity!
  debugDraw.AddLine(Vec3(-2.0f, -1.0f, -2.0f), Vec3(2.0f, -1.0f, -2.0f), Vec4(1.0f, 0.0f, 0.8f, 1.0f), 10.0f, 0.60f);

  Gpu::RenderGraph graph;
  graph.ImportTexture("FinalOut", outTex, Gpu::ResourceState::Undefined);
  deferred.RecordFrame(graph, gpuScene, cam, kW, kH, outTex);
  debugDraw.RecordPass(graph, cam._ViewProj, outTex, kW, kH, deferred.GetLastDepthTexture());
  graph.AddTransferPass(
    "ReadbackDebugDraw",
    { Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc) },
    [outTex, rbBuf]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyTextureToBuffer(outTex, rbBuf, 0u);
    });
  graph.Compile();

  const bool ok = device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(device, ioCmd, true);
  });

  std::vector<uint8_t> pixels(byteSize, 0u);
  if ( ok )
    device.ReadbackBuffer(rbBuf, pixels.data(), byteSize);

  graph.DestroyTransientResources(device);
  device.DestroyBuffer(rbBuf);
  device.DestroyTexture(outTex);
  debugDraw.Shutdown();
  deferred.Shutdown();
  gpuScene.Shutdown();
  compiler.Shutdown();
  device.Shutdown();

  if ( !ok )
    return false;

  // Center pixel (64, 64) had the strict-clipped red line behind the wall -> Red must remain dark (< 55)
  const size_t centerOff = ( 64u * kW + 64u ) * 4u;
  if ( pixels[centerOff + 0u] > 55u )
  {
    std::cerr << "Unit test failed: strict depth-clipped debug line leaked through wall (R="
              << static_cast<int>(pixels[centerOff + 0u]) << ")." << std::endl;
    return false;
  }

  // Scan center vertical column x = 64: upper half must hit bright unoccluded green (G > 180),
  // lower half must hit X-ray occluded magenta (R > 100 && B > 80 && R < 235).
  uint8_t maxUpperGreen = 0u;
  uint8_t maxLowerXrayR = 0u;
  uint8_t maxLowerXrayB = 0u;
  for ( uint32_t y = 8u; y < 58u; ++y )
    maxUpperGreen = std::max(maxUpperGreen, pixels[( y * kW + 64u ) * 4u + 1u]);
  for ( uint32_t y = 70u; y < 120u; ++y )
  {
    maxLowerXrayR = std::max(maxLowerXrayR, pixels[( y * kW + 64u ) * 4u + 0u]);
    maxLowerXrayB = std::max(maxLowerXrayB, pixels[( y * kW + 64u ) * 4u + 2u]);
  }

  if ( maxUpperGreen < 180u )
  {
    std::cerr << "Unit test failed: unoccluded foreground green debug line missing (maxG="
              << static_cast<int>(maxUpperGreen) << ")." << std::endl;
    return false;
  }
  if ( ( maxLowerXrayR < 90u ) || ( maxLowerXrayB < 70u ) || ( maxLowerXrayR > 240u ) )
  {
    std::cerr << "Unit test failed: X-ray occluded debug line blend out of range (R="
              << static_cast<int>(maxLowerXrayR) << ", B=" << static_cast<int>(maxLowerXrayB) << ")." << std::endl;
    return false;
  }

  return true;
}

} // namespace RTRT::Tests
