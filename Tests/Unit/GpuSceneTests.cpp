#include "Unit/GpuSceneTests.h"

#include "RTRT/Assets/Loader.h"
#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/World/EntityWorld.h"
#include "PathUtils.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT
{
namespace Tests
{

// ----------------------------------------------------------------------------
// TestGpuSceneSyncAndBindless
// ----------------------------------------------------------------------------

bool TestGpuSceneSyncAndBindless()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_GpuSceneTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Render::GpuScene gpuScene;
  std::string err;
  if ( !gpuScene.Initialize(device, nullptr, &err) )
  {
    std::cerr << "Unit test failed: GpuScene::Initialize failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  // 1. Add texture, material, mesh, envmap
  Assets::Texture tex;
  tex._Name = "Checker2x2";
  tex._Width = 2;
  tex._Height = 2;
  tex._Channels = 4;
  tex._PixelsU8 = {
    255, 0, 0, 255,   0, 255, 0, 255,
    0, 0, 255, 255,   255, 255, 255, 255
  };
  const Core::TextureHandle texHandle = registry.AddTexture(std::move(tex), "checker2x2");

  Assets::Material mat;
  mat._Name = "PbrTest";
  mat._Albedo = Vec3(0.8f, 0.2f, 0.1f);
  mat._Metallic = 0.75f;
  mat._Roughness = 0.25f;
  mat._BaseColorTex = texHandle;
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "pbr_test");

  Assets::Mesh mesh;
  mesh._Name = "UnitTri";
  mesh._Vertices = { Vec3(0.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  mesh._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  mesh._UVs      = { Vec2(0.f, 0.f), Vec2(1.f, 0.f), Vec2(0.f, 1.f) };
  mesh._Indices  = { Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2) };
  mesh.ComputeBounds();
  const Core::MeshHandle meshHandle = registry.AddMesh(std::move(mesh), "unit_tri");

  Assets::EnvMap env;
  env._Name = "TinyEnv";
  env._Width = 2;
  env._Height = 2;
  env._RawRGB = { 1.f, 1.f, 1.f,  2.f, 2.f, 2.f,  0.5f, 0.5f, 0.5f,  1.f, 0.5f, 0.25f };
  env._CDF = { 0.25f, 0.5f, 0.75f, 1.0f };
  registry.AddEnvMap(std::move(env), "tiny_env");

  // 2. Add entities + light
  const Core::EntityHandle e1 = world.CreateEntity("TriA");
  world.GetTransform(e1)->_LocalPos = Vec3(1.f, 2.f, 3.f);
  world.MarkTransformDirty(e1);
  World::RenderableComponent r1;
  r1._Mesh = meshHandle;
  r1._Material = matHandle;
  world.AddRenderable(e1, r1);

  const Core::EntityHandle lightEnt = world.CreateEntity("SunLight");
  world.GetTransform(lightEnt)->_LocalPos = Vec3(0.f, 10.f, 0.f);
  world.MarkTransformDirty(lightEnt);
  World::LightComponent lc;
  lc._Emission = Vec3(5.f, 5.f, 4.f);
  lc._Intensity = 2.0f;
  world.AddLight(lightEnt, lc);

  // Frame 1
  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();
  Render::FramePacket pkt1;
  extractor.Extract(world, registry, pkt1);
  if ( !gpuScene.SyncFromFramePacket(pkt1, registry, &world) )
    return false;

  const Render::GpuSceneAddresses & addr = gpuScene.GetAddresses();
  if ( ( addr._VerticesAddr == 0u ) || ( addr._IndicesAddr == 0u )
    || ( addr._MaterialsAddr == 0u ) || ( addr._InstancesAddr == 0u )
    || ( addr._LightsAddr == 0u )
    || ( addr._InstanceCount != 1u ) || ( addr._MaterialCount != 1u ) || ( addr._LightCount != 1u )
    || ( addr._EnvMapTexIdx == Gpu::Device::kInvalidBindlessIndex )
    || ( addr._EnvMapCdfTexIdx == Gpu::Device::kInvalidBindlessIndex ) )
  {
    std::cerr << "Unit test failed: GpuScene addresses or counts invalid after Frame 1." << std::endl;
    return false;
  }

  const uint32_t bindlessIdx = gpuScene.GetBindlessTextureIndex(texHandle);
  if ( bindlessIdx == Gpu::Device::kInvalidBindlessIndex )
  {
    std::cerr << "Unit test failed: texture bindless index invalid." << std::endl;
    return false;
  }

  // Verify GpuMaterialData readback from GPU
  Render::GpuMaterialData gpuMat;
  if ( !device.ReadbackBuffer(gpuScene.GetMaterialBuffer(), &gpuMat, sizeof(gpuMat)) )
    return false;
  if ( ( gpuMat._BaseColorTexIdx != bindlessIdx )
    || ( std::abs(gpuMat._Metallic - 0.75f) > 1e-5f )
    || ( std::abs(gpuMat._Roughness - 0.25f) > 1e-5f ) )
  {
    std::cerr << "Unit test failed: GpuMaterialData GPU readback mismatch." << std::endl;
    return false;
  }

  // Frame 2: Move entity e1 and verify _PrevWorldMatrix vs _WorldMatrix in GPU SSBO
  world.SnapshotPreviousTransforms();
  world.GetTransform(e1)->_LocalPos = Vec3(4.f, 5.f, 6.f);
  world.MarkTransformDirty(e1);
  world.UpdateTransformHierarchy();
  Render::FramePacket pkt2;
  extractor.Extract(world, registry, pkt2);
  if ( !gpuScene.SyncFromFramePacket(pkt2, registry, &world) )
    return false;

  Render::GpuInstanceData gpuInst;
  if ( !device.ReadbackBuffer(gpuScene.GetInstanceBuffer(), &gpuInst, sizeof(gpuInst)) )
    return false;

  const Vec3 curPos(gpuInst._WorldMatrix[3]);
  const Vec3 prevPos(gpuInst._PrevWorldMatrix[3]);
  if ( ( glm::length(curPos - Vec3(4.f, 5.f, 6.f)) > 1e-4f )
    || ( glm::length(prevPos - Vec3(1.f, 2.f, 3.f)) > 1e-4f ) )
  {
    std::cerr << "Unit test failed: GpuInstanceData _WorldMatrix / _PrevWorldMatrix mismatch." << std::endl;
    return false;
  }

  // Frame 3: no transform delta. Motion must expire in the GPU buffer.
  Render::FramePacket stationary;
  if ( !gpuScene.SyncFromFramePacket(stationary, registry, &world)
    || !device.ReadbackBuffer(gpuScene.GetInstanceBuffer(), &gpuInst, sizeof(gpuInst))
    || gpuInst._PrevWorldMatrix != gpuInst._WorldMatrix )
  {
    std::cerr << "Unit test failed: stationary instance retained stale motion." << std::endl;
    return false;
  }

  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestGpuSceneComputeSkinning
// ----------------------------------------------------------------------------

bool TestGpuSceneComputeSkinning()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_GpuSkinningTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  Render::GpuScene gpuScene;
  std::string err;
  if ( !gpuScene.Initialize(device, &compiler, &err) )
  {
    std::cerr << "Unit test failed: GpuScene::Initialize failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  // Shared immutable skinned triangle
  Assets::Mesh mesh;
  mesh._Name = "SkinnedTri";
  mesh._Vertices = { Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f), Vec3(0.f, 0.f, 0.f) };
  mesh._Normals  = { Vec3(1.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f) };
  mesh._UVs      = { Vec2(0.f, 0.f), Vec2(1.f, 0.f), Vec2(0.f, 1.f) };
  mesh._Indices  = { Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2) };
  mesh._Joints   = { Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0) };
  mesh._Weights  = { Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f) };
  mesh.ComputeBounds();
  const Core::MeshHandle meshHandle = registry.AddMesh(std::move(mesh), "skinned_tri");

  Assets::Material mat;
  mat._Name = "Default";
  const Core::MaterialHandle matHandle = registry.AddMaterial(std::move(mat), "default");

  // Entity A: pure translation (+10, 0, 0)
  const Core::EntityHandle entA = world.CreateEntity("SkinnedA");
  World::RenderableComponent rA;
  rA._Mesh = meshHandle;
  rA._Material = matHandle;
  world.AddRenderable(entA, rA);
  World::SkinInstanceComponent skinA;
  skinA._JointMatrices = { glm::translate(Mat4x4(1.f), Vec3(10.f, 0.f, 0.f)) };
  world.AddSkinInstance(entA, skinA);

  // Entity B: 90 deg CCW rotation around Z + translation (0, 5, 0)
  // (1, 0, 0) -> (0, 1, 0) + (0, 5, 0) = (0, 6, 0); normal (1, 0, 0) -> (0, 1, 0)
  const Core::EntityHandle entB = world.CreateEntity("SkinnedB");
  World::RenderableComponent rB;
  rB._Mesh = meshHandle;
  rB._Material = matHandle;
  world.AddRenderable(entB, rB);
  World::SkinInstanceComponent skinB;
  Mat4x4 rotZ90 = glm::rotate(Mat4x4(1.f), static_cast<float>(M_PI * 0.5), Vec3(0.f, 0.f, 1.f));
  skinB._JointMatrices = { glm::translate(Mat4x4(1.f), Vec3(0.f, 5.f, 0.f)) * rotZ90 };
  world.AddSkinInstance(entB, skinB);

  world.UpdateTransformHierarchy();
  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
    return false;

  if ( gpuScene.GetActiveSkinJobCount() != 2u )
  {
    std::cerr << "Unit test failed: expected 2 active skin jobs, got " << gpuScene.GetActiveSkinJobCount() << std::endl;
    return false;
  }

  // Execute GPU compute skinning via RenderGraph
  Gpu::RenderGraph graph;
  graph.ImportBuffer("MegaVertices", gpuScene.GetVertexBuffer(), Gpu::ResourceState::TransferDst);
  gpuScene.RecordSkinningPasses(graph);
  graph.AddTransferPass(
    "PrepareReadback",
    { Gpu::PassResourceAccess::ReadBuffer(gpuScene.GetVertexBuffer(), Gpu::ResourceState::TransferSrc) },
    []( Gpu::CommandList & ) {});
  graph.Compile();

  if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(device, ioCmd, true);
  }) )
  {
    std::cerr << "Unit test failed: GPU skinning ExecuteImmediate failed." << std::endl;
    return false;
  }

  // Read back posed vertices for Entity A and Entity B from the shared mega-vertex buffer
  const uint32_t offsetA = gpuScene.GetInstanceVertexOffset(entA);
  const uint32_t offsetB = gpuScene.GetInstanceVertexOffset(entB);
  if ( ( offsetA == 0u ) || ( offsetB == 0u ) || ( offsetA == offsetB ) )
  {
    std::cerr << "Unit test failed: invalid distinct skinned vertex offsets." << std::endl;
    return false;
  }

  std::vector<Render::GpuVertex> bindVerts(3);
  std::vector<Render::GpuVertex> vertsA(3);
  std::vector<Render::GpuVertex> vertsB(3);
  device.ReadbackBuffer(gpuScene.GetVertexBuffer(), bindVerts.data(), 3 * sizeof(Render::GpuVertex), 0);
  device.ReadbackBuffer(gpuScene.GetVertexBuffer(), vertsA.data(), 3 * sizeof(Render::GpuVertex), offsetA * sizeof(Render::GpuVertex));
  device.ReadbackBuffer(gpuScene.GetVertexBuffer(), vertsB.data(), 3 * sizeof(Render::GpuVertex), offsetB * sizeof(Render::GpuVertex));

  // Immutable bind pose vertex 0 must remain (1, 0, 0)
  if ( std::abs(bindVerts[0]._PosX - 1.f) > 1e-4f || std::abs(bindVerts[0]._PosY) > 1e-4f )
  {
    std::cerr << "Unit test failed: immutable bind-pose vertex was overwritten." << std::endl;
    return false;
  }

  // Entity A vertex 0: (1, 0, 0) + (10, 0, 0) = (11, 0, 0)
  if ( std::abs(vertsA[0]._PosX - 11.f) > 1e-4f || std::abs(vertsA[0]._PosY) > 1e-4f )
  {
    std::cerr << "Unit test failed: Entity A skinned vertex 0 mismatch: ("
              << vertsA[0]._PosX << ", " << vertsA[0]._PosY << ", " << vertsA[0]._PosZ << ")" << std::endl;
    return false;
  }

  // Entity B vertex 0: rotZ90((1,0,0)) + (0,5,0) = (0, 6, 0), normal = (0, 1, 0)
  if ( std::abs(vertsB[0]._PosX - 0.f) > 1e-4f
    || std::abs(vertsB[0]._PosY - 6.f) > 1e-4f
    || std::abs(vertsB[0]._NormX - 0.f) > 1e-4f
    || std::abs(vertsB[0]._NormY - 1.f) > 1e-4f )
  {
    std::cerr << "Unit test failed: Entity B skinned vertex 0 mismatch: pos=("
              << vertsB[0]._PosX << ", " << vertsB[0]._PosY << ", " << vertsB[0]._PosZ
              << ") norm=(" << vertsB[0]._NormX << ", " << vertsB[0]._NormY << ", " << vertsB[0]._NormZ << ")" << std::endl;
    return false;
  }

  // Enable velocity after allocation, skip a pose, then advance one unit over 50 ms.
  Render::FramePacket motion;
  motion._MotionDeltaSeconds = 0.01f;
  for ( const auto & delta : pkt._UpdatedInstances )
    if ( delta._Entity == entA || delta._Entity == entB )
      motion._UpdatedInstances.push_back(delta);
  if ( motion._UpdatedInstances.size() != 2u )
    return false;
  auto & first = motion._UpdatedInstances[0];
  auto & weapon = motion._UpdatedInstances[1];
  weapon._ViewModelFill = true;
  auto checkVelocity = [&]( float iExpected ) {
    const auto offset = gpuScene.GetVelocityOffset(gpuScene.GetInstanceIndex(first._Entity));
    Render::GpuVertex v;
    return offset && !gpuScene.GetVelocityOffset(gpuScene.GetInstanceIndex(weapon._Entity))
        && device.ReadbackBuffer(gpuScene.GetVertexBuffer(), &v, sizeof(v), offset * sizeof(v))
        && std::abs(v._PosX - iExpected) < 1e-3f;
  };
  if ( !gpuScene.SyncFromFramePacket(motion, registry, &world)
    || !gpuScene.ExecutePendingSkinningImmediate() || !checkVelocity(0.0f) )
    return false;
  first._SkipGpuSkinThisFrame = true;
  motion._MotionDeltaSeconds = 0.02f;
  if ( !gpuScene.SyncFromFramePacket(motion, registry, &world) || gpuScene.GetActiveSkinJobCount() != 1u
    || !gpuScene.ExecutePendingSkinningImmediate() )
    return false;
  first._SkipGpuSkinThisFrame = false;
  motion._MotionDeltaSeconds = 0.03f;
  world.GetSkinInstance(first._Entity)->_JointMatrices[0][3].x += 1.0f;
  if ( !gpuScene.SyncFromFramePacket(motion, registry, &world)
    || !gpuScene.ExecutePendingSkinningImmediate() || !checkVelocity(20.0f) )
    return false;
  first._SkipGpuSkinThisFrame = true;
  if ( !gpuScene.SyncFromFramePacket(motion, registry, &world)
    || !gpuScene.ExecutePendingSkinningImmediate() || !checkVelocity(20.0f) )
    return false;

  // Switch formats on a skipped pose, then exercise the Medium distance band.
  motion._CompactVelocity = true;
  motion._MotionRange = 12.0f;
  motion._MotionHysteresis = 2.0f;
  motion._MotionDeltaSeconds = 0.125f;
  const auto slot = gpuScene.GetInstanceIndex(first._Entity);
  auto syncAt = [&]( float iDistance ) {
    motion._MotionViewer = Vec3(iDistance, 0.0f, 0.0f);
    return gpuScene.SyncFromFramePacket(motion, registry, &world)
        && gpuScene.ExecutePendingSkinningImmediate();
  };
  auto checkPacked = [&]( uint32_t iXY, uint32_t iZ ) {
    const auto offset = gpuScene.GetVelocityOffset(slot);
    uint32_t words[6] = {};
    if ( !offset || !gpuScene.HasCompactVelocity(slot)
      || !device.ReadbackBuffer(gpuScene.GetVertexBuffer(), words, sizeof(words), offset * sizeof(Render::GpuVertex)) )
      return false;
    for ( int i = 0; i < 3; ++i )
      if ( words[i * 2] != iXY || words[i * 2 + 1] != iZ )
        return false;
    return true;
  };
  if ( !syncAt(12.0f) || !checkPacked(0u, 0u) )
    return false;
  first._SkipGpuSkinThisFrame = false;
  world.GetSkinInstance(first._Entity)->_JointMatrices[0][3] += Vec4(0.125f, -0.25f, 0.5f, 0.0f);
  // Binary16 components (1, -2, 4), including the last vertex of a partial slot.
  if ( !syncAt(13.0f) || !checkPacked(0xC0003C00u, 0x4400u) )
    return false;
  first._SkipGpuSkinThisFrame = true;
  if ( !syncAt(14.0f) || !checkPacked(0xC0003C00u, 0x4400u)
    || !syncAt(14.1f) || gpuScene.GetVelocityOffset(slot)
    || !syncAt(13.0f) || gpuScene.GetVelocityOffset(slot)
    || !syncAt(12.0f) || !checkPacked(0u, 0u) )
    return false;
  motion._CompactVelocity = false;
  motion._MotionRange = 0.0f;
  if ( !syncAt(30.0f) || gpuScene.HasCompactVelocity(slot) || !checkVelocity(0.0f) )
    return false;

  // Verify end-to-end GPU skinning + exact posed BLAS update on an-animated-cat/scene.gltf
  {
    gpuScene.ClearScene();
    Assets::Registry catAssets;
    World::EntityWorld catWorld;
    Render::Extractor catExtractor;
    RenderSettings catSettings;
    if ( !Assets::Loader::LoadScene(PathUtils::GetAssetPath("an-animated-cat/scene.gltf"), catWorld, catAssets, catSettings) )
    {
      std::cerr << "Unit test failed: GpuScene cat load failed." << std::endl;
      return false;
    }

    Render::FramePacket catPkt0;
    catExtractor.Extract(catWorld, catAssets, catPkt0);
    if ( !gpuScene.SyncFromFramePacket(catPkt0, catAssets, &catWorld)
      || ( gpuScene.GetActiveSkinJobCount() == 0u )
      || !gpuScene.ExecutePendingSkinningImmediate() )
    {
      std::cerr << "Unit test failed: GpuScene initial cat skinning dispatch failed." << std::endl;
      return false;
    }

    Render::GpuAccelStruct catAccel;
    if ( !catAccel.Initialize(device, &err) )
      return false;
    catAccel.SetSkinnedAccelMode(Render::SkinnedAccelMode::ExactPosedBlas);
    if ( !catAccel.Build(gpuScene, &err, true) )
    {
      std::cerr << "Unit test failed: GpuAccelStruct initial cat ExactPosedBlas build failed: " << err << std::endl;
      return false;
    }

    const Core::EntityHandle catSkinEnt = catWorld.SkinInstances().Handles().front();
    const uint32_t catVtxOff = gpuScene.GetInstanceVertexOffset(catSkinEnt);
    const uint32_t catVtxCap = gpuScene.GetInstanceSkinnedVertexCapacity(catSkinEnt);
    if ( ( catVtxOff == 0xFFFFFFFFu ) || ( catVtxCap == 0u ) )
      return false;

    std::vector<Render::GpuVertex> gpuVertsT0(catVtxCap);
    if ( !device.ReadbackBuffer(gpuScene.GetVertexBuffer(), gpuVertsT0.data(), catVtxCap * sizeof(Render::GpuVertex), catVtxOff * sizeof(Render::GpuVertex)) )
      return false;

    // Step animation forward by 0.35s, dispatch immediate GPU skinning + in-place posed BLAS rebuild
    catWorld.UpdateAnimations(0.35f, catAssets);
    catWorld.UpdateTransformHierarchy();
    catWorld.UpdateSkinning(catAssets, false);

    Render::FramePacket catPkt1;
    catExtractor.Extract(catWorld, catAssets, catPkt1);
    if ( !gpuScene.SyncFromFramePacket(catPkt1, catAssets, &catWorld)
      || !gpuScene.ExecutePendingSkinningImmediate()
      || !catAccel.BuildExactSkinnedBlas(gpuScene, &err)
      || !catAccel.EnsureComputeBvh(gpuScene) )
    {
      std::cerr << "Unit test failed: GpuAccelStruct animated cat BuildExactSkinnedBlas / EnsureComputeBvh failed: " << err << std::endl;
      return false;
    }

    std::vector<Render::GpuVertex> gpuVertsT1(catVtxCap);
    if ( !device.ReadbackBuffer(gpuScene.GetVertexBuffer(), gpuVertsT1.data(), catVtxCap * sizeof(Render::GpuVertex), catVtxOff * sizeof(Render::GpuVertex)) )
      return false;

    float maxGpuDelta = 0.0f;
    for ( uint32_t v = 0u; v < catVtxCap; ++v )
    {
      const Vec3 p0(gpuVertsT0[v]._PosX, gpuVertsT0[v]._PosY, gpuVertsT0[v]._PosZ);
      const Vec3 p1(gpuVertsT1[v]._PosX, gpuVertsT1[v]._PosY, gpuVertsT1[v]._PosZ);
      maxGpuDelta = std::max(maxGpuDelta, glm::length(p1 - p0));
    }
    catAccel.Shutdown();

    if ( maxGpuDelta < 1e-2f )
    {
      std::cerr << "Unit test failed: GPU-skinned cat vertices did not animate (maxGpuDelta=" << maxGpuDelta << ")." << std::endl;
      return false;
    }
  }

  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
