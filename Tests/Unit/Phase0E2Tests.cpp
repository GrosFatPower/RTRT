#include "Unit/Phase0E2Tests.h"

#include <RTRT/AI/FlowField2D.h>
#include <RTRT/AI/SpatialHashGrid.h>
#include <RTRT/Assets/AnimMetadata.h>
#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DecalSystem.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/Extractor.h>
#include <RTRT/Render/GpuAccelStruct.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/World/EntityWorld.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace RTRT::Tests
{

namespace
{

bool NearFloat( float iA, float iB, float iEps = 1e-3f )
{
  return std::fabs(iA - iB) <= iEps;
}

} // namespace

// ----------------------------------------------------------------------------
// 1. TestAiSpatialHashGrid300Separation
// ----------------------------------------------------------------------------
bool TestAiSpatialHashGrid300Separation()
{
  AI::SpatialHashGrid grid(2.5f);
  grid.Reserve(512u);
  const size_t initialCap = grid.ReservedCapacity();
  if ( initialCap < 512u )
  {
    std::cerr << "Unit test failed: SpatialHashGrid::Reserve did not preallocate capacity." << std::endl;
    return false;
  }

  constexpr uint32_t kGroundCount  = 300u;
  constexpr uint32_t kBalconyCount = 20u;
  constexpr float    kRadius       = 0.45f;

  std::vector<AI::SpatialAgent> agents;
  agents.reserve(kGroundCount + kBalconyCount);

  // Tightly pack 300 ground-floor agents inside a tiny [-2.5, +2.5]^2 square so many overlap initially
  for ( uint32_t i = 0u; i < kGroundCount; ++i )
  {
    const float fx = static_cast<float>(i % 20u) * 0.22f - 2.1f;
    const float fz = static_cast<float>(i / 20u) * 0.25f - 1.9f;
    AI::SpatialAgent a;
    a._Entity    = Core::EntityHandle{ i + 1u, 1u };
    a._Position  = Vec3(fx, 0.0f, fz);
    a._Radius    = kRadius;
    a._GroupMask = 1u;
    agents.push_back(a);
  }

  // Add 20 agents on an upper balcony (y = 6.0m) directly above (0, 0) to verify 2.5D vertical filtering
  for ( uint32_t i = 0u; i < kBalconyCount; ++i )
  {
    AI::SpatialAgent a;
    a._Entity    = Core::EntityHandle{ kGroundCount + i + 1u, 1u };
    a._Position  = Vec3(static_cast<float>(i % 5u) * 0.4f - 0.8f, 6.0f, static_cast<float>(i / 5u) * 0.4f - 0.6f);
    a._Radius    = kRadius;
    a._GroupMask = 1u;
    agents.push_back(a);
  }

  auto computeMinGroundPairDist = [&]() -> float
  {
    float minDist = std::numeric_limits<float>::max();
    for ( uint32_t i = 0u; i < kGroundCount; ++i )
    {
      for ( uint32_t j = i + 1u; j < kGroundCount; ++j )
      {
        const float dx = agents[i]._Position.x - agents[j]._Position.x;
        const float dz = agents[i]._Position.z - agents[j]._Position.z;
        const float d  = std::sqrt(dx * dx + dz * dz);
        minDist = std::min(minDist, d);
      }
    }
    return minDist;
  };

  const float initialMinDist = computeMinGroundPairDist();

  std::vector<Vec3> pushes(agents.size(), Vec3(0.0f));
  for ( uint32_t step = 0u; step < 240u; ++step )
  {
    grid.Rebuild(agents);
    if ( grid.ReservedCapacity() != initialCap )
    {
      std::cerr << "Unit test failed: SpatialHashGrid::Rebuild reallocated heap memory." << std::endl;
      return false;
    }

    for ( uint32_t i = 0u; i < kGroundCount; ++i )
      pushes[i] = grid.ComputeSeparation(i, 1.15f, 24u, 1u, 2.2f);

    for ( uint32_t i = 0u; i < kGroundCount; ++i )
    {
      agents[i]._Position += pushes[i] * 0.45f;
      if ( !std::isfinite(agents[i]._Position.x) || !std::isfinite(agents[i]._Position.z) )
      {
        std::cerr << "Unit test failed: NaN in SpatialHashGrid separation." << std::endl;
        return false;
      }
    }
  }

  grid.Rebuild(agents);

  // Verify QueryDisk on ground floor excludes y = 6.0m balcony agents
  std::vector<uint32_t> hits;
  grid.QueryDisk(Vec3(0.0f, 0.0f, 0.0f), 4.0f, hits, 1u, 2.2f);
  if ( hits.empty() )
  {
    std::cerr << "Unit test failed: SpatialHashGrid::QueryDisk returned 0 ground agents." << std::endl;
    return false;
  }
  for ( uint32_t idx : hits )
  {
    if ( std::fabs(grid.Agents()[idx]._Position.y) > 0.5f )
    {
      std::cerr << "Unit test failed: SpatialHashGrid::QueryDisk leaked upper-balcony agent onto ground floor." << std::endl;
      return false;
    }
  }

  const float finalMinDist = computeMinGroundPairDist();
  if ( ( finalMinDist <= initialMinDist * 2.5f ) || ( finalMinDist < ( 2.0f * kRadius * 0.80f ) ) )
  {
    std::cerr << "Unit test failed: 300-agent crowd separation did not resolve overlaps (initial="
              << initialMinDist << ", final=" << finalMinDist << ")." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// 2. TestAiFlowFieldBakeObstaclesStairsDropoffs
// ----------------------------------------------------------------------------
bool TestAiFlowFieldBakeObstaclesStairsDropoffs()
{
  Physics::PhysicsWorld physics;
  if ( !physics.Initialize() )
  {
    std::cerr << "Unit test failed: PhysicsWorld::Initialize failed." << std::endl;
    return false;
  }

  auto addStaticBox = [&]( const Vec3 & iCenter, const Vec3 & iHalfExtents )
  {
    Physics::BodyDesc bd;
    bd._MotionType  = Physics::MotionType::Static;
    bd._ShapeType   = Physics::ShapeType::Box;
    bd._Layer       = Physics::CollisionLayer::StaticWorld;
    bd._Position    = iCenter;
    bd._HalfExtents = iHalfExtents;
    physics.AddBody(bd);
  };

  // 1. Main arena ground floor: [-16, +16] x [-16, +16], top surface at y = 0.0
  addStaticBox(Vec3(0.0f, -0.5f, 0.0f), Vec3(16.0f, 0.5f, 16.0f));

  // 2. Central floor-to-ceiling blocking pillar at (0, 0..7, 0), half-extents (2.0, 3.5, 2.0)
  addStaticBox(Vec3(0.0f, 3.5f, 0.0f), Vec3(2.0f, 3.5f, 2.0f));

  // 3. Tall archway ceiling at (8, 3.3..3.8, 0) -> 3.3m headroom (walkable underneath!)
  addStaticBox(Vec3(8.0f, 3.55f, 0.0f), Vec3(2.0f, 0.25f, 2.0f));

  // 4. Low ceiling bulkhead at (8, 0.9..7.0, -10) -> 0.9m headroom (< 1.8m agent height -> blocked!)
  addStaticBox(Vec3(8.0f, 3.95f, -10.0f), Vec3(2.0f, 3.05f, 2.0f));

  // 5. Elevated terrace on west side: x in [-14, -5], z in [3, 13], top surface at y = 2.0m
  //    East edge at x = -5 is a sheer 2.0m one-way ledge drop-off down to ground floor!
  addStaticBox(Vec3(-9.5f, 1.0f, 8.0f), Vec3(4.5f, 1.0f, 5.0f));

  // 6. Staircase ascending from z = -5 (y = 0) up to z = +3 (y = 2.0) along x in [-12, -8]
  //    8 broad steps of 0.25m height each (<= 0.50m _MaxStepUp)
  for ( int s = 0; s < 8; ++s )
  {
    const float topY = static_cast<float>(s + 1) * 0.25f;
    const float zMid = -4.5f + static_cast<float>(s) * 1.0f;
    addStaticBox(Vec3(-10.0f, topY * 0.5f, zMid), Vec3(2.0f, topY * 0.5f, 0.55f));
  }

  AI::FlowBakeSettings bakeSettings;
  bakeSettings._CellSize        = 1.0f;
  bakeSettings._AgentRadius     = 0.35f;
  bakeSettings._AgentHeight     = 1.80f;
  bakeSettings._MaxStepUp       = 0.50f;
  bakeSettings._MaxSafeDrop     = 6.0f;
  bakeSettings._AllowLedgeDrops = true;

  AABB<Vec3> arenaBounds;
  arenaBounds._Low  = Vec3(-15.0f, -2.0f, -15.0f);
  arenaBounds._High = Vec3( 15.0f,  6.0f,  15.0f);

  AI::FlowField2D flow;
  if ( !flow.BakeFromPhysics(physics, arenaBounds, bakeSettings) )
  {
    std::cerr << "Unit test failed: FlowField2D::BakeFromPhysics returned false." << std::endl;
    return false;
  }

  // Verify pillar center (0, 0) & low overhang (8, -10) are unwalkable, while tall archway (8, 0) is walkable
  int32_t cx = 0, cz = 0;
  if ( !flow.WorldToCell(Vec3(0.0f, 0.0f, 0.0f), cx, cz) || flow.IsCellWalkable(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz)) )
  {
    std::cerr << "Unit test failed: Central pillar cell should be unwalkable." << std::endl;
    return false;
  }
  if ( !flow.WorldToCell(Vec3(8.0f, 0.0f, -10.0f), cx, cz) || flow.IsCellWalkable(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz)) )
  {
    std::cerr << "Unit test failed: Low 0.9m overhang cell should be unwalkable." << std::endl;
    return false;
  }
  if ( !flow.WorldToCell(Vec3(8.0f, 0.0f, 0.0f), cx, cz) || !flow.IsCellWalkable(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz)) )
  {
    std::cerr << "Unit test failed: Floor underneath tall 3.3m archway should be walkable." << std::endl;
    return false;
  }

  // Case A: Goal on elevated terrace (-10, 2.0, 9). Agent starts on ground floor east of cliff (-2, 0, 8):
  // Agent CANNOT climb the 2.0m cliff at x = -5; it must route south around to the stairs at (-10, -5) and climb up!
  const Vec3 terraceGoal(-10.0f, 2.0f, 9.0f);
  if ( !flow.SolveToTarget(terraceGoal) )
  {
    std::cerr << "Unit test failed: SolveToTarget(terraceGoal) failed." << std::endl;
    return false;
  }

  {
    Vec3 agentPos(-3.0f, 0.0f, 8.0f);
    bool reached = false;
    for ( int step = 0; step < 320; ++step )
    {
      float floorY = 0.0f;
      bool walkable = false;
      const Vec3 dir = flow.SampleFlow(agentPos, &floorY, &walkable);
      if ( glm::length(dir) < 1e-4f )
        break;
      agentPos += dir * 0.30f;
      agentPos.y = floorY;

      if ( glm::length(Vec2(agentPos.x - terraceGoal.x, agentPos.z - terraceGoal.z)) < 1.5f
        && ( agentPos.y > 1.7f ) )
      {
        reached = true;
        break;
      }
    }
    if ( !reached )
    {
      std::cerr << "Unit test failed: Agent failed to route around 2m cliff and climb stairs to terrace (ended at "
                << agentPos.x << ", " << agentPos.y << ", " << agentPos.z << ")." << std::endl;
      return false;
    }
  }

  // Case B: Goal on ground floor east of central pillar (10, 0, 8).
  // Agent starts on elevated terrace near east cliff (-6.5, 2.0, 8):
  // Because one-way ledge drop-offs are allowed, agent drops straight east off the 2m ledge and skirts the central pillar!
  const Vec3 eastFloorGoal(10.0f, 0.0f, 8.0f);
  if ( !flow.SolveToTarget(eastFloorGoal) )
  {
    std::cerr << "Unit test failed: SolveToTarget(eastFloorGoal) failed." << std::endl;
    return false;
  }

  {
    Vec3 agentPos(-6.5f, 2.0f, 8.0f);
    bool droppedDirectlyEast = false;
    bool reachedEastGoal = false;
    for ( int step = 0; step < 260; ++step )
    {
      float floorY = 0.0f;
      const Vec3 dir = flow.SampleFlow(agentPos, &floorY, nullptr);
      if ( step == 0 && dir.x > 0.3f )
        droppedDirectlyEast = true;

      agentPos += dir * 0.30f;
      agentPos.y = floorY;

      // Ensure agent never penetrates central pillar interior ([-1.8, +1.8]^2)
      if ( ( std::fabs(agentPos.x) < 1.7f ) && ( std::fabs(agentPos.z) < 1.7f ) )
      {
        std::cerr << "Unit test failed: FlowField routed agent inside central pillar." << std::endl;
        return false;
      }

      if ( glm::length(Vec2(agentPos.x - eastFloorGoal.x, agentPos.z - eastFloorGoal.z)) < 1.5f )
      {
        reachedEastGoal = true;
        break;
      }
    }
    if ( !droppedDirectlyEast || !reachedEastGoal )
    {
      std::cerr << "Unit test failed: Agent failed one-way ledge drop-off to east floor goal." << std::endl;
      return false;
    }
  }

  // Verify .rtrt_flow binary file round-trip
  const std::filesystem::path tempFlowPath = std::filesystem::temp_directory_path() / "rtrt_phase0_e2_test.rtrt_flow";
  if ( !flow.SaveToFile(tempFlowPath.string()) )
  {
    std::cerr << "Unit test failed: FlowField2D::SaveToFile failed." << std::endl;
    return false;
  }
  AI::FlowField2D loadedFlow;
  const bool loadOk = loadedFlow.LoadFromFile(tempFlowPath.string());
  std::error_code ec;
  std::filesystem::remove(tempFlowPath, ec);
  if ( !loadOk
    || ( loadedFlow.GetWidth() != flow.GetWidth() )
    || ( loadedFlow.GetHeight() != flow.GetHeight() )
    || ( loadedFlow.CountWalkableCells() != flow.CountWalkableCells() ) )
  {
    std::cerr << "Unit test failed: .rtrt_flow binary round-trip mismatch." << std::endl;
    return false;
  }

  // Performance budget check: bake & solve a 160x160 grid (0.1875m cells over [-15..15]^2 = 160x160)
  AI::FlowBakeSettings fineSettings = bakeSettings;
  fineSettings._CellSize = 30.0f / 160.0f;
  AI::FlowField2D fineFlow;
  if ( !fineFlow.BakeFromPhysics(physics, arenaBounds, fineSettings) )
    return false;

  const auto t0 = std::chrono::steady_clock::now();
  const bool fineSolved = fineFlow.SolveToTarget(Vec3(10.0f, 0.0f, 10.0f));
  const auto t1 = std::chrono::steady_clock::now();
  const double solveMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
  if ( !fineSolved || ( solveMs > 15.0 ) )
  {
    std::cerr << "Unit test failed: 160x160 FlowField2D::Solve exceeded budget (" << solveMs << " ms)." << std::endl;
    return false;
  }

  physics.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// 3. TestAnimationCrossfadeSocketsEventsAndLod
// ----------------------------------------------------------------------------
bool TestAnimationCrossfadeSocketsEventsAndLod()
{
  Assets::Registry registry;
  World::EntityWorld world;

  // Build 2-joint skeleton (Root -> Hand) + Muzzle socket
  Assets::Skeleton skel;
  skel._Name               = "HeroRig";
  skel._JointNames         = { "Root", "Hand" };
  skel._JointParents       = { -1, 0 };
  skel._InverseBindMatrices = { Mat4x4(1.0f), glm::translate(Mat4x4(1.0f), Vec3(0.0f, -1.0f, 0.0f)) };

  Assets::SkeletonSocket muzzleSock;
  muzzleSock._Name       = "Muzzle";
  muzzleSock._JointName  = "Hand";
  muzzleSock._JointIndex = 1;
  muzzleSock._LocalPos   = Vec3(0.0f, 0.0f, 0.5f);
  skel._Sockets.push_back(muzzleSock);

  const Core::SkeletonHandle skelH = registry.AddSkeleton(std::move(skel), "hero_rig");

  // Clip A ("IdleLoop", duration 1.0s, looping): Hand at (0, 1, 0), Footstep event at normalized t = 0.50
  Assets::AnimationClip clipA;
  clipA._Name     = "IdleLoop";
  clipA._Duration = 1.0f;
  {
    Assets::AnimSampler samp;
    samp._Interpolation = Assets::AnimInterpolation::Linear;
    samp._InputTimes    = { 0.0f, 1.0f };
    samp._OutputValues  = { Vec4(0.0f, 1.0f, 0.0f, 0.0f), Vec4(0.0f, 1.0f, 0.0f, 0.0f) };
    clipA._Samplers.push_back(samp);

    Assets::AnimChannel ch;
    ch._SamplerIndex    = 0;
    ch._TargetNodeIndex = 1; // Hand entity
    ch._Path            = Assets::AnimTargetPath::Translation;
    clipA._Channels.push_back(ch);

    Assets::AnimEvent ev;
    ev._EventName      = "Footstep";
    ev._NormalizedTime = 0.50f;
    clipA._Events.push_back(ev);
  }
  const Core::AnimClipHandle clipAH = registry.AddAnimClip(std::move(clipA), "idle_loop");

  // Clip B ("AimShoot", duration 1.0s, non-looping): Hand at (2, 1, 0), Fire event at normalized t = 0.75
  Assets::AnimationClip clipB;
  clipB._Name     = "AimShoot";
  clipB._Duration = 1.0f;
  {
    Assets::AnimSampler samp;
    samp._Interpolation = Assets::AnimInterpolation::Linear;
    samp._InputTimes    = { 0.0f, 1.0f };
    samp._OutputValues  = { Vec4(2.0f, 1.0f, 0.0f, 0.0f), Vec4(2.0f, 1.0f, 0.0f, 0.0f) };
    clipB._Samplers.push_back(samp);

    Assets::AnimChannel ch;
    ch._SamplerIndex    = 0;
    ch._TargetNodeIndex = 1;
    ch._Path            = Assets::AnimTargetPath::Translation;
    clipB._Channels.push_back(ch);

    Assets::AnimEvent ev;
    ev._EventName      = "Fire";
    ev._NormalizedTime = 0.75f;
    clipB._Events.push_back(ev);
  }
  const Core::AnimClipHandle clipBH = registry.AddAnimClip(std::move(clipB), "aim_shoot");

  // Verify .animmeta.json sidecar round-trip onto cleared skeleton/clip metadata
  std::string metaJson;
  if ( !Assets::AnimMetadata::SaveToString(registry, { skelH }, { clipAH, clipBH }, metaJson) || metaJson.empty() )
  {
    std::cerr << "Unit test failed: AnimMetadata::SaveToString failed." << std::endl;
    return false;
  }
  registry.GetSkeleton(skelH)->_Sockets.clear();
  registry.GetAnimClip(clipAH)->_Events.clear();
  registry.GetAnimClip(clipBH)->_Events.clear();
  if ( !Assets::AnimMetadata::LoadFromString(metaJson, registry)
    || !registry.GetSkeleton(skelH)->FindSocket("Muzzle")
    || ( registry.GetAnimClip(clipAH)->_Events.size() != 1u )
    || ( registry.GetAnimClip(clipBH)->_Events.size() != 1u ) )
  {
    std::cerr << "Unit test failed: AnimMetadata::LoadFromString failed to restore sockets/events." << std::endl;
    return false;
  }

  // Create character entity + Root & Hand joint entities
  const Core::EntityHandle charEnt = world.CreateEntity("Hero");
  world.GetTransform(charEnt)->_LocalPos = Vec3(10.0f, 0.0f, 5.0f);
  const Core::EntityHandle rootEnt = world.CreateEntity("Root");
  const Core::EntityHandle handEnt = world.CreateEntity("Hand");
  world.SetParent(rootEnt, charEnt);
  world.SetParent(handEnt, rootEnt);

  World::SkinInstanceComponent skin;
  skin._Skeleton      = skelH;
  skin._JointEntities = { rootEnt, handEnt };
  world.AddSkinInstance(charEnt, skin);

  World::AnimatorComponent anim;
  anim._Clip           = clipAH;
  anim._TargetEntities = { rootEnt, handEnt };
  anim._Playing        = true;
  anim._Loop           = true;
  world.AddAnimator(charEnt, anim);

  // Step 0 -> 0.60s (crosses Footstep at 0.50), then 0.60 -> 1.60s (wraps around loop and crosses 0.50 once more!)
  world.UpdateAnimations(0.60f, registry);
  auto ev1 = world.ConsumeAnimEvents();
  if ( ( ev1.size() != 1u ) || ( ev1[0]._EventName != "Footstep" ) )
  {
    std::cerr << "Unit test failed: Expected 1 Footstep event on first pass, got " << ev1.size() << "." << std::endl;
    return false;
  }

  world.UpdateAnimations(1.00f, registry);
  auto ev2 = world.ConsumeAnimEvents();
  if ( ( ev2.size() != 1u ) || ( ev2[0]._EventName != "Footstep" ) )
  {
    std::cerr << "Unit test failed: Expected 1 Footstep event across loop wrap, got " << ev2.size() << "." << std::endl;
    return false;
  }

  // Crossfade to one-shot Clip B ("AimShoot") over 0.40s, step 0.20s (exact 50% blend: Hand.x should be 1.0!)
  world.GetAnimator(charEnt)->CrossfadeTo(clipBH, 0.40f, false, 1.0f);
  world.UpdateAnimations(0.20f, registry);
  world.UpdateTransformHierarchy();
  world.UpdateSkinning(registry, false);

  const Vec3 handLocal = world.GetTransform(handEnt)->_LocalPos;
  if ( !NearFloat(handLocal.x, 1.0f, 0.05f) || !NearFloat(handLocal.y, 1.0f, 0.05f) )
  {
    std::cerr << "Unit test failed: 50% crossfade expected Hand=(1, 1, 0), got ("
              << handLocal.x << ", " << handLocal.y << ", " << handLocal.z << ")." << std::endl;
    return false;
  }

  // Check Muzzle bone socket world matrix: character (10, 0, 5) + blended Hand (1, 1, 0) + socket offset (0, 0, 0.5) = (11, 1, 5.5)
  Mat4x4 muzzleWorld(1.0f);
  if ( !world.GetSocketWorldMatrix(charEnt, "Muzzle", registry, muzzleWorld) )
  {
    std::cerr << "Unit test failed: GetSocketWorldMatrix('Muzzle') returned false." << std::endl;
    return false;
  }
  const Vec3 muzzlePos(muzzleWorld[3]);
  if ( !NearFloat(muzzlePos.x, 11.0f, 0.05f) || !NearFloat(muzzlePos.y, 1.0f, 0.05f) || !NearFloat(muzzlePos.z, 5.5f, 0.05f) )
  {
    std::cerr << "Unit test failed: Muzzle socket world position mismatch: ("
              << muzzlePos.x << ", " << muzzlePos.y << ", " << muzzlePos.z << ")." << std::endl;
    return false;
  }

  // Advance remaining 0.90s of non-looping Clip B -> crosses Fire at 0.75 and sets _Finished = true!
  world.UpdateAnimations(0.90f, registry);
  auto ev3 = world.ConsumeAnimEvents();
  if ( ( ev3.size() != 1u ) || ( ev3[0]._EventName != "Fire" ) || !world.GetAnimator(charEnt)->_Finished )
  {
    std::cerr << "Unit test failed: One-shot Clip B did not fire 'Fire' event and mark _Finished." << std::endl;
    return false;
  }

  // Verify off-frustum distance/frustum LOD marks _SkipGpuSkinThisFrame on throttled frames while keeping events/clock authoritative
  world.GetAnimator(charEnt)->CrossfadeTo(clipAH, 0.0f, true, 1.0f);
  Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
  proj[1][1] *= -1.0f;
  // Viewer at (0, 0, 0) looking toward -Z; Hero is behind camera at (10, 0, +5) -> off-frustum!
  const Mat4x4 view = glm::lookAtRH(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -10.0f), Vec3(0.0f, 1.0f, 0.0f));
  const Mat4x4 vp   = proj * view;

  uint32_t skippedFrames = 0u;
  for ( int f = 0; f < 8; ++f )
  {
    world.UpdateAnimationsLod(1.0f / 60.0f, registry, Vec3(0.0f), &vp);
    if ( world.GetSkinInstance(charEnt)->_SkipGpuSkinThisFrame )
      ++skippedFrames;
  }
  if ( skippedFrames < 4u )
  {
    std::cerr << "Unit test failed: Off-frustum UpdateAnimationsLod did not throttle pose/GPU skinning (skipped="
              << skippedFrames << "/8)." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// 4. TestRenderFrustumCullingParticlesDecalsAndSkinnedBlas
// ----------------------------------------------------------------------------
bool TestRenderFrustumCullingParticlesDecalsAndSkinnedBlas()
{
  // Verify .vfx.json preset round-trip serialization first
  Render::ParticlePresetDesc presetIn;
  presetIn._Name                  = "GibDebrisBurst";
  presetIn._RenderMode            = Render::ParticleRenderMode::Mesh3D;
  presetIn._BlendMode             = Render::ParticleBlendMode::PremultipliedAlpha;
  presetIn._BurstCount            = 12u;
  presetIn._FloorBounceEnabled    = true;
  presetIn._FloorBounceY          = 0.05f;
  presetIn._BounceRestitution     = 0.55f;
  presetIn._StartColorHdr         = Vec4(0.85f, 0.25f, 0.15f, 1.0f);
  presetIn._MeshAssetKey          = "debris_cube";

  const std::string vfxJson = Render::ParticlePresetDesc::SaveToJsonString(presetIn);
  Render::ParticlePresetDesc presetOut;
  std::string err;
  if ( !Render::ParticlePresetDesc::LoadFromJsonString(vfxJson, presetOut, &err)
    || ( presetOut._Name != "GibDebrisBurst" )
    || ( presetOut._RenderMode != Render::ParticleRenderMode::Mesh3D )
    || !presetOut._FloorBounceEnabled
    || !NearFloat(presetOut._BounceRestitution, 0.55f)
    || ( presetOut._MeshAssetKey != "debris_cube" ) )
  {
    std::cerr << "Unit test failed: ParticlePresetDesc .vfx.json round-trip mismatch: " << err << std::endl;
    return false;
  }

  // Initialize headless Vulkan device & pipelines
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "RTRT_Phase0E2Test";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
  {
    std::cerr << "Unit test failed: Gpu::Device::Initialize failed." << std::endl;
    return false;
  }

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize(&err) )
  {
    std::cerr << "Unit test failed: SlangCompiler::Initialize failed: " << err << std::endl;
    return false;
  }

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::DeferredPipeline deferred;
  Render::DecalSystem decals;
  Render::ParticleSystem particles;

  if ( !gpuScene.Initialize(device, &compiler, &err)
    || !accel.Initialize(device, &err)
    || !deferred.Initialize(device, &compiler, &err)
    || !decals.Initialize(device, &compiler, 128u, &err)
    || !particles.Initialize(device, &compiler, 2048u, &err) )
  {
    std::cerr << "Unit test failed: Render subsystem init failed: " << err << std::endl;
    return false;
  }

  Assets::Registry registry;
  World::EntityWorld world;
  Render::Extractor extractor;

  const Core::MeshHandle floorMeshH = Assets::GreyboxPrimitives::GetOrCreateBox(registry, Vec3(12.0f, 0.4f, 12.0f));
  const Core::MeshHandle boxMeshH   = Assets::GreyboxPrimitives::GetOrCreateBox(registry, Vec3(0.7f, 0.8f, 0.7f));

  Assets::Material floorMat;
  floorMat._Name      = "BrightFloor";
  floorMat._Albedo    = Vec3(0.80f, 0.82f, 0.85f);
  floorMat._Roughness = 0.85f;
  const Core::MaterialHandle floorMatH = registry.AddMaterial(std::move(floorMat), "floor_mat");

  Assets::Material charMat;
  charMat._Name      = "CyanCharacter";
  charMat._Albedo    = Vec3(0.10f, 0.75f, 0.85f);
  charMat._Roughness = 0.60f;
  const Core::MaterialHandle charMatH = registry.AddMaterial(std::move(charMat), "char_mat");

  // 1. Floor at y = -0.2..0.0 (_ReceivesDecals = true)
  const Core::EntityHandle floorEnt = world.CreateEntity("Floor");
  world.GetTransform(floorEnt)->_LocalPos = Vec3(0.0f, -0.2f, 0.0f);
  World::RenderableComponent floorRend;
  floorRend._Mesh           = floorMeshH;
  floorRend._Material       = floorMatH;
  floorRend._ReceivesDecals = true;
  world.AddRenderable(floorEnt, floorRend);

  // 2. Dynamic character block standing at (0.85f, 0.4f, 0.0f) WITH _ReceivesDecals = false!
  //    It sits right inside our floor decal OBB (radius 1.6m) so we can verify MotionDielF0.w excludes it!
  const Core::EntityHandle charEnt = world.CreateEntity("MaskedCharacter");
  world.GetTransform(charEnt)->_LocalPos = Vec3(0.85f, 0.4f, 0.0f);
  World::RenderableComponent charRend;
  charRend._Mesh           = boxMeshH;
  charRend._Material       = charMatH;
  charRend._ReceivesDecals = false;
  world.AddRenderable(charEnt, charRend);

  // 3. Three off-frustum boxes (behind camera, far left, far right) to verify Gribb-Hartmann frustum culling
  const Vec3 offFrustumPositions[3] = {
    Vec3( 0.0f,  1.0f, 25.0f), // behind camera
    Vec3(-45.0f, 1.0f,  0.0f), // far left
    Vec3( 45.0f, 1.0f,  0.0f)  // far right
  };
  for ( int i = 0; i < 3; ++i )
  {
    const Core::EntityHandle e = world.CreateEntity("OffFrustumBox");
    world.GetTransform(e)->_LocalPos = offFrustumPositions[i];
    World::RenderableComponent r;
    r._Mesh     = boxMeshH;
    r._Material = floorMatH;
    world.AddRenderable(e, r);
  }

  // 4. Overhead sun light pointing straight down (0, 1, 0)
  const Core::EntityHandle sunEnt = world.CreateEntity("OverheadSun");
  world.GetTransform(sunEnt)->_LocalPos = Vec3(0.0f, 1.0f, 0.0f);
  World::LightComponent sunLight;
  sunLight._Type      = LightType::DistantLight;
  sunLight._Emission  = Vec3(1.0f, 1.0f, 1.0f);
  sunLight._Intensity = 3.5f;
  world.AddLight(sunEnt, sunLight);

  world.UpdateTransformHierarchy();
  world.SnapshotPreviousTransforms();
  Render::FramePacket pkt;
  extractor.Extract(world, registry, pkt);
  if ( !gpuScene.SyncFromFramePacket(pkt, registry, &world) )
    return false;

  // Camera at (0, 4.2, 4.2) looking down at (0, 0, 0)
  constexpr uint32_t kW = 128u;
  constexpr uint32_t kH = 128u;
  Render::DeferredCameraData cam;
  cam._CameraPos       = Vec3(0.0f, 4.2f, 4.2f);
  const Vec3 target    = Vec3(0.0f, 0.0f, 0.0f);
  cam._CameraForward   = glm::normalize(target - cam._CameraPos);
  cam._CameraRight     = glm::normalize(glm::cross(cam._CameraForward, Vec3(0.0f, 1.0f, 0.0f)));
  cam._CameraUp        = glm::normalize(glm::cross(cam._CameraRight, cam._CameraForward));
  cam._Near            = 0.1f;
  cam._Far             = 100.0f;
  cam._FovYRadians     = glm::radians(55.0f);
  cam._ViewMatrix      = glm::lookAtRH(cam._CameraPos, target, Vec3(0.0f, 1.0f, 0.0f));
  cam._ProjMatrix      = glm::perspectiveRH_ZO(cam._FovYRadians, 1.0f, cam._Near, cam._Far);
  cam._ProjMatrix[1][1] *= -1.0f;
  cam._ViewProj        = cam._ProjMatrix * cam._ViewMatrix;
  cam._InvViewProj     = glm::inverse(cam._ViewProj);
  cam._PrevViewProj    = cam._ViewProj;
  cam._UnjitteredViewProj = cam._ViewProj;
  cam._BackgroundColor = Vec3(0.03f, 0.03f, 0.04f);

  auto projectToPixel = [&]( const Vec3 & iWorld ) -> Vec2i
  {
    const Vec4 clip = cam._ViewProj * Vec4(iWorld, 1.0f);
    const Vec2 ndc  = Vec2(clip.x, clip.y) / clip.w;
    const int px = std::clamp(static_cast<int>(( ndc.x * 0.5f + 0.5f ) * static_cast<float>(kW)), 0, static_cast<int>(kW - 1u));
    const int py = std::clamp(static_cast<int>(( ndc.y * 0.5f + 0.5f ) * static_cast<float>(kH)), 0, static_cast<int>(kH - 1u));
    return Vec2i(px, py);
  };

  // Baseline render (no decals, no particles) + verify frustum culling culled the 3 off-frustum boxes!
  std::vector<uint8_t> imgBase;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgBase) )
    return false;

  if ( ( deferred.GetLastVisibleInstanceCount() != 2u ) || ( deferred.GetLastCulledInstanceCount() != 3u ) )
  {
    std::cerr << "Unit test failed: Frustum culling expected 2 visible / 3 culled, got "
              << deferred.GetLastVisibleInstanceCount() << " / " << deferred.GetLastCulledInstanceCount() << std::endl;
    return false;
  }

  // Spawn a large crimson OBB floor decal centered at (0.3, 0.0, 0.0) covering BOTH (0, 0, 0) floor
  // AND the masked character's top/side at (0.85, 0.4, 0.0) (HalfExtents = (1.6, 1.6, 1.0))!
  Render::DecalDesc decal;
  decal._Center               = Vec3(0.30f, 0.0f, 0.0f);
  decal._Normal               = Vec3(0.0f, 1.0f, 0.0f);
  decal._HalfExtents          = Vec3(1.60f, 1.60f, 1.00f);
  decal._AlbedoColor          = Vec3(0.90f, 0.02f, 0.02f);
  decal._Opacity              = 0.95f;
  decal._ProceduralRadialMask = false; // crisp box so coverage over character at x=0.85 is 100% inside decal OBB
  decal._IgnoreReceiverMask   = false;
  decals.SpawnDecal(decal);

  std::vector<uint8_t> imgDecal;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgDecal, nullptr, nullptr, nullptr, nullptr, &decals, nullptr) )
    return false;

  const Vec2i floorPx = projectToPixel(Vec3(0.0f, 0.0f, 0.0f));
  const Vec2i charPx  = projectToPixel(Vec3(0.85f, 0.80f, 0.0f)); // top face of character (normal = +Y, inside OBB!)

  const size_t fOff = ( static_cast<size_t>(floorPx.y) * kW + static_cast<size_t>(floorPx.x) ) * 4u;
  const size_t cOff = ( static_cast<size_t>(charPx.y)  * kW + static_cast<size_t>(charPx.x)  ) * 4u;

  const int floorGreenDrop = static_cast<int>(imgBase[fOff + 1u]) - static_cast<int>(imgDecal[fOff + 1u]);
  const int charDiff = std::abs(static_cast<int>(imgBase[cOff + 0u]) - static_cast<int>(imgDecal[cOff + 0u]))
                     + std::abs(static_cast<int>(imgBase[cOff + 1u]) - static_cast<int>(imgDecal[cOff + 1u]))
                     + std::abs(static_cast<int>(imgBase[cOff + 2u]) - static_cast<int>(imgDecal[cOff + 2u]));

  if ( floorGreenDrop < 40 )
  {
    std::cerr << "Unit test failed: Crimson floor decal did not tint floor pixel (greenDrop=" << floorGreenDrop << ")." << std::endl;
    return false;
  }
  if ( charDiff > 2 )
  {
    std::cerr << "Unit test failed: Floor decal leaked onto _ReceivesDecals=false character (charDiff=" << charDiff << ")." << std::endl;
    return false;
  }
  decals.Clear();

  // Compare rendered pixels with the full-screen fallback for a near-plane
  // crossing floor box and a volume containing the camera.
  for ( float depth : { 0.3f, 5.0f } )
  {
    decal._Center = Vec3(0.0f, 0.0f, 3.0f);
    decal._HalfExtents = Vec3(1.6f, 7.0f, depth);
    decals.SpawnDecal(decal);
    std::vector<uint8_t> reference;
    std::vector<uint8_t> clipped;
    cam._ClipDecalBounds = false;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, reference, nullptr, nullptr, nullptr, nullptr, &decals, nullptr) )
      return false;
    cam._ClipDecalBounds = true;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, clipped, nullptr, nullptr, nullptr, nullptr, &decals, nullptr)
      || decals.LastRenderedDecalCount() != 1u || clipped.size() != reference.size() || reference == imgBase )
      return false;
    for ( size_t i = 0; i < reference.size(); ++i )
    {
      if ( std::abs(int(clipped[i]) - int(reference[i])) > 2 )
      {
        std::cerr << "Unit test failed: clipped decal changed coverage at byte " << i << std::endl;
        return false;
      }
    }
    decals.Clear();
  }
  cam._ClipDecalBounds = false;

  // Verify ParticleSystem floor bounce + soft HDR billboard & 3D mesh particle rendering
  Render::ParticlePresetDesc meshBurst = presetOut;
  meshBurst._MeshHandle      = boxMeshH;
  meshBurst._BurstCount      = 1u;
  meshBurst._SpreadConeDegrees = 0.0f;
  meshBurst._SpeedRange      = Vec2(0.0f, 0.0f);
  meshBurst._Gravity         = Vec3(0.0f, -20.0f, 0.0f);
  meshBurst._LifetimeRange   = Vec2(5.0f, 5.0f);
  meshBurst._StartSizeRange  = Vec2(0.45f, 0.45f);
  meshBurst._EndSizeScale    = 1.0f;
  meshBurst._StartColorHdr   = Vec4(0.10f, 0.95f, 0.20f, 1.0f);
  meshBurst._EndColorHdr     = Vec4(0.10f, 0.95f, 0.20f, 1.0f);
  meshBurst._FloorBounceEnabled = true;
  meshBurst._FloorBounceY    = 0.30f;
  meshBurst._BounceRestitution = 0.70f;

  particles.SpawnBurst(meshBurst, Vec3(-0.9f, 0.45f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  // Step 0.20s so gravity pulls particle below FloorBounceY=0.30 and bounces it back above 0.30!
  for ( int s = 0; s < 10; ++s )
    particles.Step(0.02f);

  Render::ParticlePresetDesc glowBillboard;
  glowBillboard._Name          = "PlasmaGlow";
  glowBillboard._RenderMode    = Render::ParticleRenderMode::Billboard;
  glowBillboard._BlendMode     = Render::ParticleBlendMode::Additive;
  glowBillboard._BurstCount    = 4u;
  glowBillboard._SpeedRange    = Vec2(0.0f, 0.0f);
  glowBillboard._Gravity       = Vec3(0.0f);
  glowBillboard._LifetimeRange = Vec2(5.0f, 5.0f);
  glowBillboard._StartSizeRange = Vec2(0.90f, 0.90f);
  glowBillboard._EndSizeScale  = 1.0f;
  glowBillboard._StartColorHdr = Vec4(4.0f, 2.0f, 0.2f, 1.0f);
  glowBillboard._EndColorHdr   = Vec4(4.0f, 2.0f, 0.2f, 1.0f);
  particles.SpawnBurst(glowBillboard, Vec3(0.0f, 0.6f, 0.0f));

  std::vector<uint8_t> imgParticles;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgParticles, nullptr, nullptr, nullptr, nullptr, nullptr, &particles) )
    return false;

  if ( ( particles.LastRenderedMeshParticleCount() != 1u ) || ( particles.LastRenderedBillboardCount() != 4u ) )
  {
    std::cerr << "Unit test failed: ParticleSystem rendered counts mismatch (mesh="
              << particles.LastRenderedMeshParticleCount() << ", bb=" << particles.LastRenderedBillboardCount() << ")." << std::endl;
    return false;
  }

  const Vec2i glowPx = projectToPixel(Vec3(0.0f, 0.6f, 0.0f));
  const size_t gOff  = ( static_cast<size_t>(glowPx.y) * kW + static_cast<size_t>(glowPx.x) ) * 4u;
  if ( static_cast<int>(imgParticles[gOff + 0u]) <= static_cast<int>(imgBase[gOff + 0u]) + 15 )
  {
    std::cerr << "Unit test failed: Additive HDR billboard particle did not brighten target pixel." << std::endl;
    return false;
  }
  particles.ClearParticles();

  // A short-lived burst forces swap removal. Sampling must follow the
  // surviving particles, and toggling quality must restore the whole burst.
  glowBillboard._ScalableBurst = true;
  Render::ParticlePresetDesc scalable;
  if ( !Render::ParticlePresetDesc::LoadFromJsonString(Render::ParticlePresetDesc::SaveToJsonString(glowBillboard), scalable)
    || !scalable._ScalableBurst )
    return false;
  const Vec3 origin(0.0f, 0.6f, 0.0f);
  glowBillboard._LifetimeRange = Vec2(0.03f);
  glowBillboard._BurstCount = 1u;
  particles.SpawnBurst(glowBillboard, origin);
  Render::ParticlePresetDesc unscaled = scalable;
  unscaled._ScalableBurst = false;
  particles.SpawnBurst(unscaled, origin);
  scalable._BurstCount = 2u;
  particles.SpawnBurst(scalable, origin);
  scalable._BurstCount = 4u;
  particles.SpawnBurst(scalable, origin);
  particles.Step(0.05f);
  for ( uint32_t stride : { 2u, 4u, 1u } )
  {
    cam._AdditiveBurstStride = stride;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgParticles, nullptr, nullptr, nullptr, nullptr, nullptr, &particles)
      || particles.ActiveParticleCount() != 10u || particles.LastRenderedBillboardCount() != 6u + 4u / stride )
    {
      std::cerr << "Unit test failed: additive burst sampling at stride " << stride << std::endl;
      return false;
    }
  }
  particles.ClearParticles();

  // Verify GpuAccelStruct::BuildExactSkinnedBlas traces posed GPU-skinned geometry!
  // Bind-pose triangle sits far off to the side at x = -9..-7, y = 1.8 (casts NO overhead shadow onto (0, 0, 0)).
  // Bone 0 translates the triangle by (+8, 0, 0) so its posed geometry covers x = -1..+1, z = -1..+1 at y = 1.8,
  // directly shading (0, 0, 0) from the overhead sun!
  Assets::Mesh skinCanopy;
  skinCanopy._Name     = "SkinnedCanopy";
  skinCanopy._Vertices = {
    Vec3(-9.0f, 1.8f, -1.2f),
    Vec3(-7.0f, 1.8f, -1.2f),
    Vec3(-8.0f, 1.8f,  1.4f)
  };
  skinCanopy._Normals = { Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f) };
  skinCanopy._UVs     = { Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(0.5f, 1.0f) };
  skinCanopy._Indices = { Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2) };
  skinCanopy._Joints  = { Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0), Vec4i(0, 0, 0, 0) };
  skinCanopy._Weights = { Vec4(1.0f, 0.0f, 0.0f, 0.0f), Vec4(1.0f, 0.0f, 0.0f, 0.0f), Vec4(1.0f, 0.0f, 0.0f, 0.0f) };
  skinCanopy.ComputeBounds();
  const Core::MeshHandle canopyMeshH = registry.AddMesh(std::move(skinCanopy), "skinned_canopy");

  const Core::EntityHandle canopyEnt = world.CreateEntity("SkinnedShadowCaster");
  World::RenderableComponent canopyRend;
  canopyRend._Mesh     = canopyMeshH;
  canopyRend._Material = floorMatH;
  world.AddRenderable(canopyEnt, canopyRend);

  World::SkinInstanceComponent canopySkin;
  canopySkin._JointMatrices = { glm::translate(Mat4x4(1.0f), Vec3(8.0f, 0.0f, 0.0f)) };
  world.AddSkinInstance(canopyEnt, canopySkin);

  world.UpdateTransformHierarchy();
  Render::FramePacket pktSkin;
  extractor.Extract(world, registry, pktSkin);
  if ( !gpuScene.SyncFromFramePacket(pktSkin, registry, &world) )
    return false;

  // Execute GPU compute skinning so mega-vertex buffer holds the posed (+8, 0, 0) vertices
  {
    Gpu::RenderGraph skinGraph;
    skinGraph.ImportBuffer("MegaVertices", gpuScene.GetVertexBuffer(), Gpu::ResourceState::TransferDst);
    gpuScene.RecordSkinningPasses(skinGraph);
    skinGraph.Compile();
    if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
      skinGraph.Execute(device, ioCmd, true);
    }) )
      return false;
  }

  // First build FastBindPoseProxy BLAS -> origin (0, 0, 0) is UNSHADOWED because bind pose is at x = -8!
  accel.SetSkinnedAccelMode(Render::SkinnedAccelMode::FastBindPoseProxy);
  if ( !accel.Build(gpuScene, &err, false) )
    return false;

  Render::DeferredHybridSettings hybrid;
  hybrid._EnableRtShadows = true;
  hybrid._EnableDenoiser  = false;
  hybrid._RtBackend       = Render::RayTraceBackend::ComputeBvh;

  std::vector<uint8_t> imgBindShadow;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgBindShadow, &accel, &hybrid) )
    return false;

  // Now build ExactSkinnedBlas -> posed canopy at x = -1..+1 MUST shadow origin (0, 0, 0) in BOTH ComputeBvh and HwRayQuery!
  if ( !accel.BuildExactSkinnedBlas(gpuScene, &err) )
  {
    std::cerr << "Unit test failed: BuildExactSkinnedBlas failed: " << err << std::endl;
    return false;
  }

  std::vector<uint8_t> imgExactComputeShadow;
  if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgExactComputeShadow, &accel, &hybrid) )
    return false;

  if ( static_cast<int>(imgExactComputeShadow[fOff + 0u]) + 35 >= static_cast<int>(imgBindShadow[fOff + 0u]) )
  {
    std::cerr << "Unit test failed: ExactSkinnedBlas (ComputeBvh) did not cast posed shadow at origin ("
              << static_cast<int>(imgBindShadow[fOff + 0u]) << " vs "
              << static_cast<int>(imgExactComputeShadow[fOff + 0u]) << ")." << std::endl;
    return false;
  }

  if ( device.GetFeatures()._HasHardwareRayQuery )
  {
    hybrid._RtBackend = Render::RayTraceBackend::HardwareRayQuery;
    std::vector<uint8_t> imgExactHwShadow;
    if ( !deferred.RenderToCpuImage(gpuScene, cam, kW, kH, imgExactHwShadow, &accel, &hybrid) )
      return false;

    if ( static_cast<int>(imgExactHwShadow[fOff + 0u]) + 35 >= static_cast<int>(imgBindShadow[fOff + 0u]) )
    {
      std::cerr << "Unit test failed: ExactSkinnedBlas (HwRayQuery) did not cast posed shadow at origin ("
                << static_cast<int>(imgBindShadow[fOff + 0u]) << " vs "
                << static_cast<int>(imgExactHwShadow[fOff + 0u]) << ")." << std::endl;
      return false;
    }
  }

  particles.Shutdown();
  decals.Shutdown();
  deferred.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  device.Shutdown();
  return true;
}

} // namespace RTRT::Tests
