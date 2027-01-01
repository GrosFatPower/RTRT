#include "Phase0E3Tests.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Framework/Audio/AudioSourceComponent.h>
#include <RTRT/Framework/Editor/EditorCommandHistory.h>
#include <RTRT/Framework/Editor/LodEditorPanel.h>
#include <RTRT/Framework/Input/InputActionMap.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/FramePacket.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/World/EntityWorld.h>
#include <RTRT/World/Serializer.h>

#include "AudioEngine.h"
#include "PathUtils.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT::Tests
{

namespace
{

bool CheckE3( bool iCond, const char * iMsg )
{
  if ( !iCond )
    std::cerr << "Phase0E3Tests FAILED: " << iMsg << std::endl;
  return iCond;
}

Assets::Mesh BuildUvSphereMesh( uint32_t iStacks, uint32_t iSlices, float iRadius, bool iWithSkinning )
{
  Assets::Mesh mesh;
  mesh._Name = iWithSkinning ? "test_skinned_sphere" : "test_static_sphere";
  mesh._SourcePath = mesh._Name;

  constexpr float kPi = 3.14159265358979323846f;
  for ( uint32_t y = 0u; y <= iStacks; ++y )
  {
    const float v = static_cast<float>(y) / static_cast<float>(iStacks);
    const float phi = v * kPi;
    for ( uint32_t x = 0u; x <= iSlices; ++x )
    {
      const float u = static_cast<float>(x) / static_cast<float>(iSlices);
      const float theta = u * 2.0f * kPi;

      const Vec3 n(
        std::sin(phi) * std::cos(theta),
        std::cos(phi),
        std::sin(phi) * std::sin(theta));
      mesh._Vertices.push_back(n * iRadius);
      mesh._Normals.push_back(n);
      mesh._UVs.emplace_back(u, v);

      if ( iWithSkinning )
      {
        const float t = std::clamp(v, 0.0f, 1.0f);
        mesh._Joints.emplace_back(0, 1, 2, 0);
        mesh._Weights.emplace_back(1.0f - t, t * 0.7f, t * 0.3f, 0.0f);
      }
    }
  }

  const uint32_t row = iSlices + 1u;
  for ( uint32_t y = 0u; y < iStacks; ++y )
  {
    for ( uint32_t x = 0u; x < iSlices; ++x )
    {
      const int i0 = static_cast<int>(y * row + x);
      const int i1 = static_cast<int>(i0 + 1);
      const int i2 = static_cast<int>(( y + 1u ) * row + x);
      const int i3 = static_cast<int>(i2 + 1);

      if ( y != 0u )
      {
        mesh._Indices.emplace_back(i0, i0, i0);
        mesh._Indices.emplace_back(i2, i2, i2);
        mesh._Indices.emplace_back(i1, i1, i1);
      }
      if ( y != ( iStacks - 1u ) )
      {
        mesh._Indices.emplace_back(i1, i1, i1);
        mesh._Indices.emplace_back(i2, i2, i2);
        mesh._Indices.emplace_back(i3, i3, i3);
      }
    }
  }

  mesh.ComputeBounds();
  return mesh;
}

struct TestEnemyTagComponent
{
  int _Hp = 100;
  std::string _Archetype = "grunt";
};

void RegisterTestEnemyPool( World::EntityWorld & ioWorld )
{
  World::ComponentHooks<TestEnemyTagComponent> hooks;
  hooks._Serialize = []( const TestEnemyTagComponent & iC, World::JsonArchiveWriter & ioW )
  {
    ioW.WriteInt("hp", iC._Hp);
    ioW.WriteString("archetype", iC._Archetype);
  };
  hooks._Deserialize = []( TestEnemyTagComponent & oC, const World::JsonArchiveReader & iR )
  {
    oC._Hp        = iR.ReadInt("hp", oC._Hp);
    oC._Archetype = iR.ReadString("archetype", oC._Archetype);
  };
  ioWorld.RegisterComponentPool<TestEnemyTagComponent>("testEnemyTag", std::move(hooks));
}

} // namespace

// ----------------------------------------------------------------------------
// Test 1: QEM MeshSimplifier (Static + Skinned), lod:// Round-Trip,
//         LodGroupComponent +/-10% Hysteresis & GpuScene Skinned Slice Growth
// ----------------------------------------------------------------------------
bool TestMeshSimplifierAndLodGroupHysteresis()
{
  // 1. Static UV mesh QEM simplification
  Assets::Mesh staticSphere = BuildUvSphereMesh(16u, 24u, 1.0f, false);
  const uint32_t staticInputTris = static_cast<uint32_t>(staticSphere.TriangleCount());
  Assets::SimplifyOptions opts;
  opts._TargetRatio = 0.5f;
  opts._MaxError    = 0.0f;
  const Assets::SimplifyResult staticLod1 = Assets::MeshSimplifier::Simplify(staticSphere, opts);
  if ( !CheckE3(staticLod1._OutputTriangles < staticInputTris, "Static QEM must reduce triangle count") )
    return false;
  if ( !CheckE3(staticLod1._OutputTriangles <= static_cast<uint32_t>(staticInputTris * 0.65f), "Static QEM should hit ~50% ratio") )
    return false;
  if ( !CheckE3(staticLod1._Mesh._Indices.size() == staticLod1._OutputTriangles * 3u, "Output must keep 3 Vec3i corners per tri") )
    return false;

  // 2. Skinned mesh QEM simplification (verify normalized 4-bone weights)
  Assets::Registry assets;
  Assets::Skeleton skel;
  skel._Name = "test_skel";
  skel._InverseBindMatrices.resize(3u, Mat4x4(1.0f));
  skel._JointParents = { -1, 0, 1 };
  skel._JointNames   = { "Root", "Spine", "Head" };
  const Core::SkeletonHandle skelH = assets.AddSkeleton(std::move(skel), "test_skel");

  Assets::Mesh skinnedSphere = BuildUvSphereMesh(16u, 24u, 1.0f, true);
  skinnedSphere._DefaultSkeleton = skelH;
  const Core::MeshHandle lod0H = assets.AddMesh(std::move(skinnedSphere), "test_skinned_sphere");

  const std::vector<Core::MeshHandle> chain = Assets::MeshSimplifier::GenerateLodChain(assets, lod0H, { 0.5f, 0.25f });
  if ( !CheckE3(chain.size() == 3u, "GenerateLodChain must produce LOD0/LOD1/LOD2") )
    return false;

  const Assets::Mesh * lod0Mesh = assets.GetMesh(chain[0]);
  const Assets::Mesh * lod1Mesh = assets.GetMesh(chain[1]);
  const Assets::Mesh * lod2Mesh = assets.GetMesh(chain[2]);
  if ( !CheckE3(lod0Mesh && lod1Mesh && lod2Mesh, "All LOD meshes must be valid") )
    return false;
  if ( !CheckE3(lod1Mesh->TriangleCount() < lod0Mesh->TriangleCount(), "LOD1 must have fewer tris than LOD0") )
    return false;
  if ( !CheckE3(lod2Mesh->TriangleCount() < lod1Mesh->TriangleCount(), "LOD2 must have fewer tris than LOD1") )
    return false;
  if ( !CheckE3(lod2Mesh->HasSkinning(), "LOD2 must preserve skinning attributes") )
    return false;
  if ( !CheckE3(lod2Mesh->_DefaultSkeleton == skelH, "LOD2 must share base SkeletonHandle") )
    return false;

  for ( size_t i = 0u; i < lod2Mesh->_Weights.size(); ++i )
  {
    const Vec4 & w = lod2Mesh->_Weights[i];
    const float sum = w.x + w.y + w.z + w.w;
    if ( !CheckE3(std::fabs(sum - 1.0f) < 1e-3f, "LOD2 skin weights must stay normalized to 1.0") )
      return false;
  }

  // 3. LodGroupComponent +/-10% hysteresis + zero-churn steady state + lod:// serialization
  World::EntityWorld world;
  const Core::EntityHandle enemy = world.CreateEntity("SkinnedEnemy");
  if ( World::TransformComponent * tr = world.GetTransform(enemy) )
    tr->_LocalPos = Vec3(0.0f, 0.0f, 0.0f);

  World::RenderableComponent rend;
  rend._Mesh = lod0H;
  world.AddRenderable(enemy, rend);

  World::SkinInstanceComponent skin;
  skin._Skeleton = skelH;
  skin._JointMatrices.resize(3u, Mat4x4(1.0f));
  world.AddSkinInstance(enemy, skin);

  World::LodGroupComponent lod;
  lod._LevelCount      = 3u;
  lod._MaxDistances[0] = 10.0f;
  lod._MaxDistances[1] = 25.0f;
  lod._MaxDrawDistance = 50.0f;
  for ( uint32_t i = 0u; i < 3u; ++i )
  {
    lod._Meshes[i]   = chain[i];
    lod._MeshUris[i] = assets.GetMesh(chain[i])->_SourcePath;
  }
  world.AddComponent<World::LodGroupComponent>(enemy, lod);
  world.UpdateTransformHierarchy();
  world.ConsumeDirtyRenderables(); // Clear initial create dirtiness

  // Viewer at 10.5m (inside +10% hysteresis band [10..11]): must stay on LOD0, zero dirty marks
  world.UpdateLodGroups(Vec3(10.5f, 0.0f, 0.0f), 0.10f);
  if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 0u, "Must hold LOD0 inside +10% hysteresis") )
    return false;
  if ( !CheckE3(world.ConsumeDirtyRenderables().empty(), "No dirty mark when LOD does not transition") )
    return false;

  // Viewer at 12.0m (past 11.0m): transitions to LOD1
  world.UpdateLodGroups(Vec3(12.0f, 0.0f, 0.0f), 0.10f);
  if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 1u, "Must switch to LOD1 past +10%") )
    return false;
  if ( !CheckE3(world.ConsumeDirtyRenderables().size() == 1u, "Must mark dirty once on LOD transition") )
    return false;

  // Viewer at 9.5m (inside -10% band [9..10]): stays on LOD1
  world.UpdateLodGroups(Vec3(9.5f, 0.0f, 0.0f), 0.10f);
  if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 1u, "Must hold LOD1 inside -10% hysteresis") )
    return false;

  // Viewer at 30.0m: transitions to LOD2
  world.UpdateLodGroups(Vec3(30.0f, 0.0f, 0.0f), 0.10f);
  if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 2u, "Must switch to LOD2 at 30m") )
    return false;

  // Viewer at 60.0m: distance culled
  world.UpdateLodGroups(Vec3(60.0f, 0.0f, 0.0f), 0.10f);
  if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_DistanceCulled, "Must distance-cull past 55m") )
    return false;

  // Round-trip via SaveWorldToString -> LoadWorldFromString (with fresh lod:// mesh resolution)
  std::string serialized;
  if ( !CheckE3(World::Serializer::SaveWorldToString(world, assets, serialized), "SaveWorldToString failed") )
    return false;

  // Remove LOD1/LOD2 from registry to verify Serializer re-synthesizes them via lod:// URIs.
  Assets::Registry reloadAssets;
  Assets::Mesh baseCopy = BuildUvSphereMesh(16u, 24u, 1.0f, true);
  baseCopy._DefaultSkeleton = reloadAssets.AddSkeleton(Assets::Skeleton{}, "test_skel");
  reloadAssets.AddMesh(std::move(baseCopy), "test_skinned_sphere");

  World::EntityWorld reloadWorld;
  if ( !CheckE3(World::Serializer::LoadWorldFromString(serialized, reloadWorld, reloadAssets), "LoadWorldFromString failed") )
    return false;

  const Core::EntityHandle reloadedEnemy = reloadWorld.Renderables().Handles()[0];
  const World::LodGroupComponent * reloadedLod = reloadWorld.GetComponent<World::LodGroupComponent>(reloadedEnemy);
  if ( !CheckE3(reloadedLod && reloadedLod->_LevelCount == 3u, "Reloaded LodGroup must have 3 levels") )
    return false;
  if ( !CheckE3(reloadedLod->_Meshes[1].IsValid() && reloadedLod->_Meshes[2].IsValid(), "Reloaded lod:// handles must resolve") )
    return false;

  // 4. Headless Vulkan GpuScene dynamic skinned vertex slice growth (LOD2 -> LOD0)
  Gpu::DeviceCreateInfo devCI;
  devCI._AppName  = "Phase0E3LodTest";
  devCI._Headless = true;
  Gpu::Device device;
  std::string err;
  if ( device.Initialize(devCI, &err) )
  {
    Render::GpuScene gpuScene;
    if ( !CheckE3(gpuScene.Initialize(device, nullptr, &err), "GpuScene::Initialize failed") )
      return false;

    Render::Extractor extractor;
    Render::FramePacket pkt;

    // First sync at LOD2 (smaller vertex count)
    world.UpdateLodGroups(Vec3(30.0f, 0.0f, 0.0f), 0.10f);
    world.MarkRenderableDirty(enemy);
    extractor.Extract(world, assets, pkt);
    if ( !CheckE3(gpuScene.SyncFromFramePacket(pkt, assets, &world), "GpuScene sync at LOD2 failed") )
      return false;

    const uint32_t lod2VertCount = static_cast<uint32_t>(assets.GetMesh(chain[2])->_Vertices.size());
    const uint32_t lod0VertCount = static_cast<uint32_t>(assets.GetMesh(chain[0])->_Vertices.size());
    const uint32_t capAtLod2 = gpuScene.GetInstanceSkinnedVertexCapacity(enemy);
    if ( !CheckE3(capAtLod2 >= lod2VertCount && capAtLod2 < lod0VertCount, "Initial skinned slice should fit LOD2 (< LOD0)") )
      return false;

    // Transition LOD2 -> LOD0 (larger vertex count): capacity must grow without buffer overrun
    world.UpdateLodGroups(Vec3(0.0f, 0.0f, 0.0f), 0.10f);
    extractor.Extract(world, assets, pkt);
    if ( !CheckE3(gpuScene.SyncFromFramePacket(pkt, assets, &world), "GpuScene sync at LOD0 failed") )
      return false;

    const uint32_t capAtLod0 = gpuScene.GetInstanceSkinnedVertexCapacity(enemy);
    if ( !CheckE3(capAtLod0 >= lod0VertCount, "GpuScene skinned vertex slice must grow for LOD2 -> LOD0") )
      return false;

    // A throttled pose can reuse a slice only while the mesh layout is unchanged.
    world.GetSkinInstance(enemy)->_SkipGpuSkinThisFrame = true;
    world.UpdateLodGroups(Vec3(30.0f, 0.0f, 0.0f));
    extractor.Extract(world, assets, pkt);
    if ( !gpuScene.SyncFromFramePacket(pkt, assets, &world)
      || !CheckE3(gpuScene.GetActiveSkinJobCount() == 1u, "LOD0 -> LOD2 must populate the new vertex layout") )
      return false;
    world.MarkRenderableDirty(enemy);
    extractor.Extract(world, assets, pkt);
    if ( !gpuScene.SyncFromFramePacket(pkt, assets, &world)
      || !CheckE3(gpuScene.GetActiveSkinJobCount() == 0u, "Unchanged LOD2 should reuse the skinned slice") )
      return false;

    gpuScene.Shutdown();
    device.Shutdown();
  }

  // 5. Non-destructive global UpdateLodGroups parameters (distance scale, forced override, culling toggle)
  {
    world.GetComponent<World::LodGroupComponent>(enemy)->_ForcedLevel = -1;
    world.UpdateLodGroups(Vec3(6.0f, 0.0f, 0.0f), 0.10f, 1.0f, -1, true);
    if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 0u, "6m at 1.0x scale should be LOD0") )
      return false;

    world.UpdateLodGroups(Vec3(6.0f, 0.0f, 0.0f), 0.10f, 2.5f, -1, true);
    if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 1u, "6m at 2.5x scale (15m) should be LOD1") )
      return false;
    if ( !CheckE3(std::fabs(world.GetComponent<World::LodGroupComponent>(enemy)->_MaxDistances[0] - 10.0f) < 1e-4f, "Global distance scale must not mutate authored _MaxDistances") )
      return false;

    world.UpdateLodGroups(Vec3(6.0f, 0.0f, 0.0f), 0.10f, 1.0f, 2, true);
    if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ActiveLevel == 2u, "Global forced LOD2 override failed") )
      return false;
    if ( !CheckE3(world.GetComponent<World::LodGroupComponent>(enemy)->_ForcedLevel == -1, "Global forced override must not mutate entity _ForcedLevel") )
      return false;

    world.UpdateLodGroups(Vec3(60.0f, 0.0f, 0.0f), 0.10f, 1.0f, -1, false);
    if ( !CheckE3(!world.GetComponent<World::LodGroupComponent>(enemy)->_DistanceCulled, "Disabling global distance culling must prevent culling at 60m") )
      return false;
  }

  // 6. LodEditorPanel end-to-end on animated glTF (QEM batch gen, telemetry, transient N x M grid, anim LOD stats, save exclusion)
  {
    const std::string catPath = PathUtils::GetAssetPath("an-animated-cat/scene.gltf");
    World::EntityWorld catWorld;
    Assets::Registry catAssets;
    RenderSettings catSettings;
    if ( !CheckE3(Assets::Loader::LoadScene(catPath, catWorld, catAssets, catSettings), "Failed to load an-animated-cat/scene.gltf for LOD Manager test") )
      return false;

    const uint32_t initialEntityCount = catWorld.EntityCount();

    Framework::LodEditorPanel lodPanel;
    lodPanel.Authoring()._Target     = Framework::LodGenerationTarget::EntireScene;
    lodPanel.Authoring()._LevelCount = 3u;
    const uint32_t generated = lodPanel.GenerateQemLodChains(catWorld, catAssets, Core::EntityHandle::Invalid());
    if ( !CheckE3(generated >= 3u, "Expected QEM LOD chains on >= 3 cat submeshes") )
      return false;

    catWorld.UpdateLodGroups(Vec3(0.0f), 0.10f, 1.0f, 2, true);
    const Framework::LodTelemetrySnapshot tele = Framework::LodEditorPanel::ComputeTelemetry(catWorld, catAssets);
    if ( !CheckE3(tele._LodEntityCount == generated, "Telemetry _LodEntityCount mismatch") )
      return false;
    if ( !CheckE3(tele._ActiveTriangles < tele._BaseTriangles, "Forced LOD2 must reduce active triangles below LOD0 base") )
      return false;

    lodPanel.GridSettings()._Columns = 2;
    lodPanel.GridSettings()._Rows    = 2;
    const uint32_t clones = lodPanel.SpawnTestGrid(
      catWorld,
      catAssets,
      Core::EntityHandle::Invalid(),
      Vec3(0.0f, 10.0f, 40.0f),
      Vec3(0.0f, 0.0f, -1.0f));
    if ( !CheckE3(clones == 4u, "Expected 2x2 grid to spawn 4 transient clones") )
      return false;
    if ( !CheckE3(catWorld.Animators().Size() == 5u, "Expected 5 total animators (1 original + 4 clones)") )
      return false;
    if ( !CheckE3(catWorld.SkinInstances().Size() == 15u, "Expected 15 skin instances (3 submeshes x 5 cats)") )
      return false;

    catWorld.UpdateAnimationsLod(1.0f / 60.0f, catAssets, Vec3(0.0f, 10.0f, 40.0f), nullptr);
    if ( !CheckE3(catWorld.GetLastAnimLodStats()._ActiveAnimators == 5u, "AnimationLodStats must report 5 active animators") )
      return false;

    // Switching back to full-rate UpdateAnimations must clear any skipped GPU skinning flags
    catWorld.UpdateAnimations(1.0f / 60.0f, catAssets);
    if ( !CheckE3(catWorld.GetLastAnimLodStats()._SkippedGpuSkinCount == 0u, "UpdateAnimations must report 0 skipped GPU skin jobs") )
      return false;

    // World save must exclude EntityFlag_Transient clones while keeping LodGroups on original cat
    std::string savedJson;
    World::EntityWorld checkWorld;
    if ( !CheckE3(World::Serializer::SaveWorldToString(catWorld, catAssets, savedJson), "SaveWorldToString with clones failed") )
      return false;
    if ( !CheckE3(World::Serializer::LoadWorldFromString(savedJson, checkWorld, catAssets), "LoadWorldFromString after clone exclusion failed") )
      return false;
    if ( !CheckE3(checkWorld.Animators().Size() == 1u, "Saved world must exclude transient grid clone animators") )
      return false;
    if ( !CheckE3(checkWorld.EntityCount() == initialEntityCount, "Saved world must match original entity count") )
      return false;
    const auto * checkLodPool = checkWorld.TryGetPool<World::LodGroupComponent>();
    if ( !CheckE3(checkLodPool && ( checkLodPool->Size() == generated ), "Saved world must preserve authored LodGroupComponents") )
      return false;

    lodPanel.ClearSpawnedClones(catWorld);
    if ( !CheckE3(( catWorld.EntityCount() == initialEntityCount ) && ( lodPanel.SpawnedCloneCount() == 0u ), "ClearSpawnedClones must restore original entity count") )
      return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// Test 2: EditorCommandHistory GUID-Keyed Undo/Redo & Play-In-Editor (PIE)
// ----------------------------------------------------------------------------
bool TestEditorCommandHistoryGuidUndoRedoAndPie()
{
  Assets::Registry assets;
  World::EntityWorld world;
  RegisterTestEnemyPool(world);

  Framework::EditorCommandHistory history;
  history.CaptureBaseline(world, assets);

  // Create Greybox brush entity
  const Core::EntityHandle brush = world.CreateEntity("TestRamp");
  const uint64_t brushGuid = world.GetTag(brush)->_Guid;
  world.AddComponent<World::GreyboxBrushComponent>(brush, World::GreyboxBrushComponent{
    World::GreyboxShapeType::Ramp, Vec3(4.0f, 2.0f, 6.0f)
  });
  Assets::GreyboxPrimitives::SyncEntityGreyboxBrush(world, assets, brush);
  world.AddComponent<TestEnemyTagComponent>(brush, TestEnemyTagComponent{ 75, "brute" });
  world.GetTransform(brush)->_LocalPos = Vec3(1.0f, 2.0f, 3.0f);
  history.RecordSnapshot("CreateRamp", world, assets);

  // Transform edit
  world.GetTransform(brush)->_LocalPos = Vec3(10.0f, 2.0f, 3.0f);
  history.RecordSnapshot("MoveRamp", world, assets);

  // Resize brush
  world.GetComponent<World::GreyboxBrushComponent>(brush)->_Dimensions = Vec3(8.0f, 3.0f, 6.0f);
  history.RecordSnapshot("ResizeRamp", world, assets);

  // Undo resize -> dimensions back to (4,2,6)
  Core::EntityHandle sel = brush;
  if ( !CheckE3(history.Undo(world, assets, &sel), "Undo resize failed") )
    return false;
  if ( !CheckE3(sel.IsValid() && world.GetTag(sel)->_Guid == brushGuid, "Selection GUID must survive Undo") )
    return false;
  if ( !CheckE3(std::fabs(world.GetComponent<World::GreyboxBrushComponent>(sel)->_Dimensions.x - 4.0f) < 1e-4f, "Brush dim must undo to 4.0") )
    return false;

  // Undo move -> pos.x back to 1.0
  if ( !CheckE3(history.Undo(world, assets, &sel), "Undo move failed") )
    return false;
  if ( !CheckE3(std::fabs(world.GetTransform(sel)->_LocalPos.x - 1.0f) < 1e-4f, "Position must undo to 1.0") )
    return false;

  // Redo move -> pos.x back to 10.0
  if ( !CheckE3(history.Redo(world, assets, &sel), "Redo move failed") )
    return false;
  if ( !CheckE3(std::fabs(world.GetTransform(sel)->_LocalPos.x - 10.0f) < 1e-4f, "Position must redo to 10.0") )
    return false;

  // Play-In-Editor snapshot & restore (including custom component mutation)
  if ( !CheckE3(history.EnterPlayMode(world, assets), "EnterPlayMode failed") )
    return false;
  world.GetComponent<TestEnemyTagComponent>(sel)->_Hp = 12;
  world.GetTransform(sel)->_LocalPos = Vec3(99.0f, 0.0f, 0.0f);
  world.CreateEntity("SpawnedProjectile");

  if ( !CheckE3(history.ExitPlayMode(world, assets, &sel), "ExitPlayMode failed") )
    return false;
  if ( !CheckE3(world.EntityCount() == 1u, "PIE restore must discard transient spawned entities") )
    return false;
  if ( !CheckE3(world.GetComponent<TestEnemyTagComponent>(sel)->_Hp == 75, "PIE restore must revert custom component state") )
    return false;
  if ( !CheckE3(std::fabs(world.GetTransform(sel)->_LocalPos.x - 10.0f) < 1e-4f, "PIE restore must revert transform") )
    return false;

  return true;
}

// ----------------------------------------------------------------------------
// Test 3: InputActionMap Bindings, 0.12s Buffer, Radial Deadzone & JSON
// ----------------------------------------------------------------------------
bool TestInputActionMapBindingsDeadzonesAndJson()
{
  Framework::InputActionMap input;
  input.SetBufferDuration(0.12f);

  input.BindAction("Jump", { Framework::InputDeviceType::Keyboard, 32, 1.0f, 0.5f });      // Space
  input.BindAction("Jump", { Framework::InputDeviceType::GamepadButton, 0, 1.0f, 0.5f });  // A button
  input.BindAxis("MoveX", { Framework::InputDeviceType::Keyboard, 68, 65, 1.0f, 0.0f, 1.0f }); // D / A
  input.BindAxis("StickX", { Framework::InputDeviceType::GamepadAxis, 0, -1, 1.0f, 0.20f, 2.0f });

  // Frame 1: Press & release Space -> buffered press stays alive
  input.BeginFrame(0.016f);
  input.FeedKeyState(32, true);
  if ( !CheckE3(input.IsActionPressed("Jump"), "Jump should report pressed on rising edge") )
    return false;
  input.BeginFrame(0.016f);
  input.FeedKeyState(32, false);
  if ( !CheckE3(input.IsActionReleased("Jump"), "Jump should report released on falling edge") )
    return false;

  // Still inside 0.12s window -> ConsumeBufferedActionPress returns true once
  input.BeginFrame(0.05f);
  if ( !CheckE3(input.ConsumeBufferedActionPress("Jump"), "Buffered Jump press must still be valid at 0.066s") )
    return false;
  if ( !CheckE3(!input.ConsumeBufferedActionPress("Jump"), "Consumed buffer must return false second time") )
    return false;

  // Buffer expiry test
  input.BeginFrame(0.016f);
  input.FeedGamepadButton(0, true);
  input.BeginFrame(0.016f);
  input.FeedGamepadButton(0, false);
  input.BeginFrame(0.20f);
  if ( !CheckE3(!input.ConsumeBufferedActionPress("Jump"), "Buffered Jump press must expire after 0.12s") )
    return false;

  // Axis & radial deadzone tests
  input.FeedKeyState(68, true);
  if ( !CheckE3(std::fabs(input.GetAxis("MoveX") - 1.0f) < 1e-4f, "MoveX axis should read +1.0 when D down") )
    return false;

  const Vec2 insideDz = Framework::InputActionMap::ApplyRadialDeadzone(Vec2(0.10f, 0.10f), 0.20f, 2.0f);
  if ( !CheckE3(glm::length(insideDz) < 1e-5f, "Radial deadzone must zero interior stick vectors") )
    return false;
  const Vec2 outsideDz = Framework::InputActionMap::ApplyRadialDeadzone(Vec2(0.60f, 0.0f), 0.20f, 1.0f);
  if ( !CheckE3(std::fabs(outsideDz.x - 0.50f) < 1e-3f, "Radial deadzone must rescale outer stick smoothly") )
    return false;

  // JSON round-trip
  std::string json;
  if ( !CheckE3(input.SaveToJsonString(json), "SaveToJsonString failed") )
    return false;
  Framework::InputActionMap loaded;
  if ( !CheckE3(loaded.LoadFromJsonString(json), "LoadFromJsonString failed") )
    return false;
  if ( !CheckE3(std::fabs(loaded.GetBufferDuration() - 0.12f) < 1e-4f, "Loaded buffer duration mismatch") )
    return false;
  loaded.BeginFrame(0.016f);
  loaded.FeedKeyState(32, true);
  if ( !CheckE3(loaded.IsActionDown("Jump"), "Reloaded Jump binding must still work") )
    return false;

  return true;
}

// ----------------------------------------------------------------------------
// Test 4: 64-Voice Priority Stealing, Cooldowns, AudioSourceComponent & Crossfade
// ----------------------------------------------------------------------------
bool TestAudioPriorityStealingComponentsAndMusicCrossfade()
{
  AudioEngine audio; // Runs deterministically in headless virtual-voice mode without audio hardware

  ProceduralSoundDesc sfx;
  sfx._Duration = 2.0f;
  audio.RegisterProceduralSound("low_sfx", sfx, AudioBus::Sfx);
  audio.RegisterProceduralSound("crit_sfx", sfx, AudioBus::Sfx);
  audio.RegisterProceduralSound("track_a", sfx, AudioBus::Music);
  audio.RegisterProceduralSound("track_b", sfx, AudioBus::Music);

  // Fill all 64 voices with Low priority
  AudioPlayOptions lowOpts;
  lowOpts._Priority = AudioPriority::Low;
  lowOpts._Volume   = 0.5f;
  for ( uint32_t i = 0u; i < AudioEngine::kMaxVoices; ++i )
  {
    if ( !CheckE3(audio.PlaySound2DEx("low_sfx", lowOpts), "Should fill all 64 virtual voices") )
      return false;
  }

  // Steal one with Critical priority
  AudioPlayOptions critOpts;
  critOpts._Priority = AudioPriority::Critical;
  critOpts._Volume   = 1.0f;
  if ( !CheckE3(audio.PlaySound2DEx("crit_sfx", critOpts), "Critical voice must steal Low voice") )
    return false;
  if ( !CheckE3(audio.GetStats()._StolenVoicesTotal == 1u, "StolenVoicesTotal must increment to 1") )
    return false;

  // Replace remaining 63 with Critical, then confirm Low CANNOT steal Critical
  for ( uint32_t i = 0u; i < AudioEngine::kMaxVoices - 1u; ++i )
    audio.PlaySound2DEx("crit_sfx", critOpts);
  if ( !CheckE3(!audio.PlaySound2DEx("low_sfx", lowOpts), "Low voice must NOT steal Critical voice") )
    return false;

  // Retrigger cooldown check (dedicated soundId so prior voice-steal plays don't seed its cooldown)
  audio.RegisterProceduralSound("cd_sfx", sfx, AudioBus::Sfx);
  audio.StopAllSounds();
  AudioPlayOptions cdOpts;
  cdOpts._CooldownSeconds = 0.20f;
  if ( !CheckE3(audio.PlaySound2DEx("cd_sfx", cdOpts), "First cooldown play must succeed") )
    return false;
  if ( !CheckE3(!audio.PlaySound2DEx("cd_sfx", cdOpts), "Immediate repeat must be skipped by cooldown") )
    return false;
  audio.Update(0.25f);
  if ( !CheckE3(audio.PlaySound2DEx("cd_sfx", cdOpts), "Play after cooldown must succeed") )
    return false;

  // Dual-deck music crossfader curve check
  if ( !CheckE3(audio.PlayMusic("track_a", 0.0f, true), "PlayMusic track_a failed") )
    return false;
  audio.Update(0.05f);
  if ( !CheckE3(audio.GetStats()._ActiveMusicId == "track_a", "ActiveMusicId should be track_a") )
    return false;
  if ( !CheckE3(audio.PlayMusic("track_b", 1.0f, true), "Crossfade to track_b failed") )
    return false;
  audio.Update(0.5f);
  const AudioStats mid = audio.GetStats();
  if ( !CheckE3(mid._MusicDeckAGain > 0.2f && mid._MusicDeckAGain < 0.8f, "Deck A should be mid-fade-out at 0.5s") )
    return false;
  if ( !CheckE3(mid._MusicDeckBGain > 0.2f && mid._MusicDeckBGain < 0.8f, "Deck B should be mid-fade-in at 0.5s") )
    return false;
  audio.Update(0.6f);
  const AudioStats end = audio.GetStats();
  if ( !CheckE3(end._MusicDeckAGain <= 1e-4f && end._MusicDeckBGain >= 0.99f, "Crossfade must complete cleanly") )
    return false;

  // AudioSourceComponent serialization & world sync
  World::EntityWorld world;
  Assets::Registry assets;
  Framework::RegisterAudioSourceComponentPool(world);
  const Core::EntityHandle emitter = world.CreateEntity("Alarm");
  Framework::AudioSourceComponent comp;
  comp._SoundId     = "crit_sfx";
  comp._PlayOnStart = true;
  comp._Spatial3D   = true;
  world.AddComponent<Framework::AudioSourceComponent>(emitter, comp);

  std::string saved;
  if ( !CheckE3(World::Serializer::SaveWorldToString(world, assets, saved), "Save audioSource world failed") )
    return false;
  World::EntityWorld restored;
  Framework::RegisterAudioSourceComponentPool(restored);
  if ( !CheckE3(World::Serializer::LoadWorldFromString(saved, restored, assets), "Load audioSource world failed") )
    return false;
  const Core::EntityHandle rEnt = restored.Tags().Handles()[0];
  if ( !CheckE3(restored.GetComponent<Framework::AudioSourceComponent>(rEnt)->_SoundId == "crit_sfx", "Restored AudioSource SoundId mismatch") )
    return false;

  audio.StopAllSounds();
  Framework::SyncWorldAudioSources(restored, audio, 0.016f);
  if ( !CheckE3(audio.GetStats()._ActiveVoices == 1u, "SyncWorldAudioSources must trigger PlayOnStart emitter") )
    return false;

  return true;
}

} // namespace RTRT::Tests
