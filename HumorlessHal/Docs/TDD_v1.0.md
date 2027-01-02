# HUMORLESS HAL — Technical Design Document (TDD v1.0)

**Status:** Locked RTRT Reusable Engine, Editor & Gameplay Architecture Specification (supersedes `Humorless_Hal_TDD_v0.1.pdf`)  
**Architectural Doctrine:** **Engine-First Foundation.** Every technical capability, runtime subsystem, debug overlay, and authoring editor that could benefit another 3D game is built, tested, and integrated directly into **`RTRTCore` (`Engine/`)** and **`RTRTFramework` (`Framework/`)** *before* game production begins. `HumorlessHal/` is a lean gameplay & content layer sitting cleanly atop a reusable C++20 game engine.  
**Performance Mandate:** ≥ **60 FPS (`≤ 16.67 ms/frame` 99th-percentile)** with **100+ active enemies** (Initial Gate) and **200–250+ active enemies** (Scalability Target) on Windows x64 (Vulkan 1.3) & macOS Apple Silicon (Metal 3.2+).  
**Companion Documents:** `GDD_v1.0.md` • `ROADMAP_AND_PRODUCTION.md`

---

## 1. Engine-First Layering & Architectural Boundaries

Having audited `Engine/`, `Framework/`, `Apps/RenderLab/`, and `Games/FpsGame/`, RTRT is structured into **three strict layers** with zero upward dependencies and zero third-party header leakage (`volk`, `VMA`, `slang`, `Jolt`, `OIDN`) into public `include/` headers:

```mermaid
flowchart TD
  subgraph Game["Layer 3: HumorlessHal/ (Pure Gameplay Rules & Content)"]
    HalApp["HumorlessHalApp (IApplication)"]
    HalSys["Hal Gameplay Systems: Player rules, 6 Weapons, 5 Enemy FSMs + Boss, Wave Scripts, H.A.L.-TAC UI"]
  end
  subgraph FW["Layer 2: Framework/ (RTRTFramework — Reusable App Host, Audio, Input & Editor Suite)"]
    AppHost["AppHost + Shipping/Dev Lifecycle + SaveProfile + InputActionMap"]
    Editors["Reusable Editor Suite: Map/Greybox Editor + Undo/Redo + PIE, Particle Editor, Animation/Socket Editor, Frame Profiler"]
    Audio["AudioEngine: Priority Voice Limiter + 3D Spatial + Dual-Deck Music Crossfader"]
  end
  subgraph Core["Layer 1: Engine/ (RTRTCore — Reusable Headless & GPU Game Engine)"]
    ECS["World::EntityWorld + Extensible SparseSet Hooks + Prefabs + Anim Crossfade/Sockets/Events"]
    Greybox["Assets::GreyboxPrimitives (Boxes, Stairs, Ramps, Arches, Pillars + Metric Grid Material)"]
    Phys["Physics::PhysicsWorld (Jolt v5.2.0 PIMPL: CharacterVirtual, MeshShape, Layers, Sweeps, Overlaps)"]
    Nav["AI::SpatialHashGrid + AI::FlowField2D (2.5D Walkable Baker & Multi-Goal Dijkstra Solver)"]
    Rend["Render: DeferredPipeline, Frustum Culling, GPU ParticlePass, DecalPass, DebugDrawPass, Proxy BLAS, Precompiled ShaderPack"]
  end
  Game --> FW
  Game --> Core
  FW --> Core
```

### 1.1 Golden Rule of Reusability ("Does This Belong in RTRT Core/Framework?")
Before writing any class in `HumorlessHal/Source/`, apply this test:
- *Could a third-person action game, tactical RPG, stealth game, or vehicle shooter built on RTRT use this?*
  - **YES → Put it in `RTRTCore` or `RTRTFramework` with unit tests in `Tests/Unit/`:** Character controllers, static mesh colliders, sphere sweeps/overlaps, 2D/3D spatial hash grids, 2.5D flow-field pathfinding, greybox parametric geometry builders, skeletal animation blending/sockets/events, GPU particle emitters, projected decals, 3D debug wireframe drawing, offline shader packs, input action remapping, audio voice prioritization, music crossfading, and **all visual authoring editors** (Map/Greybox, Particle, Animation, Profiler).
  - **NO → Put it in `HumorlessHal/Source/`:** Hal's `10.5 m/s` Serious-style velocity tuning, `66%` armor overcharge math, the 6 specific weapons, the 5 monster FSM behaviors & Sanctum Titan boss phases, wave-overlap encounter scripts, H.A.L.-TAC Codex UI, and End-of-Level Tally screens.
- **`Games/FpsGame` Isolation:** `Games/FpsGame` (which uses the legacy `RTRT::Scene` + `VulkanLegacyRenderer` bridge) remains untouched so existing regression benchmarks continue passing.

---

## 2. Phase 0 Specification: Reusable `RTRTCore` (`Engine/`) Foundations

All items in Sections 2 and 3 must be implemented and verified by automated unit/integration tests **before** Humorless Hal gameplay production starts.

### 2.1 `RTRT::World` — Extensible ECS Lifecycle, Animation State/Sockets & World Snapshots
1. **Companion Component Pool Hooks (`Engine/include/RTRT/World/EntityWorld.h`):**
   - Add `RegisterDestroyListener( DestroyCallback )` (or type-erased `IComponentPool` attachment) so game modules storing `Core::SparseSet<T, Core::EntityTag>` pools automatically purge entries whenever `EntityWorld::DestroyEntity` or `Clear()` runs.
   - Add **World Snapshot / Clone (`World::Serializer::SerializeToMemory` / `DeserializeFromMemory`)** to power zero-disk-churn **Play-In-Editor (PIE)** enter/exit!
   - Add fixed-tick transform interpolation (`float iAlpha` in `Render::Extractor::Extract`) while preserving rendered `_PrevWorldMatrix` for motion vectors (NRD & DLSS).
2. **Skeletal Animation Blending, Bone Sockets & Events (`World::AnimatorComponent` + `Assets::AnimationMeta`):**
   - **Crossfading:** Extend `AnimatorComponent` with `_PrevClip`, `_PrevTime`, `_BlendDuration`, `_BlendElapsed`, `_Loop`, and `_Finished` flag for smooth bone-TRS blending (`Idle` ↔ `Run` → `Attack` → `Death`) without popping.
   - **Named Bone Sockets (`Assets::SkeletonSocket`):** Define named local TRS attachments parented to skeleton joints (e.g., `Muzzle`, `RightHand`, `ChestWeakpoint`, `HeadEye`), queryable in world space via `EntityWorld::GetSocketWorldMatrix( iEntity, "Muzzle" )`.
   - **Normalized Animation Events (`Assets::AnimEvent`):** Timestamped string/ID triggers (`t in [0, 1]`, e.g., `"Footstep"`, `"SpawnMuzzleVfx"`) collected into a per-frame event buffer during `UpdateAnimations` (strictly for presentation/audio cues; gameplay hit timing stays authoritative in fixed-step systems).
   - **Distance & Frustum Animation LOD:** Built-in `60 Hz` (`< 25 m`), `30 Hz` (`25–55 m`), and `15 Hz` (`> 55 m` or off-frustum) pose evaluation buckets; off-screen GPU compute skinning is skipped automatically when Hybrid RT is off.
3. **Engine-Native VFX Components (`World::Components.h`):**
   - `ParticleEmitterComponent`: References a `Core::VfxAssetHandle` (`.vfx.json` preset), active/looping state, spawn accumulator, and world velocity inheritance.
   - `DecalComponent` / `Render::DecalSystem`: Ring-buffered (`max N`, zero dynamic allocation) oriented box/quad surface decals (bullet impacts, scorch craters, blood splashes).

### 2.2 `RTRT::Assets::GreyboxPrimitives` — Procedural Blockout & Metric Grid Generator
New header `Engine/include/RTRT/Assets/GreyboxPrimitives.h`:
- Generates clean, manifold, tangent-equipped `Assets::Mesh` primitives with **world-space metric UV projection (`1 UV tile = 1.0 m x 1.0 m`)** so resizing or scaling a blockout brush never stretches checkerboard grid lines:
  - `MakeGreyboxBox( iSize )`
  - `MakeGreyboxRamp( iWidth, iHeight, iLength )`
  - `MakeGreyboxStairs( iWidth, iTotalHeight, iTotalLength, iStepCount )`
  - `MakeGreyboxCylinder( iRadius, iHeight, iSides )`
  - `MakeGreyboxArch( iWidth, iHeight, iDepth, iArchRadius )`
- `MakeMetricGridMaterial( ioRegistry, iBaseColor, iSubGridSize = 1.0f, iMajorGridSize = 5.0f )`: Procedurally generates crisp mipmapped checker/grid PBR albedo + roughness textures in memory (zero external image files required to build entire greybox levels!).

### 2.3 `RTRT::Physics::PhysicsWorld` — Complete Jolt v5.2.0 Game Physics API (PIMPL)
Extend `Engine/include/RTRT/Physics/{PhysicsComponents.h, PhysicsWorld.h}` (keeping `<Jolt/...>` strictly inside `PhysicsWorld.cpp`):
1. **Configurable 16-Bit Collision Layers & Masks (`CollisionLayerMask`):**
   - Engine presets: `StaticWorld`, `Character`, `KinematicHitbox` (query-only: **zero broadphase pairs against other `KinematicHitbox` bodies**, enabling 300 hitboxes with zero O(N²) Jolt contact overhead!), `DynamicProp`, `Projectile`, `TriggerVolume`, `Debris`.
2. **Additional Collider Shapes:**
   - `ShapeType::StaticMesh` (`JPH::MeshShape` built directly from `Assets::Mesh` triangles for modular `.glb` and `GreyboxStairs`/`GreyboxArch` geometry).
   - `ShapeType::ConvexHull` (`JPH::ConvexHullShape` for fast dynamic debris/props).
3. **Virtual Character Controller (`CharacterId` wrapping `JPH::CharacterVirtual`):**
   - Full stair step-up, step-down ground sticking, max walkable slope angle clamping, wall sliding, ceiling collision, supporting-body velocity inheritance (moving platforms/gates), and crouch shape switching (`SetCharacterHeight`).
4. **Spatial & Swept Queries:**
   - `Raycast` (closest hit) & `RaycastAll` (piercing beams like Laser Repeater), filtered by `CollisionLayerMask` + ignored `EntityHandle`.
   - `SweepSphere` & `SweepCapsule` (thick projectiles, charge collision checks).
   - `OverlapSphere` & `OverlapBox` (explosion radii, trigger volumes, pickup collection).
5. **Debug Geometry Extraction:**
   - `CollectDebugLines( DebugLineBuffer & ioLines, iFilterFlags )` emitting collider wireframes for `Render::DebugDrawPass`.

### 2.4 `RTRT::AI` — Reusable Horde Spatial Grid & 2.5D Flow-Field Navigation
New engine subsystem `Engine/include/RTRT/AI/{SpatialHashGrid.h, FlowField2D.h}`:
1. **`RTRT::AI::SpatialHashGrid`:**
   - Zero-allocation flat counting-sort 2D/2.5D uniform grid (`Rebuild( span<SpatialAgent> )` in `O(N)`).
   - Provides `QueryRadius( iPos, iRadius, oNeighbors )` and `ComputeSeparationVector( iAgentIdx, iSeparationWeight )` — usable by *any* crowd, boid, RTS, or horde game in RTRT.
2. **`RTRT::AI::FlowField2D`:**
   - **Offline / Editor Baker (`BakeFromPhysicsWorld`):** Samples `PhysicsWorld` over an arena AABB at configurable cell size (default `1.0 m`), recording walkable floor height `h`, wall-clearance penalty cost, ramp/stair connectivity (`|Δh| <= iMaxStepHeight`), and one-way ledge drop-offs (`Δh < -iMaxStepHeight` when drop height is safe). Serializes cleanly to binary `.rtrt_flow` or JSON.
   - **Runtime Solver (`SolveToTargets( span<Vec3> iGoalPositions )`):** Multi-source bounded BFS/Dijkstra computing smooth 8-way gradient flow vectors across `25,600` cells (`160 m x 160 m`) in **`< 0.15 ms` on a single CPU core**, giving 300+ agents `O(1)` obstacle- and stair-aware navigation.

### 2.5 `RTRT::Render` & `RTRT::Gpu` — Culling, Geometry Mesh LOD, GPU VFX, 3D DebugDraw & Precompiled Shaders
1. **CPU SIMD Frustum Culling (`DeferredPipeline`):** Plane-AABB visibility test skipping off-screen `Deferred_GBuffer` draws while keeping shadow/RT geometry valid.
2. **Geometry Mesh LOD (`World::LodGroupComponent`) & QEM Auto-Simplifier (`Assets::MeshSimplifier`):**
   - `LodGroupComponent` (`LOD0..LOD3` + optional `_MaxDrawDistance`) evaluated with `±10%` distance hysteresis in `EntityWorld::UpdateLodGroups`, marking renderables dirty strictly on LOD transitions and dynamically growing `GpuScene` skinned vertex slices when enemies charge from `LOD2` up to `LOD0`.
   - Built-in Quadric Error Metric edge-collapse simplifier (`Assets::MeshSimplifier`) preserving UV seams, normals, and 4-bone skeletal `(Joints, Weights)` under canonical `lod://<BaseMeshKey>?ratio=<r>` URIs so single-LOD asset-store `.glb` characters and props get automatic `LOD1 (50%)` / `LOD2 (20%)` chains without manual Blender re-rigging.
3. **GPU Instanced `ParticlePass` & `DecalPass` (`Shaders/Slang/Deferred/{Particles,Decals}.slang`):**
   - Batched instanced billboard/mesh particles (soft-depth faded against `GBufferDepth`, additive & premultiplied alpha modes, flipbook UV animation, HDR emission).
   - Ring-buffered projected box/quad decals applied before transparent forward pass.
4. **3D `DebugDrawPass` (`Engine/include/RTRT/Render/DebugDrawPass.h`):**
   - Immediate-mode C++ API (`DrawLine`, `DrawWireBox`, `DrawWireSphere`, `DrawWireCapsule`, `DrawArrow`, `DrawGrid`, `AddWorldLabel`) batched into a single dynamic vertex upload + Slang line pass (depth-tested + xray-overlay modes). Compiled/active in Dev/Editor builds, zero-cost no-op in Shipping builds.
5. **Hybrid-RT Dynamic Crowd Proxy BLAS (`GpuAccelStruct`):** Allows hundreds of animated entities to use fast rigid/capsule proxy BLAS instances via `UpdateTlas` during real-time 60+ FPS Hybrid RT gameplay, switching to full posed-mesh BLAS automatically when frozen in Path-Traced Photo Mode.
6. **Offline Precompiled Shader Pack (`Gpu::ShaderPack`) & Asset Archive (`Assets::PakArchive`):**
   - Build-time CLI tool (`RTRTShaderPacker`) precompiles all engine `.slang` entry points & specializations (`HwRayQuery` + `ComputeBvh` for Vulkan SPIR-V 1.6; Metal MSL/metallib on macOS) into a single versioned binary archive (`Shaders.rtrtpack`), eliminating `VULKAN_SDK` / `slang.dll` runtime dependencies on player PCs and dropping cold-boot pipeline creation under `250 ms`.
   - `RTRT::Assets::PakArchive` (`RTRTPakBuilder` + virtual filesystem reader in `RTRTCore`): packs shipped `.glb`, texture, audio, and level files into a single read-only `Assets.rtrtpak` container when `RTRT_SHIPPING=ON` — required by standard Asset Store EULAs (Fab, Unity Asset Store, Ovani, etc.) so store-bought assets are not redistributed as loose raw files in a ZIP.

---

## 3. Phase 0 Specification: Reusable Editors & Services in `RTRTFramework`

To make authoring maps, greybox arenas, VFX, and character rigs fast and visual, `RTRTFramework` (`Framework/include/RTRT/Framework/Editor/`) is expanded into a complete **Reusable Engine Editor Suite** (accessible in `RenderLab` and via `F1` in any RTRT game built with `RTRT_SHIPPING=OFF`):

### 3.1 Map & Greybox Blockout Editor (`Framework::SceneEditor` Upgrade)
- **Undo / Redo Command Stack (`EditorCommandHistory`):** Full `Ctrl+Z` / `Ctrl+Y` transaction support for transform gizmos, entity creation/deletion, property edits, and greybox brush resizing.
- **Greybox Blockout Palette:** One-click placement and interactive 3D face/handle resizing of `GreyboxPrimitives` (Box, Stairs, Ramp, Cylinder, Arch) with automatic `1 m` grid snapping, color-tag presets, and auto-synced Jolt `StaticMesh` / `Box` colliders.
- **Mesh LOD Chain Generator & Inspector:** 1-click `Assets::MeshSimplifier` QEM `LOD1 (50%)` / `LOD2 (20%)` generation on static or skinned entities, distance-threshold sliders, per-level triangle counts, and forced `LOD0..LOD3` viewport preview.
- **Prefab & Modular Kit Browser:** Thumbnail/tree browser for `.glb` kits and `.prefab.json` assets with surface-normal & grid-snapped stamping (`Ctrl+D` duplicate, multi-entity box/click selection).
- **Extensible Custom Component Inspector (`RegisterCustomInspector`):** Allows `HumorlessHal` (or any game) to plug ImGui inspector drawers and 3D `DebugDrawPass` gizmos for game-specific components (Spawn Zones, Sliding Arena Gates, Trigger Volumes, Wave Scripts, Bait Pickups) directly into `SceneEditor` without coupling `RTRTFramework` to Hal!
- **Flow-Field Baker & Visualizer Panel:** Configure arena bounds & step height, click **"Bake Flow Field"**, and preview walkable cells, drop-off ledges, and live flow arrows toward the cursor in 3D.
- **Play-In-Editor (PIE) Toolbar (`F5` Play / `Shift+F5` Stop / `F6` Possess/Eject Free-Cam):** Snapshots `EntityWorld` + game state in memory, drops the player directly at the camera or spawn marker for instant combat testing, and restores the exact pre-play editor state on Stop!

### 3.2 Particle & VFX Editor (`Framework::ParticleEditorPanel`)
- Live WYSIWYG authoring panel for `.vfx.json` assets:
  - Emitter shape (Point, Sphere, Cone, Box), continuous rate vs one-shot burst count (muzzle flash, rocket explosion, blood/gib burst, emerald plasma trail).
  - Lifetime, speed, gravity, drag, rotation, size-over-life curve, HDR color/alpha-over-life gradient, blend mode, and texture/flipbook picker.
  - Dedicated preview pedestal / looping Auto-Burst button + instant hot-reload across active emitters in the scene.

### 3.3 Skeletal Animation, Socket & Event Editor (`Framework::AnimationEditorPanel`)
- Dedicated character/weapon rig inspector for `.glb` assets:
  - Clip list, play/pause/speed, frame-accurate timeline scrubber, and **A → B Clip Crossfade Previewer** to tune blend durations visually.
  - **Interactive Bone Socket Authoring:** Pick any skeleton joint, attach a named socket (`Muzzle`, `ProjectileOrigin`, `WeakpointCore`), adjust local offset/rotation with `ImGuizmo`, and test-spawn a preview VFX/mesh on the socket.
  - **Timeline Event Markers:** Place normalized-time markers (`Footstep_L`, `AttackRelease`, `RoarCue`) along clips and save cleanly to `<ModelName>.animmeta.json` (so re-exporting `.glb` from Blender never overwrites socket/event metadata!).

### 3.4 Runtime Debug & Telemetry Suite (`Framework::DebugTelemetryUI`)
- Toggleable overlay (`F3` in Dev builds):
  - **Rolling 1,000-Frame Profiler:** CPU system breakdown + GPU `RenderGraph` pass timestamps (`p50`, `p95`, `p99`, max spike graph).
  - **3D Debug Visualization Toggles:** Jolt Physics colliders, `CharacterVirtual` ground/step contacts, Raycast/Explosion history trails (`2 s` persistence), `FlowField2D` vectors, `SpatialHashGrid` heatmaps, Enemy FSM state/HP floating labels, and active 3D Audio emitter spheres.
  - **Entity & Resource Watchdog:** Live entity count, deferred-destroy queue size, particle/decal pool occupancy, and active `AudioEngine` voice budget bars.

### 3.5 Reusable Runtime Services in `RTRTFramework`
1. **`AudioEngine` Priority Voice Budgets & Music Crossfader:** Per-category max voice caps, priority culling, pitch randomization, 3D attenuation curves, and seamless dual-deck `Peace` ↔ `War` ↔ `Sting` streaming crossfades.
2. **`Framework::InputActionMap`:** Rebindable logical actions & axes binding simultaneously to Keyboard, Mouse (including `GLFW_RAW_MOUSE_MOTION`), and Gamepad with deadzone/curve processing and JSON persistence.
3. **Strict `PRIVATE` Third-Party Isolation & `RTRT_SHIPPING` Hygiene:**
   - Keep `RTRTFramework` unified (preserving networking as a built-in engine service while Release dead-stripping drops unused net code from single-player binaries), tighten `enet`, `miniupnpc`, `miniaudio`, and `nativefiledialog` from `PUBLIC` to `PRIVATE` in `Framework/CMakeLists.txt`, and expose clean public headers under `Framework/include/RTRT/Framework/{Net,Audio,Input}/` (with backward-compatible forwarding headers in `Framework/src/`).
   - Guard `EditorWorkspace`, `DebugDrawPass`, and `nativefiledialog` behind `#if !defined(RTRT_SHIPPING)` in shipping executables so end-user binaries contain zero OS file-dialog or editor attack surface.

---

## 4. Layer 3 Specification: `HumorlessHal/` Gameplay Module

Because Layer 1 (`RTRTCore`) and Layer 2 (`RTRTFramework`) provide all engine mechanics and editors, `HumorlessHal/` stays remarkably clean, focused, and testable:

### 4.1 Directory Layout
```text
HumorlessHal/
├── CMakeLists.txt                     # HumorlessHalCore (STATIC) + HumorlessHal (.exe / .app)
├── Docs/                              # GDD_v1.0.md, TDD_v1.0.md, ROADMAP_AND_PRODUCTION.md
├── Assets/                            # Cleanroom runtime assets + CREDITS_LICENSES.json (ZERO legacy RTRT/Assets imports!)
│   ├── Greybox/                       # Greybox_01_MovementGym, Greybox_02_FiringRange, Greybox_03_ArenaCrucible
│   ├── Characters/                    # Production .glb rigs + .animmeta.json sidecars
│   ├── Weapons/                       # 6 view-weapon & pickup .glb rigs + .animmeta.json
│   ├── Environments/                  # Modular Sandstone, Oasis, Catacomb, Sanctum .glb kits
│   ├── Vfx/                           # .vfx.json particle presets + flipbook/decal textures
│   ├── Audio/                         # Sfx/ & Music/ (verified redistributable licenses)
│   ├── Levels/                        # Episode_01..04 & Survival_01..03 (.world.json + .hal_level.json + .rtrt_flow)
│   └── UI/                            # Custom vector HUD/menu icons, fonts, H.A.L.-TAC illustrations
├── Config/                            # GameplayConfig.json, Weapons.json, Enemies.json, Pickups.json, AudioBank.json, Locales/{EN,FR}.json
├── Source/
│   ├── Core/                          # HalTypes.h, HalConfig.h, HalWorld.h (SparseSet pools), HalEvents.h
│   ├── App/                           # main.cpp, HumorlessHalApp.{h,cpp}
│   ├── Player/                        # HalPlayerController.{h,cpp}, HalViewWeaponRig.{h,cpp}
│   ├── Combat/                        # HalWeaponSystem.{h,cpp}, HalProjectileSystem.{h,cpp}, HalDamageSystem.{h,cpp}, HalPickupSystem.{h,cpp}
│   ├── Enemies/                       # HalEnemySystem.{h,cpp}, HalBossSystem.{h,cpp}
│   ├── Encounters/                    # HalWaveDirector.{h,cpp}, HalArenaGateSystem.{h,cpp}, HalLevelManager.{h,cpp}, HalSaveData.{h,cpp}
│   ├── Presentation/                  # HalAudioDirector.{h,cpp}, HalCombatFeedback.{h,cpp}, HalPhotoMode.{h,cpp}
│   ├── UI/                            # HalHud.{h,cpp}, HalMenus.{h,cpp}, HalTacCodexUI.{h,cpp}, HalTallyScreen.{h,cpp}
│   └── Editor/                        # (#if !RTRT_SHIPPING) HalEditorInspectors.{h,cpp} — plugs Hal component gizmos/UI into Framework::SceneEditor
└── Tests/
    ├── HalUnitMain.cpp                # Headless gameplay & license/locale audit tests (<1 s)
    └── HalHordeBenchmark.cpp          # 100/200/300-enemy deterministic CPU & GPU stress benchmark
```

### 4.2 `HalWorld` ECS Gameplay Components (`Core::SparseSet<T, Core::EntityTag>`)
| Component Pool | Purpose |
|---|---|
| `HalPlayerComponent` | Serious movement state (`10.5 m/s` omnidirectional, jump buffer `0.12 s`, coyote `0.10 s`), `Physics::CharacterId`. |
| `HalVitalityComponent` | `100/200` Overcharge Health & Armor, `0.66f` flat absorption, team mask, stagger threshold, overkill gib threshold (`-35%` MaxHP). |
| `HalWeaponInventoryComponent` | Unlocked weapon bitmask, Dual-Pistol flag, active/pending slot (`0.18 s` swap), direct-reserve `AmmoPools[5]`, minigun spinup timer. |
| `HalEnemyComponent` | Archetype ID, FSM state (`SpawnIn`, `Idle`, `Approach`, `Windup`, `Attack`, `Charge`, `Stunned`, `Dead`), timers, `Physics::BodyId` (`KinematicHitbox`). |
| `HalFlyingComponent` | Cruise altitude (`8–18 m`), orbit phase, swoop vector for Winged Sand-Gargoyles. |
| `HalBossComponent` | Sanctum Titan phase (`1..3`), left/right shoulder pylon HP, exposed chest core state, pattern state machine. |
| `HalProjectileComponent` | Owner, team, velocity, gravity scale, bounce count/max, sweep radius, direct/splash damage, splash radius, lifetime. |
| `HalPickupComponent` | Pickup definition ID, hover bob phase, optional bait-trap encounter trigger ID. |
| `HalArenaGateComponent` | Open/closed local positions, lock state, `Physics::BodyId` kinematic blocker. |
| `HalSecretZoneComponent` | Secret index, discovered flag, optional explosive-breakable wall link. |

### 4.3 Deterministic `1/60 s` Fixed-Step Execution Order (`OnFixedUpdate`)
1. `EntityWorld::SnapshotPreviousTransforms()`
2. `InputActionMap::CommitFixedTick()`
3. `HalPlayerController::Tick()` → `PhysicsWorld::MoveCharacter()`
4. `HalArenaGateSystem::Tick()` & `HalWaveDirector::Tick()` (`≤ 25%` alive wave-overlap rule; throttled `≤ 16` enemy spawns/tick)
5. `AI::SpatialHashGrid::Rebuild()` & `AI::FlowField2D::SolveToTargets({ playerPos })` (`15 Hz` cadence)
6. `HalEnemySystem::Tick()` & `HalBossSystem::Tick()` (FSM + flow vector + separation + kinematic hitbox sync)
7. `HalWeaponSystem::Tick()` & `HalProjectileSystem::Tick()` (`Raycast` / `RaycastAll` / `SweepSphere`)
8. `HalDamageSystem::Tick()` (`OverlapSphere` + LOS check, `66%` armor split, stagger, death, **Overkill Gibs** via `ParticleSystem` + short-lived gib chunks)
9. `HalPickupSystem::Tick()`
10. `HalWorld::FlushDeferredDestroys()`

### 4.4 Level authoring and runtime (M6.2)

The first playable builds the Colonnade and bakes navigation at startup in `Source/Levels/HalColonnade.cpp`. This temporary implementation provides the gameplay baseline for migration. The following design applies to campaign and Survival levels planned under [M6.2](ROADMAP_AND_PRODUCTION.md).

**M6.2a — Shared level runtime.** Each level under `Assets/Levels/` uses three files with a common base name.

| File | Contents | Runtime responsibility |
|---|---|---|
| `.world.json` | Geometry, materials, lighting, colliders and entity transforms | Load the scene through `RTRT::World::Serializer`. |
| `.hal_level.json` | Player and enemy spawns, trigger volumes, encounters, waves, gates, pickups, weapon unlocks, secrets, checkpoints and objectives | Bind gameplay definitions to scene entities and drive progression through shared Hal systems. |
| `.rtrt_flow` | Walkable cells and connectivity baked from collision geometry | Load the navigation grid and solve toward moving targets during play. |

Use stable identifiers for links between gameplay definitions and scene entities. Validate references before starting play and report the level and offending identifier on failure. Keep mutable run state, including cleared encounters and checkpoint snapshots, separate from authored data. A second level using existing mechanics must run without adding a level-specific C++ class or branching on its name.

**M6.2b — Editor workflow.** Use the scene editor extensions in §3.1 for Hal-specific inspectors and viewport gizmos. Designers place entities, link triggers to encounters and gates, configure waves and rewards, and save both JSON files. Rebuild the navigation asset after collision changes. Verify that reopening the level preserves links and that stopping Play-In-Editor restores the scene and gameplay state.

**M6.2c–d — Migration and production.** Compare the authored Colonnade against the roadmap's prototype baseline before retiring the builder. Keep the command-line and menu entry points on the same loader. Use the editor for subsequent layout, lighting and encounter changes, then playtest the complete level for navigation, difficulty and duration.

---

### 4.5 Cross-platform rendering and graphics presets (M6.1b)

**Planned behavior.** Target Windows x64 with Vulkan 1.3 and Apple Silicon macOS with native Metal 3.2+. Keep deferred PBR, atmospheric sky, tone mapping, material detail and first-person fill lighting across all tiers. Use the lighting in commit `703fb93` as the Ultra visual reference.

| Preset | Sun shadows | Diffuse GI samples per pixel | RT reflections | SVGF denoising |
|---|---|---:|---|---|
| Low | Raster shadow maps | Off | Off | Off |
| Medium | Ray traced | Off | Off | Off |
| High | Ray traced | 1 | On | On |
| Ultra | Ray traced | 2 | On | On |

**M6.1b.1 — Measurement.** Report actual framebuffer and internal pixels separately from logical window size. Keep HUD and presentation at output resolution. Use the host RenderGraph timings for the previous frame. Exclude warmup, spawning and frames outside the requested population from horde percentiles. Report sample counts and identify empty runs. Compare the same camera and workload with VSync off.

**M6.1b.2 — Hybrid rendering.** Preserve Windows Ultra at native resolution with its existing AA selection, two diffuse samples, reflections, temporal and four spatial filter passes. High retains one full-resolution sample. Medium uses deterministic RT sun visibility, environment diffuse and specular lighting, material AO and first-person fill. Use Medium on the base Apple M4 with a 1920×1080 internal ceiling and AA off for headroom. Offer faster FXAA separately. Persist manual graphics choices per user, apply command-line overrides for one run and invalidate temporal history when switching. Include hardware and compute variants in Metal packs and cross-compilation tests.

**M6.1b.3 — Raster sun shadows.** Low samples two orthographic D32 maps for the directional light at index zero. Both use a 9.375 cm texel footprint, normal and depth bias, four filtered depth comparisons per map and a fade over the outer 10% of the projected radius. The lighting pass applies the darker visibility to direct sunlight only. Sky lighting and material AO remain active. Opaque casters use their rendered geometry. The depth pass skips hidden instances, non-casters and objects excluded by ray mask bit zero, including first-person rigs. Alpha cutouts are treated as solid silhouettes.

- `Sun_Static` covers 192 m at 2048². Its origin follows the camera in 12 m steps. Moving to a new cell, changing sun direction, changing the visible light-space caster set or transforms, updating geometry or resetting history refreshes the map.
- `Sun_Dynamic` covers 96 m at 1024² and runs after skinning each frame. Skinned actors and recently moving objects use this map. Rigid objects return to the static set after 30 still frames so fixed-step animation does not invalidate the cache between ticks. Both passes cull against the light frustum to include off-camera blockers.
- Low skips BLAS and TLAS builds, ray dispatches and GI filters. The two depth maps occupy 20 MiB. The shorter dynamic range and finite texel size trade distant shadows and contact detail for performance. Test edge fades and camera cell transitions during qualification.

**Future options.** Profile compact G-buffer formats, TLAS synchronization and instancing. Consider offline path-traced lightmaps and irradiance probes for moving characters in the M6.2 editor. Evaluate half-resolution GI and depth-aware reconstruction separately from Ultra. Consider MetalFX spatial or temporal upscaling on macOS, with capability checks and native fallback. Keep upscaling independent of lighting quality and exclude DLSS, MetalFX and dynamic resolution from native performance qualification.

**Controls.** The pause menu saves the preset, AA, per-object motion blur and render size in `graphics.json` under `%LOCALAPPDATA%/HumorlessHal` or `~/Library/Application Support/HumorlessHal`. Command-line choices override saved values for the session. Auto selects Ultra on Vulkan with native RT and Medium on the tested Apple M4 with native RT. Other Metal devices default to Low until benchmarked. Manual RT choices remain available on capable hardware. Missing native pipelines or a failed acceleration build fall back to Low without overwriting the saved preference. Explicit `--compute-bvh` allows diagnostic compute traversal. High and Ultra default to full output dimensions. Explicit DLAA and DLSS Quality control their own internal size. Medium and High FXAA estimate edge contrast in compressed luminance and apply ACES and sRGB conversion once per output pixel. Ultra retains the original display-space FXAA.

- `--preset auto|low|medium|high|ultra` and `--aa auto|off|fxaa|dlaa|dlss` select graphics options.
- `--motion-blur on|off` overrides per-object motion blur for the session on Medium, High and Ultra. The default is off.
- `--output-size WxH` requests physical framebuffer pixels. `--render-size auto|native|WxH` controls scene resolution. Verify both dimensions in `HAL_GRAPHICS`. The current scaled path samples HDR with linear filtering.
- `--gi-samples 0` selects Medium, 1 selects High and 2–8 select Ultra with the specified sample count. The last preset or sample argument wins.
- `--no-shadows`, `--no-reflections`, `--no-denoiser` and `--compute-bvh` isolate costs for diagnostics. A forced compute traversal can still incur native acceleration maintenance on capable hardware. Low skips both.

#### M6.1b.2 M4 checkpoint

Release ARM64 on MacBook Air M4, 24 GB, native Metal, VSync off. Run from the repository root.

```sh
build/Release/HumorlessHal --preset auto --aa auto --output-size 1920x1080 --render-size native --horde-bench 200 --smoke-frames 450
build/Release/HumorlessHal --preset auto --aa auto --render-size auto --map colonnade --smoke-frames 160
```

The first 20 eligible frames warm up the renderer. The horde timer requires the target count at both ends of each measured interval. Deaths shorten the sample window. GPU pass means are reported per sampled frame and exclude work outside the graph. The following times are wall-clock milliseconds in short hidden-window runs.

| Crucible, native 1920×1080 | Enemies | Samples | p50 | p95 | p99 |
|---|---:|---:|---:|---:|---:|
| Medium, AA off | 100 | 418 | 9.21 | 10.15 | 10.40 |
| Medium, AA off | 200 | 314 | 12.05 | 14.07 | 15.20 |
| Medium, AA off, repeat | 200 | 310 | 12.17 | 14.42 | 15.43 |
| Medium, AA off | 250 | 272 | 13.66 | 15.84 | 16.25 |
| Medium, fast FXAA | 200 | 304 | 12.32 | 14.58 | 15.71 |
| Low preview, no shadows | 200 | 401 | 9.49 | 11.84 | 13.76 |

With the default Retina output (1080p internal → 1440p), 200 enemies on Auto produced 301 eligible frames at 12.65 / 14.16 / 14.57 ms p50 / p95 / p99.

| Empty Colonnade | Internal → output | p50 | p95 | p99 |
|---|---|---:|---:|---:|
| Medium, AA off | 900p → 1440p | 11.80 | 13.67 | 14.74 |
| Auto, Medium, AA off | 1080p → 1440p | 14.05 | 16.49 | 17.53 |
| Medium, AA off | 1080p → 1080p | 13.17 | 15.45 | 16.94 |
| High, fast FXAA | 1080p → 1080p | 36.36 | 38.39 | 39.81 |
| Ultra, original FXAA | 1080p → 1080p | 48.99 | 50.74 | 51.31 |

The native horde runs cleared 16.67 ms p99. The Colonnade still needs headroom, especially for G-buffer geometry and overdraw. High and Ultra are visual reference modes on this GPU. Verify sustained combat, heat, other Apple chips, Windows Ultra visuals and packaged game builds in .4. Both shader targets compiled 60 variants and the Metal deferred pipeline booted from a pack without live compilation.

#### M6.1b.3 Low versus Medium

Release ARM64 on the same M4, native Metal, 1920×1080 internal and output, VSync and AA off. Repeat the Crucible run in Low, Medium, Medium, Low order. The table follows execution order and includes only intervals with exactly 200 enemies alive after warmup. The earlier unshadowed Low preview above is historical.

```sh
for preset in low medium medium low; do
  build/Release/HumorlessHal --preset "$preset" --aa off --output-size 1920x1080 --render-size native --horde-bench 200 --smoke-frames 450
done
```

| Preset | Samples | p50 ms | p95 ms | p99 ms | Median FPS |
|---|---:|---:|---:|---:|---:|
| Low | 345 | 11.07 | 13.00 | 13.58 | 90.4 |
| Medium | 315 | 11.82 | 14.49 | 15.20 | 84.6 |
| Medium | 311 | 11.96 | 14.31 | 15.48 | 83.6 |
| Low | 348 | 11.01 | 13.70 | 15.29 | 90.8 |

Both presets met the 16.67 ms p99 target. Low saved about 0.85 ms comparing the average of the two medians per preset. The isolated dynamic depth pass averaged 1.22–1.23 ms versus 1.05–1.06 ms for the RT shadow dispatch. These timings exclude acceleration maintenance outside the graph. The static map was reused throughout both measured Low intervals, so these runs do not establish the cost of frequent cache invalidations. Keep Medium as Auto on the M4 for wider shadow coverage. Low provides extra median headroom. A separate empty Colonnade Low run at the same native resolution measured 9.96 / 10.86 / 11.13 ms p50 / p95 / p99 across 140 eligible frames.

**Validation.** The Metal pixel test covers static occlusion, cache reuse, a moving blocker, removal of its old shadow and exclusion of a non-caster. The offline pipeline test boots with and without native ray-query variants. All 62 Metal and SPIR-V shader variants compiled. See M6.1b.4 below for platform coverage and sustained combat results.

#### M6.1b.4 M4 qualification

**Scope.** Base Apple M4 MacBook Air with 24 GB unified memory, ARM64 Release, native Metal, VSync off. The shipping executable was built with `RTRT_SHIPPING=ON`, `RTRT_GPU_BACKEND=METAL` and `RTRT_ENABLE_SLANG=OFF`. Its dynamic dependencies contained no Slang library. Launch from a staged directory containing `bin/HumorlessHal`, its runtime libraries, `Shaders.rtrtpack`, `Assets.rtrtpak` and the Hal assets and config tree for direct file readers. Use a separate profile directory for QA. This tests a local shipping layout. A signed macOS application bundle and clean machine deployment remain separate checks.

The first offline game launch failed while loading SunShadow. AppHost now initializes the compiler wrapper when a global shader pack is mounted, including builds without live Slang. Both the actual game launch and the offline pipeline tests are needed to cover this path.

**Timed combat.** The short benchmark fills the arena once. The timed mode keeps the original composition alive across the entire sample. For 200 enemies that means 80 Jackals, 40 Solar Casters, 40 Overload Zealots, 20 Bronze Minotaurs and 20 Sand Gargoyles. Initial spawns remain limited to 16 per tick. After combat each fixed tick the director replaces casualties by archetype using the spawn alcoves. Dead bodies can linger but do not count toward the target. Hal turns once per 12 simulated seconds and holds fire with health replenished. Movement input is zero, knockback is active and pickup ambushes are suppressed. This workload measures scripted combat.

```sh
./bin/HumorlessHal --preset auto --aa auto --output-size 1920x1080 --render-size native --horde-bench 200 --stress-seconds 900
```

Timing begins after 20 consecutive eligible frames. The stress clock measures elapsed time between frame recording callbacks, including waits and stalls, independently of the simulation delta clamp. Each minute logs its own percentiles and cumulative kills. The final percentiles come from all recorded intervals. A population mismatch after warmup aborts the run. A successful process exit indicates completion, and the p99 budget is assessed separately.

**200-enemy stress outcome — completed, performance target missed.** Auto selected Medium with native ray queries, RT sun shadows and AA off. The shipping process exited normally after 900.007 measured seconds. All 59,786 intervals had 200 live enemies at both endpoints. The minute totals reconcile with the full run. There were 1,877 kills. The game averaged 66.43 FPS, with p50 **14.44 ms**, p95 **22.22 ms** and p99 **24.64 ms**. Every minute exceeded the 16.67 ms p99 target. The last minute averaged 55.7 FPS. Enemy turnover varied sharply even at a constant population. A minute with few kills can still include many nearby enemies and effects.

| Minute | Frames | Kills in minute | p50 ms | p95 ms | p99 ms | Max ms |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 4960 | 308 | 11.74 | 18.36 | 20.06 | 25.47 |
| 2 | 4232 | 139 | 13.40 | 19.15 | 21.02 | 32.33 |
| 3 | 4263 | 135 | 13.68 | 19.87 | 21.72 | 30.74 |
| 4 | 4260 | 138 | 13.60 | 19.79 | 21.04 | 23.04 |
| 5 | 3925 | 2 | 14.23 | 21.39 | 22.65 | 24.84 |
| 6 | 4005 | 249 | 14.16 | 21.75 | 23.75 | 49.17 |
| 7 | 3752 | 1 | 15.11 | 22.01 | 23.31 | 26.04 |
| 8 | 3839 | 125 | 14.73 | 22.60 | 24.53 | 42.87 |
| 9 | 4348 | 114 | 13.27 | 22.40 | 24.90 | 44.78 |
| 10 | 3826 | 140 | 14.52 | 22.06 | 23.87 | 31.28 |
| 11 | 3542 | 3 | 15.69 | 24.20 | 25.87 | 29.01 |
| 12 | 3798 | 141 | 15.15 | 23.22 | 25.23 | 33.75 |
| 13 | 3934 | 243 | 14.81 | 24.17 | 26.60 | 60.11 |
| 14 | 3762 | 136 | 15.57 | 23.08 | 24.83 | 42.94 |
| 15 | 3340 | 3 | 17.21 | 23.67 | 24.71 | 27.99 |

**Profiling priorities.** GPU pass means per measured frame were 4.00 ms for G-buffer, 2.82 ms for lighting, 2.27 ms for decals, 1.90 ms for RT shadows and 1.14 ms for skinning. Decals ran on 55,233 frames. These averages cannot isolate the slowest frames. Log per-frame CPU, acceleration update and GPU timings together with visible actor and decal counts before attributing the p99 misses. Compare matched camera paths with decals toggled and measure a full Low run before changing Auto. The test did not log temperature or clocks, so it cannot establish thermal throttling.

**Short Crucible runs.** These single-spawn runs followed the stress test, using a 450-frame limit except for the compute diagnostic at native 1920×1080 with VSync and AA off. Measure only eligible frames before the first population drop. The short-run p99 gate is 16.67 ms at 100 enemies, with 200 and 250 reported separately.

| Preset and ray path | Live | Measured frames | p50 ms | p95 ms | p99 ms |
|---|---:|---:|---:|---:|---:|
| Auto → Medium hardware | 100 | 418 | 9.23 | 10.28 | 10.54 |
| Auto → Medium hardware | 200 | 316 | 12.03 | 14.05 | 14.79 |
| Auto → Medium hardware | 250 | 276 | 13.51 | 15.75 | 16.65 |
| Auto → Medium hardware | 250 | 275 | 13.48 | 15.81 | 17.32 |
| Auto → Medium hardware | 200 | 312 | 12.13 | 14.39 | 15.29 |
| Auto → Medium hardware | 100 | 420 | 9.12 | 10.87 | 12.49 |
| Low raster | 200 | 347 | 11.08 | 13.56 | 14.30 |
| Medium compute BVH | 200 | 139 | 14.69 | 16.27 | 16.92 |

Use the timed command above with `--smoke-frames 450` in place of `--stress-seconds 900` and vary `--horde-bench`. The final compute diagnostic used `--compute-bvh --preset medium --smoke-frames 160`. Both 100 and 200 cleared the budget twice on Auto. The 250 results straddled the threshold. In a separate 60.001 s Low combat sample, 200 enemies stayed alive across 4,641 intervals with 308 kills. Low measured 12.90 / 19.61 / 21.72 ms at p50 / p95 / p99. Medium's first minute also missed at 20.06 ms p99. Only Medium ran for 15 minutes. Keep Medium on M4 pending sustained comparisons. See the [benchmark data and GPU timings](../../BenchmarkResults/HumorlessHal_M6.1b.4_M4.json).

**Offline launch and fallback.** With the 62-variant Metal pack, the staged game restored a seeded High profile at 1280×720. A command-line override selected Low with raster shadows at 960×540 internal. Restart restored High and the preferences file remained byte-identical. With the 57-variant pack built using `--no-hw-rt`, the same High preference fell back to Low. Explicit Medium with compute BVH also launched. This simulates missing shaders on M4. M1/M2 devices and Windows Vulkan including NVIDIA Ultra still require separate testing.

**Colonnade visual check.** A temporary capture build sampled seven matching camera poses per tier at native 1080p with Auto AA, starting at (0, 1.62, 35), panning right 28.8° and returning. Camera logs matched across all tiers. The pickup animation varied with simulation time. The column shadows remained visible across all four presets and the pistol silhouette stayed clear. Low softened the pickup shadow compared with Medium. High and Ultra enabled GI, reflections, denoising and FXAA and showed darker shaded masonry. Sampled views showed no obvious long trails or large patches of GI noise. Still frames cannot rule out brief ghosting or temporal shimmer. Readback stalls exclude these captures from performance measurements.

**Regression checks.** All 18 Hal tests and nine targeted engine tests passed on M4, covering AppHost, offline and cross-backend shaders, deferred rendering, acceleration structures, hybrid RT and sky LUTs. A four-second shipping rerun verified the final population guard. Invalid durations and incompatible stress options returned nonzero.

#### M6.1b.5 Sustained combat profile on M4

**Decision.** Keep Medium as the M4 default while optimizing crowded views. The native 1080p target remains p99 ≤ 16.67 ms with 200 live enemies for 15 minutes. The qualification run above needs to shed **about 8 ms** at p99. A one-minute pass is a screening result only.

**Method.** Same M4 and offline Release package as M6.1b.4, based on `19b3b8d`. Each process restarted the rotating Crucible workload from the same spawn, sustained 200 enemies and recorded 308 kills. Every row measured 60 seconds after warmup, with GI, reflections, denoising, AA and VSync off. Output was always 1920×1080. The number of rendered frames and exact camera samples varied with throughput. Read the repeated Medium runs as a check on drift. The [profile data](../../BenchmarkResults/HumorlessHal_M4_Combat_Profile.json) includes frame counts, timings, scene counters and the test order.

```sh
./bin/HumorlessHal --horde-bench 200 --stress-seconds 60 --output-size 1920x1080 --render-size native --preset medium --aa off
```

For the supported comparisons use `--preset low`, add `--no-shadows` or change `--render-size`. The no-decal probe passed a null decal renderer to the deferred pipeline while keeping spawning, lifetimes and all other simulation active. The particle probe likewise skipped rendering while keeping the simulation. The sort probe used stable near-to-far G-buffer submission by squared distance to transformed mesh centers. These experiments and the extra timers used temporary profiling builds. The shipped presets and Windows Ultra remain unchanged.

| Run in test order | Frames | p50 ms | p95 ms | p99 ms |
|---|---:|---:|---:|---:|
| Medium native | 4,938 | 11.83 | 18.52 | 20.40 |
| Medium without decal rendering | 5,607 | 9.26 | 17.52 | 19.89 |
| Medium 1280×720 internal | 6,365 | 8.98 | 12.92 | 14.29 |
| Medium without shadows or TLAS | 6,021 | 9.31 | 14.53 | 16.20 |
| Low native, raster shadows | 5,225 | 11.50 | 16.66 | 18.61 |
| Medium native repeat | 4,847 | 12.20 | 18.48 | 20.51 |
| Medium native, detailed counters | 4,834 | 12.23 | 18.74 | 20.73 |
| Medium native, near-first probe | 4,875 | 12.31 | 17.70 | 19.41 |
| Shipping Medium 1600×900 internal | 5,694 | 9.70 | 15.55 | 17.10 |
| Shipping Medium 1280×720 internal | 6,364 | 8.99 | 12.95 | 14.29 |
| Medium native, particle rendering off | 5,002 | 11.77 | 18.06 | 19.99 |

**Timing attribution.** The temporary probes used a frame ID for CPU scopes, the Metal submission completion handler and scene counts. For an interval between two render callbacks, pair the earlier submitted render command buffer and visible instances with the following simulation and acceleration update. Medium waits for that update on the same queue. With Low or shadows off, more than one frame can be outstanding, so compare aggregate GPU distributions only. Durations overlap. Adding CPU waits and GPU durations double-counts work.

- **GPU pressure.** In the first Medium run, frame time correlated with render command buffer GPU duration (Pearson r = 0.991). In the slowest 1% of intervals, wall time averaged 21.44 ms, GPU rendering 19.61 ms and sampled CPU work outside acceleration and acquisition 6.47 ms. Fixed simulation averaged 1.36 ms there, including enemy AI and physics. The view weapon, animation, hierarchy, LOD and skinning preparation group averaged 3.95 ms. Preserve simulation rate and gameplay events.
- **Crowded views.** Of 519 over-budget intervals, 462 had at least 500 frustum-visible render instances. These are mesh instances, including scenery and multiple parts per actor. No interval with fewer than 100 visible instances missed. All intervals still had 200 live enemies. Removing decals helped average throughput but left 370 misses in the ≥500 group.
- **Synchronization.** In that same slowest 1%, the CPU spent 13.62 ms inside Metal TLAS commit and completion while the TLAS command buffer itself averaged 0.68 ms on GPU. `GpuAccelStruct::BuildHwTlas` waits behind earlier rendering. Removing shadows also skips TLAS maintenance and shifts backpressure to drawable acquisition (5.69 ms mean). The difference from Medium measures both changes. Removing the wait alone cannot recover 13.62 ms.

**Where the GPU time goes.** The detailed Medium probe collected the prior render graph timestamps after the synchronous TLAS update, before reusing the Metal counter slots. This avoids assigning an immediate post-submit read to a still-running frame. The pass sum averaged 10.80 ms and the independently timed render command buffer averaged 10.80 ms. The slowest 49 of 4,834 intervals averaged 21.96 ms wall and 20.05 ms GPU. The table compares means for those same intervals. Individual pass percentiles would select different frames.

| Measurement | All intervals | Slowest 1% |
|---|---:|---:|
| G-buffer | 3.14 ms | **8.55 ms** |
| Billboard particles | 0.34 ms | **2.95 ms** |
| RT sun shadows | 1.59 ms | 2.58 ms |
| Deferred lighting | 2.62 ms | 2.47 ms |
| GPU skinning | 0.85 ms | **2.05 ms** |
| Post-process | 0.57 ms | 0.66 ms |
| Projected decals | 1.44 ms | 0.50 ms |
| Visible instance triangles before depth rejection | 0.65 M | 1.81 M |
| Skinning dispatches / vertices | 226 / 0.71 M | 554 / 1.41 M |

G-buffer time tracked visible triangle count (r = 0.894). The renderer already frustum-culls mesh bounds but issues one indexed draw per surviving G-buffer instance. Skinning dispatches once per pending job. The data points to expensive crowded views, with both geometry and pixel work contributing. The near-first probe reduced p99 from 20.73 to 19.41 ms. Its slowest 1% shifted toward particle-heavy frames. Skipping particle rendering alone with the original order measured 19.99 ms p99. These tests select different slow frames, so their gains cannot be added.

A separate problem appears when looking away from the crowd. Projected decal cost tracked summed screen rectangle area including overlap (r = 0.959). On 2,261 frames with a full-screen decal rectangle, the decal pass averaged 2.58 ms, versus 0.44 ms on the remaining 2,573. In `ComputeDecalNdcRect`, even one corner behind the eye can expand a surviving box to the entire screen. Some nearby marks really do cover the view, so measure the benefit of tighter bounds before reducing decal density.

**Scaled fallback.** At 1080p output the uninstrumented shipping build measured 17.10 ms p99 at 1600×900 internal and 14.29 ms at 1280×720. This used the existing linear filter. Try `--preset medium --aa off --output-size 1920x1080 --render-size 1280x720` for current playtesting. Evaluate optional MetalFX against that baseline, including reconstruction time, edge shimmer and ghosting. Keep output-resolution UI and a native option. Neither MetalFX nor sustained 15-minute performance at the reduced size was measured.

**Proposed optimization sequence.** Treat these as experiments. Compare one change at a time against the same build and camera script. Savings from different runs can overlap.

1. **Reduce horde geometry and skinning together.** Test the near-first ordering behind a Medium/Low switch. Use projected size with hysteresis for shared lower-poly enemy meshes, including coarser skeletons where practical. Preserve close silhouettes, animation events, projectile hitboxes and off-screen shadow casters. Reuse unchanged skin outputs and batch compatible skin jobs. Track visible triangles, skinned vertices, draw count and the slowest 1% G-buffer time. Check depth ties, masked materials and LOD transitions in motion.
2. **Limit particle fill during close combat.** Measure projected area per effect. Fade oversized near-camera smoke, merge overlapping low-opacity sprites and prototype half-resolution soft particles with depth-aware compositing. Keep projectile cues, muzzle flashes and HUD sharp. Verify readability during explosions against the baseline.
3. **Reduce shadow work and serialization.** Test reduced-resolution RT visibility with depth/normal-aware reconstruction on Medium. On Low, use simplified caster meshes in the dynamic sun pass. Then test frame-owned Metal TLAS input, scratch and output resources with explicit GPU dependencies and deferred retirement. Check shadow stability, stale transforms, resource lifetimes and frame latency. Retain the current synchronization until those checks pass.
4. **Recover average GPU headroom.** Clip decal box edges against the near plane before computing conservative screen bounds. Check camera-inside cases and compare edge coverage. If bandwidth remains limiting, test packing the four RGBA16F G-buffer attachments on Low/Medium, starting with albedo/metalness. Retain precision for depth, velocity and temporal consumers. Keep the existing Windows Ultra path as the visual reference.
5. **Validate and qualify.** Repeat 60-second baseline/change pairs in both orders. Keep the 100-enemy gate and report 250 separately. For candidates passing 200, repeat native 1080p for 900 seconds and report per-minute p99, overall p99, missed frames and worst frame. Run a separate scaled test for any macOS fallback and compare the Colonnade in motion. Recheck Windows Vulkan Ultra and M1/M2-class hardware before closing qualification.

#### M6.1b.6 Enemy geometry LOD and GPU skinning

**Scope.** Low and Medium use simplified enemy meshes, less frequent pose evaluation and near-first G-buffer draws. High and Ultra use the original meshes, animation schedule and draw ordering. Selecting a quality preset during combat restores the base mesh and original pose schedule on the next visual update. No changes to GI, reflections, denoising, AA, render size or the Windows Ultra default.

**Selection and reuse.** When preloading the enemy prefabs, Hal collects eligible mesh handles. The first Low/Medium update generates two shared QEM levels per source mesh using RTRT's mesh simplifier. Targets are 45% and 18% of the original triangle count. Existing error limits, UV seam penalties and normal checks can stop simplification early. Meshes retain their skeleton and four-weight skinning. The registry caches the chain. Spawning more actors and changing levels reuse the same meshes. Generation is synchronous, so first use after switching from a quality preset can cause a loading hitch outside the steady-state measurement.

For each enemy, approximate screen size by dividing the larger of radius and half-height by eye distance times the tangent of half the horizontal FOV. Use one level across the actor's eligible parts. Hysteresis prevents oscillation at the two boundaries.

| Level | Enter as size decreases | Return to finer level | Triangle target | Minimum pose interval |
|---|---:|---:|---:|---:|
| Near | Default | — | 100% | 1 frame |
| Middle | Below 18% | At least 22% | 45% | 2 frames |
| Far | Below 7.2% | At least 8.8% | 18% | 4 frames |

Existing animation distance and frustum rules can extend the pose interval. The animator continues advancing clip time, completion and events. Staggered pose evaluation lets the GPU reuse the previous skinned output between updates. A level transition requests a fresh pose. Even when the previous vertex allocation is large enough, a changed mesh must populate its own vertex layout before reuse. These changes leave physics, hitboxes, AI, gameplay timing and the first-person rig independent of enemy detail. The optional G-buffer sort uses transformed mesh-center distance and preserves ties. Transparent forward rendering retains back-to-front order.

**Visual verification.** In a temporary Metal capture build, two fixed-step replays used the same eight camera poses in Crucible. A first pass revealed bright patches where the Overload Zealot's trousers overlapped the body. The final `minLodTriangles` threshold in `Config/Enemies.json` keeps the smaller Zealot parts intact below 2,000 triangles, while the body still simplifies. Other enemies default to 128 triangles per part. The corrected sample retained the red trousers. Distant texture and silhouette detail still varies. Static samples cannot establish temporal smoothness at the LOD boundaries.

Over frames 51–751 of this replay, both paths reached 138 kills. Mean visible triangles before depth rejection fell from 725,722 to 256,223 (65%), skinned vertices from 510,180 to 139,237 (73%), and GPU skinning jobs from 156 to 94 (40%). Counts include the entire scene. The capture build was excluded from timing.

**M4 measurements.** ARM64 shipping Release, native Metal, offline shaders, 1920×1080 internal and output, VSync and AA off. Use the M6.1b.4 timed command with `--preset medium` or `--preset low`. Each 60-second run maintained 200 live enemies and recorded 308 kills. Use the two baseline runs to gauge variability. Pass timings are approximate GPU means across all measured frames. The [complete results](../../BenchmarkResults/HumorlessHal_M6.1b.6_M4.json) include the intermediate builds and run order.

| 60-second run | Frames | p50 ms | p95 ms | p99 ms | G-buffer ms | Skinning ms |
|---|---:|---:|---:|---:|---:|---:|
| Previous Medium | 4,944 | 11.79 | 18.57 | 20.26 | 3.08 | 0.83 |
| Initial Medium LOD only | 5,322 | 11.19 | 15.38 | 16.75 | 2.52 | 0.39 |
| Initial Medium with sorting | 5,387 | 11.05 | 14.64 | 16.22 | 2.31 | 0.40 |
| Initial Medium with sorting, repeat | 5,250 | 11.38 | 15.11 | 16.43 | 2.38 | 0.40 |
| Previous Medium repeat | 4,621 | 12.97 | 20.23 | 22.25 | 3.31 | 0.86 |
| Initial Low | 5,741 | 10.24 | 13.48 | 14.54 | 2.60 | 0.42 |
| Final Medium | 5,406 | 10.99 | 14.63 | 15.98 | 2.31 | 0.39 |
| Final Low | 5,997 | 9.53 | 12.99 | 14.13 | 2.50 | 0.41 |

**Sustained qualification remains open.** Final Medium completed 900.016 seconds with 61,247 measured intervals and 1,877 kills. The game averaged 68.05 FPS. p50 was 14.58 ms, p95 was 19.39 ms and p99 was **21.36 ms**. Compared with M6.1b.4, p99 improved by 13.3%, leaving 4.69 ms to recover. The earlier reference was a separate run. Performance varied even across identical one-minute workloads. No clock or temperature measurements were collected. Low has only a short-run result on this build.

| Minute | Live | Frames | Cumulative kills | Previous p99 ms | Final p99 ms |
|---:|---:|---:|---:|---:|---:|
| 1 | 200 | 4,865 | 308 | 20.06 | 18.29 |
| 2 | 200 | 4,097 | 447 | 21.02 | 19.27 |
| 3 | 200 | 4,234 | 582 | 21.72 | 19.52 |
| 4 | 200 | 4,289 | 720 | 21.04 | 19.04 |
| 5 | 200 | 4,003 | 722 | 22.65 | 20.08 |
| 6 | 200 | 4,056 | 971 | 23.75 | 22.18 |
| 7 | 200 | 3,866 | 972 | 23.31 | 20.83 |
| 8 | 200 | 3,920 | 1,097 | 24.53 | 21.63 |
| 9 | 200 | 4,472 | 1,211 | 24.90 | 21.39 |
| 10 | 200 | 4,014 | 1,351 | 23.87 | 20.94 |
| 11 | 200 | 3,806 | 1,354 | 25.87 | 21.44 |
| 12 | 200 | 4,040 | 1,495 | 25.23 | 21.73 |
| 13 | 200 | 4,150 | 1,738 | 26.60 | 22.96 |
| 14 | 200 | 3,969 | 1,874 | 24.83 | 21.13 |
| 15 | 200 | 3,466 | 1,877 | 24.71 | 21.74 |

| GPU pass mean per measured frame | Previous ms | Final ms |
|---|---:|---:|
| G-buffer | 4.00 | 3.25 |
| GPU skinning | 1.14 | 0.60 |
| Decals | 2.27 | 2.38 |
| RT shadows | 1.90 | 2.15 |
| Lighting | 2.82 | 3.11 |
| Billboards | 0.25 | 0.27 |

M6.1b.7 follows up on billboard and decal coverage. Use the same 900-second workload to qualify each candidate. Keep optional MetalFX evaluation separate from native rendering.

**Validation.** All 19 Hal unit tests and seven targeted RenderRegression tests passed on M4. Coverage includes geometry selection and hysteresis, pose reuse, mesh changes in a recycled vertex allocation, quality restoration, deferred rendering, hybrid RT and offline shader startup. A five-second M4 Ultra smoke test with AA explicitly off retained hardware RT shadows, two GI samples, reflections and denoising. Windows Vulkan Ultra still requires hardware validation.

#### M6.1b.7 Particle overdraw and decal coverage

**Diagnosis.** In a fresh two-minute Medium profile with 200 enemies, the slowest 1% of frame intervals averaged 19.25 ms. The GPU took 17.36 ms, including 6.19 ms for billboards, 4.03 ms for the G-buffer and 2.15 ms for shadows. Billboards averaged only 0.29 ms across the run. Decals had a different cost pattern. Their worst 1% averaged 5.83 ms, but they accounted for only 1.00 ms in the slowest 1% of frames. Estimated screen coverage correlated with pass time for both billboards (r = 0.918) and decals (r = 0.958).

**Preset behavior.** Low and Medium clip projected decal box faces against the near and four viewport planes when a box crosses a boundary. This tightens the draw rectangle while retaining decal count, lifetime, texture and shading. Leaving the far plane open preserves the exit face when the camera is inside a volume.

Only Explosion and ExplosionRing opt into additive billboard sampling. Within each complete group of four sprites, Medium submits two and Low submits one. Remaining sprites outside a complete group draw normally. Each selected sprite keeps its phase through particle removal and receives a 2× or 4× linear RGB multiplier to approximate the original aggregate brightness. Individual bursts can look sparser or locally brighter. Simulation, random draws, mesh debris, muzzle flashes and impact sparks are unchanged. High and Ultra use full bursts and the original decal bounds on all platforms, including Windows Vulkan.

**Shipping benchmark.** Apple M4 MacBook Air, 24 GB, arm64 Metal Release with offline shaders, native 1920×1080, VSync and AA off. Run each preset from the staged game directory.

```sh
./bin/HumorlessHal --preset low --aa off --output-size 1920x1080 --render-size native --horde-bench 200 --stress-seconds 120
./bin/HumorlessHal --preset medium --aa off --output-size 1920x1080 --render-size native --horde-bench 200 --stress-seconds 120
```

| Preset | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Minute 1 p99 ms | Minute 2 p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Low before | 11,718 | 97.65 | 10.19 | 12.84 | 14.13 | 13.74 | 14.29 |
| Low after | 12,596 | 104.96 | 9.42 | 11.55 | 12.55 | 12.08 | 12.94 |
| Medium before | 10,235 | 85.28 | 11.78 | 14.75 | 16.82 | 15.81 | 17.57 |
| Medium after | 10,495 | 87.46 | 11.45 | 14.49 | 16.16 | 15.25 | 17.36 |

Low improved by 11.2% at p99 and cleared 16.67 ms in both minutes. Medium p99 fell by 3.9% and cleared the two-minute target overall. It passed minute one at 15.25 ms and missed minute two at 17.36 ms. The 15-minute qualification remains open. Each minute ended with 200 live enemies and cumulative kills of 308 then 447. One run per configuration limits precision. The baseline ran Medium then Low, and the optimized build ran Low then Medium in a later session. Clock speeds and temperatures were uncontrolled. See the [benchmark data](../../BenchmarkResults/HumorlessHal_M6.1b.7_M4.json) for pass means, settings and per-minute results.

**Separate Medium profiles.** Temporary instrumentation paired each interval with the preceding Metal submission. The table shows means in ms unless labeled otherwise. Each slowest 1% group is ranked independently. Coverage sums viewport-clamped bounding rectangles, counting overlap. It estimates overdraw without measuring actual fragment invocations.

| Medium metric | Before | After |
|---|---:|---:|
| Matched intervals | 10,236 | 10,588 |
| Mean decal coverage in screens | 5.83 | 4.02 |
| Intervals with a full-screen decal rectangle | 5,772 | 0 |
| Mean billboard coverage in screens | 1.27 | 1.15 |
| Mean decal time | 1.714 | 1.421 |
| Mean billboard time | 0.295 | 0.235 |
| Worst 1% by decal time, decals | 5.83 | 4.86 |
| Worst 1% by billboard time, billboards | 8.40 | 4.88 |
| Slowest 1% by frame time, wall | 19.25 | 18.26 |
| Slowest 1% by frame time, GPU | 17.36 | 15.10 |
| Slowest 1% by frame time, billboards | 6.19 | 1.33 |
| Slowest 1% by frame time, decals | 1.00 | 0.59 |
| Slowest 1% by frame time, G-buffer | 4.03 | 5.68 |
| Slowest 1% by frame time, RT shadows | 2.15 | 3.04 |

The worst 1% of billboard and decal pass times fell by 42% and 17% respectively. The slowest frames now skew toward crowded views. The two samples contain different frames, so the G-buffer and shadow numbers do not establish a regression. M6.1b.8 compares tighter enemy LOD thresholds and reduced Medium sun sampling independently.

**Verification.** All 19 Hal unit tests and four targeted deferred, hybrid RT and offline shader tests passed. Eight fixed-step Medium captures with clipping alone were byte-identical to their unclipped counterparts. The combined frustum test passed the new near-plane, camera-inside, serialization, particle compaction and preset restoration checks, then failed the existing exact skinned hardware shadow assertion on Metal (228 vs 228). Rebuilding the original test and affected rendering sources from `780e230` reproduced the same failure. A five-second M4 Ultra smoke test logged full bursts, original decal bounds, hardware RT shadows, two GI samples, reflections and denoising with AA explicitly off. Windows Ultra still needs a Vulkan hardware check.

#### M6.1b.8 G-buffer geometry and RT sun shadows

**Enemy detail.** Low and Medium use the M6.1b.6 projected hitbox size and 10% hysteresis with earlier transitions. The following settings supersede the M6.1b.6 table. The simplifier targets a fraction of each eligible original mesh. The existing per-archetype exclusions protect small layered parts. Low uses the mesh-based pose intervals below. Medium also accounts for distance to the viewer.

| Detail | Enter as apparent size shrinks | Leave as size grows | Triangle target | Base pose interval |
|---|---:|---:|---:|---:|
| Near | Default | — | 100% | 1 frame |
| Middle | Below 25.2% | At least 30.8% | 32% | 2 frames |
| Far | Below 10.35% | At least 12.65% | 12% | 4 frames |

**Medium close combat follow-up.** A small enemy can use the far mesh while still close enough to attack. Visible enemies approaching within 12 m now update their poses every frame, and those within 24 m update at least every other frame. On retreat the distance limits extend to 14 m and 26 m to avoid rapid switching. A cadence change requests a fresh pose even when the mesh stays the same. The engine still skips off-screen skinning. The original M6.1b.8 measurements below predate this change.

A repeat of the Medium shipping benchmark with the new pose cadence held 200 enemies for 120.003 seconds on M4 at native 1080p with AA off. Across 11,718 intervals it averaged 97.65 FPS with 10.20 ms p50, 12.45 ms p95 and 13.61 ms p99. The two minute windows measured 13.11 and 13.92 ms p99. Mean GPU skinning rose from 0.37 to 0.64 ms. All 19 Hal unit tests passed, including frame-by-frame pose updates on a close Jackal using its far mesh.

**Sun visibility.** Medium alone enables `_HalfResRtShadows`. At native 1080p the shadow shader evaluates 960×540 sample locations, up to 518,400 rays instead of 2,073,600 before early exits. It uses the upper-left receiver of each 2×2 block and writes its visibility to all valid pixels in the full-size mask. Both hardware RT and compute BVH use the same path. The G-buffer, lighting and output remain native. Low keeps cached raster sun shadows. High and Ultra retain original meshes and full-resolution RT shadows. Rebuild the offline shader pack with the executable because the reduced dispatch requires the updated shader.

**Visual tradeoffs.** Distant silhouettes can simplify earlier and poses can update less often. Medium can show stepped shadow edges or transfer a neighboring surface's shadow across a thin silhouette. Check motion and transitions during playtesting. The matched captures retained the Zealot's layered clothing and emissive core.

**Isolated checks.** Separate fixed-step replays of 845 frames used eight matching camera poses. Mean visible scene triangles before depth rejection fell from 299,528 to 249,581 (16.7%) and peak triangles from 842,209 to 675,022 (19.9%). With full-resolution shadows, the geometry change took mean G-buffer time from 1.98 to 1.83 ms. Holding the new geometry constant and reducing sun sampling lowered mean shadow time from 1.34 to 0.48 ms. G-buffer time varied back to 1.98 ms in that run. These diagnostic builds included capture overhead.

**Shipping benchmark.** Repeat the two M6.1b.7 commands on the 24 GB M4 MacBook Air with the arm64 Metal Release build, offline shaders, 200 live enemies, native 1920×1080, AA and VSync off. Low ran first, then Medium. Each ran for 120 measured seconds without capture hooks. The M6.1b.7 results came from a previous session on this machine. Each configuration has one run and no temperature or clock controls. See the [benchmark data](../../BenchmarkResults/HumorlessHal_M6.1b.8_M4.json).

| Preset | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Minute 1 p99 ms | Minute 2 p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Low M6.1b.7 | 12,596 | 104.96 | 9.42 | 11.55 | 12.55 | 12.08 | 12.94 |
| Low M6.1b.8 | 13,202 | 110.02 | 8.98 | 10.77 | 11.63 | 11.26 | 11.91 |
| Medium M6.1b.7 | 10,495 | 87.46 | 11.45 | 14.49 | 16.16 | 15.25 | 17.36 |
| Medium M6.1b.8 | 11,938 | 99.48 | 9.99 | 12.07 | 13.35 | 12.66 | 13.94 |

| Mean GPU time (ms) | G-buffer | Skinning | RT shadows | Lighting |
|---|---:|---:|---:|---:|
| Low M6.1b.7 | 2.56 | 0.43 | — | 2.77 |
| Low M6.1b.8 | 2.27 | 0.37 | — | 2.72 |
| Medium M6.1b.7 | 2.57 | 0.42 | 1.73 | 2.64 |
| Medium M6.1b.8 | 2.37 | 0.37 | 0.62 | 2.64 |

Both presets cleared 16.67 ms p99 overall and in each minute. Low p99 improved by 7.3% and Medium by 17.4%. Each minute ended with 200 live enemies and cumulative kills of 308 then 447. Keep Medium as the M4 default. Repeat both presets for 900 seconds to assess sustained performance and inspect any minutes above budget before closing qualification.

**Verification.** All 19 Hal unit tests and six targeted rendering tests passed. The new tests cover both directions of enemy LOD hysteresis and compare representative shadow samples against full resolution on a 67×65 target with automatic and compute BVH selection. Both Metal and SPIR-V packs compiled all 62 entries. An M4 Ultra smoke test retained hardware RT shadows at full resolution, two GI samples, reflections and denoising with AA explicitly off. All eight fixed-step M4 Ultra PNGs matched the previous executable and shader pack byte for byte. Windows Vulkan Ultra still requires hardware validation.

#### M6.1b.9 Sky quality and animation

**Quality limits.** `Hal::ResolveSky` uses the effective game preset after Auto selection and hardware fallback. “Scene” preserves the authored value, including disabled effects.

| Preset | Cloud layers | Cloud ground shadows | Sun or moon shafts | Height fog | Night |
|---|---|---|---|---|---|
| Low | Off | Off | Off | Scene | Scene without Milky Way |
| Medium | Scene | Off | Off | Scene | Scene |
| High | Scene | Scene | Off | Scene | Scene |
| Ultra | Scene | Scene | Scene | Scene | Scene |

Keep physical scattering, aerial perspective, sun direction, moonlight and the existing raster or RT caster shadows independent of these limits. Disabling night globally also prevents the directional light from switching to the moon. Preserve authored fog for encounter visibility. Crucible has no height fog. Test fog-heavy maps separately.

**Clock and rendering.** During gameplay and play-in-editor, `OnUpdate` calls `AdvanceSkyAnimation` once per frame for the first active sky component used by the renderer. Pausing or leaving play stops the clock. Only wind and star twinkle advance. The game never calls `AdvanceTimeOfDay`, even when the map specifies a nonzero cycle speed. Direct angles or the authored hour continue to determine the sun and moon positions.

The renderer applies limits to a copy before passing the same settings to `RecordUpdate` and `BuildAtmosphereSunLight`. Switching presets restores authored values. Editor authoring previews the uncapped sky. `HAL_SKY` logs the resolved settings alongside graphics diagnostics. Zero cloud shadow strength bypasses the projected noise calculation. Reducing shaft intensity alone retains the 24-tap composite unless it reaches the skip threshold.

**Shipping results.** Repeat the [M6.1b.7 commands](#m61b7-particle-overdraw-and-decal-coverage) on the M4 MacBook Air with the 65-entry Phase 7 offline shader pack. The arm64 Metal Release build ran Crucible at native 1920×1080 with VSync and AA off. Low ran first, then Medium. Each sustained 200 live enemies for 120 measured seconds and recorded 308 kills after one minute and 447 after two.

| Preset | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Minute 1 p99 ms | Minute 2 p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Low | 12,611 | 105.09 | 9.38 | 11.67 | 12.64 | 11.80 | 12.98 |
| Medium | 10,861 | 90.50 | 11.15 | 13.52 | 14.93 | 14.18 | 16.17 |

Both presets cleared 16.67 ms p99 overall and in each minute. Medium had only 0.50 ms of headroom in minute two. It retained moving clouds and recorded nine sky-light bakes. Low recorded none after warmup. Neither tier dispatched shaft passes. Keep Medium as the M4 default pending 900-second qualification. See the [complete results](../../BenchmarkResults/HumorlessHal_M6.1b.9_M4.json).

**Checks.** All 20 Hal tests and five targeted rendering checks passed, covering sky LUTs, deferred and path-traced sky parity, software sky rendering, offline shader startup and deferred rendering. A Moonlit Night test advanced the sky clock with a nonzero cycle speed and verified unchanged time of day and sun and moon directions. Six-second M4 smoke tests confirmed projected cloud shadows were enabled on High and Ultra. Only Ultra rendered shafts. It also retained full-resolution hardware RT shadows, two GI samples, reflections and denoising with AA explicitly off. Windows Vulkan Ultra still requires hardware validation.

##### Phase 7 prototype and isolated costs

At revision `5f3a54b`, all tiers inherited the same sky settings and the sky clock was stationary. The prototype measurements below informed M6.1b.9. The one-minute runs and two-minute implementation checks cover different portions of the fight.

**Real-time measurements.** M4 MacBook Air, arm64 Metal shipping Release with a fresh 65-entry offline pack, native 1920×1080, VSync and AA off. Run the M6.1b.7 combat commands with `--stress-seconds 60`. All runs maintained 200 live enemies. The prototype also enabled the animation clock, so these comparisons include the cost of animation and periodic environment refreshes.

| Preset | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Lighting ms | Shafts ms across all frames |
|---|---:|---:|---:|---:|---:|---:|---:|
| Stock Low | 5,807 | 96.77 | 10.15 | 13.32 | 14.04 | 3.82 | 0.60 |
| Prototype Low | 6,496 | 108.26 | 8.98 | 11.48 | 12.37 | 3.07 | 0.00 |
| Stock Medium | 5,516 | 91.91 | 10.64 | 14.33 | 15.26 | 3.42 | 0.55 |
| Prototype Medium | 5,869 | 97.80 | 10.01 | 12.78 | 13.78 | 3.15 | 0.00 |

Each run recorded 308 kills. The animated Medium prototype retained both cloud layers, refreshed sky lighting four times and improved p99 by 1.49 ms. One run per configuration and uncontrolled clocks and temperatures limit precision. High and Ultra were excluded from the prototype comparison.

**Isolated costs.** A separate Medium build ran 1,080 fixed steps at 60 Hz per variant, with 1,048 measured intervals. All eleven replays matched enemy counts and kills at nine checkpoints. The camera followed the combat sequence. Lighting includes sky pixels, surface shading and fog. Differences in that pass estimate incremental costs. The aerial perspective LUT runs separately even with height fog off.

| Change | Mean GPU cost in this replay |
|---|---:|
| Height fog at default density 0.012 over clear daylight | +0.46 ms |
| Cumulus alone over clear daylight | +0.23 ms |
| Both cloud layers over clear daylight, no ground shadows | +0.23 to +0.32 ms across two pairs |
| Projected ground shadows over both layers | +0.24 ms |
| Shafts, half-resolution mask and full-resolution composite | 0.70 ms averaged over all frames, 1.25 ms when active |
| Stars and Milky Way together over moon-only lighting | +0.07 ms |

At night the replay used Moonlit Night with clouds and shafts off, retaining moonlight throughout. Mean lighting was 2.97 ms with the moon, 2.99 ms with stars and 3.04 ms with the Milky Way added. Clear and cloudy daytime repeats varied by about 0.05 ms, so the individual night differences are inconclusive. The measured sky coverage is specific to this fight. Avoid adding isolated costs to predict frame percentiles.

`GPU_PASS mean_ms` divides by all measured intervals. In stock Medium, shafts ran on 2,461 of 5,516 frames (45%). The two passes together averaged 0.55 ms overall and 1.22 ms when active. At default wind speed 0.04, the 0.5 wind-offset threshold triggers an environment refresh about every 12.5 seconds of animation. Check those frames and views facing the sun in longer runs. See the [benchmark data](../../BenchmarkResults/HumorlessHal_SkyV2_Phase7_M4.json).

#### M6.1b.10 Per-object motion blur

The pause menu’s **Per-object motion blur** checkbox is off by default. Existing configurations, including Windows Ultra, keep their original image. The setting persists as `objectBlur`. Low ignores an enabled preference and restores it when the player returns to a higher tier.

| Effective preset | Maximum samples including center | Shutter angle | Maximum full span at 1080p |
|---|---:|---:|---:|
| Low | Disabled | — | — |
| Medium | 5 | 90° | 8 px |
| High | 9 | 120° | 12 px |
| Ultra | 13 | 120° | 16 px |

**Motion data.** The opt-in path tracks visible skinned meshes outside the first-person rig. Each skinning dispatch reads the previous local position before replacing it and writes local velocity to an adjacent slice of the vertex buffer. Divide displacement by the elapsed update time since the previous evaluated pose. Skipped poses reuse that velocity. New slices, visibility changes, mesh switches and pose intervals of at least 250 ms discard the old pose delta. Pausing and disabling blur reset history. In M6.1b.10 the extra slice costs one additional vertex per tracked vertex and can stay allocated for reuse after disabling the effect.

The alternate G-buffer pipeline combines the previous world transform with one frame of skeletal displacement. Both endpoints use the current unjittered camera, so camera pans and translation alone produce zero blur. A fifth RG16F attachment stores object motion in UV units. DLSS and denoising continue to use their original motion vectors. With blur off, rendering uses the four original attachments. Rebuild the offline shader pack for this version.

**Filter.** The existing post-process pass samples at output resolution. This avoids separate half-resolution downsampling and compositing. Skip spans below one pixel, scale the cap with output height and cap exposure at the selected fraction of a 60 Hz frame. Reject taps outside the viewport, across depth discontinuities or moving in a conflicting direction. The filter only starts on moving opaque skinned pixels. Rigid props, the weapon and sky produce no blur. HUD and crosshair draw separately. Transparent effects composited over a moving enemy can inherit its blur. Check that interaction during close explosions.

**M4 comparison.** Shipping arm64 Metal Release with the 67-entry offline shader pack. Run Crucible in the following order at native 1920×1080 with VSync and AA off.

```sh
for blur in off on; do
  ./bin/HumorlessHal --preset medium --aa off --motion-blur "$blur" \
    --output-size 1920x1080 --render-size native --horde-bench 200 --stress-seconds 120
done
```

Both runs sustained 200 live enemies and recorded 308 kills after one minute and 447 after two. Each recorded nine sky-light bakes. [Full measurements and GPU pass timings](../../BenchmarkResults/HumorlessHal_M6.1b.10_M4.json).

| Medium | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Minute 1 p99 ms | Minute 2 p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Off | 11,236 | 93.63 | 10.72 | 12.98 | 14.13 | 13.80 | 14.53 |
| On | 10,424 | 86.86 | 11.39 | 14.90 | 16.64 | 15.82 | 17.19 |

| GPU pass, mean ms | Off | On | Change |
|---|---:|---:|---:|
| Skinning | 0.635 | 0.901 | +0.266 |
| G-buffer | 2.308 | 2.449 | +0.141 |
| Post-processing | 0.562 | 0.915 | +0.353 |
| Combined | 3.505 | 4.265 | +0.760 |

**Decision.** Leave blur off by default. With blur on, overall p99 barely cleared 16.67 ms and minute two exceeded it by 0.52 ms. The combined increase exceeded the 0.5 ms GPU budget. A single ordered pair on a fanless Mac includes thermal and workload variation. The pass deltas estimate cost and cannot explain the entire p99 change. Next, try compact velocity storage for nearby enemies and compare a depth-aware half-resolution gather against the current filter. Recheck near silhouettes and fast strafing, repeat in reverse order and require both minutes to pass before considering a default change. Keep close-range pose rates unchanged. See [M6.1b.11](#m61b11-medium-motion-blur-optimization) for the updated Medium path and results.

**Checks.** All 20 Hal tests and five targeted engine checks passed on M4. GPU readback verified zero initial velocity, 20 units/s after a one-unit change over 50 ms including a skipped pose, reuse on the next skip and exclusion of the view model. The other checks covered LOD hysteresis, shader translation, offline startup and deferred rendering. Both Metal and SPIR-V packs compiled. A separate fixed-step replay matched camera poses at eight checkpoints. Frame 100 was identical, later captures showed changes on moving enemies and a lower-right weapon sample stayed identical across all eight pairs. These checks do not establish a subjective improvement in motion. Six-second M4 smoke tests confirmed Low suppressed blur, High allowed nine samples and Ultra retained full-resolution RT shadows, two GI samples, reflections and denoising with blur both off and on. Windows Vulkan, DLAA and DLSS still need hardware testing.

#### M6.1b.11 Medium motion blur optimization

**Scope.** The M6.1b.10 controls, shutter angle and maximum span remain in effect. Medium changes how the renderer tracks motion and filters it. Low ignores blur. High and Ultra retain full-distance, full-precision history and their original sampling budgets. Neither enemy mesh selection nor animation cadence changes.

**Velocity storage.** During active play Medium passes the eye position and a 12 m radius to the renderer. A visible skinned mesh starts tracking when its world origin enters that radius and stays tracked through 14 m. This uses the same thresholds as nearby animation updates, measured per renderable. Outside the band the renderer skips both skeletal and root blur for that mesh. Untracked skinned vertices still receive their normal pose updates. Crossing back into range, changing mesh or switching storage formats forces a fresh pose and clears the local velocity, even on a skipped animation frame.

Medium packs three signed binary16 components into two 32-bit words. Four velocities share one 32-byte vertex slot, rounded up at the end of each mesh. This reduces the extra storage request from 32 to 8 bytes per tracked vertex before rounding. Larger pooled slices can remain allocated. This ratio describes velocity storage only. The posed mesh and RG16F screen-space target are unchanged. The frame packet defaults keep other applications on the original path.

**Filtering.** At native resolution with AA off, Medium now averages linear HDR samples before applying ACES and sRGB conversion once. Spans below one pixel keep the original center. Through four pixels of travel the filter uses at most three samples, then up to five. Depth and direction rejection still apply. The 90° shutter and eight-pixel cap at 1080p limit streaks, including around the weapon.

**Half-resolution experiment.** Two separate fixed-step Medium replays with 200 enemies matched camera poses at eight checkpoints and recorded 813 measured frames each. The prototype gathered into a 960×540 RGBA16F color and depth target and checked depth and motion when compositing at 1920×1080. The gather averaged 0.127 ms and the composite with post-processing took 0.611 ms. The combined 0.738 ms exceeded the single full-resolution pass at 0.661 ms. Keep the single pass. These short captures compare filter costs separately from the wall-clock runs below.

**Reproduction.** Use the [M6.1b.10 command](#m61b10-per-object-motion-blur) with `for blur in on off`. This reverses the earlier order. Rebuild the shader pack because the skinning and G-buffer push constants changed. The shipping arm64 Metal Release build used the 67-entry pack on the M4 MacBook Air. Both runs used native 1920×1080, VSync and AA off, Medium hardware RT shadows and 200 live enemies in Crucible. Check `HAL_GRAPHICS` for `blurPairs=2 blurRange=12 blurHysteresis=2 compactVelocity=1` when enabled. [Complete timings](../../BenchmarkResults/HumorlessHal_M6.1b.11_M4.json).

| Medium | Frames | Avg FPS | p50 ms | p95 ms | p99 ms | Minute 1 p99 ms | Minute 2 p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| On | 10,755 | 89.61 | 11.12 | 13.97 | 15.37 | 15.00 | 15.95 |
| Off | 10,710 | 89.25 | 11.33 | 13.91 | 15.18 | 14.43 | 15.74 |

| GPU pass, mean ms | On | Off | On minus off |
|---|---:|---:|---:|
| Skinning | 0.832 | 0.698 | +0.134 |
| G-buffer | 2.455 | 2.414 | +0.041 |
| Post-processing | 0.608 | 0.594 | +0.014 |
| Combined, from unrounded measurements | 3.894 | 3.706 | +0.188 |

Both runs recorded 308 kills after one minute and 447 after two. Each minute passed the 16.67 ms p99 gate. With blur on, second-minute p99 improved from 17.19 ms in M6.1b.10 to 15.95 ms, leaving 0.72 ms of headroom. The slowest individual frames still took 25.62 ms on and 23.28 ms off. The observed three-pass difference fell from 0.760 to 0.188 ms, below the 0.5 ms goal. These are separate ordered pairs on a fanless laptop. Lighting alone took 0.115 ms longer in the new off run. Treat the average FPS difference as run variation.

**Decision.** Keep blur opt-in. Repeat with the order swapped and run a 900-second soak before changing the default. Review transitions through the distance band, highlights during explosions and perceived clarity while strafing.

**Validation.** All 20 Hal tests and five targeted engine checks passed, including GPU skinning, mesh LOD hysteresis, shader translation, offline startup and deferred rendering. The GPU test checked signed packed components on a three-vertex mesh, skipped poses, both range thresholds and a return to full precision. Both Metal and SPIR-V packs compiled. Six-second M4 smoke tests covered Low and High with blur requested and Ultra with blur off and on.

Separate fixed-step replays at native 1080p with AA off compared frames 100, 550, 575, 615, 750, 782, 798 and 841. All eight Medium blur-off images and all eight Ultra blur-on images matched their M6.1b.10 Metal counterparts byte for byte. Enabling Medium blur changed six of eight frames and left the sampled weapon region unchanged in all eight. These captures cover the deferred output before the HUD. Windows Vulkan, DLAA and DLSS remain unverified on hardware.

**Verification**

- Launch packaged builds without a live shader compiler on Windows Vulkan and Apple Silicon Metal. Cover non-NVIDIA hardware, an M1/M2-class Mac and a hardware-accelerated RT Mac where available. Record untested devices explicitly.
- Force Low, exercise available RT paths, simulate missing optional shaders and verify fallback, saved preferences and restart behavior. Compare the same Colonnade camera positions at rest and in motion for shadow coverage, GI noise, ghosting and weapon readability.
- Benchmark the recommended preset on each target at native 1920×1080 with VSync off. Repeat the same Crucible workload and log GPU, backend, effective preset, resolution, active enemy counts and p50/p95/p99 frame times. Measure only intervals sustaining the stated enemy count. Require p99 ≤ 16.67 ms at 100+ active enemies and report 200–250 enemy scaling separately.

---

## 5. Performance Budgets & Verification Targets (200-enemy scalability target)

- **Target frame budget** — Aim for p99 ≤ 16.67 ms and typical frame times of 8–12 ms on mid-range discrete Vulkan 1.3 and Apple M2 Pro GPUs at 1080p using the raster path. Section 4.5 defines the initial 100-enemy gate.
- **CPU Simulation Total (`60 Hz` tick):** **`≤ 6.9 ms`** (`PhysicsWorld` `≤ 0.8 ms`, `SpatialHashGrid + FlowField2D + AI` `≤ 1.2 ms`, `Combat/Projectiles` `≤ 0.5 ms`, `Animation LOD + Transform Sync` `≤ 2.2 ms`, `Render Extract + SIMD Frustum Cull` `≤ 0.8 ms`, `Command Record + Audio/UI` `≤ 1.4 ms`).
- **GPU frame budget at 1080p raster** — Target ≤ 8.1 ms total, with ≤ 0.8 ms for compute skinning, ≤ 5.5 ms for the G-buffer, sky, shadows and lighting, and ≤ 1.8 ms for particles, decals, post-processing and HUD. Measure additional RT and denoising costs per device against this baseline.
