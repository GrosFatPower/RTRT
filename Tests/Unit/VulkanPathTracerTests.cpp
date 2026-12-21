#include "Unit/VulkanPathTracerTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/PathTracerPipeline.h"
#include "RTRT/World/EntityWorld.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT
{
namespace Tests
{

namespace
{

bool BuildPathTracerTestScene(
  Assets::Registry &   ioRegistry,
  World::EntityWorld & ioWorld,
  Render::Extractor &  ioExtractor,
  Render::GpuScene &   ioGpuScene,
  Render::GpuAccelStruct & ioAccel )
{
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
  const Core::MeshHandle quadMesh = ioRegistry.AddMesh(std::move(quad), "pt_quad");

  Assets::Material wallMat;
  wallMat._Name      = "WhiteWall";
  wallMat._Albedo    = Vec3(0.8f, 0.75f, 0.7f);
  wallMat._Roughness = 0.8f;
  const Core::MaterialHandle wallMatH = ioRegistry.AddMaterial(std::move(wallMat), "pt_wall");

  Assets::Material blockerMat;
  blockerMat._Name      = "RedBlocker";
  blockerMat._Albedo    = Vec3(0.85f, 0.15f, 0.1f);
  blockerMat._Roughness = 0.5f;
  const Core::MaterialHandle blockerMatH = ioRegistry.AddMaterial(std::move(blockerMat), "pt_blocker");

  // Back wall receiving light & shadow
  Core::EntityHandle wall = ioWorld.CreateEntity("BackWall");
  ioWorld.GetTransform(wall)->_LocalPos   = Vec3(0.0f, 0.0f, -1.0f);
  ioWorld.GetTransform(wall)->_LocalScale = Vec3(2.5f, 2.5f, 1.0f);
  ioWorld.MarkTransformDirty(wall);
  World::RenderableComponent rWall;
  rWall._Mesh     = quadMesh;
  rWall._Material = wallMatH;
  ioWorld.AddRenderable(wall, rWall);

  // Small red occluder casting a shadow on the wall
  Core::EntityHandle blocker = ioWorld.CreateEntity("Blocker");
  ioWorld.GetTransform(blocker)->_LocalPos   = Vec3(-0.35f, 0.0f, 0.3f);
  ioWorld.GetTransform(blocker)->_LocalScale = Vec3(0.45f, 0.45f, 1.0f);
  ioWorld.MarkTransformDirty(blocker);
  World::RenderableComponent rBlock;
  rBlock._Mesh     = quadMesh;
  rBlock._Material = blockerMatH;
  ioWorld.AddRenderable(blocker, rBlock);

  // Key light
  Core::EntityHandle lightEnt = ioWorld.CreateEntity("KeyLight");
  ioWorld.GetTransform(lightEnt)->_LocalPos = Vec3(0.5f, 0.8f, 2.5f);
  ioWorld.MarkTransformDirty(lightEnt);
  World::LightComponent lc;
  lc._Emission  = Vec3(20.0f, 19.0f, 17.0f);
  lc._Intensity = 1.0f;
  ioWorld.AddLight(lightEnt, lc);

  ioWorld.UpdateTransformHierarchy();
  Render::FramePacket pkt;
  ioExtractor.Extract(ioWorld, ioRegistry, pkt);
  return ioGpuScene.SyncFromFramePacket(pkt, ioRegistry, &ioWorld) && ioAccel.Build(ioGpuScene);
}

} // namespace

// ----------------------------------------------------------------------------
// TestVulkanPathTracerDualRtParity
// ----------------------------------------------------------------------------

bool TestVulkanPathTracerDualRtParity()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_PathTracerParityTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::PathTracerPipeline pt;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err)
    || !accel.Initialize(device, &err)
    || !pt.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: PathTracer init failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildPathTracerTestScene(registry, world, extractor, gpuScene, accel) )
    return false;

  Render::PathTracerCameraData cam;
  cam._CameraPos       = Vec3(0.0f, 0.0f, 3.0f);
  cam._CameraForward   = Vec3(0.0f, 0.0f, -1.0f);
  cam._CameraRight     = Vec3(1.0f, 0.0f, 0.0f);
  cam._CameraUp        = Vec3(0.0f, 1.0f, 0.0f);
  cam._FovYDegrees     = 60.0f;
  cam._BackgroundColor = Vec3(0.04f, 0.06f, 0.12f);

  constexpr uint32_t kW = 32u;
  constexpr uint32_t kH = 32u;
  constexpr uint32_t kFrames = 8u;

  Render::PathTracerSettings computeSettings;
  computeSettings._Backend         = Render::RayTraceBackend::ComputeBvh;
  computeSettings._MaxBounces      = 3u;
  computeSettings._SamplesPerFrame = 2u;

  std::vector<float> computeHdr;
  std::vector<uint8_t> computeSrgb;
  if ( !pt.RenderToCpuImage(gpuScene, accel, cam, computeSettings, kW, kH, kFrames, computeHdr, &computeSrgb) )
    return false;

  // Verify non-black finite output
  double meanLum = 0.0;
  for ( size_t i = 0; i < kW * kH; ++i )
  {
    const float r = computeHdr[i * 4u + 0u];
    const float g = computeHdr[i * 4u + 1u];
    const float b = computeHdr[i * 4u + 2u];
    if ( !std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) )
    {
      std::cerr << "Unit test failed: non-finite radiance in ComputeBvh PathTracer." << std::endl;
      return false;
    }
    meanLum += (r + g + b) / 3.0;
  }
  meanLum /= static_cast<double>(kW * kH);
  if ( meanLum < 0.05 )
  {
    std::cerr << "Unit test failed: PathTracer output too dark (meanLum=" << meanLum << ")" << std::endl;
    return false;
  }

  // Compare against HardwareRayQuery when supported
  if ( pt.HasHardwareRayQueryPipeline() && accel.HasHwTlas() )
  {
    Render::PathTracerSettings hwSettings = computeSettings;
    hwSettings._Backend = Render::RayTraceBackend::HardwareRayQuery;

    std::vector<float> hwHdr;
    if ( !pt.RenderToCpuImage(gpuScene, accel, cam, hwSettings, kW, kH, kFrames, hwHdr) )
      return false;

    double absDiffSum = 0.0;
    for ( size_t i = 0; i < kW * kH * 4u; ++i )
      absDiffSum += std::abs(static_cast<double>(computeHdr[i]) - static_cast<double>(hwHdr[i]));
    const double mae = absDiffSum / static_cast<double>(kW * kH * 4u);

    std::cout << "PathTracer Dual-RT Parity (16 spp, 32x32): MAE=" << mae << " (meanLum=" << meanLum << ")" << std::endl;
    if ( mae > 5e-3 )
    {
      std::cerr << "Unit test failed: PathTracer HW RT vs Compute BVH MAE too high: " << mae << std::endl;
      return false;
    }
  }

  pt.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanPathTracerOidnDenoise
// ----------------------------------------------------------------------------

bool TestVulkanPathTracerOidnDenoise()
{
  if ( !Render::OidnDenoiser::IsAvailable() )
    return true;

  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_PathTracerOidnTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::PathTracerPipeline pt;
  if ( !gpuScene.Initialize(device, &compiler) || !accel.Initialize(device) || !pt.Initialize(device, &compiler) )
    return false;

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildPathTracerTestScene(registry, world, extractor, gpuScene, accel) )
    return false;

  Render::PathTracerCameraData cam;
  cam._CameraPos       = Vec3(0.0f, 0.0f, 3.0f);
  cam._CameraForward   = Vec3(0.0f, 0.0f, -1.0f);
  cam._CameraRight     = Vec3(1.0f, 0.0f, 0.0f);
  cam._CameraUp        = Vec3(0.0f, 1.0f, 0.0f);
  cam._FovYDegrees     = 60.0f;

  Render::PathTracerSettings settings;
  settings._Backend         = Render::RayTraceBackend::Auto;
  settings._MaxBounces      = 3u;
  settings._SamplesPerFrame = 2u;
  settings._EnableOidn      = true;

  constexpr uint32_t kW = 32u;
  constexpr uint32_t kH = 32u;
  std::vector<float> denoisedHdr;
  std::vector<uint8_t> denoisedSrgb;
  if ( !pt.RenderToCpuImage(gpuScene, accel, cam, settings, kW, kH, 2u, denoisedHdr, &denoisedSrgb) )
  {
    std::cerr << "Unit test failed: PathTracer + OIDN render failed." << std::endl;
    return false;
  }

  double meanLum = 0.0;
  for ( size_t i = 0; i < kW * kH; ++i )
  {
    const float r = denoisedHdr[i * 4u + 0u];
    const float g = denoisedHdr[i * 4u + 1u];
    const float b = denoisedHdr[i * 4u + 2u];
    if ( !std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) )
      return false;
    meanLum += (r + g + b) / 3.0;
  }
  meanLum /= static_cast<double>(kW * kH);
  if ( meanLum < 0.05 )
    return false;

  pt.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

bool TestVulkanPathTracerTemporalReprojection()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "RTRT_PathTracerTemporalReprojTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::PathTracerPipeline pt;
  if ( !gpuScene.Initialize(device, &compiler) || !accel.Initialize(device) || !pt.Initialize(device, &compiler) )
    return false;

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildPathTracerTestScene(registry, world, extractor, gpuScene, accel) )
    return false;

  Render::PathTracerCameraData cam;
  cam._CameraPos     = Vec3(0.0f, 0.0f, 3.0f);
  cam._CameraForward = Vec3(0.0f, 0.0f, -1.0f);
  cam._CameraRight   = Vec3(1.0f, 0.0f, 0.0f);
  cam._CameraUp      = Vec3(0.0f, 1.0f, 0.0f);
  cam._FovYDegrees   = 60.0f;

  Render::PathTracerSettings settings;
  settings._Backend              = Render::RayTraceBackend::Auto;
  settings._MaxBounces           = 2u;
  settings._SamplesPerFrame      = 1u;
  settings._TemporalReprojection = true;
  settings._TemporalMaxHistory   = 8u;

  constexpr uint32_t kW = 64u;
  constexpr uint32_t kH = 64u;

  auto runOneFrame = [&]( const Render::PathTracerCameraData & iCam ) -> bool
  {
    Gpu::RenderGraph graph;
    if ( !pt.RecordFrame(graph, gpuScene, accel, iCam, settings, kW, kH) )
      return false;
    graph.AddTransferPass(
      "PrepareReadback",
      { Gpu::PassResourceAccess::ReadBuffer(pt.GetAccumRadianceBuffer(), Gpu::ResourceState::TransferSrc) },
      []( Gpu::CommandList & ) {});
    graph.Compile();
    return device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
      graph.Execute(device, ioCmd, false);
    });
  };

  // Frame 0: initial camera
  if ( !runOneFrame(cam) )
    return false;

  // Frame 1: translate camera horizontally -> should reproject overlapping pixels
  cam._CameraPos.x += 0.15f;
  if ( !runOneFrame(cam) )
    return false;

  const size_t pixelCount = static_cast<size_t>(kW) * static_cast<size_t>(kH);
  std::vector<float> buf(pixelCount * 4u, 0.0f);
  if ( !device.ReadbackBuffer(pt.GetAccumRadianceBuffer(), buf.data(), buf.size() * sizeof(float)) )
    return false;

  size_t reprojectedCount = 0u;
  for ( size_t i = 0u; i < pixelCount; ++i )
  {
    if ( !std::isfinite(buf[i * 4u + 0u]) || !std::isfinite(buf[i * 4u + 1u]) || !std::isfinite(buf[i * 4u + 2u]) || !std::isfinite(buf[i * 4u + 3u]) )
    {
      std::cerr << "Unit test failed: non-finite value in reprojected PathTracer buffer." << std::endl;
      return false;
    }
    if ( buf[i * 4u + 3u] > 1.5f )
      ++reprojectedCount;
  }

  if ( reprojectedCount < ( pixelCount / 4u ) )
  {
    std::cerr << "Unit test failed: expected >= 25% reprojected pixels after camera shift, got "
              << reprojectedCount << " / " << pixelCount << std::endl;
    return false;
  }

  // Frame 2: static camera -> history should grow further (> 2.5)
  if ( !runOneFrame(cam) )
    return false;

  if ( !device.ReadbackBuffer(pt.GetAccumRadianceBuffer(), buf.data(), buf.size() * sizeof(float)) )
    return false;

  size_t convergedCount = 0u;
  for ( size_t i = 0u; i < pixelCount; ++i )
  {
    if ( buf[i * 4u + 3u] > 2.5f )
      ++convergedCount;
  }

  if ( convergedCount < ( pixelCount / 4u ) )
  {
    std::cerr << "Unit test failed: expected static history growth (> 2.5), got "
              << convergedCount << " / " << pixelCount << std::endl;
    return false;
  }

  pt.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
