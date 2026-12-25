#include "Unit/PhysicsWorldTests.h"

#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/World/EntityWorld.h>

#include <cmath>
#include <iostream>
#include <vector>

namespace RTRT::Tests
{

using namespace RTRT::Core;
using namespace RTRT::Physics;
using namespace RTRT::World;

// ----------------------------------------------------------------------------
// TestPhysicsBoxDropAndSync
// ----------------------------------------------------------------------------
bool TestPhysicsBoxDropAndSync()
{
  EntityWorld world;
  PhysicsWorld physics;
  if ( !physics.Initialize(Vec3(0.0f, -9.81f, 0.0f)) )
  {
    std::cerr << "Unit test failed: PhysicsWorld::Initialize failed." << std::endl;
    return false;
  }

  // Static floor: top surface at y = 0.0
  BodyDesc floorDesc;
  floorDesc._MotionType  = MotionType::Static;
  floorDesc._ShapeType   = ShapeType::Box;
  floorDesc._Position    = Vec3(0.0f, -1.0f, 0.0f);
  floorDesc._HalfExtents = Vec3(50.0f, 1.0f, 50.0f);
  const BodyId floorBody = physics.AddBody(floorDesc);

  // Dynamic crate linked to an EntityHandle, dropped from y = 5.0
  const EntityHandle crateEntity = world.CreateEntity("Crate");
  BodyDesc crateDesc;
  crateDesc._MotionType  = MotionType::Dynamic;
  crateDesc._ShapeType   = ShapeType::Box;
  crateDesc._Position    = Vec3(0.0f, 5.0f, 0.0f);
  crateDesc._HalfExtents = Vec3(0.5f, 0.5f, 0.5f);
  crateDesc._Entity      = crateEntity;
  const BodyId crateBody = physics.AddBody(crateDesc);

  if ( !floorBody.IsValid() || !crateBody.IsValid() || ( physics.BodyCount() != 2u ) )
  {
    std::cerr << "Unit test failed: AddBody failed." << std::endl;
    return false;
  }

  // Simulate 2 seconds at 60 Hz
  for ( int i = 0; i < 120; ++i )
    physics.Step(1.0f / 60.0f);

  physics.SyncToEntityWorld(world);
  world.UpdateTransformHierarchy();

  const TransformComponent * tr = world.GetTransform(crateEntity);
  if ( !tr || ( std::fabs(tr->_LocalPos.y - 0.5f) > 0.08f ) )
  {
    std::cerr << "Unit test failed: dropped crate did not rest on floor (y="
              << ( tr ? tr->_LocalPos.y : -999.f ) << ")." << std::endl;
    return false;
  }

  physics.RemoveBody(crateBody);
  if ( physics.BodyCount() != 1u )
  {
    std::cerr << "Unit test failed: RemoveBody did not decrement BodyCount." << std::endl;
    return false;
  }

  physics.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestPhysicsRaycast
// ----------------------------------------------------------------------------
bool TestPhysicsRaycast()
{
  EntityWorld world;
  PhysicsWorld physics;
  if ( !physics.Initialize() )
    return false;

  const EntityHandle wallEntity = world.CreateEntity("TargetWall");
  BodyDesc wallDesc;
  wallDesc._MotionType  = MotionType::Static;
  wallDesc._ShapeType   = ShapeType::Box;
  wallDesc._Position    = Vec3(0.0f, 0.0f, 10.0f);
  wallDesc._HalfExtents = Vec3(5.0f, 5.0f, 1.0f); // Front face at z = 9.0
  wallDesc._Entity      = wallEntity;
  physics.AddBody(wallDesc);

  RaycastHit hit;
  if ( !physics.Raycast(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), 50.0f, hit) )
  {
    std::cerr << "Unit test failed: PhysicsWorld::Raycast missed target wall." << std::endl;
    return false;
  }

  if ( !hit._Hit || ( hit._Entity != wallEntity ) ||
       ( std::fabs(hit._Distance - 9.0f) > 0.05f ) ||
       ( hit._Normal.z > -0.95f ) )
  {
    std::cerr << "Unit test failed: PhysicsWorld::Raycast hit data mismatch." << std::endl;
    return false;
  }

  // Opposite direction must miss.
  RaycastHit miss;
  if ( physics.Raycast(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f), 50.0f, miss) || miss._Hit )
  {
    std::cerr << "Unit test failed: PhysicsWorld::Raycast unexpectedly hit behind origin." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestPhysicsHeightField
// ----------------------------------------------------------------------------
bool TestPhysicsHeightField()
{
  EntityWorld world;
  PhysicsWorld physics;
  if ( !physics.Initialize() )
    return false;

  // Flat 8x8 heightfield at y = 2.0
  constexpr uint32_t kSamples = 8u;
  std::vector<float> heights(kSamples * kSamples, 2.0f);
  const EntityHandle terrainEntity = world.CreateEntity("Terrain");
  const BodyId terrainBody = physics.AddHeightField(Vec3(-4.0f, 0.0f, -4.0f), Vec3(1.0f, 1.0f, 1.0f), heights, kSamples, terrainEntity);
  if ( !terrainBody.IsValid() )
  {
    std::cerr << "Unit test failed: PhysicsWorld::AddHeightField failed." << std::endl;
    return false;
  }

  RaycastHit hit;
  if ( !physics.Raycast(Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 20.0f, hit) )
  {
    std::cerr << "Unit test failed: Raycast missed HeightField." << std::endl;
    return false;
  }
  if ( ( hit._Entity != terrainEntity ) || ( std::fabs(hit._Position.y - 2.0f) > 0.05f ) )
  {
    std::cerr << "Unit test failed: HeightField raycast height mismatch (y=" << hit._Position.y << ")." << std::endl;
    return false;
  }

  return true;
}

} // namespace RTRT::Tests
