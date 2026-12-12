#include "Unit/RenderExtractorTests.h"

#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/Simulation/BoidWorldBinding.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/ISoftwarePresenter.h>
#include <RTRT/Render/RenderConfig.h>
#include <RTRT/World/EntityWorld.h>

#include "Mesh.h"
#include "Scene.h"
#include "SoftwareRasterizer.h"

#include <cmath>
#include <iostream>

namespace RTRT::Tests
{

using namespace RTRT::Core;
using namespace RTRT::Assets;
using namespace RTRT::World;
using namespace RTRT::Render;

// ----------------------------------------------------------------------------
// TestRenderConfigLegacyBridge
// ----------------------------------------------------------------------------
bool TestRenderConfigLegacyBridge()
{
  RenderSettings src;
  src._WindowResolution       = { 2560, 1440 };
  src._RenderScale            = 75;
  src._Exposure               = 2.25f;
  src._Gamma                  = 2.2f;
  src._ShadowMapResolution    = 2048;
  src._SSRMaxSteps            = 64;
  src._Bounces                = 8;
  src._NbSamplesPerPixel      = 4;
  src._DenoisingMethod        = 3u;
  src._NbThreads              = 12u;

  const RenderConfig cfg = RenderConfig::FromLegacy(src);
  if ( ( cfg._Display._WindowResolution != Vec2i(2560, 1440) ) ||
       ( cfg._Display._RenderScale != 75 ) ||
       ( std::fabs(cfg._PostProcess._Exposure - 2.25f) > 1e-5f ) ||
       ( cfg._Deferred._ShadowMapResolution != 2048 ) ||
       ( cfg._PathTracer._Bounces != 8 ) ||
       ( cfg._PathTracer._Denoiser != PathTracerDenoiser::Oidn ) ||
       ( cfg._Software._NbThreads != 12u ) )
  {
    std::cerr << "Unit test failed: RenderConfig::FromLegacy mismatch." << std::endl;
    return false;
  }

  RenderSettings dst;
  cfg.ToLegacy(dst);
  if ( ( dst._WindowResolution != src._WindowResolution ) ||
       ( dst._RenderScale != src._RenderScale ) ||
       ( std::fabs(dst._Exposure - src._Exposure) > 1e-5f ) ||
       ( dst._ShadowMapResolution != src._ShadowMapResolution ) ||
       ( dst._Bounces != src._Bounces ) ||
       ( dst._DenoisingMethod != src._DenoisingMethod ) ||
       ( dst._NbThreads != src._NbThreads ) )
  {
    std::cerr << "Unit test failed: RenderConfig::ToLegacy round-trip mismatch." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestRenderExtractorDeltas
// ----------------------------------------------------------------------------
bool TestRenderExtractorDeltas()
{
  Registry assets;
  EntityWorld world;
  Extractor extractor;
  FramePacket packet;

  Assets::Mesh mesh;
  mesh._Name = "Tri";
  mesh._Vertices = { Vec3(0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  mesh._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  mesh._Indices  = { Vec3i(0, 0, -1), Vec3i(1, 1, -1), Vec3i(2, 2, -1) };
  const MeshHandle meshH = assets.AddMesh(std::move(mesh));

  Assets::Material mat;
  mat._Name = "Red";
  mat._Albedo = Vec3(1.f, 0.f, 0.f);
  const MaterialHandle matH = assets.AddMaterial(std::move(mat));

  const EntityHandle e1 = world.CreateEntity("E1");
  const EntityHandle e2 = world.CreateEntity("E2");
  world.AddRenderable(e1, RenderableComponent{ meshH, matH });
  world.AddRenderable(e2, RenderableComponent{ meshH, matH });
  world.UpdateTransformHierarchy();

  // Frame 1: both entities and assets should appear as deltas.
  extractor.Extract(world, assets, packet);
  if ( ( packet._FrameIndex != 1u ) || ( packet._UpdatedInstances.size() != 2u ) ||
       ( packet._DirtyMeshes.size() != 1u ) || ( packet._DirtyMaterials.size() != 1u ) )
  {
    std::cerr << "Unit test failed: Frame 1 extraction deltas mismatch." << std::endl;
    return false;
  }

  // Frame 2 (idle): no changes should produce empty deltas.
  extractor.Extract(world, assets, packet);
  if ( ( packet._FrameIndex != 2u ) || packet.HasGeometryOrInstanceChanges() || packet.HasMaterialOrTextureChanges() )
  {
    std::cerr << "Unit test failed: idle Frame 2 reported unexpected deltas." << std::endl;
    return false;
  }

  // Frame 3: move e1 and destroy e2.
  world.SnapshotPreviousTransforms();
  world.GetTransform(e1)->_LocalPos = Vec3(5.f, 0.f, 0.f);
  world.MarkTransformDirty(e1);
  world.DestroyEntity(e2);
  world.UpdateTransformHierarchy();

  extractor.Extract(world, assets, packet);
  if ( ( packet._UpdatedInstances.size() != 1u ) || ( packet._UpdatedInstances[0]._Entity != e1 ) ||
       ( packet._RemovedInstances.size() != 1u ) || ( packet._RemovedInstances[0] != e2 ) )
  {
    std::cerr << "Unit test failed: Frame 3 incremental move/remove deltas mismatch." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestRenderExtractorLegacySync
// ----------------------------------------------------------------------------
bool TestRenderExtractorLegacySync()
{
  Registry assets;
  EntityWorld world;
  Extractor extractor;
  FramePacket packet;
  Scene legacyScene;

  Assets::Mesh mesh;
  mesh._Name = "Quad";
  mesh._Vertices = { Vec3(0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  mesh._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  mesh._Indices  = { Vec3i(0, 0, -1), Vec3i(1, 1, -1), Vec3i(2, 2, -1) };
  const MeshHandle meshH = assets.AddMesh(std::move(mesh));

  Assets::Material mat;
  mat._Name = "Blue";
  mat._Albedo = Vec3(0.1f, 0.2f, 0.9f);
  const MaterialHandle matH = assets.AddMaterial(std::move(mat));

  const EntityHandle boxA = world.CreateEntity("BoxA");
  const EntityHandle boxB = world.CreateEntity("BoxB");
  world.AddRenderable(boxA, RenderableComponent{ meshH, matH });
  world.AddRenderable(boxB, RenderableComponent{ meshH, matH });
  world.GetTransform(boxA)->_LocalPos = Vec3(1.f, 2.f, 3.f);
  world.MarkTransformDirty(boxA);

  const EntityHandle lightEnt = world.CreateEntity("KeyLight");
  world.GetTransform(lightEnt)->_LocalPos = Vec3(0.f, 5.f, 0.f);
  world.AddLight(lightEnt, LightComponent{});
  world.UpdateTransformHierarchy();

  extractor.Extract(world, assets, packet);
  extractor.SyncToLegacyScene(packet, world, assets, legacyScene);

  if ( ( legacyScene.GetNbMeshes() != 1 ) || ( legacyScene.GetNbMaterials() != 1 ) ||
       ( legacyScene.GetNbMeshInstances() != 2 ) || ( legacyScene.GetNbLights() != 1 ) )
  {
    std::cerr << "Unit test failed: SyncToLegacyScene initial counts mismatch." << std::endl;
    return false;
  }

  // Move boxA and remove boxB: legacyScene should update boxA in-place and hide boxB.
  world.GetTransform(boxA)->_LocalPos = Vec3(9.f, 0.f, 0.f);
  world.MarkTransformDirty(boxA);
  world.DestroyEntity(boxB);
  world.UpdateTransformHierarchy();

  extractor.Extract(world, assets, packet);
  extractor.SyncToLegacyScene(packet, world, assets, legacyScene);

  int visibleCount = 0;
  bool foundMovedBoxA = false;
  for ( const MeshInstance & inst : legacyScene.GetMeshInstances() )
  {
    if ( inst._Visible )
    {
      ++visibleCount;
      if ( ( inst._Filename == "BoxA" ) && ( std::fabs(inst._Transform[3].x - 9.f) < 1e-4f ) )
        foundMovedBoxA = true;
    }
  }

  if ( ( visibleCount != 1 ) || !foundMovedBoxA )
  {
    std::cerr << "Unit test failed: SyncToLegacyScene incremental update/hide failed." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestBoidWorldBinding
// ----------------------------------------------------------------------------
bool TestBoidWorldBinding()
{
  Registry assets;
  EntityWorld world;
  BoidSettings settings;
  settings._Count = 16;

  BoidSimulation sim;
  sim.Initialize(settings);

  Framework::BoidWorldBinding binding;
  if ( ( 0 != binding.Attach(world, assets, settings) ) || !binding.Attached() || ( binding.GetEntities().size() != 16u ) )
  {
    std::cerr << "Unit test failed: BoidWorldBinding::Attach failed." << std::endl;
    return false;
  }

  // Shrink count: excess entities must be genuinely destroyed in EntityWorld.
  settings._Count = 6;
  sim.Resize(settings);
  binding.Attach(world, assets, settings);
  binding.SyncTransforms(world, sim, settings);
  world.UpdateTransformHierarchy();

  // Expect 1 root entity + 6 boid children = 7 live entities.
  if ( ( binding.GetEntities().size() != 6u ) || ( world.EntityCount() != 7u ) || ( world.Renderables().Size() != 6u ) )
  {
    std::cerr << "Unit test failed: BoidWorldBinding shrink did not destroy excess entities." << std::endl;
    return false;
  }

  // Detach destroys root + all boid children.
  binding.Detach(world);
  if ( binding.Attached() || ( world.EntityCount() != 0u ) )
  {
    std::cerr << "Unit test failed: BoidWorldBinding::Detach left live entities." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestSoftwareRasterizerHeadlessCpu
// Runs SoftwareRasterizer with NullSoftwarePresenter (no OpenGL context!).
// ----------------------------------------------------------------------------
bool TestSoftwareRasterizerHeadlessCpu()
{
  Scene scene;
  scene.GetCamera().Initialize(Vec3(0.f, 0.f, -3.f), Vec3(0.f, 0.f, 0.f), 60.f);
  scene.GetCamera().SetZNearFar(0.1f, 50.f);

  RTRT::Material mat;
  mat._Albedo   = Vec3(0.9f, 0.2f, 0.2f);
  mat._Emission = Vec3(0.8f, 0.0f, 0.0f);
  const int matId = scene.AddMaterial(mat, "RedHeadless");

  RTRT::Light light;
  light._Pos       = Vec3(0.f, 0.f, -2.f);
  light._Emission  = Vec3(1.f, 1.f, 1.f);
  light._Intensity = 5.f;
  scene.AddLight(light);

  std::vector<Vec3> verts = { Vec3(-1.5f, -1.5f, 0.f), Vec3(1.5f, -1.5f, 0.f), Vec3(0.f, 1.5f, 0.f),
                              Vec3(-1.5f, -1.5f, 0.f), Vec3(0.f, 1.5f, 0.f), Vec3(1.5f, -1.5f, 0.f) };
  std::vector<Vec3> norms = { Vec3(0.f, 0.f, -1.f), Vec3(0.f, 0.f, -1.f), Vec3(0.f, 0.f, -1.f),
                              Vec3(0.f, 0.f, -1.f), Vec3(0.f, 0.f, -1.f), Vec3(0.f, 0.f, -1.f) };
  std::vector<Vec2> uvs   = { Vec2(0.f, 0.f), Vec2(1.f, 0.f), Vec2(0.5f, 1.f),
                              Vec2(0.f, 0.f), Vec2(0.5f, 1.f), Vec2(1.f, 0.f) };
  std::vector<Vec3i> idx  = { Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2),
                              Vec3i(3, 3, 3), Vec3i(4, 4, 4), Vec3i(5, 5, 5) };
  const int meshId = scene.AddMesh(new RTRT::Mesh("HeadlessTri", verts, norms, uvs, idx));
  MeshInstance inst("HeadlessTriInst", meshId, matId, Mat4x4(1.f));
  scene.AddMeshInstance(inst);

  RenderSettings settings;
  settings._WindowResolution   = { 64, 64 };
  settings._RenderResolution   = { 64, 64 };
  settings._RenderScale        = 100;
  settings._EnableBackGround   = true;
  settings._BackgroundColor    = Vec3(0.1f, 0.1f, 0.2f);
  settings._EnableUniformLight = true;
  settings._ShadingType        = ShadingType::Flat;

  SoftwareRasterizer rasterizer(scene, settings);
  rasterizer.SetPresenter(std::make_unique<NullSoftwarePresenter>());
  if ( ( 0 != rasterizer.Initialize() ) || ( 0 != rasterizer.Update() ) || ( 0 != rasterizer.RenderToTexture() ) )
  {
    std::cerr << "Unit test failed: headless SoftwareRasterizer pipeline returned error." << std::endl;
    return false;
  }

  RenderImage img;
  if ( ( 0 != rasterizer.ReadbackFinalColor(img) ) || !img.IsValid() || ( img._Width != 64 ) || ( img._Height != 64 ) )
  {
    std::cerr << "Unit test failed: headless SoftwareRasterizer ReadbackFinalColor failed." << std::endl;
    return false;
  }

  // Center pixel should show the red triangle (R > B).
  const size_t centerIdx = ( static_cast<size_t>(32) * 64u + 32u ) * 4u;
  if ( img._Pixels[centerIdx + 0] <= img._Pixels[centerIdx + 2] )
  {
    std::cerr << "Unit test failed: headless SoftwareRasterizer center pixel did not rasterize red triangle." << std::endl;
    return false;
  }

  rasterizer.Done();
  return true;
}

} // namespace RTRT::Tests
