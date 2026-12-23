#include "Unit/VulkanPathTracerTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/DlssUpscaler.h"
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
  ioWorld.SnapshotPreviousTransforms();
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

bool TestVulkanDlssSrAndRr()
{
  Gpu::DeviceCreateInfo ci;
  ci._Headless         = true;
  ci._EnableValidation = false;
  ci._EnableDlss       = true;
  ci._AppName          = "RTRT_Unit_DlssSrAndRr";

  Gpu::Device device;
  if ( !device.Initialize(ci) )
  {
    std::cout << "  [SKIP] Vulkan 1.3 device not available." << std::endl;
    return true;
  }

  if ( !device.GetFeatures()._HasDlssSr )
  {
    std::cout << "  [SKIP] NVIDIA DLSS-SR not supported on this GPU/environment." << std::endl;
    device.Shutdown();
    return true;
  }

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
  {
    std::cerr << "Unit test failed: SlangCompiler::Initialize for DLSS test." << std::endl;
    device.Shutdown();
    return false;
  }
  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  if ( !gpuScene.Initialize(device, &compiler) || !accel.Initialize(device) )
  {
    std::cerr << "Unit test failed: GpuScene/GpuAccelStruct init for DLSS test." << std::endl;
    accel.Shutdown();
    gpuScene.Shutdown();
    device.Shutdown();
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildPathTracerTestScene(registry, world, extractor, gpuScene, accel) )
  {
    accel.Shutdown();
    gpuScene.Shutdown();
    device.Shutdown();
    return false;
  }

  Render::DlssUpscaler dlss;
  if ( !dlss.Initialize(device, 0u) || !dlss.IsDlssSrSupported() )
  {
    std::cerr << "Unit test failed: DlssUpscaler::Initialize failed despite _HasDlssSr." << std::endl;
    accel.Shutdown();
    gpuScene.Shutdown();
    device.Shutdown();
    return false;
  }

  const uint32_t dispW = 640u;
  const uint32_t dispH = 360u;

  const Render::DlssOptimalSettings optSr = dlss.QueryOptimalSettings(dispW, dispH, DlssMode::Quality, false);
  if ( ( optSr._RenderWidth == 0u ) || ( optSr._RenderHeight == 0u ) ||
       ( optSr._RenderWidth >= dispW ) || ( optSr._RenderHeight >= dispH ) )
  {
    std::cerr << "Unit test failed: unexpected DLSS-SR Quality optimal resolution "
              << optSr._RenderWidth << "x" << optSr._RenderHeight << std::endl;
    dlss.Shutdown();
    accel.Shutdown();
    gpuScene.Shutdown();
    device.Shutdown();
    return false;
  }

  // 1) Test Deferred + DLSS-SR for 3 frames
  {
    Render::DeferredPipeline deferred;
    if ( !deferred.Initialize(device, &compiler, nullptr, Gpu::Format::RGBA8Unorm) )
    {
      std::cerr << "Unit test failed: DeferredPipeline::Initialize for DLSS-SR." << std::endl;
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }

    Gpu::TextureDesc outDesc;
    outDesc._Width     = dispW;
    outDesc._Height    = dispH;
    outDesc._Format    = Gpu::Format::RGBA8Unorm;
    outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
    outDesc._DebugName = "DlssSrTestOut";
    Gpu::TextureHandle outTex = device.CreateTexture(outDesc);

    Gpu::BufferDesc rbDesc;
    rbDesc._Size        = static_cast<uint64_t>(dispW) * static_cast<uint64_t>(dispH) * 4u;
    rbDesc._Usage       = Gpu::BufferUsage::TransferDst;
    rbDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
    Gpu::BufferHandle rbBuf = device.CreateBuffer(rbDesc);

    const float aspect = static_cast<float>(dispW) / static_cast<float>(dispH);
    const float fovRad = MathUtil::ToRadians(60.0f);
    const float zNear  = 0.1f;
    const float zFar   = 100.0f;
    Mat4x4 view = glm::lookAt(Vec3(0.0f, 0.35f, 2.2f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
    Mat4x4 proj = glm::perspectiveRH_ZO(fovRad, aspect, zNear, zFar);
    proj[1][1] *= -1.0f;
    const Mat4x4 unjitVP = proj * view;

    for ( uint32_t f = 0u; f < 3u; ++f )
    {
      const Vec2 jitterPx = Render::DlssUpscaler::ComputeHaltonJitter(f, optSr._RenderWidth, dispW);
      Mat4x4 jitProj = proj;
      jitProj[2][0] += ( 2.0f * jitterPx.x ) / static_cast<float>(optSr._RenderWidth);
      jitProj[2][1] += ( 2.0f * jitterPx.y ) / static_cast<float>(optSr._RenderHeight);

      Render::DeferredCameraData cam;
      cam._ViewProj           = jitProj * view;
      cam._InvViewProj        = glm::inverse(cam._ViewProj);
      cam._PrevViewProj       = unjitVP;
      cam._UnjitteredViewProj = unjitVP;
      cam._ViewMatrix         = view;
      cam._ProjMatrix         = proj;
      cam._CameraPos          = Vec3(0.0f, 0.35f, 2.2f);
      cam._CameraRight        = Vec3(1.0f, 0.0f, 0.0f);
      cam._CameraUp           = Vec3(0.0f, 1.0f, 0.0f);
      cam._CameraForward      = glm::normalize(Vec3(0.0f, -0.35f, -2.2f));
      cam._Near               = zNear;
      cam._Far                = zFar;
      cam._FovYRadians        = fovRad;
      cam._JitterOffsetPixels = jitterPx;

      Render::DeferredHybridSettings hybrid;
      hybrid._FrameIndex = f;

      Gpu::RenderGraph graph;
      deferred.RecordFrame(
        graph, gpuScene, cam, optSr._RenderWidth, optSr._RenderHeight,
        outTex, &accel, &hybrid, dispW, dispH, &dlss, DlssMode::Quality, ( f == 0u ));

      if ( f == 2u )
      {
        graph.AddTransferPass(
          "DlssSr_Readback",
          {
            Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc),
            Gpu::PassResourceAccess::WriteBuffer(rbBuf, Gpu::ResourceState::TransferDst)
          },
          [outTex, rbBuf]( Gpu::CommandList & ioCmd ) {
            ioCmd.CopyTextureToBuffer(outTex, rbBuf, 0u);
          });
      }

      graph.Compile();
      if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
             graph.Execute(device, ioCmd, false);
           }) )
        return false;
    }

    std::vector<uint8_t> pixels(static_cast<size_t>(dispW) * static_cast<size_t>(dispH) * 4u, 0u);
    const bool readOk = device.ReadbackBuffer(rbBuf, pixels.data(), pixels.size());
    device.DestroyBuffer(rbBuf);
    device.DestroyTexture(outTex);
    deferred.Shutdown();

    if ( !readOk )
    {
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }

    uint64_t sumRgb = 0u;
    for ( size_t i = 0u; i < pixels.size(); i += 4u )
      sumRgb += pixels[i] + pixels[i + 1u] + pixels[i + 2u];
    if ( sumRgb == 0u )
    {
      std::cerr << "Unit test failed: DLSS-SR Deferred output image is completely black." << std::endl;
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }
  }

  // 2) Test PathTracer + DLSS-RR for 3 frames (when supported)
  if ( dlss.IsDlssRrSupported() )
  {
    Render::PathTracerPipeline pt;
    if ( !pt.Initialize(device, &compiler, nullptr, Gpu::Format::RGBA8Unorm) )
    {
      std::cerr << "Unit test failed: PathTracerPipeline::Initialize for DLSS-RR." << std::endl;
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }

    const Render::DlssOptimalSettings optRr = dlss.QueryOptimalSettings(dispW, dispH, DlssMode::Quality, true);

    Gpu::TextureDesc outDesc;
    outDesc._Width     = dispW;
    outDesc._Height    = dispH;
    outDesc._Format    = Gpu::Format::RGBA8Unorm;
    outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
    outDesc._DebugName = "DlssRrTestOut";
    Gpu::TextureHandle outTex = device.CreateTexture(outDesc);

    Gpu::BufferDesc rbDesc;
    rbDesc._Size        = static_cast<uint64_t>(dispW) * static_cast<uint64_t>(dispH) * 4u;
    rbDesc._Usage       = Gpu::BufferUsage::TransferDst;
    rbDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
    Gpu::BufferHandle rbBuf = device.CreateBuffer(rbDesc);

    const float aspect = static_cast<float>(dispW) / static_cast<float>(dispH);
    const float fovRad = MathUtil::ToRadians(60.0f);
    const float zNear  = 0.1f;
    const float zFar   = 100.0f;
    Mat4x4 view = glm::lookAt(Vec3(0.0f, 0.35f, 2.2f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
    Mat4x4 proj = glm::perspectiveRH_ZO(fovRad, aspect, zNear, zFar);
    proj[1][1] *= -1.0f;
    const Mat4x4 unjitVP = proj * view;

    Render::PathTracerCameraData ptCam;
    ptCam._CameraPos       = Vec3(0.0f, 0.35f, 2.2f);
    ptCam._CameraForward   = glm::normalize(Vec3(0.0f, -0.35f, -2.2f));
    ptCam._CameraRight     = glm::normalize(glm::cross(ptCam._CameraForward, Vec3(0.0f, 1.0f, 0.0f)));
    ptCam._CameraUp        = glm::normalize(glm::cross(ptCam._CameraRight, ptCam._CameraForward));
    ptCam._FovYDegrees     = 60.0f;
    ptCam._BackgroundColor = Vec3(0.15f, 0.25f, 0.45f);
    ptCam._EnableSkybox    = false;

    for ( uint32_t f = 0u; f < 3u; ++f )
    {
      const Vec2 jitterPx = Render::DlssUpscaler::ComputeHaltonJitter(f, optRr._RenderWidth, dispW);
      Render::PathTracerSettings settings;
      settings._Backend          = Render::RayTraceBackend::Auto;
      settings._MaxBounces       = 3u;
      settings._SamplesPerFrame  = 1u;
      settings._DlssActive       = true;
      settings._DlssJitterPixels = jitterPx;
      settings._CameraNear       = zNear;
      settings._CameraFar        = zFar;

      pt.ResetAccumulation();

      Gpu::RenderGraph graph;
      pt.RecordFrame(graph, gpuScene, accel, ptCam, settings, optRr._RenderWidth, optRr._RenderHeight);
      const Gpu::TextureHandle dlssOut = pt.RecordDlssPass(
        graph, dlss, ptCam, DlssMode::Quality, true, ( f == 0u ), f, jitterPx,
        dispW, dispH, view, proj, unjitVP, zNear, zFar);

      if ( !dlssOut.IsValid() )
      {
        std::cerr << "Unit test failed: PathTracerPipeline::RecordDlssPass returned invalid texture." << std::endl;
        device.DestroyBuffer(rbBuf);
        device.DestroyTexture(outTex);
        pt.Shutdown();
        dlss.Shutdown();
        accel.Shutdown();
        gpuScene.Shutdown();
        device.Shutdown();
        return false;
      }

      pt.RecordPresentTexture(graph, dlssOut, outTex, dispW, dispH, 1.0f, true);

      if ( f == 2u )
      {
        graph.AddTransferPass(
          "DlssRr_Readback",
          {
            Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc),
            Gpu::PassResourceAccess::WriteBuffer(rbBuf, Gpu::ResourceState::TransferDst)
          },
          [outTex, rbBuf]( Gpu::CommandList & ioCmd ) {
            ioCmd.CopyTextureToBuffer(outTex, rbBuf, 0u);
          });
      }

      graph.Compile();
      if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
             graph.Execute(device, ioCmd, false);
           }) )
        return false;
    }

    std::vector<uint8_t> pixels(static_cast<size_t>(dispW) * static_cast<size_t>(dispH) * 4u, 0u);
    const bool readOk = device.ReadbackBuffer(rbBuf, pixels.data(), pixels.size());
    device.DestroyBuffer(rbBuf);
    device.DestroyTexture(outTex);
    pt.Shutdown();

    if ( !readOk )
    {
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }

    uint64_t sumRgb = 0u;
    for ( size_t i = 0u; i < pixels.size(); i += 4u )
      sumRgb += pixels[i] + pixels[i + 1u] + pixels[i + 2u];
    if ( sumRgb == 0u )
    {
      std::cerr << "Unit test failed: DLSS-RR PathTracer output image is completely black." << std::endl;
      dlss.Shutdown();
      accel.Shutdown();
      gpuScene.Shutdown();
      device.Shutdown();
      return false;
    }
  }

  dlss.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
