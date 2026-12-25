# HUMORLESS HAL — Technical Design Document (TDD v1.0)

**Status:** Locked RTRT Engine & Gameplay Architecture Specification (supersedes `Humorless_Hal_TDD_v0.1.pdf`)  
**Engine Baseline:** RTRT C++20 (`RTRTCore` + `RTRTFramework`, Vulkan 1.3 on Windows x64, Metal 3.2+ on Apple Silicon macOS)  
**Performance Mandate:** ≥ **60 FPS (`≤ 16.67 ms/frame` 99th-percentile)** with **100+ active enemies** (Initial Gate) and **200–250+ active enemies** (Scalability Target)  
**Companion Documents:** `GDD_v1.0.md` • `ROADMAP_AND_PRODUCTION.md`

---

## 1. Architectural Reconciliation with the RTRT Codebase

`Humorless_Hal_TDD_v0.1.pdf` was drafted conceptually before auditing the live RTRT repository. Having inspected `Engine/`, `Framework/`, `Apps/RenderLab/`, and `Games/FpsGame/`, the following concrete architectural decisions govern `HumorlessHal`:

| Topic | TDD v0.1 Conceptual Assumption | Concrete RTRT Reality & v1.0 Decision |
|---|---|---|
| **Module Location & Stack** | Conceptual game folder; unknown app loop. | Top-level **`HumorlessHal/`** module (`HumorlessHalCore` static lib + `HumorlessHal` executable), built directly on **`Framework::AppHost` + `Framework::IApplication`** and the modern **`World::EntityWorld` → `Render::Extractor` → `Render::GpuScene` → `Render::DeferredPipeline`** stack (as proven in `RenderLab`). **`Games/FpsGame` is left untouched** as a legacy `RTRT::Scene` demo. |
| **Physics & Collision** | Assumed custom collision only ("do not introduce a third-party physics library"). | `RTRTCore` **already links Jolt Physics v5.2.0** behind PIMPL (`RTRT::Physics::PhysicsWorld`). We use a **Hybrid Jolt + Horde Spatial Grid** architecture: Jolt handles static glTF `MeshShape`/primitive level collision, Player `CharacterVirtual` (stairs/slopes), raycasts, projectile sweeps, and triggers; a fast game-side **2D Uniform Spatial Hash + 2.5D Flow Field** drives 100–300 enemies without dynamic rigid-body pileups. |
| **ECS Component Storage** | Conceptual ECS registration. | `World::EntityWorld` owns rendering/transform `Core::SparseSet<T>` pools; `HumorlessHal` stores all FPS gameplay components in **`HalWorld`** using `RTRT::Core::SparseSet<T, Core::EntityTag>` keyed by the **exact same `Core::EntityHandle`**, synchronized via a lightweight `EntityWorld` destroy callback hook. |
| **Engine Boundary Rule** | Keep gameplay decoupled from Vulkan/Metal. | **Strict Layer Isolation:** Reusable, game-agnostic upgrades (e.g., Jolt `CharacterVirtual`/`MeshShape`/layer queries, frustum culling, GPU particles/decals, clip crossfading, audio voice limiting/music crossfade, precompiled shader bundles) go into `RTRTCore`/`RTRTFramework` behind PIMPL/clean headers (`AGENTS.md` house style). All FPS rules, AI, weapons, waves, and HUD live strictly inside `HumorlessHal/`. |

---

## 2. High-Level Module & Directory Organization

### 2.1 Repository Layout
```text
HumorlessHal/
├── CMakeLists.txt                     # Defines HumorlessHalCore (STATIC) + HumorlessHal (.exe / .app)
├── Docs/
│   ├── GDD_v1.0.md
│   ├── TDD_v1.0.md
│   └── ROADMAP_AND_PRODUCTION.md
├── Assets/                            # Packaged runtime assets (+ CREDITS_LICENSES.json)
│   ├── Characters/                    # Hal hands/arms, 5 enemy .glb rigs, Sanctum Titan .glb
│   ├── Weapons/                       # 6 first-person view-weapon .glb + world pickup meshes
│   ├── Environments/                  # Modular Sandstone, Oasis, Catacomb, Sanctum .glb kits
│   ├── Effects/                       # Particle flipbooks, muzzle flashes, decals, gib chunks
│   ├── Audio/                         # Sfx/{Weapons,Enemies,Impacts,HalVoice} + Music/{Peace,War,Boss}
│   ├── Levels/                        # Episode_01..04 (.world.json + .hal_level.json + .hal_flow.bin)
│   └── UI/                            # Vector icons, splash cards, fonts, H.A.L.-TAC illustrations
├── Config/                            # Data-driven JSON tuning (hot-reloadable in HAL_DEV)
│   ├── GameplayConfig.json            # Movement, health/armor rules, difficulty multipliers
│   ├── Weapons.json                   # All 6 weapon definitions & ammo pool caps
│   ├── Enemies.json                   # All 5 horde archetypes + Sanctum Titan boss tuning
│   ├── Pickups.json                   # Health, armor, ammo, overcharge & relic definitions
│   ├── AudioBank.json                 # Sound IDs, bus assignments, priority & max-voice budgets
│   └── Locales/                       # HalLocale_EN.json, HalLocale_FR.json
├── Source/
│   ├── Core/                          # HalTypes.h, HalConfig.h, HalWorld.h, HalEvents.h, HalRng.h
│   ├── App/                           # main.cpp, HumorlessHalApp.{h,cpp}, HalRenderBridge.{h,cpp}
│   ├── Player/                        # HalPlayerController.{h,cpp}, HalCameraRig.{h,cpp}, HalInputMapper.{h,cpp}
│   ├── Weapons/                       # HalWeaponSystem.{h,cpp}, HalViewWeaponRig.{h,cpp}
│   ├── Combat/                        # HalDamageSystem.{h,cpp}, HalProjectileSystem.{h,cpp}, HalPickupSystem.{h,cpp}
│   ├── AI/                            # HalSpatialGrid.{h,cpp}, HalFlowField.{h,cpp}, HalEnemySystem.{h,cpp}, HalBossSystem.{h,cpp}
│   ├── Encounters/                    # HalWaveDirector.{h,cpp}, HalArenaTriggerSystem.{h,cpp}, HalLevelManager.{h,cpp}, HalSaveSystem.{h,cpp}
│   ├── Presentation/                  # HalVfxSystem.{h,cpp}, HalAudioDirector.{h,cpp}, HalPhotoMode.{h,cpp}
│   ├── UI/                            # HalHud.{h,cpp}, HalMenuUI.{h,cpp}, HalTacCodexUI.{h,cpp}, HalTallyScreen.{h,cpp}
│   └── Editor/                        # Compiled only when HAL_SHIPPING == 0: HalLevelEditor.{h,cpp}, HalHordeProfilerUI.{h,cpp}
└── Tests/
    ├── HalUnitMain.cpp                # Fast headless CTest suite (<1 s, zero GPU required)
    └── HalHordeBenchmark.cpp          # Headless & GPU 100/200/300-enemy deterministic stress runner
```

### 2.2 Coding & Header Conventions (`AGENTS.md` Compliance)
- Classic `.h` / `.cpp` pairs using include guards (`#ifndef _Hal_Player_HalPlayerController_`), `PascalCase` types/methods, `camelCase` locals, `_LeadingUnderscore` members, `iFoo` / `oFoo` / `ioFoo` parameters, and spaces inside parentheses (`if ( cond )`).
- Zero `volk`, `vk_mem_alloc`, `slang`, `Jolt`, or `OpenImageDenoise` headers included anywhere in `Engine/include/`, `Framework/include/`, or `HumorlessHal/Source/`.
- Namespace: `RTRT::Hal` (building cleanly atop `RTRT::{Core,Assets,World,Physics,Gpu,Render,Framework}`).

---

## 3. Required Game-Agnostic Upgrades to `RTRTCore` & `RTRTFramework`

To support a commercial 200-enemy FPS without hacking game rules into the engine, the following clean, reusable extensions are specified for `RTRTCore` and `RTRTFramework`:

### 3.1 `RTRT::World::EntityWorld` — Lifecycle Listener & Transform Interpolation
1. **Entity Destruction Callback (`RegisterDestroyCallback`):** Allows companion registries (`Hal::HalWorld`) to automatically remove `EntityHandle` entries from all game `Core::SparseSet<T>` pools whenever `EntityWorld::DestroyEntity` (including subtree destruction) executes.
2. **Clip Crossfading & One-Shot Non-Looping Completion on `AnimatorComponent`:**
   - Extend `World::AnimatorComponent` with `_PrevClip`, `_PrevTime`, `_BlendDuration`, `_BlendElapsed`, and `_Finished` flag so character transitions (`Idle` ↔ `Run` → `Attack` → `Stun` → `Death`) blend bone TRS smoothly without popping, while keeping gameplay timing authoritative.
3. **Render Transform Interpolation Support (`Render::Extractor`):**
   - Expose `float iAlpha` (`accumulator / fixedDt` in `[0, 1]`) between simulation previous tick TRS and current tick TRS when extracting `FramePacket`, while preserving previous-frame rendered `_PrevWorldMatrix` for accurate motion vectors (NRD denoiser & DLSS-SR/RR).

### 3.2 `RTRT::Physics::PhysicsWorld` — Jolt v5.2.0 FPS & Query Extensions (PIMPL)
Extend `Engine/include/RTRT/Physics/` (`PhysicsComponents.h`, `PhysicsWorld.h`) with zero Jolt header leakage:
1. **Collision Layers & Layer Mask Filtering (`CollisionLayer` bitmask):**
   - `Layer_StaticWorld (1<<0)`, `Layer_Player (1<<1)`, `Layer_EnemyHitbox (1<<2)`, `Layer_Projectile (1<<3)`, `Layer_Trigger (1<<4)`, `Layer_Pickup (1<<5)`, `Layer_Debris (1<<6)`.
   - Note: `Layer_EnemyHitbox` uses **kinematic/query-only Jolt bodies** that **do not collide with each other** in Jolt broadphase (preventing O(N²) Jolt contact pairs among 250 enemies; crowd separation is handled by `HalSpatialGrid`), while participating at full SIMD speed in Jolt raycasts, projectile sweeps, and explosion overlaps!
2. **Static Triangle Mesh & Convex Hull Colliders:**
   - `AddStaticMesh( const Assets::Mesh & iMesh, const Mat4x4 & iWorldTransform, Core::EntityHandle iEntity )` wrapping `JPH::MeshShape` for modular `.glb` temple ruins, stairs, arches, and ramps.
3. **Virtual Character Controller (`CharacterId` wrapping `JPH::CharacterVirtual`):**
   - `CreateCharacter( const CharacterDesc & iDesc )` (`_Radius`, `_Height`, `_MaxSlopeAngleDeg`, `_StepUpHeight`, `_StepDownHeight`), `MoveCharacter( CharacterId, const Vec3 & iDesiredVelocity, const Vec3 & iGravity, float iDt, CharacterGroundState & oState )` — giving rock-solid stair climbing, wall sliding, slope clamping, and moving-gate pushing.
4. **Swept Sphere/Capsule Casts & Sphere Overlap Queries:**
   - `SweepSphere( iStart, iDirection, iDistance, iRadius, iLayerMask, RaycastHit & oHit )` for rockets, grenades, and thick plasma bolts.
   - `OverlapSphere( iCenter, iRadius, iLayerMask, std::vector<Core::EntityHandle> & oEntities )` for explosions, bait-pickup triggers, and arena volume checks.

### 3.3 `RTRT::Render` — Horde GPU Culling, Particles/Decals, & RT Proxy Scaling
1. **CPU SIMD Frustum Culling in `DeferredPipeline` (`gbufferInstances` build):**
   - Test world-transformed `GpuMeshHeader` AABBs against the 6 camera frustum planes before recording `Deferred_GBuffer`, cutting vertex/draw overhead when 100+ enemies are behind Hal during arena fights (while keeping shadow-casting / RT instances intact in `GpuAccelStruct`).
2. **Lightweight GPU Instanced VFX & Projected/Quad Decal Pass:**
   - Add an instanced billboard/mesh particle & surface-decal pass (`Deferred_VfxParticles` / `Deferred_Decals` in Slang) reading `GBufferDepth` for soft depth-faded explosions, plasma trails, muzzle flashes, blood/spark bursts, and ring-buffered scorch/bullet marks (avoiding creating full `EntityWorld` scene-graph nodes for 2,000 transient sparks!).
3. **Horde Animation & Hybrid RT Acceleration Structure Scaling (`GpuScene` + `GpuAccelStruct`):**
   - **Problem Found in Codebase Audit:** Rebuilding 250 full-detail skinned BLASes every frame when Hybrid RT is enabled would dominate frame time.
   - **v1.0 Solution:**
     - **Distance-Tiered Animation & Skinning LOD:**
       - `0–25 m` (visible): Full 60 Hz pose & GPU compute skinning.
       - `25–55 m` (visible): 30 Hz staggered pose evaluation (even/odd frame buckets by `entity._Index & 1`).
       - `> 55 m` or outside view frustum: 15 Hz pose evaluation (`entity._Index & 3`); **skip GPU compute skinning dispatch completely for off-screen enemies when Hybrid RT is OFF**.
     - **Hybrid RT Horde Mode (`DeferredHybridSettings`):** When Hybrid RT Shadows/GI is enabled during live gameplay, dynamic horde enemies either use a shared rigid/capsule proxy BLAS (`REFIT`/TLAS transform update only, zero per-frame 250-BLAS rebuild!) while **Photo Mode** triggers a single full-precision posed BLAS build upon entering freeze-frame!

### 3.4 `RTRT::AudioEngine` — Priority Voice Budgets & Music Crossfader
Extend `Framework/src/AudioEngine.{h,cpp}`:
1. **Sound Group Priority & Concurrency Caps:** Each registered sound ID specifies `_Priority (0..255)`, `_MaxConcurrentVoices` (e.g., `4` for Jackal footsteps, `8` for explosions, `16` for Overload Zealot screams), `_MinRetriggerIntervalSec`, and `_PitchVariance`. Lowest-priority / farthest voice is culled cleanly before miniaudio saturates.
2. **Dual-Deck Streaming Music Crossfader:** `PlayMusicTrack( iTrackPath, iCrossfadeSec, iLoop )` + `PlayMusicSting( iStingPath )` supporting seamless `Peace` ↔ `War` ↔ `Boss` transitions without hitching the simulation thread.

### 3.5 Offline Precompiled Shader Bundle (`Gpu::SlangCompiler` Cache)
- Add a build-time / CLI shader-bake step (`HalShaderPacker` or `SlangCompiler` disk cache `.spvpack` / `.metalpack`) keyed by shader entry point + `IRayTracer` specialization (`HwRayQuery` vs `ComputeBvh`).
- **`HAL_DEV` builds:** Load cached SPIR-V if hashes match, recompile live via `SlangCompiler` when `.slang` files change.
- **`HAL_SHIPPING` builds:** Load 100% from bundled precompiled shader binary pack in `< 250 ms` on cold boot — **zero dependency on `VULKAN_SDK` or `slang.dll` on end-user itch.io machines**.

---

## 4. ECS Gameplay Data Model (`Hal::HalWorld`)

`HalWorld` wraps `World::EntityWorld &` and `Physics::PhysicsWorld &`, owning cache-friendly `Core::SparseSet<T>` pools:

| SparseSet Pool | Attached To | Key Fields |
|---|---|---|
| `HalPlayerComponent` | Hal (1 entity) | `_MoveIntent`, `_Velocity`, `_YawDeg`, `_PitchDeg`, `_Grounded`, `_Crouching`, `_JumpBufferTimer`, `_CoyoteTimer`, `_CharacterId` |
| `HalVitalityComponent` | Hal, Enemies, Breakable Secrets | `_Health`, `_MaxHealth`, `_OverchargeMaxHealth`, `_Armor`, `_MaxArmor`, `_OverchargeMaxArmor`, `_ArmorAbsorption (0.66f)`, `_Team`, `_Invulnerable` |
| `HalWeaponInventoryComponent` | Hal | `_UnlockedMask`, `_DualPistolUnlocked`, `_ActiveSlot`, `_PendingSlot`, `_SwapTimer`, `_FireCooldown`, `_SpinupTimer`, `_AmmoPools[5]` |
| `HalEnemyComponent` | Horde Enemies (100–300) | `_ArchetypeId`, `_State (SpawnIn, Idle, Approach, Windup, Attack, Charge, Stunned, Dead)`, `_StateTimer`, `_AttackCooldown`, `_StaggerAccum`, `_ChargeDir`, `_PhysicsHitboxId`, `_LodBucket` |
| `HalFlyingComponent` | Winged Gargoyles | `_CruiseAltitude`, `_OrbitPhase`, `_SwoopOffset` |
| `HalBossComponent` | Sanctum Titan | `_Phase (1..3)`, `_PylonLeftHp`, `_PylonRightHp`, `_CoreExposed`, `_AttackPatternIdx`, `_PatternTimer` |
| `HalProjectileComponent` | Rockets, Grenades, Enemy Orbs | `_Owner`, `_Team`, `_Kind`, `_Velocity`, `_GravityScale`, `_BounceCount`, `_MaxBounces`, `_Radius`, `_DirectDamage`, `_SplashDamage`, `_SplashRadius`, `_Lifetime` |
| `HalPickupComponent` | Floor Pickups & Pedestals | `_PickupDefId`, `_BobPhase`, `_RespawnDelay`, `_TriggerEncounterId` (for deadpan "bait pickup" traps!) |
| `HalArenaGateComponent` | Sliding Stone Doors | `_ClosedPos`, `_OpenPos`, `_LerpAlpha`, `_Locked`, `_ColliderBodyId` |
| `HalSecretZoneComponent` | Secret Alcoves / Walls | `_SecretIndex`, `_Discovered`, `_HintTextKey`, `_BreakableWall` |

**Memory & Pointer Rule:** Systems iterate `SparseSet<T>::Data()` and `Handles()` by index and store only `Core::EntityHandle` across frames — **never raw component pointers**. Structural entity deletions during fixed-tick systems are pushed to `HalWorld::_DeferredDestroyQueue` and flushed once at the end of the fixed step.

---

## 5. Deterministic Fixed-Timestep Frame Loop

`AppHostConfig::_FixedStepSeconds` is locked to **`1.0 / 60.0` (`16.6667 ms`)**, with `AppHost` accumulator capped at **4 catch-up steps (`66.7 ms`)** to prevent spiral-of-death after window drag or asset load.

### 5.1 Per-Tick Execution Order (`HumorlessHalApp::OnFixedUpdate(ctx, 1/60s)`)
1. `SnapshotPreviousTransforms()` — Capture previous tick transforms for render interpolation.
2. `HalInputMapper::CommitTickIntent()` — Latch mouse look delta, jump buffer (`0.12 s` window), coyote timer (`0.10 s`), weapon switch, and fire state.
3. `HalPlayerController::Tick()` — Compute arcade planar accel/decel/air-control/jump/knockback velocity → `PhysicsWorld::MoveCharacter()`.
4. `HalArenaTriggerSystem::Tick()` & `HalWaveDirector::Tick()` — Check trigger volumes / bait-pickup events, lock/unlock sliding gates, and spawn queued wave enemies up to active budget cap (`≤ 16` new spawns per tick to eliminate spawn frame spikes!).
5. `HalSpatialGrid::Rebuild()` — Insert all alive enemy `(x, z, radius, EntityHandle)` records into flat pre-allocated `O(N)` counting-sort grid (`cellSize = 3.0 m`, zero heap allocations).
6. `HalFlowField::Tick()` — If Hal moved `> 1.5 m` or `4` ticks (`66 ms`) elapsed since last update, run fast bounded BFS/Dijkstra from Hal's grid cell across the arena's walkable height/ramp grid (`~128x128` cells → `< 0.15 ms` on 1 CPU core!).
7. `HalEnemySystem::Tick()` & `HalBossSystem::Tick()` — Evaluate FSM transitions, sample `HalFlowField` direction + `HalSpatialGrid` 1-ring neighbor separation + static wall avoidance, step enemy transforms, sync kinematic Jolt hitbox bodies, and spawn enemy projectiles / melee damage events.
8. `HalWeaponSystem::Tick()` & `HalProjectileSystem::Tick()` — Fire hitscan raycasts (`PhysicsWorld::Raycast`) or spawn/step pooled projectiles (`PhysicsWorld::SweepSphere`), enqueue `HalDamageEvent` and `HalExplosionEvent`.
9. `HalDamageSystem::Tick()` — Resolve explosions (`PhysicsWorld::OverlapSphere` + optional static-world LOS raycast), apply `66%` armor absorption, accumulate stagger, trigger `Stunned` or `Dead` / **Overkill Gibbing**, spawn heavy-kill bonus drops, and emit HUD/Audio/VFX events.
10. `HalPickupSystem::Tick()` — Collect overlapping health/armor/ammo/secret items within player pickup cylinder.
11. `HalWorld::FlushDeferredDestroys()` — Cleanly recycle dead entities, expired corpses/gibs, and spent projectiles.

### 5.2 Variable-Rate Render Frame (`OnUpdate` + `OnRenderUI` + `OnRenderVulkan`)
1. Interpolate camera & visible entity transforms by `alpha = accumulator / fixedDt`; position 1st-person `HalViewWeaponRig` (recoil, bob, sway, draw/holster).
2. Update `EntityWorld::UpdateAnimations` (using distance/frustum LOD buckets), `UpdateTransformHierarchy`, `HalVfxSystem` (GPU particles, gib chunks, decals), and `HalAudioDirector` (listener 3D pose + music crossfade).
3. Extract `FramePacket` → `GpuScene::SyncFromFramePacket` → `GpuAccelStruct` (`UpdateTlas` / proxy BLAS) → `DeferredPipeline::RecordFrame` (or `PathTracerPipeline` when `HalPhotoMode` is active) → `HalHud` / `HalMenuUI` custom vector overlay.

---

## 6. Horde Navigation & Crowd Separation Details

### 6.1 Baked 2.5D Walkable Arena Flow Grid (`.hal_flow.bin`)
- **Cell Resolution:** `1.0 m x 1.0 m` cells covering the active arena bounds (a massive `160 m x 160 m` courtyard is only `25,600` cells = `~100 KB` in L2 cache!).
- **Bake Process (in `HalLevelEditor` or at level compile):** Downward Jolt raycasts/capsule checks classify each cell's floor height `h`, walkability flag, wall-clearance cost (biasing enemies slightly away from sharp pillar corners), and 8-neighbor height delta (`|Δh| <= 0.55 m` connects stairs and ramps seamlessly; drop-offs `Δh < -0.55 m` allow one-way jump-downs where flagged!).
- **Runtime Cost:** Recomputing Dijkstra integration + flow vectors every `4` ticks (`15 Hz`) across `25,600` cells takes **`< 0.15 ms` single-threaded**, giving **300 simultaneous enemies O(1) obstacle-aware pathfinding** around obelisks, sunken pits, stairs, and spawn alcoves.

### 6.2 Crowd Separation Without Physics Pileups (`HalSpatialGrid`)
- Flat counting-sort 2D spatial hash (`O(N)` build, contiguous array, zero `std::vector` per-cell allocations).
- Each ground enemy queries its `3x3` cell neighborhood (capped at `12` nearest neighbors) and accumulates a smooth radial push vector when `dist < (rA + rB) * 1.15f`, combined with flow-field velocity and clamped against static Jolt wall normals when near `wallClearance < 1.2f`.
- **Result:** Dense 200-enemy hordes fan out into wide, menacing crescent waves rather than collapsing into a single overlapping point!

---

## 7. Data-Driven Configuration & Level File Formats

All tuning and content descriptors use `nlohmann_json` (`Dependencies/nlohmann_json`), validated on load with clear diagnostic fallbacks:

1. **`Config/Weapons.json` & `Config/Enemies.json`:** Immutable archetype tables (stats in `GDD_v1.0.md` Sections 6 & 7, `.glb` asset paths, animation clip mappings, muzzle/projectile sockets, sound IDs, gib prefab lists). Hot-reloadable via `F5` in `HAL_DEV`.
2. **Level Package (`Assets/Levels/<LevelName>/`):**
   - `<LevelName>.world.json` — Standard `RTRT::World::Serializer` visual scene (modular `.glb` temple meshes, lights, `SkyAtmosphere`, `WaterSurface`, `Terrain`).
   - `<LevelName>.hal_level.json` — Gameplay layer referencing entity GUIDs: player spawn, arena gates, secret zones, pickup placements, and **Encounter Wave Scripts**:
     ```json
     {
       "encounters": [
         {
           "id": "courtyard_ambush_01",
           "triggerType": "OnPickupOrVolume",
           "lockGates": ["gate_north", "gate_south"],
           "musicState": "War",
           "maxSimultaneousActive": 140,
           "nextWaveAliveRatioThreshold": 0.25,
           "waves": [
             { "spawns": [{ "archetype": "anubis_swarmer", "zone": "alcove_east", "count": 24, "interval": 0.15 }] },
             { "spawns": [
                 { "archetype": "solar_caster", "zone": "terrace_upper", "count": 10, "interval": 0.25 },
                 { "archetype": "overload_zealot", "zone": "dune_west", "count": 8, "interval": 0.40 },
                 { "archetype": "bronze_minotaur", "zone": "temple_main_door", "count": 2, "interval": 0.80 }
               ],
               "activateRestockPedestals": ["ammo_depot_center"]
             }
           ]
         }
       ]
     }
     ```
   - `<LevelName>.hal_flow.bin` — Pre-baked 2.5D flow-field topology grid.
3. **Player Save & Settings (`<UserSaveDir>/HumorlessHal/`):**
   - `settings.json` — Graphics preset, resolution, VSync, FOV, DLSS/Hybrid-RT toggles, audio bus volumes, KBM/Gamepad bindings, accessibility sliders, language (`en` / `fr`).
   - `profile.json` — Unlocked episode levels, per-level best score / par time / max secrets / highest difficulty badge, unlocked H.A.L.-TAC Dossier entries, Survival Mode leaderboards, and active level arena-checkpoint state.

---

## 8. Performance Budgets & Profiling Instrumentation

### 8.1 Target Frame Budget (`16.67 ms` = 60 FPS Floor; `< 8.33 ms` = 120 FPS Target on Mid-Range Discrete GPU)
**Reference Baseline Hardware:**
- *Tier-1 Target (1080p–1440p High, 60–120+ FPS @ 200 enemies):* Desktop discrete GPU supporting Vulkan 1.3 (e.g., RTX 3060 / RX 6600 XT / Intel Arc A750) or Apple Silicon M2 Pro/Max (Metal 3.2+).
- *Minimum Playable Spec (1080p Medium / Raster-Only, 60 FPS @ 120+ enemies):* GTX 1660 / RX 5600 / Apple M1 / Steam Deck-class APU.

| Subsystem | CPU Budget (`@ 200 Active Enemies`) | GPU Budget (`1080p High Raster`) | Key Optimization Guarantee |
|---|---|---|---|
| **Player + Jolt Physics Queries** | `≤ 0.80 ms` | — | Only 1 `CharacterVirtual`; enemies use query-only kinematic hitboxes without enemy-enemy Jolt pairs. |
| **Spatial Grid + Flow Field + AI FSM** | `≤ 1.20 ms` | — | Flat counting-sort grid + 15 Hz single-source flow field (`< 0.15 ms`) + O(1) FSM evaluation. |
| **Projectiles, Damage & Spawning** | `≤ 0.50 ms` | — | Object/handle pooling, max `16` enemy spawns per tick, zero mid-combat asset disk I/O (all level archetypes prewarmed at load!). |
| **Skeletal Animation + Transform Sync** | `≤ 2.20 ms` | `≤ 0.80 ms` (Compute Skinning) | Distance + frustum 60/30/15 Hz animation LOD; off-screen skinning skipped in raster mode. |
| **Render Extract + Frustum Culling** | `≤ 0.80 ms` | — | Plane-AABB SIMD frustum culling + dirty delta upload to `GpuScene` ring buffers. |
| **Deferred G-Buffer + Lighting + Sky** | `≤ 0.60 ms` (record) | `≤ 5.50 ms` | `1.5k–4k` tris/enemy (`≤ 800k` dynamic enemy tris + `≤ 500k` visible temple tris). |
| **VFX Particles, Decals & Post/UI** | `≤ 0.40 ms` | `≤ 1.80 ms` | Instanced GPU billboards, ring-buffered decals (`max 256`), `3.5 s` gib auto-fade. |
| **Optional Hybrid RT + NRD / DLSS** | `≤ 0.40 ms` | `≤ 4.50 ms` (Opt-in) | Rigid/capsule proxy BLAS for moving horde; full posed BLAS reserved for Photo Mode. |
| **Total Frame Budget** | **`≤ 6.90 ms` CPU** | **`≤ 8.10 ms` Raster (`≤ 12.6 ms` RT)** | Leaves generous headroom below **`16.67 ms`** (`99th-percentile`) to absorb peak explosive waves. |

### 8.2 Built-In Telemetry & Automated Verification
- **Horde Profiler Overlay (`F3` in `HAL_DEV`):** Live rolling 1,000-frame p50 / p95 / p99 CPU & GPU pass timings (`RenderGraph::CollectTimestamps`), active enemy/projectile/gib/voice counts, and visual debug toggles (Flow-Field arrows, Spatial Grid occupancy, Jolt colliders, Spawn triggers).
- **Deterministic CLI Benchmark (`HumorlessHal --horde-bench 200 --frames 1800`):** Runs an automated 30-second 200-enemy combat stress scenario (both headless simulation-only and full GPU rendered) and emits a machine-readable JSON performance report (`p50_ms`, `p99_ms`, `max_spike_ms`, `zero_alloc_violations`) for regression gating in CI/CTest.

---

## 9. Build Modes: `HAL_DEV` vs `HAL_SHIPPING`

| Capability | `HAL_DEV` (`-DHAL_SHIPPING=OFF`, Default in Dev) | `HAL_SHIPPING` (`-DHAL_SHIPPING=ON`, itch.io Package) |
|---|---|---|
| **In-Game Level Editor (`F1`) & Gizmos** | Enabled (`HalLevelEditor` + `Framework::SceneEditor`) | Compiled out (`#if !HAL_SHIPPING`) |
| **Horde Profiler (`F3`) & JSON Hot-Reload (`F5`)** | Enabled | Disabled (clean optional minimal FPS counter toggle in Options only) |
| **Shader Loading** | Cached SPIR-V/Metal + live `.slang` recompile | **100% Precompiled Shader Pack** (zero `VULKAN_SDK` / `slang` compiler needed) |
| **Window & Crash Polish** | Console attached, validation flags optional | Clean windowed/borderless-fullscreen boot, custom app icon, friendly GPU/driver check dialog on non-Vulkan-1.3 hardware |
