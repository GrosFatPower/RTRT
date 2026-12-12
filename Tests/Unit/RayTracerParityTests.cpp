#include "Unit/RayTracerParityTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/World/EntityWorld.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace RTRT
{
namespace Tests
{

namespace
{

struct RayParityOut
{
  uint32_t _Hit            = 0u;
  uint32_t _AnyHit         = 0u;
  uint32_t _InstanceIndex  = 0u;
  uint32_t _PrimitiveIndex = 0u;
  float    _T              = 0.0f;
  float    _BaryU          = 0.0f;
  float    _BaryV          = 0.0f;
  uint32_t _Pad            = 0u;
};
static_assert(sizeof(RayParityOut) == 32u, "RayParityOut size check");

struct ParityPushParams
{
  uint64_t _VerticesAddr = 0u;
  uint64_t _IndicesAddr  = 0u;
  uint64_t _BvhAddr      = 0u;
  uint64_t _OutputAddr   = 0u;
  uint32_t _Width        = 0u;
  uint32_t _Height       = 0u;
};
static_assert(sizeof(ParityPushParams) == 40u, "ParityPushParams size check");

} // namespace

// ----------------------------------------------------------------------------
// TestDualRayTracerHwVsComputeParity
// Dispatches the exact same Slang IRayTracer shader compiled for BOTH
// HwRayQueryTracer (VK_KHR_ray_query) and ComputeBvhTracer on the same
// GpuScene + GpuAccelStruct and asserts hit-for-hit parity across 256 rays.
// ----------------------------------------------------------------------------

bool TestDualRayTracerHwVsComputeParity()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_RayTracerParityTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err) || !accel.Initialize(device, &err) )
  {
    std::cerr << "Unit test failed: GpuScene/GpuAccelStruct init failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  Assets::Mesh quad;
  quad._Name = "Quad";
  quad._Vertices = {
    Vec3(-1.0f, -1.0f, 0.0f),
    Vec3( 1.0f, -1.0f, 0.0f),
    Vec3( 1.0f,  1.0f, 0.0f),
    Vec3(-1.0f,  1.0f, 0.0f)
  };
  quad._Normals = { Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1) };
  quad._UVs     = { Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1) };
  quad._Indices = {
    Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2),
    Vec3i(0, 0, 0), Vec3i(2, 2, 2), Vec3i(3, 3, 3)
  };
  quad.ComputeBounds();
  const Core::MeshHandle quadMesh = registry.AddMesh(std::move(quad), "quad");

  Assets::Material mat;
  mat._Name = "Default";
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "default");

  // 3 transformed quads at distinct depths, positions, and scales
  auto spawn = [&]( const char * iName, const Vec3 & iPos, const Vec3 & iScale ) {
    Core::EntityHandle e = world.CreateEntity(iName);
    world.GetTransform(e)->_LocalPos   = iPos;
    world.GetTransform(e)->_LocalScale = iScale;
    world.MarkTransformDirty(e);
    World::RenderableComponent r;
    r._Mesh = quadMesh;
    r._Material = matHandle;
    world.AddRenderable(e, r);
  };

  spawn("FrontLeft",  Vec3(-1.8f, -1.2f,  1.0f), Vec3(1.1f, 1.1f, 1.0f));
  spawn("CenterMid",  Vec3( 0.2f,  0.3f,  0.0f), Vec3(1.3f, 1.3f, 1.0f));
  spawn("BackRight",  Vec3( 2.0f,  1.5f, -2.0f), Vec3(1.2f, 1.2f, 1.0f));

  world.UpdateTransformHierarchy();
  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) || !accel.Build(gpuScene, &err) )
  {
    std::cerr << "Unit test failed: scene/accel build failed: " << err << std::endl;
    return false;
  }

  constexpr uint32_t kW = 16u;
  constexpr uint32_t kH = 16u;
  constexpr uint32_t kRayCount = kW * kH;

  // Upload GpuComputeBvhAddresses struct to a small BDA buffer
  const Render::GpuComputeBvhAddresses bvhAddrStruct = accel.GetComputeBvhAddresses();
  Gpu::BufferDesc bvhDesc;
  bvhDesc._Size        = sizeof(Render::GpuComputeBvhAddresses);
  bvhDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  bvhDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
  Gpu::BufferHandle bvhAddrBuf = device.CreateBuffer(bvhDesc, &bvhAddrStruct);

  Gpu::BufferDesc outDesc;
  outDesc._Size        = kRayCount * sizeof(RayParityOut);
  outDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferSrc;
  outDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
  Gpu::BufferHandle computeOutBuf = device.CreateBuffer(outDesc);
  Gpu::BufferHandle hwOutBuf      = device.CreateBuffer(outDesc);

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core" };

  // 1. Compile & dispatch ComputeBvhTracer variant
  const auto computeSlang = compiler.CompileFile(
    "Shaders/Slang/Core/RayTraceParityTest.slang",
    "CSMain",
    Gpu::ShaderStage::Compute,
    searchPaths,
    { { "USE_HW_RAY_QUERY", "0" } });
  if ( !computeSlang._Success )
  {
    std::cerr << "Unit test failed: ComputeBvhTracer Slang compile failed: " << computeSlang._Diagnostics << std::endl;
    return false;
  }

  Gpu::ComputePipelineDesc computePipeDesc;
  computePipeDesc._Spirv            = computeSlang._Spirv;
  computePipeDesc._EntryPoint       = "main";
  computePipeDesc._PushConstantSize = sizeof(ParityPushParams);
  computePipeDesc._UseBindlessSet   = true;
  Gpu::PipelineHandle computePipe = device.CreateComputePipeline(computePipeDesc, &err);
  if ( !computePipe.IsValid() )
  {
    std::cerr << "Unit test failed: ComputeBvhTracer pipeline failed: " << err << std::endl;
    return false;
  }

  ParityPushParams computePush;
  computePush._VerticesAddr = gpuScene.GetAddresses()._VerticesAddr;
  computePush._IndicesAddr  = gpuScene.GetAddresses()._IndicesAddr;
  computePush._BvhAddr      = device.GetBufferDeviceAddress(bvhAddrBuf);
  computePush._OutputAddr   = device.GetBufferDeviceAddress(computeOutBuf);
  computePush._Width        = kW;
  computePush._Height       = kH;

  if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    ioCmd.BindPipeline(computePipe);
    ioCmd.BindBindlessSet(computePipe, 0u);
    ioCmd.PushConstants(computePipe, &computePush, sizeof(computePush));
    ioCmd.Dispatch(kW / 8u, kH / 8u, 1u);
    ioCmd.Barrier(computeOutBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::TransferSrc);
  }) )
    return false;

  std::vector<RayParityOut> computeResults(kRayCount);
  device.ReadbackBuffer(computeOutBuf, computeResults.data(), kRayCount * sizeof(RayParityOut));

  // Verify ComputeBvhTracer hit all 3 instances AND had misses
  std::set<uint32_t> hitInstances;
  uint32_t hitCount = 0u;
  uint32_t missCount = 0u;
  for ( const RayParityOut & r : computeResults )
  {
    if ( r._Hit != r._AnyHit )
    {
      std::cerr << "Unit test failed: ComputeBvhTracer TraceClosest vs TraceAnyHit mismatch." << std::endl;
      return false;
    }
    if ( r._Hit )
    {
      ++hitCount;
      hitInstances.insert(r._InstanceIndex);
    }
    else
    {
      ++missCount;
    }
  }

  if ( ( hitInstances.size() != 3u ) || ( hitCount == 0u ) || ( missCount == 0u ) )
  {
    std::cerr << "Unit test failed: ComputeBvhTracer expected hits on all 3 instances + misses (hits="
              << hitCount << ", misses=" << missCount << ", distinctInstances=" << hitInstances.size() << ")" << std::endl;
    return false;
  }

  // 2. If GPU supports HW RayQuery, compile & dispatch HwRayQueryTracer and assert exact parity!
  if ( device.GetFeatures()._HasHardwareRayQuery && accel.HasHwTlas() )
  {
    const auto hwSlang = compiler.CompileFile(
      "Shaders/Slang/Core/RayTraceParityTest.slang",
      "CSMain",
      Gpu::ShaderStage::Compute,
      searchPaths,
      { { "USE_HW_RAY_QUERY", "1" } });
    if ( !hwSlang._Success )
    {
      std::cerr << "Unit test failed: HwRayQueryTracer Slang compile failed: " << hwSlang._Diagnostics << std::endl;
      return false;
    }

    Gpu::ComputePipelineDesc hwPipeDesc;
    hwPipeDesc._Spirv            = hwSlang._Spirv;
    hwPipeDesc._EntryPoint       = "main";
    hwPipeDesc._PushConstantSize = sizeof(ParityPushParams);
    hwPipeDesc._UseBindlessSet   = true;
    Gpu::PipelineHandle hwPipe = device.CreateComputePipeline(hwPipeDesc, &err);
    if ( !hwPipe.IsValid() )
    {
      std::cerr << "Unit test failed: HwRayQueryTracer pipeline failed: " << err << std::endl;
      return false;
    }

    ParityPushParams hwPush = computePush;
    hwPush._OutputAddr = device.GetBufferDeviceAddress(hwOutBuf);

    if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(hwPipe);
      ioCmd.BindBindlessSet(hwPipe, 0u);
      ioCmd.PushConstants(hwPipe, &hwPush, sizeof(hwPush));
      ioCmd.Dispatch(kW / 8u, kH / 8u, 1u);
      ioCmd.Barrier(hwOutBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::TransferSrc);
    }) )
      return false;

    std::vector<RayParityOut> hwResults(kRayCount);
    device.ReadbackBuffer(hwOutBuf, hwResults.data(), kRayCount * sizeof(RayParityOut));

    for ( uint32_t i = 0u; i < kRayCount; ++i )
    {
      const RayParityOut & c = computeResults[i];
      const RayParityOut & h = hwResults[i];

      if ( ( c._Hit != h._Hit ) || ( c._AnyHit != h._AnyHit ) )
      {
        std::cerr << "Unit test failed: HW vs Compute hit mismatch at ray " << i << std::endl;
        return false;
      }

      if ( c._Hit )
      {
        const bool sameInst = ( c._InstanceIndex == h._InstanceIndex );
        const bool sameT    = ( std::abs(c._T - h._T) <= 1e-4f );
        const bool samePrim = ( c._PrimitiveIndex == h._PrimitiveIndex );
        const bool sameBary = ( std::abs(c._BaryU - h._BaryU) <= 1e-4f )
                           && ( std::abs(c._BaryV - h._BaryV) <= 1e-4f );
        const bool onSharedEdge =
          ( c._BaryU <= 1e-4f ) || ( c._BaryV <= 1e-4f ) || ( ( 1.0f - c._BaryU - c._BaryV ) <= 1e-4f ) ||
          ( h._BaryU <= 1e-4f ) || ( h._BaryV <= 1e-4f ) || ( ( 1.0f - h._BaryU - h._BaryV ) <= 1e-4f );

        if ( !sameInst || !sameT || ( !samePrim && !onSharedEdge ) || ( samePrim && !sameBary ) )
        {
          std::cerr << "Unit test failed: HW vs Compute hit data mismatch at ray " << i
                    << " (inst " << h._InstanceIndex << " vs " << c._InstanceIndex
                    << ", prim " << h._PrimitiveIndex << " vs " << c._PrimitiveIndex
                    << ", t " << h._T << " vs " << c._T
                    << ", bary (" << h._BaryU << "," << h._BaryV << ") vs (" << c._BaryU << "," << c._BaryV << "))" << std::endl;
          return false;
        }
      }
    }

    device.DestroyPipeline(hwPipe);
    std::cout << "Dual-RT Parity Verified: 256/256 rays matched (HwRayQueryTracer == ComputeBvhTracer, "
              << hitCount << " hits across 3 instances, " << missCount << " misses)" << std::endl;
  }

  device.DestroyPipeline(computePipe);
  device.DestroyBuffer(hwOutBuf);
  device.DestroyBuffer(computeOutBuf);
  device.DestroyBuffer(bvhAddrBuf);
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
