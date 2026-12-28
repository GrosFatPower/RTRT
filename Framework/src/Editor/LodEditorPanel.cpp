#include <RTRT/Framework/Editor/LodEditorPanel.h>
#include <RTRT/World/Serializer.h>

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
#include <RTRT/Render/DebugDrawPass.h>
#include "imgui.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace RTRT::Framework
{

namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;

Core::EntityHandle FindTopLevelRoot( const World::EntityWorld & iWorld, Core::EntityHandle iEntity )
{
  Core::EntityHandle cur = iEntity;
  while ( cur.IsValid() && iWorld.IsAlive(cur) )
  {
    const World::TransformComponent * tr = iWorld.GetTransform(cur);
    if ( !tr || !tr->_Parent.IsValid() || !iWorld.IsAlive(tr->_Parent) )
      return cur;
    cur = tr->_Parent;
  }
  return Core::EntityHandle::Invalid();
}

void CollectSubtreeEntities( const World::EntityWorld & iWorld,
                             Core::EntityHandle iRoot,
                             std::vector<Core::EntityHandle> & oOut )
{
  if ( !iRoot.IsValid() || !iWorld.IsAlive(iRoot) )
    return;
  oOut.push_back(iRoot);
  for ( Core::EntityHandle child : iWorld.GetChildren(iRoot) )
    CollectSubtreeEntities(iWorld, child, oOut);
}

bool ComputeEntityWorldAabb( const World::EntityWorld & iWorld,
                             const Assets::Registry & iAssets,
                             Core::EntityHandle iEntity,
                             Vec3 & oMin,
                             Vec3 & oMax )
{
  const World::RenderableComponent * rend = iWorld.GetRenderable(iEntity);
  const World::TransformComponent *  tr   = iWorld.GetTransform(iEntity);
  if ( !rend || !tr )
    return false;

  const World::LodGroupComponent * lod = iWorld.GetComponent<World::LodGroupComponent>(iEntity);
  Core::MeshHandle activeMeshH = rend->_Mesh;
  if ( lod && ( lod->_LevelCount > 0u ) && !lod->_DistanceCulled )
  {
    const uint32_t lvl = std::min(lod->_ActiveLevel, lod->_LevelCount - 1u);
    if ( lod->_Meshes[lvl].IsValid() )
      activeMeshH = lod->_Meshes[lvl];
  }

  const Assets::Mesh * mesh = iAssets.GetMesh(activeMeshH);
  if ( !mesh || mesh->_Vertices.empty() )
    return false;

  AABB<Vec3> localBox = mesh->_LocalBounds;
  const World::SkinInstanceComponent * skin = iWorld.GetSkinInstance(iEntity);
  if ( skin && !skin->_PosedVertices.empty() )
  {
    Vec3 pMin( std::numeric_limits<float>::max());
    Vec3 pMax(-std::numeric_limits<float>::max());
    for ( const Vec3 & pv : skin->_PosedVertices )
    {
      pMin = glm::min(pMin, pv);
      pMax = glm::max(pMax, pv);
    }
    localBox._Low  = pMin;
    localBox._High = pMax;
  }

  Vec3 corners[8];
  localBox.Corners(corners);
  oMin = Vec3( std::numeric_limits<float>::max());
  oMax = Vec3(-std::numeric_limits<float>::max());
  for ( int c = 0; c < 8; ++c )
  {
    const Vec3 wp = Vec3(tr->_WorldMatrix * Vec4(corners[c], 1.0f));
    oMin = glm::min(oMin, wp);
    oMax = glm::max(oMax, wp);
  }
  return true;
}

bool ComputeSubtreeWorldAabb( const World::EntityWorld & iWorld,
                              const Assets::Registry & iAssets,
                              Core::EntityHandle iRoot,
                              Vec3 & oMin,
                              Vec3 & oMax )
{
  std::vector<Core::EntityHandle> entities;
  CollectSubtreeEntities(iWorld, iRoot, entities);

  bool hasAny = false;
  oMin = Vec3( std::numeric_limits<float>::max());
  oMax = Vec3(-std::numeric_limits<float>::max());
  for ( Core::EntityHandle e : entities )
  {
    Vec3 eMin(0.0f);
    Vec3 eMax(0.0f);
    if ( ComputeEntityWorldAabb(iWorld, iAssets, e, eMin, eMax) )
    {
      oMin   = glm::min(oMin, eMin);
      oMax   = glm::max(oMax, eMax);
      hasAny = true;
    }
  }
  return hasAny;
}

bool SubtreeHasRenderable( const World::EntityWorld & iWorld, Core::EntityHandle iRoot )
{
  std::vector<Core::EntityHandle> entities;
  CollectSubtreeEntities(iWorld, iRoot, entities);
  for ( Core::EntityHandle e : entities )
  {
    if ( iWorld.GetRenderable(e) != nullptr )
      return true;
  }
  return false;
}

Core::EntityHandle ResolveGridSourceRoot( const World::EntityWorld & iWorld, Core::EntityHandle iSelectedEntity )
{
  auto isTransient = [&]( Core::EntityHandle iEnt ) -> bool
  {
    const World::TagComponent * tag = iWorld.GetTag(iEnt);
    return tag && ( ( tag->_Flags & World::EntityFlag_Transient ) != 0u );
  };

  if ( iSelectedEntity.IsValid() && iWorld.IsAlive(iSelectedEntity) )
  {
    const Core::EntityHandle root = FindTopLevelRoot(iWorld, iSelectedEntity);
    if ( root.IsValid() && !isTransient(root) && SubtreeHasRenderable(iWorld, root) )
      return root;
  }

  for ( Core::EntityHandle e : iWorld.Transforms().Handles() )
  {
    const World::TransformComponent * tr = iWorld.GetTransform(e);
    if ( !tr || tr->_Parent.IsValid() || isTransient(e) )
      continue;
    if ( iWorld.GetCamera(e) || iWorld.GetLight(e) )
      continue;
    if ( ( iWorld.GetAnimator(e) != nullptr ) && SubtreeHasRenderable(iWorld, e) )
      return e;
  }

  for ( Core::EntityHandle e : iWorld.Transforms().Handles() )
  {
    const World::TransformComponent * tr = iWorld.GetTransform(e);
    if ( !tr || tr->_Parent.IsValid() || isTransient(e) )
      continue;
    if ( iWorld.GetCamera(e) || iWorld.GetLight(e) )
      continue;
    if ( SubtreeHasRenderable(iWorld, e) )
      return e;
  }

  return Core::EntityHandle::Invalid();
}

std::string MeshAssetKey( const Assets::Mesh & iMesh )
{
  return !iMesh._SourcePath.empty() ? iMesh._SourcePath : iMesh._Name;
}

std::vector<Core::EntityHandle> GatherTargetRenderables( const World::EntityWorld & iWorld,
                                                         LodGenerationTarget iTarget,
                                                         Core::EntityHandle iSelectedEntity )
{
  std::vector<Core::EntityHandle> out;
  if ( ( iTarget == LodGenerationTarget::SelectedSubtree ) && iSelectedEntity.IsValid() && iWorld.IsAlive(iSelectedEntity) )
  {
    std::vector<Core::EntityHandle> subtree;
    CollectSubtreeEntities(iWorld, iSelectedEntity, subtree);
    for ( Core::EntityHandle e : subtree )
    {
      if ( iWorld.GetRenderable(e) != nullptr )
        out.push_back(e);
    }
    return out;
  }

  const auto & handles = iWorld.Renderables().Handles();
  out.assign(handles.begin(), handles.end());
  return out;
}

float ComputeSceneRadius( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
  Vec3 sMin( std::numeric_limits<float>::max());
  Vec3 sMax(-std::numeric_limits<float>::max());
  bool hasAny = false;
  for ( Core::EntityHandle e : iWorld.Renderables().Handles() )
  {
    Vec3 eMin(0.0f);
    Vec3 eMax(0.0f);
    if ( ComputeEntityWorldAabb(iWorld, iAssets, e, eMin, eMax) )
    {
      sMin   = glm::min(sMin, eMin);
      sMax   = glm::max(sMax, eMax);
      hasAny = true;
    }
  }
  return hasAny ? std::max(0.5f, glm::length(sMax - sMin) * 0.5f) : 4.0f;
}

#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING

Vec4 GetLodTierColor( uint32_t iLevel, bool iCulled )
{
  if ( iCulled )
    return Vec4(0.55f, 0.58f, 0.62f, 0.70f);
  switch ( iLevel )
  {
    case 0u:  return Vec4(0.20f, 0.90f, 0.35f, 0.95f); // Green
    case 1u:  return Vec4(0.95f, 0.85f, 0.20f, 0.95f); // Yellow
    case 2u:  return Vec4(0.98f, 0.52f, 0.15f, 0.95f); // Orange
    default:  return Vec4(0.95f, 0.22f, 0.22f, 0.95f); // Red
  }
}

void EmitHorizontalRing( Render::DebugDrawPass & ioDebugDraw,
                         const Vec3 & iCenter,
                         float iRadius,
                         const Vec4 & iColor,
                         uint32_t iSegments = 40u )
{
  if ( iRadius <= 0.05f )
    return;
  const uint32_t segs = std::clamp(iSegments, 12u, 64u);
  for ( uint32_t i = 0u; i < segs; ++i )
  {
    const float a0 = ( kTwoPi * static_cast<float>(i) ) / static_cast<float>(segs);
    const float a1 = ( kTwoPi * static_cast<float>(i + 1u) ) / static_cast<float>(segs);
    const Vec3 p0(iCenter.x + std::cos(a0) * iRadius, iCenter.y, iCenter.z + std::sin(a0) * iRadius);
    const Vec3 p1(iCenter.x + std::cos(a1) * iRadius, iCenter.y, iCenter.z + std::sin(a1) * iRadius);
    ioDebugDraw.AddLine(p0, p1, iColor, 1.5f, 0.20f);
  }
}

const World::AnimatorComponent * FindNearestAncestorAnimator( const World::EntityWorld & iWorld,
                                                              Core::EntityHandle iEntity )
{
  Core::EntityHandle cur = iEntity;
  while ( cur.IsValid() && iWorld.IsAlive(cur) )
  {
    if ( const World::AnimatorComponent * anim = iWorld.GetAnimator(cur) )
      return anim;
    const World::TransformComponent * tr = iWorld.GetTransform(cur);
    cur = tr ? tr->_Parent : Core::EntityHandle::Invalid();
  }
  return nullptr;
}

#endif

} // namespace

// ----------------------------------------------------------------------------
// OnSceneLoaded
// ----------------------------------------------------------------------------
void LodEditorPanel::OnSceneLoaded() noexcept
{
  _SpawnedCloneRoots.clear();
  _Runtime._FreezeReferenceCamera = false;
  _StatusMessage.clear();
}

// ----------------------------------------------------------------------------
// ComputeTelemetry
// ----------------------------------------------------------------------------
LodTelemetrySnapshot LodEditorPanel::ComputeTelemetry( const World::EntityWorld & iWorld,
                                                       const Assets::Registry & iAssets )
{
  LodTelemetrySnapshot snap;
  for ( Core::EntityHandle e : iWorld.Renderables().Handles() )
  {
    const World::RenderableComponent * rend = iWorld.GetRenderable(e);
    if ( !rend || !rend->_Visible )
      continue;

    const World::LodGroupComponent * lod = iWorld.GetComponent<World::LodGroupComponent>(e);
    if ( lod && ( lod->_LevelCount > 0u ) )
    {
      ++snap._LodEntityCount;
      const uint32_t levelCount = std::min(lod->_LevelCount, World::LodGroupComponent::kMaxLevels);
      const Core::MeshHandle baseH = lod->_Meshes[0].IsValid() ? lod->_Meshes[0] : rend->_Mesh;
      if ( const Assets::Mesh * baseMesh = iAssets.GetMesh(baseH) )
        snap._BaseTriangles += static_cast<uint64_t>(baseMesh->TriangleCount());

      if ( lod->_DistanceCulled )
      {
        ++snap._DistanceCulledCount;
      }
      else
      {
        const uint32_t lvl = std::min(lod->_ActiveLevel, levelCount - 1u);
        ++snap._TierCounts[std::min(lvl, 3u)];
        const Core::MeshHandle actH = lod->_Meshes[lvl].IsValid() ? lod->_Meshes[lvl] : rend->_Mesh;
        if ( const Assets::Mesh * actMesh = iAssets.GetMesh(actH) )
          snap._ActiveTriangles += static_cast<uint64_t>(actMesh->TriangleCount());
      }
    }
    else
    {
      ++snap._StaticEntityCount;
      if ( const Assets::Mesh * mesh = iAssets.GetMesh(rend->_Mesh) )
      {
        const uint64_t tris = static_cast<uint64_t>(mesh->TriangleCount());
        snap._BaseTriangles   += tris;
        snap._ActiveTriangles += tris;
      }
    }
  }
  return snap;
}

// ----------------------------------------------------------------------------
// GenerateQemLodChains
// ----------------------------------------------------------------------------
uint32_t LodEditorPanel::GenerateQemLodChains( World::EntityWorld & ioWorld,
                                               Assets::Registry & ioAssets,
                                               Core::EntityHandle iSelectedEntity )
{
  const std::vector<Core::EntityHandle> targets = GatherTargetRenderables(ioWorld, _Authoring._Target, iSelectedEntity);
  if ( targets.empty() )
  {
    _StatusMessage = "No target renderable entities found.";
    return 0u;
  }

  const uint32_t levelCount = std::clamp(_Authoring._LevelCount, 2u, World::LodGroupComponent::kMaxLevels);
  std::vector<float> ratios;
  ratios.reserve(levelCount - 1u);
  for ( uint32_t lvl = 1u; lvl < levelCount; ++lvl )
    ratios.push_back(std::clamp(_Authoring._TargetRatios[lvl - 1u], 0.02f, 0.99f));

  // Pre-compute union world bounding radius per top-level model root so sibling
  // submeshes (e.g. cat eyes/whiskers/body) share identical transition distances.
  std::unordered_map<Core::EntityHandle, float> rootModelRadii;
  if ( _Authoring._AutoScaleDistances )
  {
    std::unordered_map<Core::EntityHandle, std::pair<Vec3, Vec3>> rootBounds;
    for ( Core::EntityHandle e : targets )
    {
      Vec3 eMin(0.0f);
      Vec3 eMax(0.0f);
      if ( !ComputeEntityWorldAabb(ioWorld, ioAssets, e, eMin, eMax) )
        continue;
      const Core::EntityHandle root = FindTopLevelRoot(ioWorld, e);
      auto it = rootBounds.find(root);
      if ( it == rootBounds.end() )
        rootBounds.emplace(root, std::make_pair(eMin, eMax));
      else
      {
        it->second.first  = glm::min(it->second.first, eMin);
        it->second.second = glm::max(it->second.second, eMax);
      }
    }
    for ( const auto & kv : rootBounds )
    {
      const float r = std::max(0.5f, glm::length(kv.second.second - kv.second.first) * 0.5f);
      rootModelRadii[kv.first] = r;
    }
  }

  std::unordered_set<Core::MeshHandle> refreshedBaseMeshes;
  std::unordered_map<Core::MeshHandle, std::vector<Core::MeshHandle>> generatedChains;
  uint32_t updatedCount = 0u;
  uint32_t skippedCount = 0u;

  for ( Core::EntityHandle e : targets )
  {
    World::RenderableComponent * rend = ioWorld.GetRenderable(e);
    if ( !rend )
      continue;

    World::LodGroupComponent * existingLod = ioWorld.GetComponent<World::LodGroupComponent>(e);
    Core::MeshHandle baseMeshH = rend->_Mesh;
    if ( existingLod && ( existingLod->_LevelCount > 0u ) && existingLod->_Meshes[0].IsValid() )
    {
      baseMeshH   = existingLod->_Meshes[0];
      rend->_Mesh = baseMeshH;
    }

    const Assets::Mesh * baseMesh = ioAssets.GetMesh(baseMeshH);
    if ( !baseMesh || ( baseMesh->TriangleCount() < _Authoring._MinBaseTriangles ) )
    {
      ++skippedCount;
      continue;
    }

    std::vector<Core::MeshHandle> chain;
    auto chainIt = generatedChains.find(baseMeshH);
    if ( chainIt != generatedChains.end() )
    {
      chain = chainIt->second;
    }
    else
    {
      const std::string baseKey = MeshAssetKey(*baseMesh);
      if ( refreshedBaseMeshes.insert(baseMeshH).second )
      {
        // Evict cached lod:// variants for this base mesh so updated QEM settings take effect
        for ( float ratio : ratios )
        {
          const std::string lodUri = Assets::MeshSimplifier::MakeLodUri(baseKey, ratio);
          const Core::MeshHandle oldLod = ioAssets.FindMesh(lodUri);
          if ( oldLod.IsValid() && ( oldLod != baseMeshH ) )
            ioAssets.RemoveMesh(oldLod);
        }
      }

      chain = Assets::MeshSimplifier::GenerateLodChain(ioAssets, baseMeshH, ratios, _Authoring._QemOptions);
      generatedChains[baseMeshH] = chain;
    }

    if ( chain.size() < 2u )
    {
      ++skippedCount;
      continue;
    }

    World::LodGroupComponent & lod = existingLod
      ? *existingLod
      : ioWorld.AddComponent<World::LodGroupComponent>(e);

    lod._LevelCount     = static_cast<uint32_t>(std::min<size_t>(chain.size(), World::LodGroupComponent::kMaxLevels));
    lod._ActiveLevel    = std::min(lod._ActiveLevel, lod._LevelCount - 1u);
    lod._DistanceCulled = false;

    for ( uint32_t i = 0u; i < World::LodGroupComponent::kMaxLevels; ++i )
    {
      if ( i < lod._LevelCount )
      {
        lod._Meshes[i] = chain[i];
        if ( const Assets::Mesh * m = ioAssets.GetMesh(chain[i]) )
          lod._MeshUris[i] = MeshAssetKey(*m);
        else
          lod._MeshUris[i].clear();
      }
      else
      {
        lod._Meshes[i] = Core::MeshHandle::Invalid();
        lod._MeshUris[i].clear();
      }
    }

    if ( _Authoring._AutoScaleDistances )
    {
      const Core::EntityHandle root = FindTopLevelRoot(ioWorld, e);
      auto radIt = rootModelRadii.find(root);
      const float r = ( radIt != rootModelRadii.end() ) ? radIt->second : 2.0f;
      lod._MaxDistances[0] = 4.0f  * r;
      lod._MaxDistances[1] = 9.0f  * r;
      lod._MaxDistances[2] = 18.0f * r;
      lod._MaxDistances[3] = 32.0f * r;
      lod._MaxDrawDistance = _Authoring._EnableMaxDrawCull ? ( 45.0f * r ) : 0.0f;
    }
    else
    {
      for ( uint32_t i = 0u; i < World::LodGroupComponent::kMaxLevels; ++i )
        lod._MaxDistances[i] = std::max(0.5f, _Authoring._ManualDistances[i]);
      lod._MaxDrawDistance = _Authoring._EnableMaxDrawCull ? std::max(1.0f, _Authoring._ManualMaxDrawDist) : 0.0f;
    }

    ioWorld.MarkRenderableDirty(e);
    ++updatedCount;
  }

  _StatusMessage = "Generated LODs on " + std::to_string(updatedCount) + " mesh(es)"
    + ( skippedCount > 0u ? ( " (skipped " + std::to_string(skippedCount) + ")" ) : "" );
  return updatedCount;
}

// ----------------------------------------------------------------------------
// RemoveLodGroups
// ----------------------------------------------------------------------------
uint32_t LodEditorPanel::RemoveLodGroups( World::EntityWorld & ioWorld,
                                          Core::EntityHandle iSelectedEntity )
{
  const std::vector<Core::EntityHandle> targets = GatherTargetRenderables(ioWorld, _Authoring._Target, iSelectedEntity);
  uint32_t removed = 0u;

  for ( Core::EntityHandle e : targets )
  {
    World::LodGroupComponent * lod = ioWorld.GetComponent<World::LodGroupComponent>(e);
    if ( !lod )
      continue;

    if ( ( lod->_LevelCount > 0u ) && lod->_Meshes[0].IsValid() )
    {
      if ( World::RenderableComponent * rend = ioWorld.GetRenderable(e) )
        rend->_Mesh = lod->_Meshes[0];
    }
    ioWorld.RemoveComponent<World::LodGroupComponent>(e);
    ioWorld.MarkRenderableDirty(e);
    ++removed;
  }

  _StatusMessage = "Removed LOD groups from " + std::to_string(removed) + " entity(s).";
  return removed;
}

// ----------------------------------------------------------------------------
// SpawnTestGrid & ClearSpawnedClones
// ----------------------------------------------------------------------------
uint32_t LodEditorPanel::SpawnTestGrid( World::EntityWorld & ioWorld,
                                        Assets::Registry & ioAssets,
                                        Core::EntityHandle iSelectedEntity,
                                        const Vec3 & iCameraPos,
                                        const Vec3 & iCameraForward )
{
  // Prune any dead handles first
  _SpawnedCloneRoots.erase(
    std::remove_if(_SpawnedCloneRoots.begin(), _SpawnedCloneRoots.end(),
      [&ioWorld]( Core::EntityHandle iH ) { return !iH.IsValid() || !ioWorld.IsAlive(iH); }),
    _SpawnedCloneRoots.end());

  const Core::EntityHandle sourceRoot = ResolveGridSourceRoot(ioWorld, iSelectedEntity);
  if ( !sourceRoot.IsValid() )
  {
    _StatusMessage = "No renderable source entity found to clone.";
    return 0u;
  }

  Vec3 sMin(0.0f);
  Vec3 sMax(0.0f);
  float diam = 2.0f;
  Vec3 sourceOrigin(0.0f);
  if ( const World::TransformComponent * srcTr = ioWorld.GetTransform(sourceRoot) )
    sourceOrigin = Vec3(srcTr->_WorldMatrix[3]);

  if ( ComputeSubtreeWorldAabb(ioWorld, ioAssets, sourceRoot, sMin, sMax) )
    diam = std::max(1.0f, glm::length(Vec2(sMax.x - sMin.x, sMax.z - sMin.z)));

  const float spacing = _Grid._AutoSpacing ? ( diam * 1.45f ) : std::max(0.25f, _Grid._SpacingMeters);
  const int cols = std::clamp(_Grid._Columns, 1, 16);
  const int rows = std::clamp(_Grid._Rows, 1, 16);

  std::string prefabJson;
  if ( !World::Serializer::SavePrefabToString(sourceRoot, ioWorld, ioAssets, prefabJson) )
  {
    _StatusMessage = "Failed to serialize source subtree for grid cloning.";
    return 0u;
  }

  Vec3 fwdXZ(iCameraForward.x, 0.0f, iCameraForward.z);
  if ( glm::length(fwdXZ) < 1e-4f )
    fwdXZ = Vec3(0.0f, 0.0f, -1.0f);
  else
    fwdXZ = glm::normalize(fwdXZ);
  const Vec3 rightXZ = glm::normalize(glm::cross(fwdXZ, Vec3(0.0f, 1.0f, 0.0f)));
  (void)iCameraPos;

  const int totalClones = cols * rows;
  uint32_t spawned = 0u;
  int cloneIndex = 0;

  for ( int r = 0; r < rows; ++r )
  {
    for ( int c = 0; c < cols; ++c )
    {
      const Core::EntityHandle cloneRoot = World::Serializer::InstantiatePrefabFromString(prefabJson, ioWorld, ioAssets);
      if ( !cloneRoot.IsValid() )
        continue;

      const float lateral = ( static_cast<float>(c) - 0.5f * static_cast<float>(cols - 1) ) * spacing;
      const float depth   = static_cast<float>(r + 1) * spacing;
      const Vec3 offset   = rightXZ * lateral + fwdXZ * depth;

      if ( World::TransformComponent * rootTr = ioWorld.GetTransform(cloneRoot) )
      {
        rootTr->_LocalPos = sourceOrigin + offset;
        ioWorld.MarkTransformDirty(cloneRoot);
      }

      std::vector<Core::EntityHandle> cloneSubtree;
      CollectSubtreeEntities(ioWorld, cloneRoot, cloneSubtree);
      const float phaseFraction = ( totalClones > 0 )
        ? ( static_cast<float>(cloneIndex + 1) / static_cast<float>(totalClones + 1) )
        : 0.0f;

      for ( Core::EntityHandle ce : cloneSubtree )
      {
        if ( World::TagComponent * tag = ioWorld.GetTag(ce) )
          tag->_Flags |= World::EntityFlag_Transient;

        if ( _Grid._StaggerAnimPhases )
        {
          if ( World::AnimatorComponent * anim = ioWorld.GetAnimator(ce) )
          {
            if ( const Assets::AnimationClip * clip = ioAssets.GetAnimClip(anim->_Clip) )
            {
              if ( clip->_Duration > 1e-4f )
              {
                anim->_Time = std::fmod(phaseFraction * clip->_Duration, clip->_Duration);
                ioWorld.EvaluateAnimatorPose(ce, ioAssets, false);
              }
            }
          }
        }
      }

      _SpawnedCloneRoots.push_back(cloneRoot);
      ++spawned;
      ++cloneIndex;
    }
  }

  ioWorld.UpdateTransformHierarchy();
  if ( !ioWorld.SkinInstances().Empty() )
    ioWorld.UpdateSkinning(ioAssets, false);

  _StatusMessage = "Spawned " + std::to_string(spawned) + " transient clone(s) (spacing "
    + std::to_string(static_cast<int>(std::lround(spacing))) + "m).";
  return spawned;
}

uint32_t LodEditorPanel::ClearSpawnedClones( World::EntityWorld & ioWorld )
{
  uint32_t destroyed = 0u;
  for ( Core::EntityHandle root : _SpawnedCloneRoots )
  {
    if ( root.IsValid() && ioWorld.IsAlive(root) )
    {
      if ( ioWorld.DestroyEntity(root) )
        ++destroyed;
    }
  }
  _SpawnedCloneRoots.clear();
  _StatusMessage = "Cleared " + std::to_string(destroyed) + " transient clone(s).";
  return destroyed;
}

// ----------------------------------------------------------------------------
// Draw (ImGui Panel)
// ----------------------------------------------------------------------------
bool LodEditorPanel::Draw( bool & ioOpen,
                           World::EntityWorld & ioWorld,
                           Assets::Registry & ioAssets,
                           Core::EntityHandle & ioSelectedEntity,
                           const Vec3 & iLiveCameraPos,
                           const Vec3 & iLiveCameraForward,
                           const Mat4x4 & iLiveViewProj )
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  if ( !ioOpen )
    return false;

  bool modified = false;

  ImGui::SetNextWindowPos(ImVec2(780.0f, 32.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(410.0f, 640.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("LOD Manager", &ioOpen) )
  {
    ImGui::End();
    return false;
  }

  // Prune dead clone handles for accurate UI count
  _SpawnedCloneRoots.erase(
    std::remove_if(_SpawnedCloneRoots.begin(), _SpawnedCloneRoots.end(),
      [&ioWorld]( Core::EntityHandle iH ) { return !iH.IsValid() || !ioWorld.IsAlive(iH); }),
    _SpawnedCloneRoots.end());

  // 1. Live Telemetry Summary
  if ( ImGui::CollapsingHeader("Live Telemetry", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    const LodTelemetrySnapshot tele = ComputeTelemetry(ioWorld, ioAssets);
    const float savedPct = ( tele._BaseTriangles > 0u )
      ? ( 100.0f * static_cast<float>(tele._BaseTriangles - std::min(tele._BaseTriangles, tele._ActiveTriangles))
          / static_cast<float>(tele._BaseTriangles) )
      : 0.0f;

    ImGui::Text("Active / Base Tris: %llu / %llu",
      static_cast<unsigned long long>(tele._ActiveTriangles),
      static_cast<unsigned long long>(tele._BaseTriangles));
    char barOverlay[64];
    std::snprintf(barOverlay, sizeof(barOverlay), "%.1f%% triangles saved", savedPct);
    ImGui::ProgressBar(std::clamp(savedPct * 0.01f, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), barOverlay);

    ImGui::Text("LOD Groups: %u (Static: %u)", tele._LodEntityCount, tele._StaticEntityCount);
    ImGui::Text("Tiers  L0:%u  L1:%u  L2:%u  L3:%u  Culled:%u",
      tele._TierCounts[0], tele._TierCounts[1], tele._TierCounts[2], tele._TierCounts[3],
      tele._DistanceCulledCount);

    const World::AnimationLodStats & aStats = ioWorld.GetLastAnimLodStats();
    const uint32_t skinInstCount = ioWorld.SkinInstances().Size();
    const bool usingExactBlas = ( _Runtime._SkinnedBlasPolicy == SkinnedBlasPolicy::ExactPosedBlas )
      || ( ( _Runtime._SkinnedBlasPolicy == SkinnedBlasPolicy::Auto ) && ( skinInstCount <= _Runtime._AutoCrowdThreshold ) );
    ImGui::Text("Animators: %u (60Hz:%u  30Hz:%u  15Hz:%u  Off:%u)",
      aStats._ActiveAnimators, aStats._Tier60HzCount, aStats._Tier30HzCount, aStats._Tier15HzCount, aStats._OffFrustumCount);
    ImGui::TextDisabled("Eval: %u | Skinned Inst: %u | Skipped Skin: %u | BLAS: %s",
      aStats._EvaluatedThisFrame,
      skinInstCount,
      aStats._SkippedGpuSkinCount,
      ( skinInstCount == 0u ) ? "N/A" : ( usingExactBlas ? "ExactPosed" : "FastProxy" ));
  }

  // 2. Global Runtime & Reference Camera Controls
  if ( ImGui::CollapsingHeader("Global Runtime & Reference Camera", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    const char * forceLabels[] = { "Auto", "Force LOD 0", "Force LOD 1", "Force LOD 2", "Force LOD 3" };
    int forceIdx = std::clamp(_Runtime._GlobalForcedLevel + 1, 0, 4);
    if ( ImGui::Combo("Global Override", &forceIdx, forceLabels, 5) )
    {
      _Runtime._GlobalForcedLevel = forceIdx - 1;
      modified = true;
    }

    if ( ImGui::SliderFloat("Distance Scale", &_Runtime._GlobalDistanceScale, 0.10f, 10.0f, "%.2fx") )
      modified = true;
    if ( ImGui::SliderFloat("Hysteresis", &_Runtime._HysteresisRatio, 0.0f, 0.45f, "%.2f") )
      modified = true;
    if ( ImGui::Checkbox("Enable Distance Culling", &_Runtime._EnableDistanceCulling) )
      modified = true;

    ImGui::Separator();
    if ( ImGui::Checkbox("Freeze LOD Reference Camera", &_Runtime._FreezeReferenceCamera) )
    {
      if ( _Runtime._FreezeReferenceCamera )
      {
        _Runtime._FrozenViewerPos     = iLiveCameraPos;
        _Runtime._FrozenViewerForward = iLiveCameraForward;
        _Runtime._FrozenViewProj      = iLiveViewProj;
      }
      modified = true;
    }
    if ( _Runtime._FreezeReferenceCamera )
    {
      ImGui::SameLine();
      if ( ImGui::Button("Snap to Camera") )
      {
        _Runtime._FrozenViewerPos     = iLiveCameraPos;
        _Runtime._FrozenViewerForward = iLiveCameraForward;
        _Runtime._FrozenViewProj      = iLiveViewProj;
        modified = true;
      }
      ImGui::TextDisabled("Frozen Ref: (%.1f, %.1f, %.1f)",
        _Runtime._FrozenViewerPos.x, _Runtime._FrozenViewerPos.y, _Runtime._FrozenViewerPos.z);
    }

    ImGui::Separator();
    ImGui::Checkbox("3D Color-Coded LOD AABBs", &_Runtime._Show3dBounds);
    ImGui::SameLine();
    ImGui::Checkbox("Viewport Badges", &_Runtime._ShowViewportBadges);
    ImGui::Checkbox("Threshold Distance Rings", &_Runtime._ShowDistanceRings);
  }

  // 3. QEM Geometry LOD Generator
  if ( ImGui::CollapsingHeader("QEM Geometry LOD Generator", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    int targetIdx = static_cast<int>(_Authoring._Target);
    if ( ImGui::RadioButton("Selected Subtree", &targetIdx, 0) )
      _Authoring._Target = LodGenerationTarget::SelectedSubtree;
    ImGui::SameLine();
    if ( ImGui::RadioButton("Entire Scene", &targetIdx, 1) )
      _Authoring._Target = LodGenerationTarget::EntireScene;

    int minTris = static_cast<int>(_Authoring._MinBaseTriangles);
    if ( ImGui::DragInt("Min Base Triangles", &minTris, 4.0f, 0, 100000) )
      _Authoring._MinBaseTriangles = static_cast<uint32_t>(std::max(0, minTris));

    int lvlCount = static_cast<int>(std::clamp(_Authoring._LevelCount, 2u, World::LodGroupComponent::kMaxLevels));
    if ( ImGui::SliderInt("LOD Levels", &lvlCount, 2, static_cast<int>(World::LodGroupComponent::kMaxLevels)) )
      _Authoring._LevelCount = static_cast<uint32_t>(lvlCount);

    for ( uint32_t lvl = 1u; lvl < _Authoring._LevelCount; ++lvl )
    {
      char label[32];
      std::snprintf(label, sizeof(label), "LOD %u Target Ratio", lvl);
      ImGui::SliderFloat(label, &_Authoring._TargetRatios[lvl - 1u], 0.05f, 0.95f, "%.3f");
    }

    if ( ImGui::TreeNode("QEM Simplifier Parameters") )
    {
      ImGui::DragFloat("Max Error (0=off)", &_Authoring._QemOptions._MaxError, 0.005f, 0.0f, 1.0f, "%.4f");
      ImGui::DragFloat("UV Seam Weight", &_Authoring._QemOptions._UvSeamWeight, 0.5f, 0.0f, 200.0f, "%.1f");
      ImGui::DragFloat("Border Weight", &_Authoring._QemOptions._BorderWeight, 2.0f, 0.0f, 500.0f, "%.1f");
      ImGui::Checkbox("Preserve Normals", &_Authoring._QemOptions._PreserveNormals);
      ImGui::TreePop();
    }

    ImGui::Checkbox("Auto-Scale Distances from Bounds Radius", &_Authoring._AutoScaleDistances);
    if ( !_Authoring._AutoScaleDistances )
    {
      for ( uint32_t lvl = 0u; lvl < _Authoring._LevelCount; ++lvl )
      {
        char label[32];
        std::snprintf(label, sizeof(label), "LOD %u Max Dist (m)", lvl);
        ImGui::DragFloat(label, &_Authoring._ManualDistances[lvl], 0.5f, 0.5f, 2000.0f, "%.1f");
      }
    }
    ImGui::Checkbox("Enable Max Draw Distance Cull", &_Authoring._EnableMaxDrawCull);
    if ( _Authoring._EnableMaxDrawCull && !_Authoring._AutoScaleDistances )
      ImGui::DragFloat("Max Draw Dist (m)", &_Authoring._ManualMaxDrawDist, 1.0f, 1.0f, 5000.0f, "%.1f");

    if ( ImGui::Button("Generate QEM LODs") )
    {
      if ( GenerateQemLodChains(ioWorld, ioAssets, ioSelectedEntity) > 0u )
        modified = true;
    }
    ImGui::SameLine();
    if ( ImGui::Button("Remove LODs") )
    {
      if ( RemoveLodGroups(ioWorld, ioSelectedEntity) > 0u )
        modified = true;
    }
  }

  // 4. Animation & Skinned RT LOD
  if ( ImGui::CollapsingHeader("Animation & Skinned RT LOD", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    if ( ImGui::Checkbox("Enable Distance & Frustum Animation LOD", &_Runtime._EnableAnimationLod) )
      modified = true;

    ImGui::DragFloat("60 Hz Max Dist (m)", &_Runtime._AnimLodSettings._FullRateMaxDist, 0.5f, 1.0f, 1000.0f, "%.1f");
    ImGui::DragFloat("30 Hz Max Dist (m)", &_Runtime._AnimLodSettings._HalfRateMaxDist, 1.0f, 2.0f, 2000.0f, "%.1f");
    if ( _Runtime._AnimLodSettings._HalfRateMaxDist < _Runtime._AnimLodSettings._FullRateMaxDist )
      _Runtime._AnimLodSettings._HalfRateMaxDist = _Runtime._AnimLodSettings._FullRateMaxDist;
    ImGui::Checkbox("Skip Off-Frustum GPU Skinning", &_Runtime._AnimLodSettings._SkipOffFrustumGpuSkinning);
    if ( ImGui::Button("Auto-Scale Anim Distances") )
    {
      const float r = ComputeSceneRadius(ioWorld, ioAssets);
      _Runtime._AnimLodSettings._FullRateMaxDist = std::max(5.0f, r * 1.2f);
      _Runtime._AnimLodSettings._HalfRateMaxDist = std::max(12.0f, r * 2.5f);
      modified = true;
    }

    ImGui::Separator();
    const char * blasItems[] = { "Auto (Crowd Proxy)", "Exact Posed BLAS", "Fast Bind-Pose Proxy" };
    int blasIdx = static_cast<int>(_Runtime._SkinnedBlasPolicy);
    if ( ImGui::Combo("Skinned RT BLAS", &blasIdx, blasItems, 3) )
    {
      _Runtime._SkinnedBlasPolicy = static_cast<SkinnedBlasPolicy>(blasIdx);
      modified = true;
    }
    if ( _Runtime._SkinnedBlasPolicy == SkinnedBlasPolicy::Auto )
    {
      int thresh = static_cast<int>(_Runtime._AutoCrowdThreshold);
      if ( ImGui::SliderInt("Auto Crowd Threshold", &thresh, 1, 32) )
      {
        _Runtime._AutoCrowdThreshold = static_cast<uint32_t>(thresh);
        modified = true;
      }
    }
  }

  // 5. Test Grid Spawner & Scene LOD Groups Table
  if ( ImGui::CollapsingHeader("Crowd Test Grid & LOD Groups", ImGuiTreeNodeFlags_DefaultOpen) )
  {
    ImGui::SliderInt("Grid Columns", &_Grid._Columns, 1, 12);
    ImGui::SliderInt("Grid Rows", &_Grid._Rows, 1, 12);
    ImGui::Checkbox("Auto Spacing", &_Grid._AutoSpacing);
    if ( !_Grid._AutoSpacing )
      ImGui::DragFloat("Spacing (m)", &_Grid._SpacingMeters, 0.25f, 0.5f, 100.0f, "%.2f");
    ImGui::Checkbox("Stagger Animation Phases", &_Grid._StaggerAnimPhases);

    if ( ImGui::Button("Spawn Test Grid") )
    {
      if ( SpawnTestGrid(ioWorld, ioAssets, ioSelectedEntity, iLiveCameraPos, iLiveCameraForward) > 0u )
        modified = true;
    }
    ImGui::SameLine();
    if ( ImGui::Button("Clear Clones") )
    {
      if ( ClearSpawnedClones(ioWorld) > 0u )
        modified = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(%u clones)", static_cast<unsigned int>(_SpawnedCloneRoots.size()));

    if ( !_StatusMessage.empty() )
      ImGui::TextWrapped("%s", _StatusMessage.c_str());

    ImGui::Separator();

    const auto * lodPool = ioWorld.TryGetPool<World::LodGroupComponent>();
    if ( !lodPool || lodPool->Empty() )
    {
      ImGui::TextDisabled("No LodGroupComponent entities in scene.");
    }
    else
    {
      const Vec3 refPos = _Runtime._FreezeReferenceCamera ? _Runtime._FrozenViewerPos : iLiveCameraPos;
      if ( ImGui::BeginTable("LodEntitiesTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 150.0f)) )
      {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Entity", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Tier", ImGuiTableColumnFlags_WidthFixed, 52.0f);
        ImGui::TableSetupColumn("Tris", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableHeadersRow();

        const auto & handles = lodPool->Handles();
        const auto & data    = lodPool->Data();
        for ( size_t i = 0u; i < handles.size(); ++i )
        {
          const Core::EntityHandle e = handles[i];
          const World::LodGroupComponent & lod = data[i];
          const World::TagComponent * tag = ioWorld.GetTag(e);
          const World::TransformComponent * tr = ioWorld.GetTransform(e);
          const std::string name = ( tag && !tag->_Name.empty() ) ? tag->_Name : ( "Entity #" + std::to_string(e._Index) );
          const float dist = tr ? glm::length(Vec3(tr->_WorldMatrix[3]) - refPos) : 0.0f;

          uint64_t baseTris = 0u;
          uint64_t actTris  = 0u;
          if ( ( lod._LevelCount > 0u ) && lod._Meshes[0].IsValid() )
          {
            if ( const Assets::Mesh * bm = ioAssets.GetMesh(lod._Meshes[0]) )
              baseTris = bm->TriangleCount();
          }
          if ( !lod._DistanceCulled && ( lod._ActiveLevel < lod._LevelCount ) )
          {
            if ( const Assets::Mesh * am = ioAssets.GetMesh(lod._Meshes[lod._ActiveLevel]) )
              actTris = am->TriangleCount();
          }

          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          const bool selected = ( e == ioSelectedEntity );
          char selLabel[160];
          std::snprintf(selLabel, sizeof(selLabel), "%s##lodrow_%u", name.c_str(), e._Index);
          if ( ImGui::Selectable(selLabel, selected, ImGuiSelectableFlags_SpanAllColumns) )
            ioSelectedEntity = e;

          ImGui::TableSetColumnIndex(1);
          ImGui::Text("%.1fm", dist);

          ImGui::TableSetColumnIndex(2);
          if ( lod._DistanceCulled )
            ImGui::TextDisabled("Cull");
          else
            ImGui::Text("LOD%u", lod._ActiveLevel);

          ImGui::TableSetColumnIndex(3);
          ImGui::Text("%llu/%llu", static_cast<unsigned long long>(actTris), static_cast<unsigned long long>(baseTris));
        }

        ImGui::EndTable();
      }

      // Inline selected entity per-LodGroup override & distance editor
      if ( ioSelectedEntity.IsValid() && ioWorld.IsAlive(ioSelectedEntity) )
      {
        if ( World::LodGroupComponent * selLod = ioWorld.GetComponent<World::LodGroupComponent>(ioSelectedEntity) )
        {
          ImGui::Separator();
          const World::TagComponent * tag = ioWorld.GetTag(ioSelectedEntity);
          ImGui::Text("Selected: %s", ( tag && !tag->_Name.empty() ) ? tag->_Name.c_str() : "Entity");
          const char * previewLabels[] = { "Auto", "LOD 0", "LOD 1", "LOD 2", "LOD 3" };
          int forcedCombo = std::clamp(selLod->_ForcedLevel + 1, 0, 4);
          if ( ImGui::Combo("Entity Override", &forcedCombo, previewLabels, 5) )
          {
            selLod->_ForcedLevel = forcedCombo - 1;
            ioWorld.MarkRenderableDirty(ioSelectedEntity);
            modified = true;
          }
          const uint32_t count = std::min(selLod->_LevelCount, World::LodGroupComponent::kMaxLevels);
          for ( uint32_t i = 0u; i < count; ++i )
          {
            ImGui::PushID(static_cast<int>(i));
            char label[32];
            std::snprintf(label, sizeof(label), "Max Dist LOD %u", i);
            if ( ImGui::DragFloat(label, &selLod->_MaxDistances[i], 0.5f, 0.5f, 2000.0f, "%.1f m") )
            {
              ioWorld.MarkRenderableDirty(ioSelectedEntity);
              modified = true;
            }
            ImGui::PopID();
          }
          if ( ImGui::DragFloat("Cull Dist", &selLod->_MaxDrawDistance, 1.0f, 0.0f, 5000.0f, "%.1f m") )
          {
            ioWorld.MarkRenderableDirty(ioSelectedEntity);
            modified = true;
          }
        }
      }
    }
  }

  ImGui::End();
  return modified;
#else
  (void)ioOpen;
  (void)ioWorld;
  (void)ioAssets;
  (void)ioSelectedEntity;
  (void)iLiveCameraPos;
  (void)iLiveCameraForward;
  (void)iLiveViewProj;
  return false;
#endif
}

// ----------------------------------------------------------------------------
// EmitDebugOverlays
// ----------------------------------------------------------------------------
void LodEditorPanel::EmitDebugOverlays( const World::EntityWorld & iWorld,
                                        const Assets::Registry & iAssets,
                                        Render::DebugDrawPass & ioDebugDraw,
                                        const Vec3 & iEvalViewerPos,
                                        const Mat4x4 & iLiveViewProj,
                                        const Vec2 & iViewportPos,
                                        const Vec2 & iViewportSize ) const
{
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
  if ( !_Runtime._Show3dBounds && !_Runtime._ShowViewportBadges && !_Runtime._FreezeReferenceCamera )
    return;

  const auto * lodPool = iWorld.TryGetPool<World::LodGroupComponent>();
  ImDrawList * drawList = _Runtime._ShowViewportBadges ? ImGui::GetBackgroundDrawList() : nullptr;

  if ( lodPool && !lodPool->Empty() )
  {
    const auto & handles = lodPool->Handles();
    const auto & data    = lodPool->Data();

    for ( size_t i = 0u; i < handles.size(); ++i )
    {
      const Core::EntityHandle e = handles[i];
      const World::LodGroupComponent & lod = data[i];
      if ( lod._LevelCount == 0u )
        continue;

      Vec3 wMin(0.0f);
      Vec3 wMax(0.0f);
      if ( !ComputeEntityWorldAabb(iWorld, iAssets, e, wMin, wMax) )
        continue;

      const Vec3 center      = 0.5f * ( wMin + wMax );
      const Vec3 halfExtents = glm::max(0.5f * ( wMax - wMin ), Vec3(0.05f));
      const Vec4 color       = GetLodTierColor(lod._ActiveLevel, lod._DistanceCulled);

      if ( _Runtime._Show3dBounds && ioDebugDraw.IsInitialized() )
        ioDebugDraw.AddWireBox(center, halfExtents, color, 2.0f, 0.25f);

      if ( drawList && ( iViewportSize.x > 1.0f ) && ( iViewportSize.y > 1.0f ) )
      {
        const Vec3 anchor(center.x, wMax.y + 0.15f, center.z);
        const Vec4 clip = iLiveViewProj * Vec4(anchor, 1.0f);
        if ( clip.w > 0.05f )
        {
          const Vec2 ndc(clip.x / clip.w, clip.y / clip.w);
          if ( ( ndc.x >= -1.1f ) && ( ndc.x <= 1.1f ) && ( ndc.y >= -1.1f ) && ( ndc.y <= 1.1f ) )
          {
            const float sx = iViewportPos.x + ( ndc.x * 0.5f + 0.5f ) * iViewportSize.x;
            const float sy = iViewportPos.y + ( ndc.y * 0.5f + 0.5f ) * iViewportSize.y;

            const World::TransformComponent * tr = iWorld.GetTransform(e);
            const float dist = tr ? glm::length(Vec3(tr->_WorldMatrix[3]) - iEvalViewerPos) : 0.0f;
            uint64_t tris = 0u;
            if ( !lod._DistanceCulled && ( lod._ActiveLevel < lod._LevelCount ) )
            {
              if ( const Assets::Mesh * m = iAssets.GetMesh(lod._Meshes[lod._ActiveLevel]) )
                tris = m->TriangleCount();
            }

            char badge[96];
            const World::AnimatorComponent * anim = FindNearestAncestorAnimator(iWorld, e);
            if ( anim && _Runtime._EnableAnimationLod )
            {
              const uint32_t hz = ( anim->_LastEvalPeriod <= 1u ) ? 60u : ( ( anim->_LastEvalPeriod == 2u ) ? 30u : 15u );
              if ( lod._DistanceCulled )
                std::snprintf(badge, sizeof(badge), "CULL | %.1fm | %uHz", dist, hz);
              else
                std::snprintf(badge, sizeof(badge), "L%u | %.1fm | %llut | %uHz",
                  lod._ActiveLevel, dist, static_cast<unsigned long long>(tris), hz);
            }
            else
            {
              if ( lod._DistanceCulled )
                std::snprintf(badge, sizeof(badge), "CULL | %.1fm", dist);
              else
                std::snprintf(badge, sizeof(badge), "L%u | %.1fm | %llut",
                  lod._ActiveLevel, dist, static_cast<unsigned long long>(tris));
            }

            const ImVec2 textSize = ImGui::CalcTextSize(badge);
            const ImVec2 pMin(sx - textSize.x * 0.5f - 4.0f, sy - textSize.y - 4.0f);
            const ImVec2 pMax(sx + textSize.x * 0.5f + 4.0f, sy + 2.0f);
            const ImU32 bgCol = IM_COL32(16, 18, 24, 210);
            const ImU32 fgCol = ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, 1.0f));
            drawList->AddRectFilled(pMin, pMax, bgCol, 3.0f);
            drawList->AddRect(pMin, pMax, fgCol, 3.0f);
            drawList->AddText(ImVec2(pMin.x + 4.0f, pMin.y + 2.0f), fgCol, badge);
          }
        }
      }
    }
  }

  // Frozen reference camera marker & threshold rings
  if ( _Runtime._FreezeReferenceCamera && ioDebugDraw.IsInitialized() )
  {
    const Vec4 cyan(0.20f, 0.90f, 1.00f, 0.95f);
    ioDebugDraw.AddWireBox(_Runtime._FrozenViewerPos, Vec3(0.45f), cyan, 2.2f, 0.35f);
    ioDebugDraw.AddArrow(
      _Runtime._FrozenViewerPos,
      _Runtime._FrozenViewerPos + glm::normalize(_Runtime._FrozenViewerForward) * 3.0f,
      cyan, 0.55f, 2.2f, 0.35f);

    if ( _Runtime._ShowDistanceRings )
    {
      const float invScale = 1.0f / std::max(0.01f, _Runtime._GlobalDistanceScale);
      const Vec3 ringCenter(_Runtime._FrozenViewerPos.x, 0.05f, _Runtime._FrozenViewerPos.z);

      if ( lodPool && !lodPool->Empty() )
      {
        const World::LodGroupComponent & sample = lodPool->Data().front();
        const uint32_t count = std::min(sample._LevelCount, World::LodGroupComponent::kMaxLevels);
        for ( uint32_t i = 0u; i + 1u < count; ++i )
          EmitHorizontalRing(ioDebugDraw, ringCenter, sample._MaxDistances[i] * invScale, GetLodTierColor(i, false));
        if ( _Runtime._EnableDistanceCulling && ( sample._MaxDrawDistance > 0.0f ) )
          EmitHorizontalRing(ioDebugDraw, ringCenter, sample._MaxDrawDistance * invScale, GetLodTierColor(0u, true));
      }

      if ( _Runtime._EnableAnimationLod )
      {
        EmitHorizontalRing(ioDebugDraw, ringCenter + Vec3(0.0f, 0.1f, 0.0f), _Runtime._AnimLodSettings._FullRateMaxDist, Vec4(0.30f, 0.85f, 1.0f, 0.70f));
        EmitHorizontalRing(ioDebugDraw, ringCenter + Vec3(0.0f, 0.1f, 0.0f), _Runtime._AnimLodSettings._HalfRateMaxDist, Vec4(0.75f, 0.45f, 1.0f, 0.70f));
      }
    }
  }
#else
  (void)iWorld;
  (void)iAssets;
  (void)ioDebugDraw;
  (void)iEvalViewerPos;
  (void)iLiveViewProj;
  (void)iViewportPos;
  (void)iViewportSize;
#endif
}

} // namespace RTRT::Framework
