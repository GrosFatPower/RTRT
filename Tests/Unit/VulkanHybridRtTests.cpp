#include "Unit/VulkanHybridRtTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/PathTracerPipeline.h"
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

namespace
{

bool BuildHybridTestScene(
  Assets::Registry &       ioRegistry,
  World::EntityWorld &     ioWorld,
  Render::Extractor &      ioExtractor,
  Render::GpuScene &       ioGpuScene,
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
  const Core::MeshHandle quadMesh = ioRegistry.AddMesh(std::move(quad), "hybrid_quad");

  Assets::Material wallMat;
  wallMat._Name      = "ReceivingWall";
  wallMat._Albedo    = Vec3(0.85f, 0.85f, 0.85f);
  wallMat._Roughness = 0.7f;
  const Core::MaterialHandle wallMatH = ioRegistry.AddMaterial(std::move(wallMat), "hybrid_wall");

  Assets::Material occluderMat;
  occluderMat._Name      = "Occluder";
  occluderMat._Albedo    = Vec3(0.9f, 0.1f, 0.1f);
  occluderMat._Roughness = 0.4f;
  const Core::MaterialHandle occMatH = ioRegistry.AddMaterial(std::move(occluderMat), "hybrid_occ");

  // Large white receiving wall at z = -1
  Core::EntityHandle wall = ioWorld.CreateEntity("Wall");
  ioWorld.GetTransform(wall)->_LocalPos   = Vec3(0.0f, 0.0f, -1.0f);
  ioWorld.GetTransform(wall)->_LocalScale = Vec3(3.0f, 3.0f, 1.0f);
  ioWorld.MarkTransformDirty(wall);
  World::RenderableComponent rWall;
  rWall._Mesh     = quadMesh;
  rWall._Material = wallMatH;
  ioWorld.AddRenderable(wall, rWall);

  // Off-axis occluder between the key light (0, 2.5, 2.0) and the center of the wall (0, 0, -1):
  // Placed at (0, 1.0, 0.2) so the camera at (0, 0, 3.0) sees the wall center directly,
  // while the ray from wall center (0, 0, -1) to light (0, 2.5, 2.0) passes through (0, 1.0, 0.2)!
  Core::EntityHandle occ = ioWorld.CreateEntity("ShadowCaster");
  ioWorld.GetTransform(occ)->_LocalPos   = Vec3(0.0f, 1.0f, 0.2f);
  ioWorld.GetTransform(occ)->_LocalScale = Vec3(0.7f, 0.4f, 1.0f);
  ioWorld.MarkTransformDirty(occ);
  World::RenderableComponent rOcc;
  rOcc._Mesh     = quadMesh;
  rOcc._Material = occMatH;
  ioWorld.AddRenderable(occ, rOcc);

  // Key light
  Core::EntityHandle lightEnt = ioWorld.CreateEntity("KeyLight");
  ioWorld.GetTransform(lightEnt)->_LocalPos = Vec3(0.0f, 2.5f, 2.0f);
  ioWorld.MarkTransformDirty(lightEnt);
  World::LightComponent lc;
  lc._Emission  = Vec3(30.0f, 30.0f, 30.0f);
  lc._Intensity = 1.0f;
  ioWorld.AddLight(lightEnt, lc);

  ioWorld.UpdateTransformHierarchy();
  ioWorld.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  ioExtractor.Extract(ioWorld, ioRegistry, pkt);
  return ioGpuScene.SyncFromFramePacket(pkt, ioRegistry, &ioWorld) && ioAccel.Build(ioGpuScene);
}

Render::DeferredCameraData MakeDeferredCam()
{
  const Vec3 camPos(0.0f, 0.0f, 3.0f);
  const Mat4x4 view = glm::lookAt(camPos, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, 0.1f, 50.0f);
  proj[1][1] *= -1.0f;

  Render::DeferredCameraData cam;
  cam._ViewProj        = proj * view;
  cam._InvViewProj     = glm::inverse(cam._ViewProj);
  cam._PrevViewProj    = cam._ViewProj;
  cam._CameraPos       = camPos;
  cam._BackgroundColor = Vec3(0.02f, 0.04f, 0.10f);
  return cam;
}

} // namespace

// ----------------------------------------------------------------------------
// TestVulkanHybridRtDeferredShadowsAndDenoise
// ----------------------------------------------------------------------------

bool TestVulkanHybridRtDeferredShadowsAndDenoise()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_HybridRtTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::DeferredPipeline deferred;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err)
    || !accel.Initialize(device, &err)
    || !deferred.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: Hybrid RT init failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildHybridTestScene(registry, world, extractor, gpuScene, accel) )
    return false;

  const Render::DeferredCameraData cam = MakeDeferredCam();
  constexpr uint32_t kW = 64u;
  constexpr uint32_t kH = 64u;

  // 1. Render without RT shadows
  std::vector<uint8_t> noShadowImg;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, noShadowImg) )
    return false;

  // 2. Render WITH Hybrid RT Shadows + GI/Reflections + NrdDenoiser (Auto -> HW RayQuery on RTX)
  Render::DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = true;
  hybrid._EnableRtGiReflections = true;
  hybrid._EnableDenoiser        = true;
  hybrid._RtBackend             = Render::RayTraceBackend::Auto;

  std::vector<uint8_t> hybridImg;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, hybridImg, &accel, &hybrid) )
    return false;

  // Center pixel (32, 32) on the wall lies in the shadow of the occluder!
  const size_t centerIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;
  const int unshadowedLum = (noShadowImg[centerIdx] + noShadowImg[centerIdx + 1] + noShadowImg[centerIdx + 2]) / 3;
  const int shadowedLum   = (hybridImg[centerIdx]   + hybridImg[centerIdx + 1]   + hybridImg[centerIdx + 2])   / 3;

  // Lit pixel on the lower-left wall (16, 48) is outside the shadow
  const size_t litIdx = (static_cast<size_t>(48u) * kW + 16u) * 4u;
  const int litLum = (hybridImg[litIdx] + hybridImg[litIdx + 1] + hybridImg[litIdx + 2]) / 3;

  if ( !( shadowedLum + 30 < unshadowedLum ) || ( litLum < 80 ) )
  {
    std::cerr << "Unit test failed: Hybrid RT shadow contrast insufficient (unshadowed=" << unshadowedLum
              << ", shadowed=" << shadowedLum << ", lit=" << litLum << ")" << std::endl;
    return false;
  }

  // 3. Also verify ComputeBvh hybrid fallback runs cleanly
  hybrid._RtBackend = Render::RayTraceBackend::ComputeBvh;
  std::vector<uint8_t> computeHybridImg;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, computeHybridImg, &accel, &hybrid) )
    return false;

  const int computeShadowedLum = (computeHybridImg[centerIdx] + computeHybridImg[centerIdx + 1] + computeHybridImg[centerIdx + 2]) / 3;
  if ( !( computeShadowedLum + 30 < unshadowedLum ) )
  {
    std::cerr << "Unit test failed: ComputeBvh Hybrid RT shadow failed (lum=" << computeShadowedLum << ")" << std::endl;
    return false;
  }

  // Odd dimensions exercise the final partial row, column and workgroup.
  constexpr uint32_t width = 67u;
  constexpr uint32_t height = 65u;
  for ( auto backend : { Render::RayTraceBackend::Auto, Render::RayTraceBackend::ComputeBvh } )
  {
    Render::DeferredHybridSettings sun;
    sun._RtBackend = backend;
    sun._EnableRtShadows = true;
    sun._EnableDenoiser = false;
    std::vector<uint8_t> full, reduced;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, width, height, full, &accel, &sun) )
      return false;
    sun._HalfResRtShadows = true;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, width, height, reduced, &accel, &sun) )
      return false;

    for ( uint32_t y = 0u; y < height; y += 2u )
    {
      for ( uint32_t x = 0u; x < width; x += 2u )
      {
        const size_t idx = ( y * width + x ) * 4u;
        for ( size_t c = 0u; c < 3u; ++c )
        {
          if ( full[idx + c] != reduced[idx + c] )
          {
            std::cerr << "Unit test failed: RT shadow sample changed at " << x << ", " << y << std::endl;
            return false;
          }
        }
      }
    }
    const size_t shadow = ( 33u * width + 33u ) * 4u;
    const size_t lit = ( 49u * width + 17u ) * 4u;
    if ( reduced[shadow] + 30 >= reduced[lit] )
    {
      std::cerr << "Unit test failed: reduced RT shadow contrast" << std::endl;
      return false;
    }
  }

  deferred.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanZeroReloadPhotoModeSwitch
// Proves DeferredPipeline (Hybrid RT) <-> PathTracerPipeline (Photo Mode + OIDN)
// switch on the EXACT SAME GpuScene + GpuAccelStruct with ZERO scene reload.
// ----------------------------------------------------------------------------

bool TestVulkanZeroReloadPhotoModeSwitch()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_ZeroReloadPhotoModeTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::DeferredPipeline deferred;
  Render::PathTracerPipeline pathtracer;
  if ( !gpuScene.Initialize(device, &compiler)
    || !accel.Initialize(device)
    || !deferred.Initialize(device, &compiler)
    || !pathtracer.Initialize(device, &compiler) )
    return false;

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;
  if ( !BuildHybridTestScene(registry, world, extractor, gpuScene, accel) )
    return false;

  const uint64_t initialVertAddr = gpuScene.GetAddresses()._VerticesAddr;
  const uint64_t initialTlasAddr = accel.GetHwTlasDeviceAddress();

  const Render::DeferredCameraData defCam = MakeDeferredCam();
  Render::DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = true;
  hybrid._EnableRtGiReflections = true;
  hybrid._EnableDenoiser        = true;

  // 1. Gameplay frame (Hybrid Deferred)
  std::vector<uint8_t> gameplayImg1;
  if ( !deferred.RenderToCpuImage(gpuScene, defCam, 32u, 32u, gameplayImg1, &accel, &hybrid) )
    return false;

  // 2. Enter Photo Mode on the SAME GpuScene + GpuAccelStruct (zero reload!)
  Render::PathTracerCameraData ptCam;
  ptCam._CameraPos     = Vec3(0.0f, 0.0f, 3.0f);
  ptCam._CameraForward = Vec3(0.0f, 0.0f, -1.0f);
  ptCam._CameraRight   = Vec3(1.0f, 0.0f, 0.0f);
  ptCam._CameraUp      = Vec3(0.0f, 1.0f, 0.0f);
  ptCam._FovYDegrees   = 60.0f;

  Render::PathTracerSettings ptSettings;
  ptSettings._Backend         = Render::RayTraceBackend::Auto;
  ptSettings._MaxBounces      = 3u;
  ptSettings._SamplesPerFrame = 2u;
  ptSettings._EnableOidn      = Render::OidnDenoiser::IsAvailable();

  std::vector<float> photoHdr;
  std::vector<uint8_t> photoSrgb;
  if ( !pathtracer.RenderToCpuImage(gpuScene, accel, ptCam, ptSettings, 32u, 32u, 2u, photoHdr, &photoSrgb) )
    return false;

  // 3. Return to Gameplay (Hybrid Deferred) on the SAME GpuScene + GpuAccelStruct
  std::vector<uint8_t> gameplayImg2;
  if ( !deferred.RenderToCpuImage(gpuScene, defCam, 32u, 32u, gameplayImg2, &accel, &hybrid) )
    return false;

  // Verify zero reallocation / reload occurred
  if ( ( gpuScene.GetAddresses()._VerticesAddr != initialVertAddr )
    || ( accel.GetHwTlasDeviceAddress() != initialTlasAddr )
    || ( gameplayImg1.size() != gameplayImg2.size() )
    || photoSrgb.empty() )
  {
    std::cerr << "Unit test failed: Photo Mode switch altered GpuScene/AccelStruct or produced empty output." << std::endl;
    return false;
  }

  pathtracer.Shutdown();
  deferred.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanHybridRtOccludedIbl
// Verifies that Hybrid RT Diffuse GI properly occludes sky IBL inside an
// enclosed room (dark interior) while illuminating an unoccluded surface.
// ----------------------------------------------------------------------------

bool TestVulkanHybridRtOccludedIbl()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "RTRT_HybridRtOccludedIblTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::DeferredPipeline deferred;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err)
    || !accel.Initialize(device, &err)
    || !deferred.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: Occluded IBL init failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;

  // Uniform bright HDR environment map (8x4 RGB = 2.0)
  Assets::EnvMap env;
  env._Name   = "BrightSky";
  env._Width  = 8;
  env._Height = 4;
  env._RawRGB.assign(static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height) * 3u, 2.0f);
  registry.AddEnvMap(std::move(env), "bright_sky");

  // Unit quad facing +Z
  Assets::Mesh quad;
  quad._Name = "WallQuad";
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
  const Core::MeshHandle quadMesh = registry.AddMesh(std::move(quad), "ibl_quad");

  Assets::Material whiteMat;
  whiteMat._Name      = "WhiteDiffuse";
  whiteMat._Albedo    = Vec3(0.85f, 0.85f, 0.85f);
  whiteMat._Roughness = 0.9f;
  whiteMat._Metallic  = 0.0f;
  const Core::MaterialHandle whiteMatH = registry.AddMaterial(std::move(whiteMat), "ibl_white");

  const Render::DeferredCameraData cam = MakeDeferredCam();
  Render::DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows       = false;
  hybrid._EnableRtGiReflections = true;
  hybrid._EnableDenoiser        = true;
  hybrid._GiSamplesPerPixel     = 4u;
  hybrid._ResetGiHistory        = true;

  constexpr uint32_t kW = 64u;
  constexpr uint32_t kH = 64u;
  const size_t centerIdx = (static_cast<size_t>(kH / 2u) * kW + (kW / 2u)) * 4u;

  // 1. Unoccluded wall facing open sky (0 direct lights, IBL only)
  {
    World::EntityWorld openWorld;
    Render::Extractor extractor;

    Core::EntityHandle wall = openWorld.CreateEntity("OpenWall");
    openWorld.GetTransform(wall)->_LocalPos   = Vec3(0.0f, 0.0f, -1.0f);
    openWorld.GetTransform(wall)->_LocalScale = Vec3(3.0f, 3.0f, 1.0f);
    openWorld.MarkTransformDirty(wall);
    World::RenderableComponent rw;
    rw._Mesh     = quadMesh;
    rw._Material = whiteMatH;
    openWorld.AddRenderable(wall, rw);
    openWorld.UpdateTransformHierarchy();
    openWorld.SnapshotPreviousTransforms();

    Render::FramePacket pkt;
    extractor.Extract(openWorld, registry, pkt);
    if ( !gpuScene.SyncFromFramePacket(pkt, registry, &openWorld) || !accel.Build(gpuScene) )
      return false;

    std::vector<uint8_t> openImg;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, openImg, &accel, &hybrid) )
      return false;

    const int openLum = (openImg[centerIdx] + openImg[centerIdx + 1] + openImg[centerIdx + 2]) / 3;
    if ( openLum < 120 )
    {
      std::cerr << "Unit test failed: Unoccluded IBL surface too dark (lum=" << openLum << ")" << std::endl;
      return false;
    }
  }

  // 2. Sealed box enclosing camera & wall (0 direct lights, IBL only)
  {
    World::EntityWorld closedWorld;
    Render::Extractor extractor;

    auto addWall = [&]( const char * iName, const Vec3 & iPos, const Vec3 & iRotDeg, const Vec3 & iScale ) {
      Core::EntityHandle e = closedWorld.CreateEntity(iName);
      const glm::quat q = glm::quat(glm::radians(iRotDeg));
      closedWorld.GetTransform(e)->_LocalPos   = iPos;
      closedWorld.GetTransform(e)->_LocalRot   = Vec4(q.x, q.y, q.z, q.w);
      closedWorld.GetTransform(e)->_LocalScale = iScale;
      closedWorld.MarkTransformDirty(e);
      World::RenderableComponent r;
      r._Mesh     = quadMesh;
      r._Material = whiteMatH;
      closedWorld.AddRenderable(e, r);
    };

    // Enclose [-4, 4] x [-4, 4] x [-1, 5] (camera at (0,0,3) looking at -Z)
    addWall("FrontWall", Vec3( 0.0f,  0.0f, -1.0f), Vec3(  0.0f,   0.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));
    addWall("BackWall",  Vec3( 0.0f,  0.0f,  5.0f), Vec3(  0.0f, 180.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));
    addWall("LeftWall",  Vec3(-4.0f,  0.0f,  2.0f), Vec3(  0.0f,  90.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));
    addWall("RightWall", Vec3( 4.0f,  0.0f,  2.0f), Vec3(  0.0f, -90.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));
    addWall("Ceiling",   Vec3( 0.0f,  4.0f,  2.0f), Vec3( 90.0f,   0.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));
    addWall("Floor",     Vec3( 0.0f, -4.0f,  2.0f), Vec3(-90.0f,   0.0f, 0.0f), Vec3(5.0f, 5.0f, 1.0f));

    closedWorld.UpdateTransformHierarchy();
    closedWorld.SnapshotPreviousTransforms();

    Render::FramePacket pkt;
    extractor.Extract(closedWorld, registry, pkt);
    if ( !gpuScene.SyncFromFramePacket(pkt, registry, &closedWorld) || !accel.Build(gpuScene) )
      return false;

    std::vector<uint8_t> closedImg;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, closedImg, &accel, &hybrid) )
      return false;

    const int closedLum = (closedImg[centerIdx] + closedImg[centerIdx + 1] + closedImg[centerIdx + 2]) / 3;
    if ( closedLum > 15 )
    {
      std::cerr << "Unit test failed: Enclosed room leaked unoccluded IBL (lum=" << closedLum << ")" << std::endl;
      return false;
    }
  }

  deferred.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
