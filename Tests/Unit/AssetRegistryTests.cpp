#include "Unit/AssetRegistryTests.h"

#include <RTRT/Assets/Registry.h>

#include <cmath>
#include <iostream>

namespace RTRT::Tests
{

using namespace RTRT::Core;
using namespace RTRT::Assets;

// ----------------------------------------------------------------------------
// TestAssetRegistryMeshesAndDedup
// ----------------------------------------------------------------------------
bool TestAssetRegistryMeshesAndDedup()
{
  Registry registry;

  Assets::Mesh tri;
  tri._Name = "UnitTriangle";
  tri._SourcePath = "Assets/Models/unit_tri.obj";
  tri._Vertices = { Vec3(-1.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 2.f, 0.f) };
  tri._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  tri._Indices  = { Vec3i(0, 0, -1), Vec3i(1, 1, -1), Vec3i(2, 2, -1) };

  const MeshHandle h1 = registry.AddMesh(std::move(tri));
  if ( !h1.IsValid() || ( registry.MeshCount() != 1u ) )
  {
    std::cerr << "Unit test failed: AddMesh failed." << std::endl;
    return false;
  }

  const Assets::Mesh * fetched = registry.GetMesh(h1);
  if ( !fetched || ( fetched->TriangleCount() != 1u ) )
  {
    std::cerr << "Unit test failed: GetMesh returned invalid mesh." << std::endl;
    return false;
  }
  if ( ( std::fabs(fetched->_LocalBounds._Low.x + 1.f) > 1e-5f ) || ( std::fabs(fetched->_LocalBounds._High.y - 2.f) > 1e-5f ) )
  {
    std::cerr << "Unit test failed: AddMesh did not compute local bounds." << std::endl;
    return false;
  }

  // Deduplication by key/source path should return the exact same handle.
  Assets::Mesh duplicate;
  duplicate._Name = "UnitTriangleDup";
  duplicate._SourcePath = "Assets/Models/unit_tri.obj";
  const MeshHandle hDup = registry.AddMesh(std::move(duplicate));
  if ( ( hDup != h1 ) || ( registry.MeshCount() != 1u ) )
  {
    std::cerr << "Unit test failed: AddMesh deduplication failed." << std::endl;
    return false;
  }

  if ( registry.FindMesh("Assets/Models/unit_tri.obj") != h1 )
  {
    std::cerr << "Unit test failed: FindMesh failed." << std::endl;
    return false;
  }

  // Removing and re-adding must invalidate the old handle and issue a new generation.
  if ( !registry.RemoveMesh(h1) || ( registry.GetMesh(h1) != nullptr ) || ( registry.MeshCount() != 0u ) )
  {
    std::cerr << "Unit test failed: RemoveMesh failed." << std::endl;
    return false;
  }

  Assets::Mesh tri2;
  tri2._SourcePath = "Assets/Models/unit_tri.obj";
  const MeshHandle h2 = registry.AddMesh(std::move(tri2));
  if ( !h2.IsValid() || ( h2 == h1 ) || ( h2._Index != h1._Index ) || ( h2._Generation == h1._Generation ) )
  {
    std::cerr << "Unit test failed: re-added mesh did not bump handle generation." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestAssetRegistryDirtyTracking
// ----------------------------------------------------------------------------
bool TestAssetRegistryDirtyTracking()
{
  Registry registry;

  Assets::Texture tex;
  tex._Name = "Checker";
  tex._Width = 2;
  tex._Height = 2;
  tex._Channels = 4;
  tex._PixelsU8.assign(16u, 255u);
  const TextureHandle texHandle = registry.AddTexture(std::move(tex));

  Assets::Material mat;
  mat._Name = "Gold";
  mat._Albedo = Vec3(1.f, 0.85f, 0.3f);
  mat._Metallic = 1.0f;
  mat._Roughness = 0.2f;
  mat._BaseColorTex = texHandle;
  const MaterialHandle matHandle = registry.AddMaterial(std::move(mat));

  const auto dirtyTex = registry.ConsumeDirtyTextures();
  const auto dirtyMat = registry.ConsumeDirtyMaterials();
  if ( ( dirtyTex.size() != 1u ) || ( dirtyTex[0] != texHandle ) || ( dirtyMat.size() != 1u ) || ( dirtyMat[0] != matHandle ) )
  {
    std::cerr << "Unit test failed: newly added assets were not reported dirty." << std::endl;
    return false;
  }

  // Consuming again without changes must be empty.
  if ( !registry.ConsumeDirtyMaterials().empty() || !registry.ConsumeDirtyTextures().empty() )
  {
    std::cerr << "Unit test failed: dirty lists were not cleared after consume." << std::endl;
    return false;
  }

  // Mutating material and marking dirty.
  Assets::Material * mutableMat = registry.GetMaterial(matHandle);
  if ( !mutableMat )
    return false;
  mutableMat->_Roughness = 0.4f;
  registry.MarkMaterialDirty(matHandle);
  registry.MarkMaterialDirty(matHandle); // Deduplicated in dirty set.

  const auto dirtyMat2 = registry.ConsumeDirtyMaterials();
  if ( ( dirtyMat2.size() != 1u ) || ( dirtyMat2[0] != matHandle ) )
  {
    std::cerr << "Unit test failed: MarkMaterialDirty tracking mismatch." << std::endl;
    return false;
  }

  // Removing records handle in removed list and strips it from dirty list.
  registry.MarkMaterialDirty(matHandle);
  registry.RemoveMaterial(matHandle);
  if ( !registry.ConsumeDirtyMaterials().empty() )
  {
    std::cerr << "Unit test failed: removed material remained in dirty list." << std::endl;
    return false;
  }
  const auto removedMat = registry.ConsumeRemovedMaterials();
  if ( ( removedMat.size() != 1u ) || ( removedMat[0] != matHandle ) )
  {
    std::cerr << "Unit test failed: removed material was not recorded." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestAssetRegistryAllAssetTypes
// ----------------------------------------------------------------------------
bool TestAssetRegistryAllAssetTypes()
{
  Registry registry;

  Assets::Skeleton skel;
  skel._Name = "HeroRig";
  skel._JointNames = { "Root", "Spine" };
  skel._JointParents = { -1, 0 };
  skel._InverseBindMatrices = { Mat4x4(1.f), Mat4x4(1.f) };
  const SkeletonHandle skelH = registry.AddSkeleton(std::move(skel));

  Assets::AnimationClip clip;
  clip._Name = "Idle";
  clip._Duration = 2.0f;
  const AnimClipHandle clipH = registry.AddAnimClip(std::move(clip));

  Assets::EnvMap env;
  env._Name = "StudioHDR";
  env._Width = 2;
  env._Height = 1;
  env._RawRGB = { 1.f, 1.f, 1.f, 0.5f, 0.5f, 0.5f };
  env._TotalWeight = 1.5f;
  const EnvMapHandle envH = registry.AddEnvMap(std::move(env));

  if ( !registry.GetSkeleton(skelH) || ( registry.GetSkeleton(skelH)->JointCount() != 2u ) )
  {
    std::cerr << "Unit test failed: Skeleton registration failed." << std::endl;
    return false;
  }
  if ( !registry.GetAnimClip(clipH) || ( std::fabs(registry.GetAnimClip(clipH)->_Duration - 2.0f) > 1e-5f ) )
  {
    std::cerr << "Unit test failed: AnimationClip registration failed." << std::endl;
    return false;
  }
  if ( !registry.GetEnvMap(envH) || !registry.GetEnvMap(envH)->IsValid() )
  {
    std::cerr << "Unit test failed: EnvMap registration failed." << std::endl;
    return false;
  }

  registry.Clear();
  if ( ( registry.SkeletonCount() != 0u ) || ( registry.AnimClipCount() != 0u ) || ( registry.EnvMapCount() != 0u ) )
  {
    std::cerr << "Unit test failed: Registry::Clear did not reset all pools." << std::endl;
    return false;
  }

  return true;
}

} // namespace RTRT::Tests
