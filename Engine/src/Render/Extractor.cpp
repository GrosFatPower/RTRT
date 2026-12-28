#include <RTRT/Render/Extractor.h>

#include "Mesh.h"
#include "Renderer.h"
#include "Scene.h"
#include "Texture.h"

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Extract
// ----------------------------------------------------------------------------
void Extractor::Extract( World::EntityWorld & ioWorld,
                         Assets::Registry & ioAssets,
                         FramePacket & oPacket )
{
  oPacket.Clear();
  oPacket._FrameIndex = ++_FrameCounter;

  // Asset deltas
  oPacket._DirtyMeshes      = ioAssets.ConsumeDirtyMeshes();
  oPacket._RemovedMeshes    = ioAssets.ConsumeRemovedMeshes();
  oPacket._DirtyMaterials   = ioAssets.ConsumeDirtyMaterials();
  oPacket._RemovedMaterials = ioAssets.ConsumeRemovedMaterials();
  oPacket._DirtyTextures    = ioAssets.ConsumeDirtyTextures();
  oPacket._RemovedTextures  = ioAssets.ConsumeRemovedTextures();
  oPacket._DirtyEnvMaps     = ioAssets.ConsumeDirtyEnvMaps();

  // Instance deltas
  const auto dirtyRenderables = ioWorld.ConsumeDirtyRenderables();
  oPacket._UpdatedInstances.reserve(dirtyRenderables.size());
  for ( Core::EntityHandle entity : dirtyRenderables )
  {
    const World::RenderableComponent * rend = ioWorld.GetRenderable(entity);
    const World::TransformComponent  * tr   = ioWorld.GetTransform(entity);
    if ( !rend || !tr )
      continue;

    const World::SkinInstanceComponent * skin = ioWorld.GetSkinInstance(entity);
    const World::LodGroupComponent     * lod  = ioWorld.GetComponent<World::LodGroupComponent>(entity);

    Core::MeshHandle activeMesh = rend->_Mesh;
    bool             isVisible  = rend->_Visible;
    if ( lod && ( lod->_LevelCount > 0u ) )
    {
      if ( lod->_DistanceCulled )
      {
        isVisible = false;
      }
      else if ( ( lod->_ActiveLevel < lod->_LevelCount ) && lod->_Meshes[lod->_ActiveLevel].IsValid() )
      {
        activeMesh = lod->_Meshes[lod->_ActiveLevel];
      }
    }

    InstanceDelta delta;
    delta._Entity               = entity;
    delta._Mesh                 = activeMesh;
    delta._Material             = rend->_Material;
    delta._WorldMatrix          = tr->_WorldMatrix;
    delta._PrevWorldMatrix      = tr->_PrevWorldMatrix;
    delta._Visible              = isVisible;
    delta._CastShadow           = rend->_CastShadow;
    delta._ReceivesDecals       = rend->_ReceivesDecals;
    delta._RayTraceMask         = rend->_RayTraceMask;
    delta._LayerMask            = rend->_LayerMask;
    delta._HasSkinnedPose       = ( skin != nullptr );
    delta._SkipGpuSkinThisFrame = ( skin != nullptr ) ? skin->_SkipGpuSkinThisFrame : false;
    oPacket._UpdatedInstances.push_back(delta);
  }

  oPacket._RemovedInstances = ioWorld.ConsumeRemovedRenderables();

  // Lights
  oPacket._LightsDirty = ioWorld.ConsumeLightsDirty();
  const auto & lightHandles = ioWorld.Lights().Handles();
  const auto & lightData    = ioWorld.Lights().Data();
  oPacket._Lights.reserve(lightHandles.size());
  for ( size_t i = 0; i < lightHandles.size(); ++i )
  {
    const Core::EntityHandle entity = lightHandles[i];
    const World::LightComponent & l = lightData[i];

    LightSnapshot snap;
    snap._Entity = entity;
    if ( const World::TransformComponent * tr = ioWorld.GetTransform(entity) )
      snap._Position = Vec3(tr->_WorldMatrix[3]);
    snap._Type         = l._Type;
    snap._Emission     = l._Emission;
    snap._DirU         = l._DirU;
    snap._DirV         = l._DirV;
    snap._Intensity    = l._Intensity;
    snap._Radius       = l._Radius;
    snap._ShadowRadius = l._ShadowRadius;
    snap._Area         = l._Area;
    snap._CastShadow   = l._CastShadow;
    oPacket._Lights.push_back(snap);
  }

  // Active Camera
  const Core::EntityHandle activeCam = ioWorld.GetActiveCameraEntity();
  if ( activeCam.IsValid() )
  {
    const World::CameraComponent    * cam = ioWorld.GetCamera(activeCam);
    const World::TransformComponent * tr  = ioWorld.GetTransform(activeCam);
    if ( cam && tr )
    {
      oPacket._Camera._Entity       = activeCam;
      oPacket._Camera._WorldMatrix  = tr->_WorldMatrix;
      oPacket._Camera._PrevViewProj = cam->_PrevViewProj;
      oPacket._Camera._FovY         = cam->_FovY;
      oPacket._Camera._Near         = cam->_Near;
      oPacket._Camera._Far          = cam->_Far;
      oPacket._Camera._Orthographic = cam->_Orthographic;
      oPacket._Camera._OrthoHeight  = cam->_OrthoHeight;
      oPacket._Camera._Valid        = true;
    }
  }
}

// ----------------------------------------------------------------------------
// ResetLegacyMapping
// ----------------------------------------------------------------------------
void Extractor::ResetLegacyMapping()
{
  _TexToLegacyId.clear();
  _MatToLegacyId.clear();
  _MeshToLegacyId.clear();
  _EntityToLegacyInstId.clear();
  _SkinnedEntityToLegacyMeshId.clear();
  _SkinnedEntityLegacyMeshSrc.clear();
  _HasSyncedWorldLights = false;
}

int Extractor::GetLegacyInstanceId( Core::EntityHandle iEntity ) const noexcept
{
  auto it = _EntityToLegacyInstId.find(iEntity);
  return ( it != _EntityToLegacyInstId.end() ) ? it->second : -1;
}

// ----------------------------------------------------------------------------
// Legacy Bridge Helpers
// ----------------------------------------------------------------------------
int Extractor::ResolveOrUploadLegacyTexture( Core::TextureHandle iHandle,
                                             const Assets::Registry & iAssets,
                                             Scene & ioLegacyScene )
{
  if ( !iHandle.IsValid() )
    return -1;

  auto it = _TexToLegacyId.find(iHandle);
  if ( it != _TexToLegacyId.end() )
    return it->second;

  const Assets::Texture * tex = iAssets.GetTexture(iHandle);
  if ( !tex )
    return -1;

  int legacyId = -1;
  if ( !tex->_PixelsU8.empty() && ( tex->_Width > 0 ) && ( tex->_Height > 0 ) )
  {
    std::string key = !tex->_Name.empty() ? tex->_Name : ( "__AssetTex_" + std::to_string(iHandle.ToU64()) );
    legacyId = ioLegacyScene.AddTexture(key,
                                        const_cast<unsigned char *>(tex->_PixelsU8.data()),
                                        tex->_Width,
                                        tex->_Height,
                                        tex->_Channels);
  }
  else if ( !tex->_SourcePath.empty() )
  {
    legacyId = ioLegacyScene.AddTexture(tex->_SourcePath);
  }

  if ( legacyId >= 0 )
    _TexToLegacyId[iHandle] = legacyId;
  return legacyId;
}

int Extractor::ResolveOrUploadLegacyMaterial( Core::MaterialHandle iHandle,
                                              const Assets::Registry & iAssets,
                                              Scene & ioLegacyScene )
{
  if ( !iHandle.IsValid() )
    return -1;

  const Assets::Material * src = iAssets.GetMaterial(iHandle);
  if ( !src )
    return -1;

  auto fillLegacyMat = [&]( RTRT::Material & oMat )
  {
    oMat._Albedo                 = src->_Albedo;
    oMat._Emission               = src->_Emission;
    oMat._Anisotropic            = src->_Anisotropic;
    oMat._MediumColor            = src->_MediumColor;
    oMat._MediumAnisotropy       = src->_MediumAnisotropy;
    oMat._MediumType             = static_cast<float>(src->_MediumType);
    oMat._MediumDensity          = src->_MediumDensity;
    oMat._Metallic               = src->_Metallic;
    oMat._Roughness              = src->_Roughness;
    oMat._Subsurface             = src->_Subsurface;
    oMat._SpecTint               = src->_SpecTint;
    oMat._Sheen                  = src->_Sheen;
    oMat._SheenTint              = src->_SheenTint;
    oMat._Clearcoat              = src->_Clearcoat;
    oMat._ClearcoatGloss         = src->_ClearcoatGloss;
    oMat._SpecTrans              = src->_SpecTrans;
    oMat._IOR                    = src->_IOR;
    oMat._Opacity                = src->_Opacity;
    oMat._AlphaMode              = static_cast<float>(src->_AlphaMode);
    oMat._AlphaCutoff            = src->_AlphaCutoff;
    oMat._Reflectance            = src->_Reflectance;
    oMat._BaseColorTexId         = static_cast<float>(ResolveOrUploadLegacyTexture(src->_BaseColorTex, iAssets, ioLegacyScene));
    oMat._MetallicRoughnessTexID = static_cast<float>(ResolveOrUploadLegacyTexture(src->_MetallicRoughnessTex, iAssets, ioLegacyScene));
    oMat._NormalMapTexID         = static_cast<float>(ResolveOrUploadLegacyTexture(src->_NormalMapTex, iAssets, ioLegacyScene));
    oMat._EmissionMapTexID       = static_cast<float>(ResolveOrUploadLegacyTexture(src->_EmissionMapTex, iAssets, ioLegacyScene));
  };

  auto it = _MatToLegacyId.find(iHandle);
  if ( it != _MatToLegacyId.end() )
  {
    const int idx = it->second;
    if ( ( idx >= 0 ) && ( idx < static_cast<int>(ioLegacyScene.GetMaterials().size()) ) )
      fillLegacyMat(ioLegacyScene.GetMaterials()[idx]);
    return idx;
  }

  RTRT::Material legacyMat;
  fillLegacyMat(legacyMat);
  const std::string matName = !src->_Name.empty() ? src->_Name : ( "__AssetMat_" + std::to_string(iHandle.ToU64()) );
  const int legacyId = ioLegacyScene.AddMaterial(legacyMat, matName);
  if ( legacyId >= 0 )
    _MatToLegacyId[iHandle] = legacyId;
  return legacyId;
}

int Extractor::ResolveOrUploadLegacyMesh( Core::MeshHandle iHandle,
                                          const Assets::Registry & iAssets,
                                          Scene & ioLegacyScene )
{
  if ( !iHandle.IsValid() )
    return -1;

  auto it = _MeshToLegacyId.find(iHandle);
  if ( it != _MeshToLegacyId.end() )
    return it->second;

  const Assets::Mesh * src = iAssets.GetMesh(iHandle);
  if ( !src )
    return -1;

  const std::string meshName = !src->_Name.empty() ? src->_Name : ( "__AssetMesh_" + std::to_string(iHandle.ToU64()) );
  RTRT::Mesh * legacyMesh = new RTRT::Mesh(meshName, src->_Vertices, src->_Normals, src->_UVs, src->_Indices);
  const int legacyId = ioLegacyScene.AddMesh(legacyMesh);
  if ( legacyId < 0 )
  {
    delete legacyMesh;
    return ioLegacyScene.FindMeshID(meshName);
  }

  _MeshToLegacyId[iHandle] = legacyId;
  return legacyId;
}

// ----------------------------------------------------------------------------
// SyncToLegacyScene
// ----------------------------------------------------------------------------
void Extractor::SyncToLegacyScene( const FramePacket & iPacket,
                                   const World::EntityWorld & iWorld,
                                   const Assets::Registry & iAssets,
                                   Scene & ioLegacyScene,
                                   Renderer * ioRenderer )
{
  bool texturesDirty  = false;
  bool materialsDirty = false;
  bool instancesDirty = false;
  bool meshDataDirty  = false;

  for ( Core::TextureHandle texH : iPacket._DirtyTextures )
  {
    if ( ResolveOrUploadLegacyTexture(texH, iAssets, ioLegacyScene) >= 0 )
      texturesDirty = true;
  }

  for ( Core::MaterialHandle matH : iPacket._DirtyMaterials )
  {
    if ( ResolveOrUploadLegacyMaterial(matH, iAssets, ioLegacyScene) >= 0 )
      materialsDirty = true;
  }

  for ( Core::MeshHandle meshH : iPacket._DirtyMeshes )
    ResolveOrUploadLegacyMesh(meshH, iAssets, ioLegacyScene);

  // Hide removed instances in legacy Scene (legacy Scene uses flat index array).
  for ( Core::EntityHandle removedEntity : iPacket._RemovedInstances )
  {
    auto it = _EntityToLegacyInstId.find(removedEntity);
    if ( it != _EntityToLegacyInstId.end() )
    {
      const int instId = it->second;
      if ( ( instId >= 0 ) && ( instId < static_cast<int>(ioLegacyScene.GetMeshInstances().size()) ) )
      {
        ioLegacyScene.GetMeshInstances()[instId]._Visible = false;
        instancesDirty = true;
      }
      _EntityToLegacyInstId.erase(it);
      _SkinnedEntityToLegacyMeshId.erase(removedEntity);
      _SkinnedEntityLegacyMeshSrc.erase(removedEntity);
    }
  }

  // Upsert updated instances.
  for ( const InstanceDelta & delta : iPacket._UpdatedInstances )
  {
    int       legacyMeshId = ResolveOrUploadLegacyMesh(delta._Mesh, iAssets, ioLegacyScene);
    const int legacyMatId  = ResolveOrUploadLegacyMaterial(delta._Material, iAssets, ioLegacyScene);
    if ( legacyMeshId < 0 )
      continue;

    // Skinned instances each own a private legacy mesh so clones sharing one
    // asset mesh do not overwrite each other's posed vertices.
    if ( delta._HasSkinnedPose )
    {
      auto skIt = _SkinnedEntityToLegacyMeshId.find(delta._Entity);
      if ( ( skIt != _SkinnedEntityToLegacyMeshId.end() ) && ( _SkinnedEntityLegacyMeshSrc[delta._Entity] == delta._Mesh ) )
        legacyMeshId = skIt->second;
      else if ( const Assets::Mesh * src = iAssets.GetMesh(delta._Mesh) )
      {
        _SkinnedEntityLegacyMeshSrc[delta._Entity] = delta._Mesh;
        const std::string meshName = "__SkinnedMesh_" + std::to_string(delta._Entity.ToU64()) + "_" + std::to_string(delta._Mesh.ToU64());
        RTRT::Mesh * privMesh = new RTRT::Mesh(meshName, src->_Vertices, src->_Normals, src->_UVs, src->_Indices);
        const int privId = ioLegacyScene.AddMesh(privMesh);
        if ( privId >= 0 )
        {
          _SkinnedEntityToLegacyMeshId[delta._Entity] = privId;
          legacyMeshId  = privId;
          meshDataDirty = true;
        }
        else
        {
          delete privMesh;
          const int existing = ioLegacyScene.FindMeshID(meshName);
          if ( existing >= 0 )
          {
            _SkinnedEntityToLegacyMeshId[delta._Entity] = existing;
            legacyMeshId = existing;
          }
        }
      }
    }

    if ( delta._HasSkinnedPose )
    {
      if ( const World::SkinInstanceComponent * skin = iWorld.GetSkinInstance(delta._Entity) )
      {
        if ( !skin->_PosedVertices.empty() && ( legacyMeshId < static_cast<int>(ioLegacyScene.GetMeshes().size()) ) )
        {
          if ( RTRT::Mesh * legacyMesh = ioLegacyScene.GetMeshes()[legacyMeshId] )
          {
            legacyMesh->SetDynamic(true);
            if ( legacyMesh->UpdateGeometry(skin->_PosedVertices, skin->_PosedNormals) )
              meshDataDirty = true;
          }
        }
      }
    }

    auto it = _EntityToLegacyInstId.find(delta._Entity);
    if ( it != _EntityToLegacyInstId.end() )
    {
      const int instId = it->second;
      if ( ( instId >= 0 ) && ( instId < static_cast<int>(ioLegacyScene.GetMeshInstances().size()) ) )
      {
        MeshInstance & inst = ioLegacyScene.GetMeshInstances()[instId];
        inst._MeshID     = legacyMeshId;
        inst._MaterialID = legacyMatId;
        inst._Transform  = delta._WorldMatrix;
        inst._Visible    = delta._Visible;
        instancesDirty   = true;
      }
    }
    else
    {
      std::string name;
      if ( const World::TagComponent * tag = iWorld.GetTag(delta._Entity) )
        name = tag->_Name;
      MeshInstance newInst(name, legacyMeshId, legacyMatId, delta._WorldMatrix);
      newInst._Visible = delta._Visible;
      const int newId = ioLegacyScene.AddMeshInstance(newInst);
      if ( newId >= 0 )
      {
        _EntityToLegacyInstId[delta._Entity] = newId;
        instancesDirty = true;
      }
    }
  }

  // Sync lights only when EntityWorld owns lights (or previously owned them).
  // This preserves lights managed directly by legacy RTRT::Scene during hybrid migration.
  bool lightsSynced = false;
  if ( iPacket._LightsDirty && ( !iPacket._Lights.empty() || _HasSyncedWorldLights ) )
  {
    while ( ioLegacyScene.GetNbLights() > 0 )
      ioLegacyScene.RemoveLight(0u);
    for ( const LightSnapshot & ls : iPacket._Lights )
    {
      RTRT::Light l;
      l._Pos          = ls._Position;
      l._Emission     = ls._Emission;
      l._DirU         = ls._DirU;
      l._DirV         = ls._DirV;
      l._CastShadow   = ls._CastShadow;
      l._Intensity    = ls._Intensity;
      l._Radius       = ls._Radius;
      l._ShadowRadius = ls._ShadowRadius;
      l._Area         = ls._Area;
      l._Type         = static_cast<float>(ls._Type);
      ioLegacyScene.AddLight(l);
    }
    _HasSyncedWorldLights = !iPacket._Lights.empty();
    lightsSynced = true;
  }

  if ( ioRenderer )
  {
    if ( texturesDirty )  ioRenderer->Notify(DirtyState::Textures);
    if ( materialsDirty ) ioRenderer->Notify(DirtyState::SceneMaterials);
    if ( instancesDirty ) ioRenderer->Notify(DirtyState::SceneInstances);
    if ( meshDataDirty )  ioRenderer->Notify(DirtyState::SceneMeshData);
    if ( lightsSynced )   ioRenderer->Notify(DirtyState::SceneLights);
  }
}

} // namespace RTRT::Render
