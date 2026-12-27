#include "Unit/WorldSerializerTests.h"

#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>
#include <RTRT/World/Serializer.h>

#include "PathUtils.h"
#include "RenderSettings.h"

#include <cmath>
#include <filesystem>
#include <glm/gtc/quaternion.hpp>
#include <iostream>

namespace RTRT::Tests
{

using namespace RTRT::Core;
using namespace RTRT::Assets;
using namespace RTRT::World;

namespace
{

bool Near3( const Vec3 & iA, const Vec3 & iB, float iEps = 1e-4f )
{
  return ( std::fabs(iA.x - iB.x) <= iEps ) &&
         ( std::fabs(iA.y - iB.y) <= iEps ) &&
         ( std::fabs(iA.z - iB.z) <= iEps );
}

} // namespace

// ----------------------------------------------------------------------------
// TestWorldSerializerRoundTrip
// ----------------------------------------------------------------------------
bool TestWorldSerializerRoundTrip()
{
  Registry srcAssets;
  EntityWorld srcWorld;

  Assets::Texture tex;
  tex._Name = "WoodTex";
  tex._SourcePath = "Assets/Textures/wood.png";
  const TextureHandle texH = srcAssets.AddTexture(std::move(tex));

  Assets::Material mat;
  mat._Name = "WoodMat";
  mat._Albedo = Vec3(0.6f, 0.4f, 0.2f);
  mat._Roughness = 0.35f;
  mat._Metallic = 0.1f;
  mat._BaseColorTex = texH;
  const MaterialHandle matH = srcAssets.AddMaterial(std::move(mat));

  Assets::Mesh mesh;
  mesh._Name = "CrateMesh";
  mesh._SourcePath = "Assets/Models/crate.obj";
  const MeshHandle meshH = srcAssets.AddMesh(std::move(mesh));

  const EntityHandle root  = srcWorld.CreateEntity("CrateGroup");
  const EntityHandle child = srcWorld.CreateEntity("CrateChild");
  srcWorld.GetTransform(root)->_LocalPos  = Vec3(2.f, 0.f, 0.f);
  srcWorld.GetTransform(child)->_LocalPos = Vec3(0.f, 3.f, 0.f);
  srcWorld.SetParent(child, root);

  RenderableComponent rend;
  rend._Mesh     = meshH;
  rend._Material = matH;
  srcWorld.AddRenderable(child, rend);

  const EntityHandle lightEnt = srcWorld.CreateEntity("SunLight");
  srcWorld.GetTransform(lightEnt)->_LocalPos = Vec3(0.f, 10.f, 0.f);
  LightComponent light;
  light._Type      = LightType::DistantLight;
  light._Intensity = 3.5f;
  srcWorld.AddLight(lightEnt, light);

  const EntityHandle camEnt = srcWorld.CreateEntity("MainCam");
  CameraComponent cam;
  cam._FovY   = 75.f;
  cam._Active = true;
  srcWorld.AddCamera(camEnt, cam);

  const EntityHandle waterEnt = srcWorld.CreateEntity("Lake");
  WaterSurfaceComponent water;
  water._Roughness = 0.08f;
  srcWorld.AddWaterSurface(waterEnt, water);

  srcWorld.UpdateTransformHierarchy();

  const std::filesystem::path tempPath = std::filesystem::temp_directory_path() / "rtrt_unit_test_roundtrip.world.json";
  if ( !Serializer::SaveWorld(tempPath.string(), srcWorld, srcAssets) )
  {
    std::cerr << "Unit test failed: Serializer::SaveWorld failed." << std::endl;
    return false;
  }

  Registry dstAssets;
  EntityWorld dstWorld;
  const bool loaded = Serializer::LoadWorld(tempPath.string(), dstWorld, dstAssets);
  std::error_code ec;
  std::filesystem::remove(tempPath, ec);

  if ( !loaded )
  {
    std::cerr << "Unit test failed: Serializer::LoadWorld failed." << std::endl;
    return false;
  }

  if ( ( dstWorld.EntityCount() != 5u ) || ( dstWorld.Renderables().Size() != 1u ) ||
       ( dstWorld.Lights().Size() != 1u ) || ( dstWorld.Cameras().Size() != 1u ) ||
       ( dstWorld.WaterSurfaces().Size() != 1u ) )
  {
    std::cerr << "Unit test failed: loaded world entity/component counts mismatch." << std::endl;
    return false;
  }

  const EntityHandle loadedChild = dstWorld.Renderables().Handles()[0];
  const Vec3 loadedWorldPos = Vec3(dstWorld.GetTransform(loadedChild)->_WorldMatrix[3]);
  if ( !Near3(loadedWorldPos, Vec3(2.f, 3.f, 0.f)) )
  {
    std::cerr << "Unit test failed: loaded hierarchy world position mismatch." << std::endl;
    return false;
  }

  const Assets::Material * loadedMat = dstAssets.GetMaterial(dstWorld.GetRenderable(loadedChild)->_Material);
  if ( !loadedMat || ( std::fabs(loadedMat->_Roughness - 0.35f) > 1e-4f ) || !loadedMat->_BaseColorTex.IsValid() )
  {
    std::cerr << "Unit test failed: loaded material/texture link mismatch." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestWorldPrefabInstantiation
// ----------------------------------------------------------------------------
bool TestWorldPrefabInstantiation()
{
  Registry assets;
  EntityWorld world;

  const EntityHandle root  = world.CreateEntity("TurretBase");
  const EntityHandle child = world.CreateEntity("TurretBarrel");
  world.GetTransform(child)->_LocalPos = Vec3(0.f, 1.f, 2.f);
  world.SetParent(child, root);
  world.UpdateTransformHierarchy();

  const std::filesystem::path prefabPath = std::filesystem::temp_directory_path() / "rtrt_unit_turret.prefab.json";
  if ( !Serializer::SavePrefab(prefabPath.string(), root, world, assets) )
  {
    std::cerr << "Unit test failed: Serializer::SavePrefab failed." << std::endl;
    return false;
  }

  const EntityHandle anchorA = world.CreateEntity("AnchorA");
  const EntityHandle anchorB = world.CreateEntity("AnchorB");
  world.GetTransform(anchorA)->_LocalPos = Vec3(10.f, 0.f, 0.f);
  world.GetTransform(anchorB)->_LocalPos = Vec3(-10.f, 0.f, 0.f);

  const EntityHandle instA = Serializer::InstantiatePrefab(prefabPath.string(), world, assets, anchorA);
  const EntityHandle instB = Serializer::InstantiatePrefab(prefabPath.string(), world, assets, anchorB);

  std::error_code ec;
  std::filesystem::remove(prefabPath, ec);

  if ( !instA.IsValid() || !instB.IsValid() || ( instA == instB ) )
  {
    std::cerr << "Unit test failed: InstantiatePrefab did not create distinct instances." << std::endl;
    return false;
  }

  const auto childrenA = world.GetChildren(instA);
  const auto childrenB = world.GetChildren(instB);
  if ( ( childrenA.size() != 1u ) || ( childrenB.size() != 1u ) )
  {
    std::cerr << "Unit test failed: instantiated prefab missing child." << std::endl;
    return false;
  }

  const Vec3 posA = Vec3(world.GetTransform(childrenA[0])->_WorldMatrix[3]);
  const Vec3 posB = Vec3(world.GetTransform(childrenB[0])->_WorldMatrix[3]);
  if ( !Near3(posA, Vec3(10.f, 1.f, 2.f)) || !Near3(posB, Vec3(-10.f, 1.f, 2.f)) )
  {
    std::cerr << "Unit test failed: instantiated prefab world positions mismatch." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestUnifiedAssetsLoader
// ----------------------------------------------------------------------------
bool TestUnifiedAssetsLoader()
{
  const std::string gltfPath = PathUtils::GetAssetPath("GLTFTests/StaticImport.gltf");
  EntityWorld world;
  Registry assets;
  RenderSettings settings;

  if ( !Assets::Loader::LoadScene(gltfPath, world, assets, settings) )
  {
    std::cerr << "Unit test failed: Assets::Loader::LoadScene failed on StaticImport.gltf." << std::endl;
    return false;
  }

  if ( ( assets.MeshCount() == 0u ) || ( world.Renderables().Size() == 0u ) || !world.GetActiveCameraEntity().IsValid() )
  {
    std::cerr << "Unit test failed: Assets::Loader::LoadScene did not populate EntityWorld & Registry." << std::endl;
    return false;
  }

  // Verify authored .scene camera pose, right-handed basis (up = +Y), FOV in degrees, and orbit distance
  {
    EntityWorld boxWorld;
    Registry boxAssets;
    RenderSettings boxSettings;
    if ( !Assets::Loader::LoadScene(PathUtils::GetAssetPath("TexturedBox.scene"), boxWorld, boxAssets, boxSettings) )
    {
      std::cerr << "Unit test failed: Assets::Loader::LoadScene failed on TexturedBox.scene." << std::endl;
      return false;
    }

    const EntityHandle camEnt = boxWorld.GetActiveCameraEntity();
    const TransformComponent * camTr = boxWorld.GetTransform(camEnt);
    const CameraComponent * camComp  = boxWorld.GetCamera(camEnt);
    if ( !camTr || !camComp )
    {
      std::cerr << "Unit test failed: TexturedBox.scene missing active camera." << std::endl;
      return false;
    }

    const glm::quat q(camTr->_LocalRot.w, camTr->_LocalRot.x, camTr->_LocalRot.y, camTr->_LocalRot.z);
    const Vec3 forward = q * Vec3(0.0f, 0.0f, -1.0f);
    const Vec3 up      = q * Vec3(0.0f, 1.0f, 0.0f);

    if ( !Near3(camTr->_LocalPos, Vec3(0.0f, 0.0f, -5.0f))
      || !Near3(forward, Vec3(0.0f, 0.0f, 1.0f), 1e-3f)
      || !Near3(up, Vec3(0.0f, 1.0f, 0.0f), 1e-3f)
      || ( std::abs(camComp->_FovY - 80.0f) > 1e-3f )
      || ( std::abs(camComp->_OrbitDistance - 5.0f) > 1e-3f ) )
    {
      std::cerr << "Unit test failed: TexturedBox.scene camera pose/FOV/orbitDistance mismatch." << std::endl;
      return false;
    }
  }

  // Verify animated & skinned glTF import (an-animated-cat/scene.gltf): hierarchy, Animator, SkinInstance,
  // paused dirty suppression, paused timeline scrubbing, and Serializer undo/redo round-trip
  {
    const std::string catPath = PathUtils::GetAssetPath("an-animated-cat/scene.gltf");
    EntityWorld catWorld;
    Registry catAssets;
    RenderSettings catSettings;
    if ( !Assets::Loader::LoadScene(catPath, catWorld, catAssets, catSettings) )
    {
      std::cerr << "Unit test failed: Assets::Loader::LoadScene failed on an-animated-cat/scene.gltf." << std::endl;
      return false;
    }

    if ( ( catAssets.AnimClipCount() == 0u )
      || ( catAssets.SkeletonCount() == 0u )
      || ( catWorld.Animators().Size() == 0u )
      || ( catWorld.SkinInstances().Size() == 0u )
      || catWorld.GetActiveCameraEntity().IsValid() )
    {
      std::cerr << "Unit test failed: Animated glTF missing animators/skins or had unexpected explicit camera." << std::endl;
      return false;
    }

    const EntityHandle animEnt = catWorld.Animators().Handles().front();
    const EntityHandle skinEnt = catWorld.SkinInstances().Handles().front();
    const SkinInstanceComponent * skin0 = catWorld.GetSkinInstance(skinEnt);
    if ( !skin0 || skin0->_PosedVertices.empty() )
    {
      std::cerr << "Unit test failed: Animated glTF initial posed vertices missing on load." << std::endl;
      return false;
    }
    const std::vector<Vec3> poseAtT0 = skin0->_PosedVertices;
    catWorld.ConsumeDirtyRenderables();

    // Advance animation by 0.35s and verify posed vertices move
    catWorld.UpdateAnimations(0.35f, catAssets);
    catWorld.UpdateTransformHierarchy();
    catWorld.UpdateSkinning(catAssets, true);
    catWorld.ConsumeDirtyRenderables();

    const SkinInstanceComponent * skin1 = catWorld.GetSkinInstance(skinEnt);
    float maxVertexDelta = 0.0f;
    for ( size_t v = 0u; v < poseAtT0.size(); ++v )
      maxVertexDelta = std::max(maxVertexDelta, glm::length(skin1->_PosedVertices[v] - poseAtT0[v]));
    if ( maxVertexDelta < 1e-2f )
    {
      std::cerr << "Unit test failed: Animated glTF posed vertices did not move after UpdateAnimations." << std::endl;
      return false;
    }

    // Pause animator: next tick must NOT dirty renderables (keeps PathTracer accumulation stable)
    AnimatorComponent * animComp = catWorld.GetAnimator(animEnt);
    animComp->_Playing = false;
    catWorld.UpdateAnimations(0.10f, catAssets);
    catWorld.UpdateTransformHierarchy();
    catWorld.UpdateSkinning(catAssets, false);
    if ( !catWorld.ConsumeDirtyRenderables().empty() )
    {
      std::cerr << "Unit test failed: Paused skinned glTF unexpectedly marked renderables dirty." << std::endl;
      return false;
    }

    // Scrub back to t = 0.0 while paused via EvaluateAnimatorPose -> must restore t = 0.0 posed vertices
    animComp->_Time = 0.0f;
    catWorld.EvaluateAnimatorPose(animEnt, catAssets, true);
    catWorld.UpdateTransformHierarchy();
    catWorld.UpdateSkinning(catAssets, true);
    float maxResetErr = 0.0f;
    for ( size_t v = 0u; v < poseAtT0.size(); ++v )
      maxResetErr = std::max(maxResetErr, glm::length(catWorld.GetSkinInstance(skinEnt)->_PosedVertices[v] - poseAtT0[v]));
    if ( maxResetErr > 1e-3f )
    {
      std::cerr << "Unit test failed: Paused EvaluateAnimatorPose scrub to t=0 mismatch (err=" << maxResetErr << ")." << std::endl;
      return false;
    }

    // Verify in-memory World::Serializer round-trip preserves Animators and SkinInstances
    std::string snapshotJson;
    EntityWorld restoredWorld;
    if ( !Serializer::SaveWorldToString(catWorld, catAssets, snapshotJson)
      || !Serializer::LoadWorldFromString(snapshotJson, restoredWorld, catAssets)
      || ( restoredWorld.Animators().Size() != catWorld.Animators().Size() )
      || ( restoredWorld.SkinInstances().Size() != catWorld.SkinInstances().Size() ) )
    {
      std::cerr << "Unit test failed: World::Serializer round-trip lost Animators or SkinInstances." << std::endl;
      return false;
    }
  }

  return true;
}

} // namespace RTRT::Tests
