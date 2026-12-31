#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/AnimMetadata.h>
#include <RTRT/Assets/Vfs.h>
#include <RTRT/World/Serializer.h>

#include "Loader.h"
#include "Mesh.h"
#include "Scene.h"
#include "Texture.h"
#include "stb_image.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Assets
{

namespace
{

bool EndsWithInsensitive( const std::string & iStr, const std::string & iSuffix )
{
  if ( iStr.size() < iSuffix.size() )
    return false;
  const size_t offset = iStr.size() - iSuffix.size();
  for ( size_t i = 0; i < iSuffix.size(); ++i )
  {
    if ( std::tolower(static_cast<unsigned char>(iStr[offset + i])) !=
         std::tolower(static_cast<unsigned char>(iSuffix[i])) )
      return false;
  }
  return true;
}

void DecomposeMatrixTRS( const Mat4x4 & iMat, Vec3 & oPos, Vec4 & oRot, Vec3 & oScale )
{
  oPos = Vec3(iMat[3]);

  Vec3 col0(iMat[0]);
  Vec3 col1(iMat[1]);
  Vec3 col2(iMat[2]);

  oScale.x = glm::length(col0);
  oScale.y = glm::length(col1);
  oScale.z = glm::length(col2);

  glm::mat3 rotMat(1.0f);
  if ( oScale.x > 1e-6f ) rotMat[0] = col0 / oScale.x;
  if ( oScale.y > 1e-6f ) rotMat[1] = col1 / oScale.y;
  if ( oScale.z > 1e-6f ) rotMat[2] = col2 / oScale.z;

  if ( glm::determinant(rotMat) < 0.0f )
  {
    oScale.x  = -oScale.x;
    rotMat[0] = -rotMat[0];
  }

  const glm::quat q = glm::normalize(glm::quat_cast(rotMat));
  oRot = Vec4(q.x, q.y, q.z, q.w);
}

bool EqualsInsensitive( const std::string & iA, const std::string & iB )
{
  if ( iA.size() != iB.size() )
    return false;
  for ( size_t i = 0u; i < iA.size(); ++i )
  {
    if ( std::tolower(static_cast<unsigned char>(iA[i])) !=
         std::tolower(static_cast<unsigned char>(iB[i])) )
      return false;
  }
  return true;
}

} // namespace

// ----------------------------------------------------------------------------
// ModelPrefab & ModelInstance Helpers
// ----------------------------------------------------------------------------
Core::AnimClipHandle ModelPrefab::FindClip( const std::string & iName ) const noexcept
{
  for ( const ModelPrefabClip & c : _Clips )
  {
    if ( c._Name == iName )
      return c._Handle;
  }
  for ( const ModelPrefabClip & c : _Clips )
  {
    if ( EqualsInsensitive(c._Name, iName) )
      return c._Handle;
  }
  return Core::AnimClipHandle::Invalid();
}

int ModelPrefab::FindNodeIndex( const std::string & iName ) const noexcept
{
  for ( size_t i = 0u; i < _Nodes.size(); ++i )
  {
    if ( _Nodes[i]._Name == iName )
      return static_cast<int>(i);
  }
  for ( size_t i = 0u; i < _Nodes.size(); ++i )
  {
    if ( EqualsInsensitive(_Nodes[i]._Name, iName) )
      return static_cast<int>(i);
  }
  return -1;
}

Core::EntityHandle ModelInstance::FindNodeEntity( const ModelPrefab & iPrefab, const std::string & iNodeName ) const noexcept
{
  const int idx = iPrefab.FindNodeIndex(iNodeName);
  if ( ( idx >= 0 ) && ( static_cast<size_t>(idx) < _NodeEntities.size() ) )
    return _NodeEntities[static_cast<size_t>(idx)];
  return Core::EntityHandle::Invalid();
}

// ----------------------------------------------------------------------------
// LoadTextureFromFile
// ----------------------------------------------------------------------------
Core::TextureHandle Loader::LoadTextureFromFile( const std::string & iFilename,
                                                 Registry & ioAssets,
                                                 const std::string & iAssetKey )
{
  const std::string key = !iAssetKey.empty() ? iAssetKey : iFilename;
  if ( key.empty() )
    return Core::TextureHandle::Invalid();

  const Core::TextureHandle existing = ioAssets.FindTexture(key);
  if ( existing.IsValid() )
    return existing;

  std::vector<uint8_t> bytes;
  if ( !Assets::Vfs::Get().ReadBytes(iFilename, bytes) || bytes.empty() )
    return Core::TextureHandle::Invalid();

  int w = 0;
  int h = 0;
  int comp = 0;
  unsigned char * pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
  if ( !pixels || ( w <= 0 ) || ( h <= 0 ) )
  {
    if ( pixels )
      stbi_image_free(pixels);
    return Core::TextureHandle::Invalid();
  }

  Assets::Texture tex;
  tex._Name       = key;
  tex._SourcePath = iFilename;
  tex._Width      = w;
  tex._Height     = h;
  tex._Channels   = 4;
  tex._IsFloat    = false;
  const size_t byteCount = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
  tex._PixelsU8.assign(pixels, pixels + byteCount);
  stbi_image_free(pixels);

  return ioAssets.AddTexture(std::move(tex), key);
}

// ----------------------------------------------------------------------------
// LoadModelPrefab
// ----------------------------------------------------------------------------
bool Loader::LoadModelPrefab( const std::string & iFilename,
                              Registry & ioAssets,
                              ModelPrefab & oPrefab )
{
  oPrefab = ModelPrefab{};

  RTRT::Scene legacyScene;
  RenderSettings unusedSettings;
  if ( !RTRT::Loader::LoadScene(iFilename, legacyScene, unusedSettings) )
    return false;

  oPrefab._SourcePath = iFilename;

  // 1. Import Textures (namespaced by iFilename so shared names never collide)
  std::vector<Core::TextureHandle> texHandles(legacyScene.GetTextures().size());
  for ( size_t i = 0u; i < legacyScene.GetTextures().size(); ++i )
  {
    const RTRT::Texture * srcTex = legacyScene.GetTextures()[i];
    if ( !srcTex )
      continue;

    const std::string key = iFilename + "#tex_" + std::to_string(i);
    const Core::TextureHandle existing = ioAssets.FindTexture(key);
    if ( existing.IsValid() )
    {
      texHandles[i] = existing;
      continue;
    }

    Assets::Texture tex;
    tex._Name       = !srcTex->Filename().empty() ? srcTex->Filename() : key;
    tex._SourcePath = srcTex->Filename();
    tex._Width      = srcTex->GetWidth();
    tex._Height     = srcTex->GetHeight();
    tex._Channels   = srcTex->GetNbComponents();
    const size_t elemCount = static_cast<size_t>(std::max(0, tex._Width)) *
                             static_cast<size_t>(std::max(0, tex._Height)) *
                             static_cast<size_t>(std::max(0, tex._Channels));
    if ( const unsigned char * uc = srcTex->GetUCData() )
    {
      tex._IsFloat = false;
      tex._PixelsU8.assign(uc, uc + elemCount);
    }
    else if ( const float * f = srcTex->GetFData() )
    {
      tex._IsFloat = true;
      tex._PixelsF32.assign(f, f + elemCount);
    }

    texHandles[i] = ioAssets.AddTexture(std::move(tex), key);
  }

  auto mapTexHandle = [&]( float iLegacyTexId ) -> Core::TextureHandle
  {
    const int idx = static_cast<int>(iLegacyTexId);
    if ( ( idx >= 0 ) && ( idx < static_cast<int>(texHandles.size()) ) )
      return texHandles[static_cast<size_t>(idx)];
    return Core::TextureHandle::Invalid();
  };

  // 2. Import Materials (namespaced by iFilename)
  std::vector<Core::MaterialHandle> matHandles(legacyScene.GetMaterials().size());
  for ( size_t i = 0u; i < legacyScene.GetMaterials().size(); ++i )
  {
    const RTRT::Material & srcMat = legacyScene.GetMaterials()[i];
    const std::string key = iFilename + "#mat_" + std::to_string(i);
    const Core::MaterialHandle existing = ioAssets.FindMaterial(key);
    if ( existing.IsValid() )
    {
      matHandles[i] = existing;
      continue;
    }

    Assets::Material mat;
    mat._Name                 = legacyScene.FindMaterialName(static_cast<int>(i));
    if ( mat._Name.empty() )
      mat._Name = "Material_" + std::to_string(i);
    mat._Albedo               = srcMat._Albedo;
    mat._Emission             = srcMat._Emission;
    mat._Anisotropic          = srcMat._Anisotropic;
    mat._MediumColor          = srcMat._MediumColor;
    mat._MediumAnisotropy     = srcMat._MediumAnisotropy;
    mat._MediumType           = static_cast<MediumType>(static_cast<int>(srcMat._MediumType + 0.5f));
    mat._MediumDensity        = srcMat._MediumDensity;
    mat._Metallic             = srcMat._Metallic;
    mat._Roughness            = srcMat._Roughness;
    mat._Subsurface           = srcMat._Subsurface;
    mat._SpecTint             = srcMat._SpecTint;
    mat._Sheen                = srcMat._Sheen;
    mat._SheenTint            = srcMat._SheenTint;
    mat._Clearcoat            = srcMat._Clearcoat;
    mat._ClearcoatGloss       = srcMat._ClearcoatGloss;
    mat._SpecTrans            = srcMat._SpecTrans;
    mat._IOR                  = srcMat._IOR;
    mat._Opacity              = srcMat._Opacity;
    mat._AlphaMode            = MaterialAlphaMode(srcMat);
    mat._AlphaCutoff          = srcMat._AlphaCutoff;
    mat._Reflectance          = srcMat._Reflectance;
    mat._BaseColorTex         = mapTexHandle(srcMat._BaseColorTexId);
    mat._MetallicRoughnessTex = mapTexHandle(srcMat._MetallicRoughnessTexID);
    mat._NormalMapTex         = mapTexHandle(srcMat._NormalMapTexID);
    mat._EmissionMapTex       = mapTexHandle(srcMat._EmissionMapTexID);

    matHandles[i] = ioAssets.AddMaterial(std::move(mat), key);
  }

  // 3. Import Skeletons (namespaced by iFilename)
  const auto & srcNodes = legacyScene.GetNodes();
  oPrefab._Skins.resize(legacyScene.GetSkins().size());
  std::vector<Core::SkeletonHandle> skelHandles(legacyScene.GetSkins().size());
  for ( size_t s = 0u; s < legacyScene.GetSkins().size(); ++s )
  {
    const RTRT::Skin & srcSkin = legacyScene.GetSkins()[s];
    const std::string key = iFilename + "#skel_" + std::to_string(s);
    Core::SkeletonHandle skelH = ioAssets.FindSkeleton(key);
    if ( !skelH.IsValid() )
    {
      Assets::Skeleton skel;
      skel._Name                = !srcSkin._Name.empty() ? srcSkin._Name : ( "Skin_" + std::to_string(s) );
      skel._InverseBindMatrices = srcSkin._InverseBindMatrices;

      std::unordered_map<int, int> nodeToJoint;
      for ( size_t j = 0u; j < srcSkin._JointNodeIndices.size(); ++j )
        nodeToJoint[srcSkin._JointNodeIndices[j]] = static_cast<int>(j);

      skel._JointNames.reserve(srcSkin._JointNodeIndices.size());
      skel._JointParents.reserve(srcSkin._JointNodeIndices.size());
      for ( size_t j = 0u; j < srcSkin._JointNodeIndices.size(); ++j )
      {
        const int nodeIdx = srcSkin._JointNodeIndices[j];
        if ( ( nodeIdx >= 0 ) && ( nodeIdx < static_cast<int>(srcNodes.size()) ) )
        {
          const std::string & jName = srcNodes[static_cast<size_t>(nodeIdx)]._Name;
          skel._JointNames.push_back(!jName.empty() ? jName : ( "Joint_" + std::to_string(j) ));

          int parentJoint = -1;
          int walkParent  = srcNodes[static_cast<size_t>(nodeIdx)]._ParentIndex;
          while ( ( walkParent >= 0 ) && ( walkParent < static_cast<int>(srcNodes.size()) ) )
          {
            auto it = nodeToJoint.find(walkParent);
            if ( it != nodeToJoint.end() )
            {
              parentJoint = it->second;
              break;
            }
            walkParent = srcNodes[static_cast<size_t>(walkParent)]._ParentIndex;
          }
          skel._JointParents.push_back(parentJoint);
        }
        else
        {
          skel._JointNames.push_back("Joint_" + std::to_string(j));
          skel._JointParents.push_back(-1);
        }
      }

      skelH = ioAssets.AddSkeleton(std::move(skel), key);
    }

    skelHandles[s]                      = skelH;
    oPrefab._Skins[s]._Skeleton         = skelH;
    oPrefab._Skins[s]._JointNodeIndices = srcSkin._JointNodeIndices;
  }

  // 4. Import Animation Clips (namespaced by iFilename; clean clip name stored in ModelPrefabClip)
  auto findRootNodeIdx = [&]( int iNodeIdx ) -> int
  {
    int cur   = iNodeIdx;
    int guard = 0;
    while ( ( cur >= 0 ) && ( cur < static_cast<int>(srcNodes.size()) ) && ( guard < static_cast<int>(srcNodes.size()) ) )
    {
      const int parent = srcNodes[static_cast<size_t>(cur)]._ParentIndex;
      if ( ( parent < 0 ) || ( parent >= static_cast<int>(srcNodes.size()) ) )
        return cur;
      cur = parent;
      ++guard;
    }
    return 0;
  };

  oPrefab._Clips.reserve(legacyScene.GetAnimations().size());
  for ( size_t a = 0u; a < legacyScene.GetAnimations().size(); ++a )
  {
    const RTRT::AnimationClip & srcClip = legacyScene.GetAnimations()[a];
    const std::string cleanName = !srcClip._Name.empty() ? srcClip._Name : ( "Anim_" + std::to_string(a) );
    const std::string key = iFilename + "#clip_" + cleanName + "_" + std::to_string(a);

    Core::AnimClipHandle clipH = ioAssets.FindAnimClip(key);
    if ( !clipH.IsValid() )
    {
      Assets::AnimationClip clip;
      clip._Name     = cleanName;
      clip._Duration = srcClip._Duration;
      for ( const RTRT::AnimationSampler & ss : srcClip._Samplers )
      {
        Assets::AnimSampler dst;
        dst._Interpolation = static_cast<Assets::AnimInterpolation>(static_cast<int>(ss._Interpolation));
        dst._InputTimes    = ss._InputTimes;
        dst._OutputValues  = ss._OutputValues;
        clip._Samplers.push_back(std::move(dst));
      }
      for ( const RTRT::AnimationChannel & sc : srcClip._Channels )
      {
        Assets::AnimChannel dst;
        dst._SamplerIndex    = sc._SamplerIndex;
        dst._TargetNodeIndex = sc._TargetNodeIndex;
        if ( ( sc._TargetNodeIndex >= 0 ) && ( sc._TargetNodeIndex < static_cast<int>(srcNodes.size()) ) )
          dst._TargetNodeName = srcNodes[static_cast<size_t>(sc._TargetNodeIndex)]._Name;
        dst._Path            = static_cast<Assets::AnimTargetPath>(static_cast<int>(sc._Path));
        clip._Channels.push_back(std::move(dst));
      }
      clipH = ioAssets.AddAnimClip(std::move(clip), key);
    }

    int rootIdx = 0;
    for ( const RTRT::AnimationChannel & ch : srcClip._Channels )
    {
      if ( ( ch._TargetNodeIndex >= 0 ) && ( ch._TargetNodeIndex < static_cast<int>(srcNodes.size()) ) )
      {
        rootIdx = findRootNodeIdx(ch._TargetNodeIndex);
        break;
      }
    }

    ModelPrefabClip pc;
    pc._Name          = cleanName;
    pc._Handle        = clipH;
    pc._Duration      = srcClip._Duration;
    pc._RootNodeIndex = rootIdx;
    oPrefab._Clips.push_back(std::move(pc));
  }

  // 5. Import Meshes (bind pose restored, bounds computed, namespaced by iFilename)
  std::vector<Core::MeshHandle> meshHandles(legacyScene.GetMeshes().size());
  for ( size_t m = 0u; m < legacyScene.GetMeshes().size(); ++m )
  {
    RTRT::Mesh * srcMesh = legacyScene.GetMeshes()[m];
    if ( !srcMesh )
      continue;

    srcMesh->ResetToBindPose();

    const std::string key = iFilename + "#mesh_" + std::to_string(m);
    const Core::MeshHandle existing = ioAssets.FindMesh(key);
    if ( existing.IsValid() )
    {
      meshHandles[m] = existing;
      continue;
    }

    Assets::Mesh mesh;
    mesh._Name       = !srcMesh->Filename().empty() ? srcMesh->Filename() : ( "Mesh_" + std::to_string(m) );
    mesh._SourcePath = key;
    mesh._Vertices   = srcMesh->GetVertices();
    mesh._Normals    = srcMesh->GetNormals();
    mesh._UVs        = srcMesh->GetUVs();
    mesh._Indices    = srcMesh->GetIndices();
    mesh._Joints     = srcMesh->GetJoints();
    mesh._Weights    = srcMesh->GetWeights();
    const int skinIdx = srcMesh->GetSkinIndex();
    if ( ( skinIdx >= 0 ) && ( skinIdx < static_cast<int>(skelHandles.size()) ) )
      mesh._DefaultSkeleton = skelHandles[static_cast<size_t>(skinIdx)];
    mesh.ComputeBounds();

    meshHandles[m] = ioAssets.AddMesh(std::move(mesh), key);
  }

  // 6. Import Node Hierarchy & MeshInstance primitives (skip lights & cameras!)
  const auto & instances = legacyScene.GetMeshInstances();
  std::vector<bool> instanceImported(instances.size(), false);

  if ( !srcNodes.empty() )
  {
    const std::filesystem::path srcPath(iFilename);
    std::string baseModelName = srcPath.stem().string();
    if ( baseModelName.empty() )
      baseModelName = "GltfRoot";

    oPrefab._Nodes.resize(srcNodes.size());
    for ( size_t n = 0u; n < srcNodes.size(); ++n )
    {
      const RTRT::SceneNode & srcNode = srcNodes[n];
      ModelPrefabNode & dst = oPrefab._Nodes[n];
      dst._Name        = ( srcNode._Name == "__gltf_root__" ) ? baseModelName : srcNode._Name;
      dst._ParentIndex = srcNode._ParentIndex;
      if ( srcNode._HasTRS )
      {
        dst._LocalPos   = srcNode._InitialTranslation;
        dst._LocalRot   = srcNode._InitialRotation;
        dst._LocalScale = srcNode._InitialScale;
      }
      else
      {
        DecomposeMatrixTRS(srcNode._InitialLocalMatrix, dst._LocalPos, dst._LocalRot, dst._LocalScale);
      }

      if ( dst._Name.empty() && !srcNode._MeshInstanceIndices.empty() )
      {
        const int firstInst = srcNode._MeshInstanceIndices.front();
        if ( ( firstInst >= 0 ) && ( firstInst < static_cast<int>(instances.size()) ) )
        {
          const RTRT::MeshInstance & inst = instances[static_cast<size_t>(firstInst)];
          if ( !inst._Filename.empty() && ( inst._Filename.rfind("_inst", 0u) != 0u ) )
            dst._Name = inst._Filename;
          else if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
          {
            if ( const Assets::Mesh * m = ioAssets.GetMesh(meshHandles[static_cast<size_t>(inst._MeshID)]) )
              dst._Name = m->_Name;
          }
        }
      }
      if ( dst._Name.empty() )
        dst._Name = "Node_" + std::to_string(n);

      if ( ( dst._ParentIndex < 0 ) || ( dst._ParentIndex >= static_cast<int>(srcNodes.size()) ) )
        oPrefab._RootNodeIndices.push_back(static_cast<int>(n));

      for ( size_t p = 0u; p < srcNode._MeshInstanceIndices.size(); ++p )
      {
        const int instIdx = srcNode._MeshInstanceIndices[p];
        if ( ( instIdx < 0 ) || ( instIdx >= static_cast<int>(instances.size()) ) )
          continue;

        const RTRT::MeshInstance & inst = instances[static_cast<size_t>(instIdx)];
        instanceImported[static_cast<size_t>(instIdx)] = true;

        ModelPrefabPrim prim;
        if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
          prim._Mesh = meshHandles[static_cast<size_t>(inst._MeshID)];
        if ( ( inst._MaterialID >= 0 ) && ( inst._MaterialID < static_cast<int>(matHandles.size()) ) )
          prim._Material = matHandles[static_cast<size_t>(inst._MaterialID)];

        int skinIdx = srcNode._SkinIndex;
        if ( ( skinIdx < 0 ) && ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(legacyScene.GetMeshes().size()) ) )
        {
          if ( const RTRT::Mesh * srcMesh = legacyScene.GetMeshes()[static_cast<size_t>(inst._MeshID)] )
            skinIdx = srcMesh->GetSkinIndex();
        }
        prim._SkinIndex = skinIdx;
        prim._PrimName  = !inst._Filename.empty() ? inst._Filename : ( "Prim_" + std::to_string(p) );
        prim._Visible   = inst._Visible;
        dst._Prims.push_back(std::move(prim));
      }
    }
  }

  // Import remaining standalone MeshInstances (e.g. .obj files)
  for ( size_t i = 0u; i < instances.size(); ++i )
  {
    if ( instanceImported[i] )
      continue;

    const RTRT::MeshInstance & inst = instances[i];
    ModelPrefabNode dst;
    dst._Name        = !inst._Filename.empty() ? inst._Filename : ( "Instance_" + std::to_string(i) );
    dst._ParentIndex = -1;
    DecomposeMatrixTRS(inst._Transform, dst._LocalPos, dst._LocalRot, dst._LocalScale);

    ModelPrefabPrim prim;
    if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
      prim._Mesh = meshHandles[static_cast<size_t>(inst._MeshID)];
    if ( ( inst._MaterialID >= 0 ) && ( inst._MaterialID < static_cast<int>(matHandles.size()) ) )
      prim._Material = matHandles[static_cast<size_t>(inst._MaterialID)];
    prim._PrimName = dst._Name;
    prim._Visible  = inst._Visible;
    dst._Prims.push_back(std::move(prim));

    oPrefab._RootNodeIndices.push_back(static_cast<int>(oPrefab._Nodes.size()));
    oPrefab._Nodes.push_back(std::move(dst));
  }

  // Optional .animmeta.json sidecar
  std::error_code ec;
  const std::string sidecarPath = iFilename + ".animmeta.json";
  if ( std::filesystem::exists(sidecarPath, ec) )
    AnimMetadata::LoadSidecarFile(sidecarPath, ioAssets);

  return oPrefab.IsValid();
}

// ----------------------------------------------------------------------------
// InstantiateModelPrefab
// ----------------------------------------------------------------------------
ModelInstance Loader::InstantiateModelPrefab( const ModelPrefab & iPrefab,
                                              World::EntityWorld & ioWorld,
                                              const Registry & iAssets,
                                              const ModelInstantiateDesc & iDesc )
{
  ModelInstance out;
  if ( !iPrefab.IsValid() )
    return out;

  const std::string rootName = !iDesc._RootName.empty() ? iDesc._RootName : "ModelInstance";
  out._RootEntity = ioWorld.CreateEntity(rootName);
  if ( auto * tag = ioWorld.GetTag(out._RootEntity) )
    tag->_Flags |= iDesc._EntityFlags;
  if ( auto * tr = ioWorld.GetTransform(out._RootEntity) )
  {
    tr->_LocalPos   = iDesc._LocalPos;
    tr->_LocalRot   = iDesc._LocalRot;
    tr->_LocalScale = iDesc._LocalScale;
    tr->_Dirty      = true;
  }
  if ( iDesc._Parent.IsValid() && ioWorld.IsAlive(iDesc._Parent) )
    ioWorld.SetParent(out._RootEntity, iDesc._Parent);

  const size_t nodeCount = iPrefab._Nodes.size();
  std::vector<uint8_t> includeNode(nodeCount, 1u);
  if ( ( iDesc._OnlySubtreeNodeIndex >= 0 ) && ( static_cast<size_t>(iDesc._OnlySubtreeNodeIndex) < nodeCount ) )
  {
    std::fill(includeNode.begin(), includeNode.end(), 0u);
    for ( size_t n = 0u; n < nodeCount; ++n )
    {
      int cur   = static_cast<int>(n);
      int guard = 0;
      while ( ( cur >= 0 ) && ( static_cast<size_t>(cur) < nodeCount ) && ( guard < static_cast<int>(nodeCount) ) )
      {
        if ( cur == iDesc._OnlySubtreeNodeIndex )
        {
          includeNode[n] = 1u;
          break;
        }
        cur = iPrefab._Nodes[static_cast<size_t>(cur)]._ParentIndex;
        ++guard;
      }
    }
  }

  out._NodeEntities.assign(nodeCount, Core::EntityHandle::Invalid());
  std::vector<World::AnimTargetRestPose> restPoses(nodeCount);

  for ( size_t n = 0u; n < nodeCount; ++n )
  {
    const ModelPrefabNode & src = iPrefab._Nodes[n];
    restPoses[n]._LocalPos   = src._LocalPos;
    restPoses[n]._LocalRot   = src._LocalRot;
    restPoses[n]._LocalScale = src._LocalScale;

    if ( !includeNode[n] )
      continue;

    const Core::EntityHandle ent = ioWorld.CreateEntity(src._Name);
    out._NodeEntities[n] = ent;
    if ( auto * tag = ioWorld.GetTag(ent) )
      tag->_Flags |= iDesc._EntityFlags;
    if ( auto * tr = ioWorld.GetTransform(ent) )
    {
      tr->_LocalPos   = ( ( static_cast<int>(n) == iDesc._OnlySubtreeNodeIndex ) && iDesc._ZeroSubtreeRootTranslation )
        ? Vec3(0.0f)
        : src._LocalPos;
      tr->_LocalRot   = src._LocalRot;
      tr->_LocalScale = src._LocalScale;
      tr->_Dirty      = true;
    }
  }

  // Wire parent-child hierarchy (reverse order preserves authored sibling order)
  for ( size_t rev = nodeCount; rev > 0u; --rev )
  {
    const size_t n = rev - 1u;
    if ( !includeNode[n] )
      continue;

    const int pIdx = iPrefab._Nodes[n]._ParentIndex;
    if ( ( static_cast<int>(n) == iDesc._OnlySubtreeNodeIndex ) ||
         ( pIdx < 0 ) || ( static_cast<size_t>(pIdx) >= nodeCount ) || !includeNode[static_cast<size_t>(pIdx)] )
    {
      ioWorld.SetParent(out._NodeEntities[n], out._RootEntity);
    }
    else
    {
      ioWorld.SetParent(out._NodeEntities[n], out._NodeEntities[static_cast<size_t>(pIdx)]);
    }
  }

  auto attachPrim = [&]( Core::EntityHandle iEntity, const ModelPrefabPrim & iPrim )
  {
    World::RenderableComponent rend;
    rend._Mesh           = iPrim._Mesh;
    rend._Material       = iPrim._Material;
    rend._Visible        = iDesc._Visible && iPrim._Visible;
    rend._CastShadow     = iDesc._CastShadow;
    rend._ReceivesDecals = iDesc._ReceivesDecals;
    ioWorld.AddRenderable(iEntity, rend);

    const Assets::Mesh * dstMesh = iAssets.GetMesh(rend._Mesh);
    if ( dstMesh && dstMesh->HasSkinning() &&
         ( iPrim._SkinIndex >= 0 ) && ( static_cast<size_t>(iPrim._SkinIndex) < iPrefab._Skins.size() ) )
    {
      const ModelPrefabSkin & skin = iPrefab._Skins[static_cast<size_t>(iPrim._SkinIndex)];
      World::SkinInstanceComponent skinInst;
      skinInst._Skeleton = skin._Skeleton;
      skinInst._JointEntities.reserve(skin._JointNodeIndices.size());
      for ( int jIdx : skin._JointNodeIndices )
      {
        Core::EntityHandle jEnt = ( ( jIdx >= 0 ) && ( static_cast<size_t>(jIdx) < out._NodeEntities.size() ) )
          ? out._NodeEntities[static_cast<size_t>(jIdx)]
          : Core::EntityHandle::Invalid();
        skinInst._JointEntities.push_back(jEnt);
      }
      ioWorld.AddSkinInstance(iEntity, std::move(skinInst));
    }
  };

  for ( size_t n = 0u; n < nodeCount; ++n )
  {
    if ( !includeNode[n] )
      continue;
    const ModelPrefabNode & src = iPrefab._Nodes[n];
    if ( src._Prims.empty() )
      continue;

    attachPrim(out._NodeEntities[n], src._Prims[0]);
    for ( size_t p = 1u; p < src._Prims.size(); ++p )
    {
      const Core::EntityHandle primEnt = ioWorld.CreateEntity(src._Prims[p]._PrimName);
      if ( auto * tag = ioWorld.GetTag(primEnt) )
        tag->_Flags |= iDesc._EntityFlags;
      ioWorld.SetParent(primEnt, out._NodeEntities[n]);
      attachPrim(primEnt, src._Prims[p]);
    }
  }

  // Attach AnimatorComponent to the first valid animated root (skip when filtering a static subtree)
  if ( !iPrefab._Clips.empty() && ( iDesc._OnlySubtreeNodeIndex < 0 ) )
  {
    const ModelPrefabClip & firstClip = iPrefab._Clips.front();
    Core::EntityHandle animRoot = out._RootEntity;
    if ( ( firstClip._RootNodeIndex >= 0 ) &&
         ( static_cast<size_t>(firstClip._RootNodeIndex) < out._NodeEntities.size() ) &&
         out._NodeEntities[static_cast<size_t>(firstClip._RootNodeIndex)].IsValid() )
    {
      animRoot = out._NodeEntities[static_cast<size_t>(firstClip._RootNodeIndex)];
    }

    World::AnimatorComponent anim;
    anim._Clip            = firstClip._Handle;
    anim._TargetEntities  = out._NodeEntities;
    anim._TargetRestPoses = restPoses;
    anim._Time            = 0.0f;
    anim._Speed           = 1.0f;
    anim._Playing         = true;
    anim._Loop            = true;
    ioWorld.AddAnimator(animRoot, std::move(anim));
    out._AnimatorEntity = animRoot;

    ioWorld.EvaluateAnimatorPose(animRoot, iAssets, false);
  }

  return out;
}

// ----------------------------------------------------------------------------
// SetSubtreeVisible
// ----------------------------------------------------------------------------
void Loader::SetSubtreeVisible( World::EntityWorld & ioWorld,
                                Core::EntityHandle iRoot,
                                bool iVisible )
{
  if ( !iRoot.IsValid() || !ioWorld.IsAlive(iRoot) )
    return;

  if ( World::RenderableComponent * rend = ioWorld.GetRenderable(iRoot) )
  {
    if ( rend->_Visible != iVisible )
    {
      rend->_Visible = iVisible;
      ioWorld.MarkRenderableDirty(iRoot);
      if ( iVisible )
      {
        if ( World::SkinInstanceComponent * skin = ioWorld.GetSkinInstance(iRoot) )
          skin->_SkinningDirty = true;
      }
    }
  }

  for ( Core::EntityHandle child : ioWorld.GetChildren(iRoot) )
    SetSubtreeVisible(ioWorld, child, iVisible);
}

// ----------------------------------------------------------------------------
// LoadScene
// ----------------------------------------------------------------------------
bool Loader::LoadScene( const std::string & iFilename,
                        World::EntityWorld & oWorld,
                        Registry & ioAssets,
                        RenderSettings & oRenderSettings )
{
  if ( EndsWithInsensitive(iFilename, ".world.json") )
    return World::Serializer::LoadWorld(iFilename, oWorld, ioAssets);

  // Bridge legacy .scene / .gltf / .glb / .obj through RTRT::Loader
  RTRT::Scene legacyScene;
  if ( !RTRT::Loader::LoadScene(iFilename, legacyScene, oRenderSettings) )
    return false;

  oWorld.Clear();

  // 1. Import Textures
  std::vector<Core::TextureHandle> texHandles(legacyScene.GetTextures().size());
  for ( size_t i = 0; i < legacyScene.GetTextures().size(); ++i )
  {
    const RTRT::Texture * srcTex = legacyScene.GetTextures()[i];
    if ( !srcTex )
      continue;

    Assets::Texture tex;
    tex._Name       = srcTex->Filename();
    tex._SourcePath = srcTex->Filename();
    tex._Width      = srcTex->GetWidth();
    tex._Height     = srcTex->GetHeight();
    tex._Channels   = srcTex->GetNbComponents();
    const size_t elemCount = static_cast<size_t>(std::max(0, tex._Width)) *
                             static_cast<size_t>(std::max(0, tex._Height)) *
                             static_cast<size_t>(std::max(0, tex._Channels));
    if ( const unsigned char * uc = srcTex->GetUCData() )
    {
      tex._IsFloat = false;
      tex._PixelsU8.assign(uc, uc + elemCount);
    }
    else if ( const float * f = srcTex->GetFData() )
    {
      tex._IsFloat = true;
      tex._PixelsF32.assign(f, f + elemCount);
    }

    texHandles[i] = ioAssets.AddTexture(std::move(tex));
  }

  auto mapTexHandle = [&]( float iLegacyTexId ) -> Core::TextureHandle
  {
    const int idx = static_cast<int>(iLegacyTexId);
    if ( ( idx >= 0 ) && ( idx < static_cast<int>(texHandles.size()) ) )
      return texHandles[idx];
    return Core::TextureHandle::Invalid();
  };

  // 2. Import Materials
  std::vector<Core::MaterialHandle> matHandles(legacyScene.GetMaterials().size());
  for ( size_t i = 0; i < legacyScene.GetMaterials().size(); ++i )
  {
    const RTRT::Material & srcMat = legacyScene.GetMaterials()[i];
    Assets::Material mat;
    mat._Name                 = legacyScene.FindMaterialName(static_cast<int>(i));
    if ( mat._Name.empty() )
      mat._Name = "Material_" + std::to_string(i);
    mat._Albedo               = srcMat._Albedo;
    mat._Emission             = srcMat._Emission;
    mat._Anisotropic          = srcMat._Anisotropic;
    mat._MediumColor          = srcMat._MediumColor;
    mat._MediumAnisotropy     = srcMat._MediumAnisotropy;
    mat._MediumType           = static_cast<MediumType>(static_cast<int>(srcMat._MediumType + 0.5f));
    mat._MediumDensity        = srcMat._MediumDensity;
    mat._Metallic             = srcMat._Metallic;
    mat._Roughness            = srcMat._Roughness;
    mat._Subsurface           = srcMat._Subsurface;
    mat._SpecTint             = srcMat._SpecTint;
    mat._Sheen                = srcMat._Sheen;
    mat._SheenTint            = srcMat._SheenTint;
    mat._Clearcoat            = srcMat._Clearcoat;
    mat._ClearcoatGloss       = srcMat._ClearcoatGloss;
    mat._SpecTrans            = srcMat._SpecTrans;
    mat._IOR                  = srcMat._IOR;
    mat._Opacity              = srcMat._Opacity;
    mat._AlphaMode            = MaterialAlphaMode(srcMat);
    mat._AlphaCutoff          = srcMat._AlphaCutoff;
    mat._Reflectance          = srcMat._Reflectance;
    mat._BaseColorTex         = mapTexHandle(srcMat._BaseColorTexId);
    mat._MetallicRoughnessTex = mapTexHandle(srcMat._MetallicRoughnessTexID);
    mat._NormalMapTex         = mapTexHandle(srcMat._NormalMapTexID);
    mat._EmissionMapTex       = mapTexHandle(srcMat._EmissionMapTexID);

    matHandles[i] = ioAssets.AddMaterial(std::move(mat));
  }

  // 3. Import Skeletons & Animation Clips (preserving glTF joint names & parent hierarchy)
  const auto & srcNodes = legacyScene.GetNodes();
  std::vector<Core::SkeletonHandle> skelHandles(legacyScene.GetSkins().size());
  for ( size_t s = 0; s < legacyScene.GetSkins().size(); ++s )
  {
    const RTRT::Skin & srcSkin = legacyScene.GetSkins()[s];
    Assets::Skeleton skel;
    skel._Name                = !srcSkin._Name.empty() ? srcSkin._Name : ( "Skin_" + std::to_string(s) );
    if ( ioAssets.FindSkeleton(skel._Name).IsValid() )
      skel._Name += "_" + std::to_string(s);
    skel._InverseBindMatrices = srcSkin._InverseBindMatrices;

    std::unordered_map<int, int> nodeToJoint;
    for ( size_t j = 0u; j < srcSkin._JointNodeIndices.size(); ++j )
      nodeToJoint[srcSkin._JointNodeIndices[j]] = static_cast<int>(j);

    skel._JointNames.reserve(srcSkin._JointNodeIndices.size());
    skel._JointParents.reserve(srcSkin._JointNodeIndices.size());
    for ( size_t j = 0u; j < srcSkin._JointNodeIndices.size(); ++j )
    {
      const int nodeIdx = srcSkin._JointNodeIndices[j];
      if ( ( nodeIdx >= 0 ) && ( nodeIdx < static_cast<int>(srcNodes.size()) ) )
      {
        const std::string & jName = srcNodes[nodeIdx]._Name;
        skel._JointNames.push_back(!jName.empty() ? jName : ( "Joint_" + std::to_string(j) ));

        int parentJoint = -1;
        int walkParent  = srcNodes[nodeIdx]._ParentIndex;
        while ( ( walkParent >= 0 ) && ( walkParent < static_cast<int>(srcNodes.size()) ) )
        {
          auto it = nodeToJoint.find(walkParent);
          if ( it != nodeToJoint.end() )
          {
            parentJoint = it->second;
            break;
          }
          walkParent = srcNodes[walkParent]._ParentIndex;
        }
        skel._JointParents.push_back(parentJoint);
      }
      else
      {
        skel._JointNames.push_back("Joint_" + std::to_string(j));
        skel._JointParents.push_back(-1);
      }
    }

    const std::string skelKey = skel._Name;
    skelHandles[s] = ioAssets.AddSkeleton(std::move(skel), skelKey);
  }

  std::vector<Core::AnimClipHandle> clipHandles(legacyScene.GetAnimations().size());
  for ( size_t a = 0; a < legacyScene.GetAnimations().size(); ++a )
  {
    const RTRT::AnimationClip & srcClip = legacyScene.GetAnimations()[a];
    Assets::AnimationClip clip;
    clip._Name = !srcClip._Name.empty() ? srcClip._Name : ( "Anim_" + std::to_string(a) );
    if ( ioAssets.FindAnimClip(clip._Name).IsValid() )
      clip._Name += "_" + std::to_string(a);
    clip._Duration = srcClip._Duration;
    for ( const RTRT::AnimationSampler & ss : srcClip._Samplers )
    {
      Assets::AnimSampler dst;
      dst._Interpolation = static_cast<Assets::AnimInterpolation>(static_cast<int>(ss._Interpolation));
      dst._InputTimes    = ss._InputTimes;
      dst._OutputValues  = ss._OutputValues;
      clip._Samplers.push_back(std::move(dst));
    }
    for ( const RTRT::AnimationChannel & sc : srcClip._Channels )
    {
      Assets::AnimChannel dst;
      dst._SamplerIndex    = sc._SamplerIndex;
      dst._TargetNodeIndex = sc._TargetNodeIndex;
      if ( ( sc._TargetNodeIndex >= 0 ) && ( sc._TargetNodeIndex < static_cast<int>(srcNodes.size()) ) )
        dst._TargetNodeName = srcNodes[static_cast<size_t>(sc._TargetNodeIndex)]._Name;
      dst._Path            = static_cast<Assets::AnimTargetPath>(static_cast<int>(sc._Path));
      clip._Channels.push_back(std::move(dst));
    }
    const std::string clipKey = clip._Name;
    clipHandles[a] = ioAssets.AddAnimClip(std::move(clip), clipKey);
  }

  // 4. Import Meshes (restore legacy skinned meshes to immutable bind-pose geometry first)
  std::vector<Core::MeshHandle> meshHandles(legacyScene.GetMeshes().size());
  for ( size_t m = 0; m < legacyScene.GetMeshes().size(); ++m )
  {
    RTRT::Mesh * srcMesh = legacyScene.GetMeshes()[m];
    if ( !srcMesh )
      continue;

    srcMesh->ResetToBindPose();

    Assets::Mesh mesh;
    mesh._Name       = !srcMesh->Filename().empty() ? srcMesh->Filename() : ( "Mesh_" + std::to_string(m) );
    mesh._SourcePath = srcMesh->Filename();
    mesh._Vertices   = srcMesh->GetVertices();
    mesh._Normals    = srcMesh->GetNormals();
    mesh._UVs        = srcMesh->GetUVs();
    mesh._Indices    = srcMesh->GetIndices();
    mesh._Joints     = srcMesh->GetJoints();
    mesh._Weights    = srcMesh->GetWeights();
    const int skinIdx = srcMesh->GetSkinIndex();
    if ( ( skinIdx >= 0 ) && ( skinIdx < static_cast<int>(skelHandles.size()) ) )
      mesh._DefaultSkeleton = skelHandles[skinIdx];

    meshHandles[m] = ioAssets.AddMesh(std::move(mesh));
  }

  // 5. Import EnvMap if present
  if ( legacyScene.GetEnvMap().IsInitialized() )
  {
    const RTRT::EnvMap & srcEnv = legacyScene.GetEnvMap();
    Assets::EnvMap env;
    env._Name        = srcEnv.Filename();
    env._SourcePath  = srcEnv.Filename();
    env._Width       = srcEnv.GetWidth();
    env._Height      = srcEnv.GetHeight();
    env._TotalWeight = srcEnv.GetTotalWeight();
    const size_t rgbCount = static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height) * 3u;
    if ( const float * raw = srcEnv.GetRawData() )
      env._RawRGB.assign(raw, raw + rgbCount);
    if ( const float * cdf = srcEnv.GetCDF() )
      env._CDF.assign(cdf, cdf + static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height));
    ioAssets.AddEnvMap(std::move(env));
  }

  // 6. Import SceneNode Hierarchy, MeshInstances, SkinInstances, and Animators
  const auto & instances = legacyScene.GetMeshInstances();
  std::vector<bool> instanceImported(instances.size(), false);

  if ( !srcNodes.empty() )
  {
    const std::filesystem::path srcPath(iFilename);
    std::string baseModelName = srcPath.stem().string();
    if ( ( baseModelName == "scene" ) || ( baseModelName == "Scene" ) )
    {
      const std::string parentName = srcPath.parent_path().filename().string();
      if ( !parentName.empty() && ( parentName != "Assets" ) )
        baseModelName = parentName;
    }
    if ( baseModelName.empty() )
      baseModelName = "GltfRoot";

    uint32_t gltfRootCount = 0u;
    for ( const RTRT::SceneNode & n : srcNodes )
    {
      if ( n._Name == "__gltf_root__" )
        ++gltfRootCount;
    }

    std::vector<Core::EntityHandle> nodeEntities(srcNodes.size());
    std::vector<World::AnimTargetRestPose> nodeRestPoses(srcNodes.size());
    uint32_t gltfRootOrd = 0u;

    for ( size_t n = 0u; n < srcNodes.size(); ++n )
    {
      const RTRT::SceneNode & srcNode = srcNodes[n];
      std::string nodeName = srcNode._Name;
      if ( nodeName == "__gltf_root__" )
      {
        nodeName = ( gltfRootCount > 1u )
          ? ( baseModelName + "_" + std::to_string(gltfRootOrd) )
          : baseModelName;
        ++gltfRootOrd;
      }
      else if ( nodeName.empty() )
      {
        if ( !srcNode._MeshInstanceIndices.empty() )
        {
          const int firstInst = srcNode._MeshInstanceIndices.front();
          if ( ( firstInst >= 0 ) && ( firstInst < static_cast<int>(instances.size()) ) )
          {
            const RTRT::MeshInstance & inst = instances[static_cast<size_t>(firstInst)];
            if ( !inst._Filename.empty() && ( inst._Filename.rfind("_inst", 0u) != 0u ) )
              nodeName = inst._Filename;
            else if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
            {
              if ( const Assets::Mesh * m = ioAssets.GetMesh(meshHandles[static_cast<size_t>(inst._MeshID)]) )
                nodeName = m->_Name;
            }
          }
        }
        if ( nodeName.empty() )
          nodeName = "Node_" + std::to_string(n);
      }

      const Core::EntityHandle entity = oWorld.CreateEntity(nodeName);
      nodeEntities[n] = entity;

      if ( World::TransformComponent * t = oWorld.GetTransform(entity) )
      {
        if ( srcNode._HasTRS )
        {
          t->_LocalPos   = srcNode._InitialTranslation;
          t->_LocalRot   = srcNode._InitialRotation;
          t->_LocalScale = srcNode._InitialScale;
        }
        else
        {
          DecomposeMatrixTRS(srcNode._InitialLocalMatrix, t->_LocalPos, t->_LocalRot, t->_LocalScale);
        }
        t->_Dirty = true;

        nodeRestPoses[n]._LocalPos   = t->_LocalPos;
        nodeRestPoses[n]._LocalRot   = t->_LocalRot;
        nodeRestPoses[n]._LocalScale = t->_LocalScale;
      }
    }

    // Wire parent-child hierarchy (reverse order preserves authored child sibling order)
    for ( size_t rev = srcNodes.size(); rev > 0u; --rev )
    {
      const size_t n = rev - 1u;
      const int parentIdx = srcNodes[n]._ParentIndex;
      if ( ( parentIdx >= 0 ) && ( parentIdx < static_cast<int>(srcNodes.size()) ) )
        oWorld.SetParent(nodeEntities[n], nodeEntities[static_cast<size_t>(parentIdx)]);
    }

    auto attachMeshInstance = [&]( Core::EntityHandle iEntity, int iInstIdx, int iNodeSkinIdx )
    {
      if ( ( iInstIdx < 0 ) || ( iInstIdx >= static_cast<int>(instances.size()) ) )
        return;

      const RTRT::MeshInstance & inst = instances[static_cast<size_t>(iInstIdx)];
      instanceImported[static_cast<size_t>(iInstIdx)] = true;

      World::RenderableComponent rend;
      if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
        rend._Mesh = meshHandles[static_cast<size_t>(inst._MeshID)];
      if ( ( inst._MaterialID >= 0 ) && ( inst._MaterialID < static_cast<int>(matHandles.size()) ) )
        rend._Material = matHandles[static_cast<size_t>(inst._MaterialID)];
      rend._Visible = inst._Visible;
      oWorld.AddRenderable(iEntity, rend);

      int skinIdx = iNodeSkinIdx;
      if ( ( skinIdx < 0 ) && ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(legacyScene.GetMeshes().size()) ) )
      {
        if ( const RTRT::Mesh * srcMesh = legacyScene.GetMeshes()[static_cast<size_t>(inst._MeshID)] )
          skinIdx = srcMesh->GetSkinIndex();
      }

      const Assets::Mesh * dstMesh = ioAssets.GetMesh(rend._Mesh);
      if ( dstMesh && dstMesh->HasSkinning() &&
           ( skinIdx >= 0 ) && ( skinIdx < static_cast<int>(skelHandles.size()) ) &&
           ( skinIdx < static_cast<int>(legacyScene.GetSkins().size()) ) )
      {
        const RTRT::Skin & srcSkin = legacyScene.GetSkins()[static_cast<size_t>(skinIdx)];
        World::SkinInstanceComponent skinInst;
        skinInst._Skeleton = skelHandles[static_cast<size_t>(skinIdx)];
        skinInst._JointEntities.reserve(srcSkin._JointNodeIndices.size());
        for ( int jointNodeIdx : srcSkin._JointNodeIndices )
        {
          Core::EntityHandle jointEnt = ( ( jointNodeIdx >= 0 ) && ( jointNodeIdx < static_cast<int>(nodeEntities.size()) ) )
            ? nodeEntities[static_cast<size_t>(jointNodeIdx)]
            : Core::EntityHandle::Invalid();
          skinInst._JointEntities.push_back(jointEnt);
        }
        oWorld.AddSkinInstance(iEntity, std::move(skinInst));
      }
    };

    for ( size_t n = 0u; n < srcNodes.size(); ++n )
    {
      const RTRT::SceneNode & srcNode = srcNodes[n];
      if ( srcNode._MeshInstanceIndices.empty() )
        continue;

      attachMeshInstance(nodeEntities[n], srcNode._MeshInstanceIndices[0], srcNode._SkinIndex);

      for ( size_t p = 1u; p < srcNode._MeshInstanceIndices.size(); ++p )
      {
        const int instIdx = srcNode._MeshInstanceIndices[p];
        std::string primName = "Prim_" + std::to_string(p);
        if ( ( instIdx >= 0 ) && ( instIdx < static_cast<int>(instances.size()) ) && !instances[static_cast<size_t>(instIdx)]._Filename.empty() )
          primName = instances[static_cast<size_t>(instIdx)]._Filename;

        const Core::EntityHandle primEntity = oWorld.CreateEntity(primName);
        oWorld.SetParent(primEntity, nodeEntities[n]);
        attachMeshInstance(primEntity, instIdx, srcNode._SkinIndex);
      }
    }

    // Attach AnimatorComponent to each animated glTF root subtree
    if ( !clipHandles.empty() )
    {
      auto findRootNodeIdx = [&]( int iNodeIdx ) -> int
      {
        int cur   = iNodeIdx;
        int guard = 0;
        while ( ( cur >= 0 ) && ( cur < static_cast<int>(srcNodes.size()) ) && ( guard < static_cast<int>(srcNodes.size()) ) )
        {
          const int parent = srcNodes[static_cast<size_t>(cur)]._ParentIndex;
          if ( ( parent < 0 ) || ( parent >= static_cast<int>(srcNodes.size()) ) )
            return cur;
          cur = parent;
          ++guard;
        }
        return 0;
      };

      std::vector<int> animatedRoots;
      std::unordered_map<int, Core::AnimClipHandle> firstClipPerRoot;
      for ( size_t a = 0u; a < legacyScene.GetAnimations().size(); ++a )
      {
        if ( !clipHandles[a].IsValid() )
          continue;

        int rootIdx = 0;
        const RTRT::AnimationClip & srcClip = legacyScene.GetAnimations()[a];
        for ( const RTRT::AnimationChannel & ch : srcClip._Channels )
        {
          if ( ( ch._TargetNodeIndex >= 0 ) && ( ch._TargetNodeIndex < static_cast<int>(srcNodes.size()) ) )
          {
            rootIdx = findRootNodeIdx(ch._TargetNodeIndex);
            break;
          }
        }

        if ( firstClipPerRoot.find(rootIdx) == firstClipPerRoot.end() )
        {
          firstClipPerRoot[rootIdx] = clipHandles[a];
          animatedRoots.push_back(rootIdx);
        }
      }

      for ( int rootIdx : animatedRoots )
      {
        if ( ( rootIdx < 0 ) || ( rootIdx >= static_cast<int>(nodeEntities.size()) ) )
          continue;

        World::AnimatorComponent anim;
        anim._Clip            = firstClipPerRoot[rootIdx];
        anim._TargetEntities  = nodeEntities;
        anim._TargetRestPoses = nodeRestPoses;
        anim._Time            = 0.0f;
        anim._Speed           = 1.0f;
        anim._Playing         = true;
        anim._Loop            = true;
        oWorld.AddAnimator(nodeEntities[static_cast<size_t>(rootIdx)], std::move(anim));
      }
    }
  }

  // Import remaining standalone MeshInstances (e.g. .obj or non-node meshes in .scene files)
  for ( size_t i = 0; i < instances.size(); ++i )
  {
    if ( instanceImported[i] )
      continue;

    const RTRT::MeshInstance & inst = instances[i];
    const std::string name = !inst._Filename.empty() ? inst._Filename : ( "Instance_" + std::to_string(i) );
    const Core::EntityHandle entity = oWorld.CreateEntity(name);

    if ( World::TransformComponent * t = oWorld.GetTransform(entity) )
    {
      DecomposeMatrixTRS(inst._Transform, t->_LocalPos, t->_LocalRot, t->_LocalScale);
      t->_Dirty = true;
    }

    World::RenderableComponent rend;
    if ( ( inst._MeshID >= 0 ) && ( inst._MeshID < static_cast<int>(meshHandles.size()) ) )
      rend._Mesh = meshHandles[inst._MeshID];
    if ( ( inst._MaterialID >= 0 ) && ( inst._MaterialID < static_cast<int>(matHandles.size()) ) )
      rend._Material = matHandles[inst._MaterialID];
    rend._Visible = inst._Visible;
    oWorld.AddRenderable(entity, rend);
  }

  // 7. Import Lights
  for ( int i = 0; i < legacyScene.GetNbLights(); ++i )
  {
    const RTRT::Light * srcLight = legacyScene.GetLight(static_cast<unsigned int>(i));
    if ( !srcLight )
      continue;

    const Core::EntityHandle entity = oWorld.CreateEntity("Light_" + std::to_string(i));
    if ( World::TransformComponent * t = oWorld.GetTransform(entity) )
    {
      t->_LocalPos = srcLight->_Pos;
      t->_Dirty    = true;
    }

    World::LightComponent light;
    light._Type         = static_cast<LightType>(static_cast<int>(srcLight->_Type + 0.5f));
    light._Emission     = srcLight->_Emission;
    light._DirU         = srcLight->_DirU;
    light._DirV         = srcLight->_DirV;
    light._Intensity    = srcLight->_Intensity;
    light._Radius       = srcLight->_Radius;
    light._ShadowRadius = srcLight->_ShadowRadius;
    light._Area         = srcLight->_Area;
    light._CastShadow   = srcLight->_CastShadow;
    oWorld.AddLight(entity, light);
  }

  // 8. Import Camera when explicitly authored (allows apps to auto-frame uncamera'd .gltf / .obj assets)
  if ( legacyScene.HasExplicitCamera() )
  {
    const RTRT::Camera & srcCam = legacyScene.GetCamera();
    const Core::EntityHandle camEntity = oWorld.CreateEntity("MainCamera");
    if ( World::TransformComponent * t = oWorld.GetTransform(camEntity) )
    {
      t->_LocalPos = srcCam.GetPos();
      const Vec3 f = glm::normalize(srcCam.GetForward());
      const Vec3 r = glm::normalize(srcCam.GetRight());
      const Vec3 u = glm::normalize(glm::cross(r, f));
      const glm::quat q = glm::normalize(glm::quat_cast(glm::mat3(r, u, -f)));
      t->_LocalRot = Vec4(q.x, q.y, q.z, q.w);
      t->_Dirty    = true;
    }
    World::CameraComponent cam;
    cam._FovY          = srcCam.GetFOVInDegrees();
    srcCam.GetZNearFar(cam._Near, cam._Far);
    cam._OrbitDistance = std::max(0.05f, srcCam.GetRadius());
    cam._Orthographic  = srcCam.IsOrthographic();
    cam._OrthoHeight   = srcCam.GetOrthographicHeight();
    cam._Active        = true;
    oWorld.AddCamera(camEntity, cam);
  }

  for ( Core::EntityHandle animEntity : oWorld.Animators().Handles() )
    oWorld.EvaluateAnimatorPose(animEntity, ioAssets, false);

  oWorld.UpdateTransformHierarchy();

  if ( !oWorld.SkinInstances().Empty() )
    oWorld.UpdateSkinning(ioAssets, true);

  // Auto-load optional <AssetPath>.animmeta.json sidecar if present
  std::error_code ec;
  const std::string sidecarPath = iFilename + ".animmeta.json";
  if ( std::filesystem::exists(sidecarPath, ec) )
    AnimMetadata::LoadSidecarFile(sidecarPath, ioAssets);

  return true;
}

} // namespace RTRT::Assets
