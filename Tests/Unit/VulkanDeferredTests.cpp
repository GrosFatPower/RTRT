#include "Unit/VulkanDeferredTests.h"

#include "RTRT/Assets/GreyboxPrimitives.h"
#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/SelectionOutlinePass.h"
#include "RTRT/Render/SoftwareBlitPass.h"
#include "RTRT/World/EntityWorld.h"
#include "RTRT/World/Serializer.h"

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

  // An offset caster blocks the oblique sun without obscuring the center in camera space.
  world.RemoveLight(lightEnt);
  const auto blocker = world.CreateEntity("SunCaster");
  world.AddRenderable(blocker, r);
  auto * tr = world.GetTransform(blocker);
  tr->_LocalScale = Vec3(0.55f);
  tr->_LocalPos = Vec3(0.75f, 0.0f, 0.75f);
  auto sync = [&]() {
    world.MarkTransformDirty(blocker);
    world.UpdateTransformHierarchy();
    Render::FramePacket update;
    extractor.Extract(world, registry, update);
    return gpuScene.SyncFromFramePacket(update, registry, &world);
  };
  if ( !sync() )
    return false;
  Light sun;
  sun._Type = float(LightType::DistantLight);
  sun._Pos = Vec3(1, 0, 1);
  sun._Intensity = 5.0f;
  gpuScene.SetInjectedSunLight(&sun);
  Render::DeferredHybridSettings hybrid;
  auto sample = [&]() -> int {
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, rgba8, nullptr, &hybrid) )
      return -1;
    return rgba8[centerIdx];
  };
  const int lit = sample();
  hybrid._RasterSunShadows = true;
  const int occluded = sample();
  const int cached = sample();
  for ( const auto & pass : deferred.GetLastPassTimings() )
    if ( pass._Name == "Sun_Static" || pass._Name.find("HybridRT") == 0u )
      return false;
  tr->_LocalPos.x = -0.75f;
  if ( !sync() )
    return false;
  const int uncovered = sample();
  tr->_LocalPos.x = 0.75f;
  if ( !sync() )
    return false;
  const int moving = sample();
  // A non-casting object must disappear from both maps.
  world.GetRenderable(blocker)->_CastShadow = false;
  world.MarkRenderableDirty(blocker);
  if ( !sync() )
    return false;
  const int excluded = sample();
  if ( excluded < lit - 10 || lit < 100 || occluded < 0 || occluded + 50 >= lit || cached != occluded
    || uncovered < lit - 10 || moving < 0 || moving + 50 >= lit )
  {
    std::cerr << "Raster sun mismatch: lit=" << lit << " static=" << occluded << " cached=" << cached
              << " uncovered=" << uncovered << " moving=" << moving << " excluded=" << excluded << std::endl;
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

// ----------------------------------------------------------------------------
// TestVulkanSelectionOutlinePass
// ----------------------------------------------------------------------------

bool TestVulkanSelectionOutlinePass()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "RTRT_VulkanSelectionOutlineTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::SelectionOutlinePass outlinePass;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: GpuScene::Initialize failed: " << err << std::endl;
    return false;
  }
  if ( !outlinePass.Initialize(device, &compiler, Gpu::Format::RGBA8Unorm, &err) )
  {
    std::cerr << "Unit test failed: SelectionOutlinePass::Initialize failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  // Centered quad in NDC [-0.5, 0.5] x [-0.5, 0.5] at z = 0
  Assets::Mesh quad;
  quad._Name = "OutlineQuad";
  quad._Vertices = {
    Vec3(-0.5f, -0.5f, 0.0f),
    Vec3( 0.5f, -0.5f, 0.0f),
    Vec3( 0.5f,  0.5f, 0.0f),
    Vec3(-0.5f,  0.5f, 0.0f)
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
  const Core::MeshHandle meshHandle = registry.AddMesh(std::move(quad), "outline_quad");

  Assets::Material mat;
  mat._Name = "DefaultMat";
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "default_mat");

  const Core::EntityHandle quadEnt = world.CreateEntity("OutlineQuadEnt");
  World::RenderableComponent rend;
  rend._Mesh     = meshHandle;
  rend._Material = matHandle;
  world.AddRenderable(quadEnt, rend);
  world.UpdateTransformHierarchy();

  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
  {
    std::cerr << "Unit test failed: GpuScene::SyncFromFramePacket failed." << std::endl;
    return false;
  }

  const uint32_t instIdx = gpuScene.GetInstanceIndex(quadEnt);
  if ( instIdx == 0xFFFFFFFFu )
  {
    std::cerr << "Unit test failed: GpuScene::GetInstanceIndex returned invalid slot." << std::endl;
    return false;
  }

  const uint32_t kW = 64u;
  const uint32_t kH = 64u;

  Gpu::TextureDesc outDesc;
  outDesc._Width     = kW;
  outDesc._Height    = kH;
  outDesc._Format    = Gpu::Format::RGBA8Unorm;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  outDesc._DebugName = "OutlineTestTarget";
  Gpu::TextureHandle outTex = device.CreateTexture(outDesc);

  const size_t byteSize = static_cast<size_t>(kW) * static_cast<size_t>(kH) * 4u;
  Gpu::BufferDesc rbDesc;
  rbDesc._Size        = byteSize;
  rbDesc._Usage       = Gpu::BufferUsage::TransferDst;
  rbDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle rbBuf = device.CreateBuffer(rbDesc);

  // Orthographic identity-like ViewProj mapping [-1, 1] x [-1, 1] to screen
  const Mat4x4 viewProj = Mat4x4(1.0f);

  Render::SelectionOutlineSettings settings;
  settings._Enabled     = true;
  settings._Color       = Vec3(1.0f, 0.55f, 0.08f);
  settings._Alpha       = 1.0f;
  settings._ThicknessPx = 2.5f;

  Gpu::RenderGraph graph;
  graph.ImportTexture("OutlineTarget", outTex, Gpu::ResourceState::Undefined);

  // Clear target to dark gray (32, 32, 32, 255)
  graph.AddGraphicsPass(
    "ClearTarget",
    { Gpu::PassResourceAccess::WriteTexture(outTex, Gpu::ResourceState::ColorAttachment) },
    [outTex]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment att;
      att._Texture       = outTex;
      att._LoadOp        = Gpu::LoadOp::Clear;
      att._StoreOp       = Gpu::StoreOp::Store;
      att._ClearColor[0] = 32.0f / 255.0f;
      att._ClearColor[1] = 32.0f / 255.0f;
      att._ClearColor[2] = 32.0f / 255.0f;
      att._ClearColor[3] = 1.0f;
      ioCmd.BeginRendering(kW, kH, { att });
      ioCmd.EndRendering();
    });

  outlinePass.RecordPass(graph, gpuScene, viewProj, { instIdx }, outTex, kW, kH, settings);

  graph.AddTransferPass(
    "ReadbackOutline",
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

  std::vector<RGBA8> pixels(kW * kH);
  device.ReadbackBuffer(rbBuf, pixels.data(), byteSize);

  // Quad spans x in [16..47], y in [16..47]:
  // - Center (32, 32) must remain untouched dark gray (32, 32, 32)
  // - Far corner (2, 2) must remain untouched dark gray (32, 32, 32)
  // - Just outside border (15, 32) must be bright orange
  const RGBA8 & centerPx = pixels[32u * kW + 32u];
  const RGBA8 & cornerPx = pixels[2u  * kW + 2u];
  const RGBA8 & edgePx   = pixels[32u * kW + 15u];

  bool ok = true;
  if ( ( std::abs(int(centerPx._R) - 32) > 2 ) || ( std::abs(int(centerPx._G) - 32) > 2 ) || ( std::abs(int(centerPx._B) - 32) > 2 ) )
  {
    std::cerr << "Unit test failed: SelectionOutlinePass modified interior pixel ("
              << int(centerPx._R) << "," << int(centerPx._G) << "," << int(centerPx._B) << ")" << std::endl;
    ok = false;
  }
  if ( ( std::abs(int(cornerPx._R) - 32) > 2 ) || ( std::abs(int(cornerPx._G) - 32) > 2 ) || ( std::abs(int(cornerPx._B) - 32) > 2 ) )
  {
    std::cerr << "Unit test failed: SelectionOutlinePass modified far exterior pixel ("
              << int(cornerPx._R) << "," << int(cornerPx._G) << "," << int(cornerPx._B) << ")" << std::endl;
    ok = false;
  }
  if ( ( edgePx._R < 200u ) || ( edgePx._G < 100u ) || ( edgePx._B > 60u ) )
  {
    std::cerr << "Unit test failed: SelectionOutlinePass edge pixel not orange ("
              << int(edgePx._R) << "," << int(edgePx._G) << "," << int(edgePx._B) << ")" << std::endl;
    ok = false;
  }

  graph.DestroyTransientResources(device);
  device.DestroyBuffer(rbBuf);
  device.DestroyTexture(outTex);
  outlinePass.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return ok;
}

// ----------------------------------------------------------------------------
// TestGreyboxSphereAndOrmOcclusion
// ----------------------------------------------------------------------------

bool TestGreyboxSphereAndOrmOcclusion()
{
  // Part A: Procedural UV-sphere geometry & World::Serializer round-trip
  {
    Assets::Registry reg;
    World::EntityWorld world;

    const float radius = 0.85f;
    const Vec2  uvScale(2.0f, 1.0f);
    const Core::MeshHandle sphereH = Assets::GreyboxPrimitives::GetOrCreateSphere(reg, radius, 32u, 16u, uvScale);
    const Assets::Mesh * sphere = reg.GetMesh(sphereH);
    if ( !sphere || ( sphere->TriangleCount() == 0u ) || sphere->_Vertices.empty() )
    {
      std::cerr << "Unit test failed: GetOrCreateSphere returned empty mesh." << std::endl;
      return false;
    }

    float maxU = 0.0f;
    float maxV = 0.0f;
    for ( const Vec3 & n : sphere->_Normals )
    {
      if ( std::fabs(glm::length(n) - 1.0f) > 1e-3f )
      {
        std::cerr << "Unit test failed: sphere vertex normal is not unit length." << std::endl;
        return false;
      }
    }
    for ( const Vec2 & uv : sphere->_UVs )
    {
      maxU = std::max(maxU, uv.x);
      maxV = std::max(maxV, uv.y);
    }
    if ( ( std::fabs(maxU - uvScale.x) > 1e-3f ) || ( std::fabs(maxV - uvScale.y) > 1e-3f ) )
    {
      std::cerr << "Unit test failed: sphere UV scale mismatch: (" << maxU << ", " << maxV << ")" << std::endl;
      return false;
    }
    if ( ( std::fabs(sphere->_LocalBounds._Low.x + radius) > 0.05f ) ||
         ( std::fabs(sphere->_LocalBounds._High.x - radius) > 0.05f ) )
    {
      std::cerr << "Unit test failed: sphere bounds do not match radius." << std::endl;
      return false;
    }

    Assets::Material mat;
    mat._Name              = "OrmSphereMat";
    mat._Albedo            = Vec3(1.0f);
    mat._Metallic          = 1.0f;
    mat._Roughness         = 1.0f;
    mat._UseOrmOcclusion   = true;
    mat._OcclusionStrength = 0.75f;
    const Core::MaterialHandle matH = reg.AddMaterial(std::move(mat), "OrmSphereMat");

    const Core::EntityHandle ent = world.CreateEntity("SphereEnt");
    World::RenderableComponent rend;
    rend._Mesh     = sphereH;
    rend._Material = matH;
    world.AddRenderable(ent, rend);

    std::string jsonStr;
    if ( !World::Serializer::SaveWorldToString(world, reg, jsonStr) )
    {
      std::cerr << "Unit test failed: SaveWorldToString failed." << std::endl;
      return false;
    }

    Assets::Registry reg2;
    World::EntityWorld world2;
    if ( !World::Serializer::LoadWorldFromString(jsonStr, world2, reg2) )
    {
      std::cerr << "Unit test failed: LoadWorldFromString failed." << std::endl;
      return false;
    }

    const Core::MaterialHandle loadedMatH = reg2.FindMaterial("OrmSphereMat");
    const Assets::Material * loadedMat = reg2.GetMaterial(loadedMatH);
    if ( !loadedMat || !loadedMat->_UseOrmOcclusion || ( std::fabs(loadedMat->_OcclusionStrength - 0.75f) > 1e-4f ) )
    {
      std::cerr << "Unit test failed: ORM occlusion fields did not round-trip through Serializer." << std::endl;
      return false;
    }

    const std::string uri = Assets::GreyboxPrimitives::MakeSphereUri(radius, 32u, 16u, uvScale);
    const Assets::Mesh * loadedMesh = reg2.GetMesh(reg2.FindMesh(uri));
    if ( !loadedMesh || ( loadedMesh->TriangleCount() != sphere->TriangleCount() ) )
    {
      std::cerr << "Unit test failed: greybox://sphere URI did not round-trip through Serializer." << std::endl;
      return false;
    }
  }

  // Part B: Headless Vulkan Deferred ORM AO verification (R channel opt-in)
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_OrmAoTest";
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
  if ( !deferred.Initialize(device, &compiler, &err, Gpu::Format::RGBA32Float) )
  {
    std::cerr << "Unit test failed: DeferredPipeline::Initialize failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  // Uniform white 1x1 HDR envmap so shading is driven purely by indirect IBL
  Assets::EnvMap env;
  env._Name        = "WhiteEnv";
  env._SourcePath  = "WhiteEnv";
  env._Width       = 1;
  env._Height      = 1;
  env._TotalWeight = 1.0f;
  env._RawRGB      = { 1.0f, 1.0f, 1.0f };
  env._CDF         = { 1.0f };
  registry.AddEnvMap(std::move(env), "WhiteEnv");

  // 2x2 RGBA8 ORM texture: R = 26 (~0.102 AO), G = 128 (~0.502 Roughness), B = 0 (dielectric)
  Assets::Texture ormTex;
  ormTex._Name       = "TestORM";
  ormTex._SourcePath = "TestORM";
  ormTex._Width      = 2;
  ormTex._Height     = 2;
  ormTex._Channels   = 4;
  ormTex._IsFloat    = false;
  ormTex._PixelsU8   = {
    26u, 128u, 0u, 255u,  26u, 128u, 0u, 255u,
    26u, 128u, 0u, 255u,  26u, 128u, 0u, 255u
  };
  const Core::TextureHandle ormH = registry.AddTexture(std::move(ormTex), "TestORM");

  // Front-facing sphere at origin
  const Core::MeshHandle sphereH = Assets::GreyboxPrimitives::GetOrCreateSphere(registry, 0.85f, 32u, 16u, Vec2(2.0f, 1.0f));

  Assets::Material mat;
  mat._Name                 = "OrmTestMat";
  mat._Albedo               = Vec3(0.8f);
  mat._Metallic             = 1.0f;
  mat._Roughness            = 1.0f;
  mat._MetallicRoughnessTex = ormH;
  mat._UseOrmOcclusion      = false;
  mat._OcclusionStrength    = 1.0f;
  const Core::MaterialHandle matH = registry.AddMaterial(std::move(mat), "OrmTestMat");

  const Core::EntityHandle ent = world.CreateEntity("OrmSphere");
  World::RenderableComponent r;
  r._Mesh           = sphereH;
  r._Material       = matH;
  r._ReceivesDecals = true;
  world.AddRenderable(ent, r);

  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
    return false;

  const Vec3 camPos(0.0f, 0.0f, 2.2f);
  const Mat4x4 view = glm::lookAt(camPos, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(50.0f), 1.0f, 0.1f, 50.0f);
  proj[1][1] *= -1.0f;

  Render::DeferredCameraData cam;
  cam._ViewProj        = proj * view;
  cam._InvViewProj     = glm::inverse(cam._ViewProj);
  cam._PrevViewProj    = cam._ViewProj;
  cam._CameraPos       = camPos;
  cam._Near            = 0.1f;
  cam._Far             = 50.0f;
  cam._BackgroundColor = Vec3(0.0f);
  cam._Exposure        = 1.0f;
  cam._ToneMapping     = false;

  constexpr uint32_t kW = 64u;
  constexpr uint32_t kH = 64u;
  const size_t centerIdx = ( static_cast<size_t>(kH / 2u) * kW + ( kW / 2u ) ) * 4u;

  std::vector<float> imgNoAo;
  if ( !deferred.RenderToLinearCpuImage(gpuScene, cam, kW, kH, imgNoAo) )
    return false;

  const float lumNoAo = 0.2126f * imgNoAo[centerIdx + 0u] + 0.7152f * imgNoAo[centerIdx + 1u] + 0.0722f * imgNoAo[centerIdx + 2u];

  // Enable ORM R-channel occlusion and re-render
  Assets::Material * editMat = registry.GetMaterial(matH);
  editMat->_UseOrmOcclusion   = true;
  editMat->_OcclusionStrength = 1.0f;
  registry.MarkMaterialDirty(matH);

  Render::FramePacket pkt2;
  extractor.Extract(world, registry, pkt2);
  if ( !gpuScene.SyncFromFramePacket(pkt2, registry, &world) )
    return false;

  std::vector<float> imgWithAo;
  if ( !deferred.RenderToLinearCpuImage(gpuScene, cam, kW, kH, imgWithAo) )
    return false;

  const float lumWithAo = 0.2126f * imgWithAo[centerIdx + 0u] + 0.7152f * imgWithAo[centerIdx + 1u] + 0.0722f * imgWithAo[centerIdx + 2u];

  bool ok = true;
  if ( lumNoAo <= 0.05f )
  {
    std::cerr << "Unit test failed: ORM AO disabled unexpectedly darkened sphere center (lum=" << lumNoAo << ")." << std::endl;
    ok = false;
  }
  if ( ( lumWithAo >= lumNoAo * 0.30f ) || ( lumWithAo <= 0.005f ) )
  {
    std::cerr << "Unit test failed: ORM AO enabled did not attenuate indirect lighting as expected "
              << "(noAo=" << lumNoAo << ", withAo=" << lumWithAo << ")." << std::endl;
    ok = false;
  }

  deferred.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return ok;
}

} // namespace Tests
} // namespace RTRT
