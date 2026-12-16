#include "Unit/VulkanDeferredTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/SoftwareBlitPass.h"
#include "RTRT/World/EntityWorld.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT
{
namespace Tests
{

// ----------------------------------------------------------------------------
// TestVulkanDeferredPipelineRender
// ----------------------------------------------------------------------------

bool TestVulkanDeferredPipelineRender()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_VulkanDeferredTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::DeferredPipeline deferred;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: GpuScene::Initialize failed: " << err << std::endl;
    return false;
  }
  if ( !deferred.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: DeferredPipeline::Initialize failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  // Red quad at z=0 facing +Z
  Assets::Mesh quad;
  quad._Name = "LitQuad";
  quad._Vertices = {
    Vec3(-0.7f, -0.7f, 0.0f),
    Vec3( 0.7f, -0.7f, 0.0f),
    Vec3( 0.7f,  0.7f, 0.0f),
    Vec3(-0.7f,  0.7f, 0.0f)
  };
  quad._Normals = {
    Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f),
    Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f)
  };
  quad._UVs = {
    Vec2(0.f, 0.f), Vec2(1.f, 0.f),
    Vec2(1.f, 1.f), Vec2(0.f, 1.f)
  };
  quad._Indices = {
    Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2),
    Vec3i(0, 0, 0), Vec3i(2, 2, 2), Vec3i(3, 3, 3)
  };
  quad.ComputeBounds();
  const Core::MeshHandle meshHandle = registry.AddMesh(std::move(quad), "lit_quad");

  Assets::Material mat;
  mat._Name = "RedPBR";
  mat._Albedo = Vec3(0.9f, 0.1f, 0.05f);
  mat._Metallic = 0.0f;
  mat._Roughness = 0.45f;
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "red_pbr");

  const Core::EntityHandle quadEnt = world.CreateEntity("Quad");
  World::RenderableComponent r;
  r._Mesh = meshHandle;
  r._Material = matHandle;
  world.AddRenderable(quadEnt, r);

  const Core::EntityHandle lightEnt = world.CreateEntity("KeyLight");
  world.GetTransform(lightEnt)->_LocalPos = Vec3(0.0f, 0.2f, 2.0f);
  world.MarkTransformDirty(lightEnt);
  World::LightComponent lc;
  lc._Emission  = Vec3(18.0f, 18.0f, 18.0f);
  lc._Intensity = 1.0f;
  lc._Radius    = 0.25f;
  world.AddLight(lightEnt, lc);

  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
    return false;

  // Vulkan camera (depth [0, 1])
  const Vec3 camPos(0.0f, 0.0f, 2.5f);
  const Mat4x4 view = glm::lookAt(camPos, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, 0.1f, 50.0f);
  proj[1][1] *= -1.0f; // Vulkan NDC Y-down

  Render::DeferredCameraData cam;
  cam._ViewProj        = proj * view;
  cam._InvViewProj     = glm::inverse(cam._ViewProj);
  cam._PrevViewProj    = cam._ViewProj;
  cam._CameraPos       = camPos;
  cam._Near            = 0.1f;
  cam._Far             = 50.0f;
  cam._BackgroundColor = Vec3(0.02f, 0.05f, 0.25f);
  cam._Exposure        = 1.0f;
  cam._ToneMapping     = true;

  constexpr uint32_t kW = 64u;
  constexpr uint32_t kH = 64u;
  std::vector<uint8_t> rgba8;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, rgba8) )
  {
    std::cerr << "Unit test failed: DeferredPipeline::RenderToCpuImage failed." << std::endl;
    return false;
  }

  const size_t centerIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
  const uint8_t cR = rgba8[centerIdx + 0u];
  const uint8_t cG = rgba8[centerIdx + 1u];
  const uint8_t cB = rgba8[centerIdx + 2u];

  const uint8_t bgR = rgba8[0u];
  const uint8_t bgB = rgba8[2u];

  if ( ( cR < 100u ) || ( cR <= cG + 40u ) || ( cR <= cB + 40u ) )
  {
    std::cerr << "Unit test failed: Deferred center pixel not lit red: RGB=("
              << static_cast<int>(cR) << ", " << static_cast<int>(cG) << ", " << static_cast<int>(cB) << ")" << std::endl;
    return false;
  }

  if ( bgB <= bgR )
  {
    std::cerr << "Unit test failed: Deferred corner background pixel mismatch: R="
              << static_cast<int>(bgR) << ", B=" << static_cast<int>(bgB) << std::endl;
    return false;
  }

  if ( deferred.GetLastPassTimings().size() < 3u )
  {
    std::cerr << "Unit test failed: expected >= 3 deferred pass timings." << std::endl;
    return false;
  }

  deferred.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanSoftwareBlitPass
// ----------------------------------------------------------------------------

bool TestVulkanSoftwareBlitPass()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_SoftwareBlitTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::SoftwareBlitPass blit;
  std::string err;
  if ( !blit.InitializeVulkan(device, &compiler, Gpu::Format::RGBA8Unorm, &err) )
  {
    std::cerr << "Unit test failed: SoftwareBlitPass::InitializeVulkan failed: " << err << std::endl;
    return false;
  }

  constexpr uint32_t kW = 16u;
  constexpr uint32_t kH = 16u;
  std::vector<RGBA8> srcPixels(kW * kH);
  for ( uint32_t y = 0u; y < kH; ++y )
  {
    for ( uint32_t x = 0u; x < kW; ++x )
    {
      RGBA8 p;
      p._R = static_cast<uint8_t>(x * 16u);
      p._G = static_cast<uint8_t>(y * 16u);
      p._B = 180u;
      p._A = 255u;
      srcPixels[y * kW + x] = p;
    }
  }

  if ( 0 != blit.UploadColorBuffer(srcPixels.data(), static_cast<int>(kW), static_cast<int>(kH), true) )
  {
    std::cerr << "Unit test failed: SoftwareBlitPass::UploadColorBuffer failed." << std::endl;
    return false;
  }

  Gpu::TextureDesc outDesc;
  outDesc._Width     = kW;
  outDesc._Height    = kH;
  outDesc._Format    = Gpu::Format::RGBA8Unorm;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  Gpu::TextureHandle outTex = device.CreateTexture(outDesc);

  const size_t byteSize = static_cast<size_t>(kW) * static_cast<size_t>(kH) * 4u;
  Gpu::BufferDesc rbDesc;
  rbDesc._Size        = byteSize;
  rbDesc._Usage       = Gpu::BufferUsage::TransferDst;
  rbDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle rbBuf = device.CreateBuffer(rbDesc);

  Gpu::RenderGraph graph;
  graph.ImportTexture("BlitSrc", blit.GetUploadedTexture(), Gpu::ResourceState::ShaderRead);
  graph.ImportTexture("BlitDst", outTex, Gpu::ResourceState::Undefined);
  blit.RecordBlit(graph, outTex, kW, kH);
  graph.AddTransferPass(
    "ReadbackBlit",
    { Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc) },
    [outTex, rbBuf]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyTextureToBuffer(outTex, rbBuf, 0u);
    });
  graph.Compile();

  const bool execOk = device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(device, ioCmd, true);
  });
  if ( !execOk )
    return false;

  std::vector<RGBA8> dstPixels(kW * kH);
  device.ReadbackBuffer(rbBuf, dstPixels.data(), byteSize);

  for ( size_t i = 0; i < srcPixels.size(); ++i )
  {
    if ( ( srcPixels[i]._R != dstPixels[i]._R )
      || ( srcPixels[i]._G != dstPixels[i]._G )
      || ( srcPixels[i]._B != dstPixels[i]._B ) )
    {
      std::cerr << "Unit test failed: SoftwareBlitPass pixel mismatch at " << i << std::endl;
      return false;
    }
  }

  device.DestroyBuffer(rbBuf);
  device.DestroyTexture(outTex);
  blit.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
