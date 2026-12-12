#include "Unit/GpuAccelStructTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/World/EntityWorld.h"

#include <cmath>
#include <iostream>
#include <string>

namespace RTRT
{
namespace Tests
{

namespace
{

Assets::Mesh MakeUnitQuad( const std::string & iName )
{
  Assets::Mesh m;
  m._Name = iName;
  m._Vertices = {
    Vec3(-0.5f, -0.5f, 0.0f),
    Vec3( 0.5f, -0.5f, 0.0f),
    Vec3( 0.5f,  0.5f, 0.0f),
    Vec3(-0.5f,  0.5f, 0.0f)
  };
  m._Normals = { Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1) };
  m._UVs     = { Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1) };
  m._Indices = {
    Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2),
    Vec3i(0, 0, 0), Vec3i(2, 2, 2), Vec3i(3, 3, 3)
  };
  m.ComputeBounds();
  return m;
}

Assets::Mesh MakeUnitTriangle( const std::string & iName )
{
  Assets::Mesh m;
  m._Name = iName;
  m._Vertices = { Vec3(0.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  m._Normals  = { Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1) };
  m._UVs      = { Vec2(0, 0), Vec2(1, 0), Vec2(0, 1) };
  m._Indices  = { Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2) };
  m.ComputeBounds();
  return m;
}

} // namespace

// ----------------------------------------------------------------------------
// TestGpuAccelStructDualBuild
// ----------------------------------------------------------------------------

bool TestGpuAccelStructDualBuild()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_AccelStructTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  std::string err;
  if ( !gpuScene.Initialize(device, nullptr, &err) || !accel.Initialize(device, &err) )
  {
    std::cerr << "Unit test failed: init error: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  const Core::MeshHandle quadMesh = registry.AddMesh(MakeUnitQuad("Quad"), "quad");
  const Core::MeshHandle triMesh  = registry.AddMesh(MakeUnitTriangle("Tri"), "tri");
  Assets::Material mat;
  mat._Name = "Default";
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "default");

  auto spawn = [&]( const char * iName, Core::MeshHandle iMesh, const Vec3 & iPos ) {
    Core::EntityHandle e = world.CreateEntity(iName);
    world.GetTransform(e)->_LocalPos = iPos;
    world.MarkTransformDirty(e);
    World::RenderableComponent r;
    r._Mesh = iMesh;
    r._Material = matHandle;
    world.AddRenderable(e, r);
    return e;
  };

  spawn("InstA", quadMesh, Vec3(-5.0f, 0.0f, 0.0f));
  spawn("InstB", quadMesh, Vec3( 0.0f, 0.0f, 0.0f));
  spawn("InstC", triMesh,  Vec3( 7.0f, 2.0f, 0.0f));

  world.UpdateTransformHierarchy();
  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
    return false;

  if ( !accel.Build(gpuScene, &err) )
  {
    std::cerr << "Unit test failed: GpuAccelStruct::Build failed: " << err << std::endl;
    return false;
  }

  // 1. Verify Compute BVH SSBOs + BDA + TLAS root bounds
  const Render::GpuComputeBvhAddresses & bvhAddr = accel.GetComputeBvhAddresses();
  if ( ( bvhAddr._TlasNodesAddr == 0u ) || ( bvhAddr._TlasInstIndicesAddr == 0u )
    || ( bvhAddr._BvhInstancesAddr == 0u ) || ( bvhAddr._BlasNodesAddr == 0u )
    || ( bvhAddr._BlasTriIndicesAddr == 0u )
    || ( bvhAddr._BvhInstanceCount != 3u )
    || ( accel.GetComputeBlasNodeCount() < 2u )
    || ( accel.GetComputeTlasNodeCount() < 3u ) )
  {
    std::cerr << "Unit test failed: Compute BVH addresses or node counts invalid." << std::endl;
    return false;
  }

  Render::GpuBvhNode tlasRoot;
  if ( !device.ReadbackBuffer(accel.GetTlasNodesBuffer(), &tlasRoot, sizeof(tlasRoot)) )
    return false;

  if ( ( std::abs(tlasRoot._Min[0] - (-5.5f)) > 1e-3f )
    || ( std::abs(tlasRoot._Max[0] - 8.0f) > 1e-3f )
    || ( std::abs(tlasRoot._Max[1] - 3.0f) > 1e-3f ) )
  {
    std::cerr << "Unit test failed: Compute TLAS root AABB mismatch: minX=" << tlasRoot._Min[0]
              << " maxX=" << tlasRoot._Max[0] << " maxY=" << tlasRoot._Max[1] << std::endl;
    return false;
  }

  // 2. Verify Vulkan HW RT BLAS/TLAS when supported by GPU
  if ( device.GetFeatures()._HasAccelerationStructure )
  {
    if ( !accel.HasHwTlas() || ( accel.GetHwBlasCount() != 2u ) || ( accel.GetHwTlasDeviceAddress() == 0u ) )
    {
      std::cerr << "Unit test failed: Vulkan HW BLAS/TLAS invalid on RT-capable GPU." << std::endl;
      return false;
    }
  }

  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestGpuAccelStructTlasUpdate
// ----------------------------------------------------------------------------

bool TestGpuAccelStructTlasUpdate()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_AccelStructUpdateTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  if ( !gpuScene.Initialize(device) || !accel.Initialize(device) )
    return false;

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  const Core::MeshHandle quadMesh = registry.AddMesh(MakeUnitQuad("Quad"), "quad");
  Assets::Material mat;
  mat._Name = "Default";
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "default");

  const Core::EntityHandle e1 = world.CreateEntity("Static");
  World::RenderableComponent r1;
  r1._Mesh = quadMesh;
  r1._Material = matHandle;
  world.AddRenderable(e1, r1);

  const Core::EntityHandle e2 = world.CreateEntity("Moving");
  world.GetTransform(e2)->_LocalPos = Vec3(5.0f, 0.0f, 0.0f);
  world.MarkTransformDirty(e2);
  World::RenderableComponent r2;
  r2._Mesh = quadMesh;
  r2._Material = matHandle;
  world.AddRenderable(e2, r2);

  // Frame 1: Full build
  world.UpdateTransformHierarchy();
  Render::FramePacket pkt1;
  extractor.Extract(world, registry, pkt1);
  if ( !gpuScene.SyncFromFramePacket(pkt1, registry, &world) || !accel.Build(gpuScene) )
    return false;

  // Frame 2: Move e2 to x = 20 and run fast UpdateTlas
  world.GetTransform(e2)->_LocalPos = Vec3(20.0f, 0.0f, 0.0f);
  world.MarkTransformDirty(e2);
  world.UpdateTransformHierarchy();
  Render::FramePacket pkt2;
  extractor.Extract(world, registry, pkt2);
  if ( !gpuScene.SyncFromFramePacket(pkt2, registry, &world) || !accel.UpdateTlas(gpuScene) )
    return false;

  Render::GpuBvhNode tlasRoot;
  if ( !device.ReadbackBuffer(accel.GetTlasNodesBuffer(), &tlasRoot, sizeof(tlasRoot)) )
    return false;

  if ( std::abs(tlasRoot._Max[0] - 20.5f) > 1e-3f )
  {
    std::cerr << "Unit test failed: TLAS update did not expand maxX to 20.5 (got " << tlasRoot._Max[0] << ")" << std::endl;
    return false;
  }

  if ( device.GetFeatures()._HasAccelerationStructure && !accel.HasHwTlas() )
    return false;

  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
