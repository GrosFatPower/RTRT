#include "Unit/EntityWorldTests.h"

#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>

#include <cmath>
#include <iostream>

namespace RTRT::Tests
{

using namespace RTRT::Core;
using namespace RTRT::Assets;
using namespace RTRT::World;

namespace
{

bool Vec3Near( const Vec3 & iA, const Vec3 & iB, float iEps = 1e-4f )
{
  return ( std::fabs(iA.x - iB.x) <= iEps ) &&
         ( std::fabs(iA.y - iB.y) <= iEps ) &&
         ( std::fabs(iA.z - iB.z) <= iEps );
}

} // namespace

// ----------------------------------------------------------------------------
// TestEntityWorldHierarchy
// ----------------------------------------------------------------------------
bool TestEntityWorldHierarchy()
{
  EntityWorld world;

  const EntityHandle root       = world.CreateEntity("Root");
  const EntityHandle child      = world.CreateEntity("Child");
  const EntityHandle grandchild = world.CreateEntity("Grandchild");

  world.GetTransform(root)->_LocalPos       = Vec3(10.f, 0.f, 0.f);
  world.GetTransform(child)->_LocalPos      = Vec3(0.f, 5.f, 0.f);
  world.GetTransform(grandchild)->_LocalPos = Vec3(0.f, 0.f, 2.f);

  if ( !world.SetParent(child, root) || !world.SetParent(grandchild, child) )
  {
    std::cerr << "Unit test failed: SetParent failed for valid hierarchy." << std::endl;
    return false;
  }

  // Cycles and self-parenting must be rejected.
  if ( world.SetParent(root, root) || world.SetParent(root, grandchild) )
  {
    std::cerr << "Unit test failed: SetParent allowed cycle or self-parenting." << std::endl;
    return false;
  }

  world.AddRenderable(grandchild, RenderableComponent{});
  world.UpdateTransformHierarchy();

  const Vec3 gcWorldPos = Vec3(world.GetTransform(grandchild)->_WorldMatrix[3]);
  if ( !Vec3Near(gcWorldPos, Vec3(10.f, 5.f, 2.f)) )
  {
    std::cerr << "Unit test failed: grandchild world position mismatch." << std::endl;
    return false;
  }

  // Consume dirty renderables before destroying.
  const auto dirty = world.ConsumeDirtyRenderables();
  if ( ( dirty.size() != 1u ) || ( dirty[0] != grandchild ) )
  {
    std::cerr << "Unit test failed: dirty renderable tracking mismatch." << std::endl;
    return false;
  }

  // Recursive destroy must remove root, child, and grandchild and record removed renderable.
  if ( !world.DestroyEntity(root) )
  {
    std::cerr << "Unit test failed: DestroyEntity(root) failed." << std::endl;
    return false;
  }
  if ( ( world.EntityCount() != 0u ) || world.IsAlive(root) || world.IsAlive(child) || world.IsAlive(grandchild) )
  {
    std::cerr << "Unit test failed: recursive DestroyEntity left live descendants." << std::endl;
    return false;
  }

  const auto removed = world.ConsumeRemovedRenderables();
  if ( ( removed.size() != 1u ) || ( removed[0] != grandchild ) )
  {
    std::cerr << "Unit test failed: removed renderable not tracked on recursive destroy." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestEntityWorldPrevTransform
// ----------------------------------------------------------------------------
bool TestEntityWorldPrevTransform()
{
  EntityWorld world;
  const EntityHandle entity = world.CreateEntity("Mover");

  world.GetTransform(entity)->_LocalPos = Vec3(1.f, 2.f, 3.f);
  world.MarkTransformDirty(entity);
  world.UpdateTransformHierarchy();

  world.SnapshotPreviousTransforms();

  world.GetTransform(entity)->_LocalPos = Vec3(4.f, 5.f, 6.f);
  world.MarkTransformDirty(entity);
  world.UpdateTransformHierarchy();

  const TransformComponent * t = world.GetTransform(entity);
  const Vec3 prevPos = Vec3(t->_PrevWorldMatrix[3]);
  const Vec3 curPos  = Vec3(t->_WorldMatrix[3]);

  if ( !Vec3Near(prevPos, Vec3(1.f, 2.f, 3.f)) || !Vec3Near(curPos, Vec3(4.f, 5.f, 6.f)) )
  {
    std::cerr << "Unit test failed: _PrevWorldMatrix / _WorldMatrix mismatch after snapshot." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestEntityWorldDualIndependentSkinning
// Two entities share the exact same immutable Assets::Mesh & Skeleton, yet
// animate at different times and produce independent posed vertices.
// ----------------------------------------------------------------------------
bool TestEntityWorldDualIndependentSkinning()
{
  Registry assets;
  EntityWorld world;

  Assets::Skeleton skel;
  skel._Name = "SingleJointRig";
  skel._JointNames = { "Joint0" };
  skel._JointParents = { -1 };
  skel._InverseBindMatrices = { Mat4x4(1.f) };
  const SkeletonHandle skelHandle = assets.AddSkeleton(std::move(skel));

  Assets::Mesh sharedMesh;
  sharedMesh._Name = "SharedSkinnedTri";
  sharedMesh._Vertices = { Vec3(0.f, 0.f, 0.f), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 1.f, 0.f) };
  sharedMesh._Normals  = { Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f), Vec3(0.f, 0.f, 1.f) };
  sharedMesh._Indices  = { Vec3i(0, 0, -1), Vec3i(1, 1, -1), Vec3i(2, 2, -1) };
  sharedMesh._DefaultSkeleton = skelHandle;
  sharedMesh._Joints   = { Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0) };
  sharedMesh._Weights  = { Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f), Vec4(1.f, 0.f, 0.f, 0.f) };
  const MeshHandle meshHandle = assets.AddMesh(std::move(sharedMesh));

  // Animation clip translates joint 0 from (0,0,0) at t=0 to (0,10,0) at t=1.
  Assets::AnimationClip clip;
  clip._Name = "Lift";
  clip._Duration = 1.0f;
  Assets::AnimSampler sampler;
  sampler._Interpolation = Assets::AnimInterpolation::Linear;
  sampler._InputTimes    = { 0.0f, 1.0f };
  sampler._OutputValues  = { Vec4(0.f, 0.f, 0.f, 0.f), Vec4(0.f, 10.f, 0.f, 0.f) };
  clip._Samplers.push_back(std::move(sampler));
  Assets::AnimChannel channel;
  channel._SamplerIndex    = 0;
  channel._TargetNodeIndex = 0;
  channel._Path            = Assets::AnimTargetPath::Translation;
  clip._Channels.push_back(std::move(channel));
  const AnimClipHandle clipHandle = assets.AddAnimClip(std::move(clip));

  // Spawn two independent rigged instances sharing meshHandle & skelHandle.
  auto spawnRigged = [&]( const char * iName, float iStartTime ) -> EntityHandle
  {
    const EntityHandle actor = world.CreateEntity(iName);
    const EntityHandle joint = world.CreateEntity(std::string(iName) + "_Joint0");
    world.SetParent(joint, actor);

    RenderableComponent rend;
    rend._Mesh = meshHandle;
    world.AddRenderable(actor, rend);

    SkinInstanceComponent skin;
    skin._Skeleton      = skelHandle;
    skin._JointEntities = { joint };
    world.AddSkinInstance(actor, std::move(skin));

    AnimatorComponent anim;
    anim._Clip           = clipHandle;
    anim._TargetEntities = { joint };
    anim._Time           = iStartTime;
    anim._Playing        = true;
    anim._Loop           = false;
    world.AddAnimator(actor, std::move(anim));
    return actor;
  };

  const EntityHandle actorA = spawnRigged("ActorA", 0.0f);
  const EntityHandle actorB = spawnRigged("ActorB", 0.5f);

  // Advance by 0.25s: ActorA -> t=0.25 (y=+2.5), ActorB -> t=0.75 (y=+7.5).
  world.UpdateAnimations(0.25f, assets);
  world.UpdateTransformHierarchy();
  world.UpdateSkinning(assets);

  const SkinInstanceComponent * skinA = world.GetSkinInstance(actorA);
  const SkinInstanceComponent * skinB = world.GetSkinInstance(actorB);
  const Assets::Mesh          * orig  = assets.GetMesh(meshHandle);

  if ( !skinA || !skinB || !orig || ( skinA->_PosedVertices.size() != 3u ) || ( skinB->_PosedVertices.size() != 3u ) )
  {
    std::cerr << "Unit test failed: skinned posed vertices missing." << std::endl;
    return false;
  }

  if ( !Vec3Near(skinA->_PosedVertices[0], Vec3(0.f, 2.5f, 0.f)) )
  {
    std::cerr << "Unit test failed: ActorA posed vertex mismatch." << std::endl;
    return false;
  }
  if ( !Vec3Near(skinB->_PosedVertices[0], Vec3(0.f, 7.5f, 0.f)) )
  {
    std::cerr << "Unit test failed: ActorB posed vertex mismatch." << std::endl;
    return false;
  }
  // Shared Assets::Mesh bind-pose vertex must remain completely untouched.
  if ( !Vec3Near(orig->_Vertices[0], Vec3(0.f, 0.f, 0.f)) )
  {
    std::cerr << "Unit test failed: shared Assets::Mesh bind pose was mutated!" << std::endl;
    return false;
  }

  return true;
}

} // namespace RTRT::Tests
