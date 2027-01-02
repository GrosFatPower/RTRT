# HUMORLESS HAL — Development Roadmap, Asset Provenance, License Compliance & itch.io Shipping Plan

**Status:** Locked Execution, Legal Compliance & Production Specification (Phase 0 `E1–E4`, Phase 1 `G1–G3` & `M5` **Completed** — Phase 2 `M6` **Work in Progress**)  
**Core Execution Principle:** **Foundations First → Greybox Gameplay Validation Second → Production Art & Content Third → Commercial Polish & itch.io Launch Fourth.**  
**Companion Documents:** `GDD_v1.0.md` • `TDD_v1.0.md`

---

## 1. Four-Phase "Engine-First, Greybox-Validated" Master Roadmap

No production game code is written until the reusable `RTRTCore` and `RTRTFramework` engine/editor foundations pass automated verification (**Phase 0**), and no production environment/character art is integrated into levels until the full 200-enemy Serious Sam combat loop is proven fun inside pure placeholder **Greybox Test Maps** (**Phase 1**):

```mermaid
flowchart LR
  subgraph P0["Phase 0: RTRT Engine & Editor Foundations"]
    E1["E1: ECS Hooks, Greybox Primitives, Jolt Character/Mesh & DebugDraw"] --> E2["E2: AI FlowField/SpatialGrid, Anim Sockets/Blend & GPU Particles/Decals"]
    E2 --> E3["E3: Reusable Editors (Map/PIE, Particle, Anim/Socket, Profiler) & Audio"]
    E3 --> E4["E4: Offline ShaderPack & RTRT_SHIPPING Build Pipeline"]
  end
  subgraph P1["Phase 1: Pure Greybox Gameplay Validation"]
    E4 --> G1["G1: Hal Scaffold & Greybox_01_MovementGym"]
    G1 --> G2["G2: 6-Weapon/Armor Framework & Greybox_02_FiringRange"]
    G2 --> G3["G3: 200-Enemy Horde Loop in Greybox_03_ArenaCrucible"]
  end
  subgraph P2["Phase 2: Public itch.io Demo"]
    G3 --> P2A["M5: Production Assets (4 Weapons, 4 Enemies) & Peace/War Audio"]
    P2A --> P2B["M6: Level 1, Commercial UX, H.A.L.-TAC & itch.io Demo"]
  end
  subgraph P34["Phase 3 & 4: Full Episode & itch.io v1.0"]
    P2B --> P3A["M7–M8: Full Roster, Levels 2–4, Sanctum Titan Boss & 3 Survival Arenas"]
    P3A --> P4A["M9–M10: EN/FR Locale, Photo Mode, Win64+macOS QA & itch.io v1.0"]
  end
```

---

## 2. Detailed Milestone Breakdown & Objective Exit Gates

### Phase 0 — Reusable `RTRTCore` & `RTRTFramework` Foundations (100% Game-Agnostic) — **COMPLETED**

#### **Milestone E1 — Core ECS Extensions, Greybox Primitives, Jolt Game Physics & 3D `DebugDrawPass`** *(Commit `5de9d23`)*
- **Deliverables (`Engine/`):**
  - `World::EntityWorld`: companion `SparseSet` destroy listeners, extensible `RegisterComponentPool<T>`, in-memory world snapshot/restore (for PIE), and fixed-step transform interpolation alpha in `Render::Extractor`.
  - `Assets::GreyboxPrimitives`: procedural metric-UV Box, Ramp, Stairs, Cylinder, Arch (upper corner overlap fix in `aaf92e3`) + procedural mipmapped `1 m` / `5 m` Metric Grid PBR material generator.
  - `Physics::PhysicsWorld` (PIMPL over Jolt v5.2.0): 16-bit `CollisionLayerMask` (including non-self-colliding `kQueryOnly` / `KinematicHitbox`), `StaticMesh` (`JPH::MeshShape`), `ConvexHull`, `CharacterVirtual` wrapper (step-up, slope limit, crouch resize), `RaycastAll`, `SweepSphere`/`SweepCapsule`, `OverlapSphere`/`OverlapBox`, and wireframe debug line extraction.
  - `Render::DebugDrawPass`: immediate-mode 3D thick-quad lines, wire boxes/spheres/capsules, arrows, grids, and X-ray occluded alpha in Slang.
- **Exit Gate (PASS — `78/78` unit tests):** Unit tests in `Tests/Unit/Phase0E1Tests.cpp` pass for `CharacterVirtual` stair/slope physics, layer-filtered sweeps/overlaps, `GreyboxPrimitives` manifold/UV/area checks, and headless Vulkan `DebugDrawPass` rendering.

#### **Milestone E2 — Crowd Navigation (`RTRT::AI`), Animation Blending/Sockets & GPU Particles/Decals** *(Commit `c827514`)*
- **Deliverables (`Engine/`):**
  - `RTRT::AI::SpatialHashGrid` (zero-alloc `O(N)` counting-sort neighbor & separation solver) + `RTRT::AI::FlowField2D` (`PhysicsWorld` walkable floor/ramp/ledge baker + multi-target Dijkstra solver).
  - `World::AnimatorComponent` + `Assets::AnimMetadata`: clip crossfade blending, named 3D `BoneSockets` (`GetSocketWorldMatrix`), normalized-time `AnimEvents`, `.animmeta.json` sidecars, and `60/30/15 Hz` distance/frustum Animation LOD.
  - `DeferredPipeline`: 6-plane CPU frustum culling, GPU instanced `ParticleSystem` (`.vfx.json` soft-depth HDR billboards + bouncing 3D mesh particles), ring-buffered `DecalSystem` (`_MotionDielF0.w` receiver mask), and `GpuAccelStruct` proxy vs. exact skinned BLAS modes.
- **Exit Gate (PASS — `82/82` unit tests, `4/4` CTest):** `Phase0E2Tests.cpp` verifies 300-agent `SpatialHashGrid` separation, Jolt-baked `FlowField2D` routing & `.rtrt_flow` round-trip, clip crossfading/sockets/events/LOD, frustum culling, decals, particles, and skinned BLAS RT shadows.

#### **Milestone E3 — Geometry Mesh LOD + QEM Simplifier, Reusable Editor Suite (`RTRTFramework`), Audio Priority/Crossfader & `InputActionMap`** *(Commit `bc0dfc8`)*
- **Deliverables (`Engine/`, `Framework/` & `Apps/RenderLab`):**
  - **`Assets::MeshSimplifier` & `World::LodGroupComponent`:** Quadric Error Metric (QEM) edge-collapse simplifier for static UV and 4-bone skinned meshes (`GenerateLodChain`, `lod://` URI round-trip), `±10%` hysteresis LOD transitions, active LOD selection/cull in `Extractor`, and dynamic GPU skinning slice capacity growth in `GpuScene`.
  - **`SceneEditor` Upgrade (Map & Greybox Editor):** GUID-keyed Undo/Redo command stack (`Ctrl+Z`/`Y`), multi-select, duplicate (`Ctrl+D`), standalone Greybox Brush Palette (decoupled from inspector in `aaf92e3`), `LodGroupComponent` 1-click QEM generator & forced preview, `ColliderComponent`/`AudioSourceComponent` inspectors, extensible custom game-component inspector registry, Flow-Field baker/visualizer, and **Play-In-Editor (PIE)** (`F5` Play / `Shift+F5` Restore).
  - **`ParticleEditorPanel`:** Live `.vfx.json` billboard & 3D mesh-particle authoring, repeating test burst, and Mesh3D asset picker (wired live into `RenderLab` in `aaf92e3`).
  - **`AnimationEditorPanel`:** Clip timeline scrubber, crossfade previewer, interactive `ImGuizmo` Bone Socket placement, event marker authoring, and `.animmeta.json` sidecar export.
  - **`DebugTelemetryUI` (`F3`):** Rolling 1,000-frame `p50/p95/p99` CPU & GPU pass profiler + cull/LOD/particle/decal/voice counters & 3D debug toggles.
  - **`AudioEngine` Upgrade & `InputActionMap`:** `64` voices with `(Priority, AttenuatedGain, Age)` stealing, retrigger cooldowns, `AudioSourceComponent` world sync, dual-deck streaming music crossfader, and unified KBM + Gamepad JSON-rebindable `InputActionMap` with `0.12 s` press buffering.
- **Exit Gate (PASS — `86/86` unit tests, `4/4` CTest):** `Phase0E3Tests.cpp` verifies QEM LOD simplification/hysteresis, GUID Undo/Redo & PIE restore, `InputActionMap` bindings/deadzones/JSON, and 64-voice audio stealing/crossfading; `EditorWorkspace` is mounted and dogfooded in `RenderLab`.

#### **Milestone E4 — Offline `ShaderPack`, `Assets::Vfs` / `.rtrtpak`, `RTRTFramework` `PRIVATE` Isolation & `RTRT_SHIPPING` Mode** *(Commit `aaf92e3`)*
- **Deliverables (`Engine/`, `Framework/`, `Tools/`, `CMakeLists.txt`):**
  - `RTRTShaderPacker` CLI tool + `Gpu::ShaderPack` runtime loader (`Shaders.rtrtpack` precompiled SPIR-V 1.6 / MetalSource with reflection metadata) + Windows Slang Metal MSL cross-validation (`55/55` shaders clean after `FullscreenBlit.slang` fix).
  - `RTRTPakBuilder` CLI tool + `RTRT::Assets::Vfs` / `PakArchive` virtual mount (`Assets.rtrtpak` read-only shipping container wired into `World::Serializer`, `Texture::Load`, `AnimMetadata`, `ParticleSystem`, and `AudioEngine`).
  - Kept `RTRTFramework` unified while moving `enet`, `miniupnpc`, `miniaudio`, and conditional `nativefiledialog` from `PUBLIC` to `PRIVATE` and promoting clean `Framework/include/RTRT/Framework/{Net,Audio,Input}/` headers (with thin forwarding headers in `Framework/src/`).
  - Added `RTRT_SHIPPING` CMake flag (stripping `EditorWorkspace`, `DebugDrawPass`, and `nativefiledialog`; keeping `RTRT_ENABLE_DLSS` orthogonal) + `rtrt_generate_third_party_notices()` generating `THIRD_PARTY_LICENSES.txt`.
- **Exit Gate (PASS — `90/90` unit tests, `4/4` CTest):** `Phase0E4Tests.cpp` verifies `55/55` MetalSource MSL compilation, `.rtrtpak` loading with loose files deleted/disabled, offline `DeferredPipeline` + `DebugDrawPass` boot without live Slang in **`91.5 ms`**, and `THIRD_PARTY_LICENSES.txt` coverage; `RTRTPakBuilder` and `RTRTShaderPacker` CLI smoke tests passed (`60` SPIR-V / `55` MetalSource blobs).

---

### Phase 1 — Pure Greybox Gameplay Validation (Zero External Production Art) — **COMPLETED**

#### **Milestone G1 — `HumorlessHal` Scaffold & `Greybox_01_MovementGym`** *(Commit `c1ac548`)*
- **Scope:** Create `HumorlessHal/` module (`HumorlessHalCore` + `HumorlessHal` + `HalUnitTests`), plug Hal custom inspectors into `Framework::SceneEditor`, implement `HalPlayerController` (`10.5 m/s` omnidirectional Serious kiting, `65%` air control, crouch, zero fall damage, rocket-jump impulse), and build **`Greybox_01_MovementGym`** using the new Greybox Editor.
- **Exit Gate (PASS — `5/5` `HalUnitTests`, `5/5` CTest, `90/90` `RenderRegression`):** Blind backward stair-climbing, `45°` ramp transitions, ledge drops, and kiting tracks feel crisp, snag-free, and responsive at 60–120+ FPS.

#### **Milestone G2 — Complete Combat/Weapon Mechanics & `Greybox_02_FiringRange`** *(Commit `4bbe932`)*
- **Scope:** Implement `HalWorld` pools, JSON data configs, `HalDamageSystem` (`100/200` Overcharge HP/Armor, `66%` absorption, stagger, overkill gibs), `HalPickupSystem`, direct-reserve `HalWeaponSystem` (starting with Pistol + Rocket Launcher and validating all 6 weapon firing patterns using clean geometric proxy meshes + `.vfx.json` particle presets + procedural synth SFX), minimal vector HUD, and **`Greybox_02_FiringRange`**.
- **Exit Gate (PASS — `9/9` `HalUnitTests`, `5/5` CTest, `90/90` `RenderRegression`):** All weapon mechanics (hitscan, multi-pellet shotgun fan, minigun spinup, rocket splash/rocket-jump, bouncing grenades, piercing plasma bolts) and armor/overcharge math verified in `HalUnitTests` and live on Firing Range dummies.

#### **Milestone G3 — Full Horde AI, Wave Director & 200-Enemy Gate in `Greybox_03_ArenaCrucible`** *(Completed)*
- **Scope:** Implement `HalEnemySystem` (all 5 horde archetype behaviors using color-coded geometric proxies!), `HalWaveDirector` (rebalanced `92`-enemy 3-wave paced onslaught with `≤ 25%` alive wave-overlap rule, active caps, round-robin interleaving, player-safe alcoves, and `≤ 16` spawns/tick benchmark burst throttle), `HalArenaGateSystem`, bait-pickup ambush triggers (`6` Zealots), Peace/War synth music transitions, and **`Greybox_03_ArenaCrucible`** (`120 m x 120 m` pillars/obelisk/terraces arena + baked `.rtrt_flow`) + `--horde-bench 200`.
- **Exit Gate (PASS — `13/13` `HalUnitTests`, `5/5` CTest, `90/90` `RenderRegression`):**
  - **Gameplay Sign-Off:** Rebalanced 3-wave, `92`-enemy onslaught in `Greybox_03_ArenaCrucible` (with Zealot `2.25 m` chain-explosion inner core and single-hit self-detonation fix) validated by playtest using *only* colored geometric proxies.
  - **Performance Sign-Off:** `--horde-bench 200` sustained **`p99 = 3.76 ms`** (`<= 16.67 ms` / `≥ 60 FPS` gate) with `200` active enemies; `200`-enemy CPU tick **`mean = 0.39 ms`**, `p99 = 1.52 ms`.

---

### Phase 2 — Asset Integration & Public itch.io Vertical-Slice Demo — **WORK IN PROGRESS**

#### **Milestone M5 — Production Asset Pipeline Integration (4 Demo Weapons, 4 Demo Enemies, Recorded Audio)** *(Completed — commit `c5cde55`)*
- **Scope:** Import, rig-verify (in `AnimationEditorPanel`), and license-audit (`CREDITS_LICENSES.json`) stylized production `.glb` assets, PBR ORM materials, `.vfx.json` effects, recorded SFX, Peace/War music stems, and Hal's initial dry deadpan voice lines for the Demo roster (Pistol, Coach Shotgun, Minigun, Rocket Launcher; Jackal Swarmer, Solar Caster, Overload Zealot, Bronze Minotaur).
- **Exit Gate (PASS — `55/55` M5 assets in `M5_Asset_Tracker.xlsx`, `133` entries in `CREDITS_LICENSES.json`, `15/15` `HalUnitTests`):** All Demo `.glb` weapons, enemies, pickups, environments, PBR materials, VFX/decals, UI assets, and 56 ElevenLabs audio files verified and license-audited.

#### **Milestone M6 — Level 1 (*The Sunlit Colonnade*), Commercial UX & Public itch.io Demo Launch** *(Work in progress)*
- **Scope:** Assemble **Level 1 (*The Sunlit Colonnade*)** + **1 Endless Survival Arena (*Sandstone Arena*)** with modular Sandstone `.glb` kit, 6 secrets, checkpoints, custom vector Title/Options/Pause/Tally screens, **H.A.L.-TAC Field Dossier (`Tab`)**, Save/Profile persistence, and `RTRT_SHIPPING` package → **Publish Free Public Demo (`v0.5`) on itch.io**.
- **Progress:**
  - **M6.1 — Runtime Production Asset Integration** *(Completed — commit `182b178`, polish/fixes pending playtest)*: Reusable `RTRT::Assets::Loader` prefab/texture/subtree API, 2×2 VFX sprite atlas + textured decals (`BulletHole`/`ScorchCrater`), 4 animated M5 view weapons (Pistol + Dual twin, Shotgun, Minigun with barrel spin, Rocket Launcher), 4 skinned/animated `1.5×` enemy rigs with FSM crossfading & Death linger, 15 3D pickup kit meshes, and `GpuScene`/animation-LOD performance fixes (`HalUnitTests 16/16`, `RenderRegression --unit 91/91`, `HORDE_BENCH 200: p50=3.61ms, p99=6.71ms`).
  - **M6.1 playtest fixes** *(commits `097b50b`, `2ab90d6`)* — Mirrored the left pistol, re-skinned and corrected launcher arms, separated the fired rocket from the view weapon, and synchronized minigun spin-down audio. Recheck the 200-enemy p99 budget before demo release.
  - **M6.1 rendering baseline** *(commit `703fb93`)* — Use the current Colonnade lighting as the Ultra reference. It combines RT shadows, two GI samples per pixel, RT reflections, temporal and spatial denoising, and first-person fill lighting. The earlier M6.1 benchmark predates this configuration.
  - **M6.1b — Cross-platform rendering and graphics presets** *(in progress)* — Follow the [graphics plan](TDD_v1.0.md#45-cross-platform-rendering-and-graphics-presets-m61b) before resuming level production.
    - **M6.1b.1 — Resolution and telemetry.** *(implemented)* Separate framebuffer and internal dimensions, expose benchmark overrides, report actual GPU passes and collect frame percentiles only while the requested enemy count is alive.
    - **M6.1b.2 — M4 hybrid preset.** *(implemented, Windows playtest pending)* Persist Auto, Low, Medium, High and Ultra choices. Target 1080p on M4 with RT sun shadows and environment lighting. Optimize FXAA, align Metal shader packs with native ray queries and preserve Windows Ultra. M6.1b.1 and .2 landed in `87a729d`.
    - **M4 checkpoint.** Native 1080p Medium with AA off ran at 15.20 and 15.43 ms p99 with 200 active enemies. The empty Colonnade reached 16.94 ms p99. See [measurements and remaining checks](TDD_v1.0.md#m61b2-m4-checkpoint).
    - **M6.1b.3 — Raster fallback.** *(implemented, M4 tested)* Low now caches static sun depth and redraws nearby moving casters without RT builds or ray dispatches. At native 1080p with 200 active enemies and AA off, Low measured 13.58 and 15.29 ms p99 versus 15.20 and 15.48 ms for Medium. Both cleared 16.67 ms. Keep Medium as the base M4 default for wider dynamic shadow coverage. See the [paired benchmark and validation](TDD_v1.0.md#m61b3-low-versus-medium).
    - **M6.1b.4 — Qualification.** *(partial, sustained target missed)* The staged Metal shipping build passed offline launch, preset restart and fallback checks. Compared all four presets during a Colonnade pan. Auto selected Medium at native 1080p on M4. Both short runs cleared 16.67 ms p99 at 100 and 200 active enemies. At 250 the results were mixed (16.65 and 17.32 ms). The 15-minute run held 200 enemies for 59,786 intervals at 66.43 FPS average but missed the target every minute (24.64 ms p99 overall). A one-minute Low combat check also missed at 21.72 ms. See [M4 qualification](TDD_v1.0.md#m61b4-m4-qualification).
    - **M6.1b.5 — [Sustained combat profiling](TDD_v1.0.md#m61b5-sustained-combat-profile-on-m4).** *(M4 profiled, optimization pending)* M6.1b.4 landed in `19b3b8d`. In 60-second 200-enemy runs, native Medium reached 20.40 and 20.51 ms p99. Crowded views were GPU-bound. In the slowest 1% of the detailed run the G-buffer averaged 8.55 ms, billboard particles 2.95 ms, RT shadows 2.58 ms and GPU skinning 2.05 ms.
    - **M6.1b.6 — [Enemy geometry LOD and GPU skinning](TDD_v1.0.md#m61b6-enemy-geometry-lod-and-gpu-skinning).** *(implemented, sustained target missed)* Low and Medium use shared simplified enemy meshes, staggered poses, skinned vertex reuse and near-first G-buffer drawing. High and Ultra retain the original rendering path. With 200 live enemies at native 1080p, final 60-second p99 was 15.98 ms on Medium and 14.13 ms on Low. The 15-minute Medium run improved from 24.64 to 21.36 ms p99 (68.05 FPS average). The 16.67 ms target remains open.
    - **M6.1b.7 — [Particle overdraw and decal coverage](TDD_v1.0.md#m61b7-particle-overdraw-and-decal-coverage).** *(implemented, two-minute M4 checks complete)* Low and Medium clip projected decal bounds and sample explosion sprites. High and Ultra retain full effects. At native 1080p with AA off and 200 live enemies, Low improved from 14.13 to 12.55 ms p99. Medium went from 16.82 to 16.16 ms p99. Both presets cleared 16.67 ms overall. Only Low passed both minutes. Medium missed in minute two at 17.36 ms p99.
    - **M6.1b.8 — [G-buffer geometry and RT sun shadows](TDD_v1.0.md#m61b8-g-buffer-geometry-and-rt-sun-shadows).** *(implemented, two-minute M4 checks passed)* Low and Medium use earlier enemy LOD transitions and lighter meshes. Medium shares one RT sun visibility sample per 2×2 block. High and Ultra retain full detail. With 200 live enemies at native 1080p and AA off, Low improved from 12.55 to 11.63 ms p99 and Medium from 16.16 to 13.35 ms. Both passed each minute.
    - **M6.1b.9 — [Sky quality and animation](TDD_v1.0.md#m61b9-sky-quality-and-animation).** *(implemented, two-minute M4 checks passed)* Wind and star twinkle animate during play at fixed time of day. Low skips clouds and the Milky Way. Medium restores the authored clouds, High restores projected cloud shadows and Ultra preserves the complete scene sky including shafts. All tiers respect authored fog and moonlight. At native 1080p with AA off and 200 live enemies, Low measured 12.64 ms p99 and Medium 14.93 ms. Both passed each minute.
    - **M6.1b.10 — [Per-object motion blur](TDD_v1.0.md#m61b10-per-object-motion-blur).** *(implemented, opt-in)* Medium, High and Ultra support depth-aware blur on moving skinned enemies. Low stays off. Windows Ultra defaults are unchanged. In two-minute M4 runs with 200 live enemies at native 1080p and AA off, Medium measured 93.63 FPS and 14.13 ms p99 with blur off, versus 86.86 FPS and 16.64 ms with blur on. Minute two reached 17.19 ms with blur, missing the 16.67 ms target. The three affected GPU passes added 0.76 ms combined. Test compact near-enemy velocity storage and half-resolution filtering against the 0.5 ms budget before reconsidering the default.
    - **M6.1b.11 — [Medium motion blur optimization](TDD_v1.0.md#m61b11-medium-motion-blur-optimization).** *(implemented, two-minute M4 checks passed)* Medium packs velocities for nearby skinned meshes and filters at full resolution. The half-resolution prototype cost more. High and Ultra retain full precision and range. At 1080p with AA off and 200 live enemies, blur on measured 89.61 FPS and 15.37 ms p99, blur off 89.25 FPS and 15.18 ms p99. Both passed each minute. The three affected GPU passes added 0.19 ms combined against a 0.5 ms budget. Keep blur opt-in pending longer tests and a visual review of close combat.
    - **Next — Sustained combat.** Keep Medium as the M4 default pending 900-second runs of both presets. Repeat Medium with blur off first, then on. Inspect blur transitions at 12–14 m, LOD changes, shadow edges and sky-light refreshes in motion. Check a moonlit map and a fog-heavy encounter. Recheck 100 and 250 enemies and retain the 200-enemy native 1080p qualification gate.
    - **Scaled macOS option.** Shipping Medium at 1280×720 internal with 1080p output achieved 14.29 ms p99 for 60 seconds. Compare optional MetalFX to the existing linear filter and test sustained performance separately. Keep native resolution for qualification.
    - **Remaining qualification.** Verify clean deployment, Windows Vulkan including Ultra, and M1/M2-class hardware. Consider baked static lighting and enemy irradiance probes during M6.2 authoring.
  - **M6.2 — The Sunlit Colonnade** *(first playable available, paused for M6.1b)* — The first playable uses a temporary C++ map builder. Complete the [level authoring workflow](TDD_v1.0.md#44-level-authoring-and-runtime-m62) before the final art and balance pass.
    - **M6.2a — Data-driven level architecture** *(pending M6.1b)* — Implement a shared campaign and Survival loader and runtime. Load the serialized world, Hal gameplay definitions and prebaked navigation. Verify that a second layout using existing mechanics runs without C++ changes.
    - **M6.2b — Level editor integration** *(pending)* — Place and configure gameplay entities, trigger volumes and encounters in the RTRT scene editor. Verify save and reload, navigation baking and Play-In-Editor state restoration.
    - **M6.2c — Colonnade migration** *(pending)* — Convert the prototype to editable assets. Verify both launch paths, encounter progression, weapon unlocks, secrets, retries and completion, then remove the level-specific `HalColonnade.cpp` and header.
    - **M6.2d — Level production** *(pending)* — Use the editor to refine architecture, lighting, secret routes, encounter difficulty and pacing. Sign off after the workflow and migration checks above and the playtest below pass.
    - **Prototype baseline** — Run `Build\Release\HumorlessHal.exe --map colonnade` from the repository root or select **Level 1** in the pause menu. The Court of Dawn (20 enemies), Hall of Kings (60) and Great Courtyard (120) each have two secrets. Entering a court starts combat. Clear it to open the next sun gate. Cross the last gate to finish.
    - **Retry** — Press `R` to restore the most recent cleared court's weapons, ammo, score, kills and secrets with fresh health and replenished supplies. Checkpoints last for the current run. Reselect the level to start over.
    - **Playtest before sign-off** — Verify movement and enemy navigation around pillars, check both secret routes in each court, retry after death, and measure first-run duration against the GDD's 12–20 minute target. The automated test advances encounters by removing enemies and cannot establish combat difficulty or pacing.
  - **M6.3–M6.5** *(Pending)* — *Sandstone Arena* Survival, commercial Title/Options/Pause/Tally UX & H.A.L.-TAC Dossier (`Tab`), Save/Profile persistence, and `RTRT_SHIPPING` itch.io Demo (`v0.5`) package.

---

### Phase 3 & Phase 4 — Full Episode Content, Polish & itch.io v1.0 Launch

- **Milestone M7 — Remaining Production Assets & Demo Feedback Tuning:** Finalize production `.glb`/VFX/audio for Dual Pistols, Bounce Grenade Launcher, Star-Priest Laser Repeater, and Winged Sand-Gargoyle; fold itch.io Demo player feedback into combat tuning.
- **Milestone M8 — Levels 2–4, Sanctum Titan Final Boss & 3-Arena Survival Mode:** Author *Oasis of the Sunken Gods*, *Catacombs of the Star-Priests*, and *The Great Pyramid Sanctum* + 3-phase **Sanctum Titan (Khnum-Omega)** boss + all 3 biome Survival Arenas.
- **Milestone M9 — EN/FR Localization, Path-Traced Photo Mode, Hybrid RT/DLSS & 4-Difficulty Balance:** Full English & French localization parity, `F9` freeze-frame OIDN Path-Traced Photo Mode, optional Hybrid RT/DLSS presets, and Tourist/Normal/Hard/Humorless tuning.
- **Milestone M10 — Cross-Platform Release Candidates & itch.io v1.0 Launch:** Clean-machine QA across Windows x64 (NVIDIA/AMD/Intel Vulkan 1.3) & macOS Apple Silicon (Metal 3.2+ `.app`), final `THIRD_PARTY_LICENSES.txt` + `CREDITS_LICENSES.json` audit, and itch.io `butler` release.

---

## 3. Asset Provenance & Division of Responsibilities

To remove all ambiguity around where every mesh, texture, animation, font, sound, and music file comes from, asset sourcing follows a strict **Agent-Generated vs. Creator/Store-Sourced Matrix**:

| Asset Category | Phase 1 (Greybox) Provenance | Phase 2–3 (itch.io Production) Provenance | Who Produces / Integrates |
|---|---|---|---|
| **Greybox Maps & Test Primitives** | `RTRT::Assets::GreyboxPrimitives` + procedural `1 m` Metric Grid PBR textures | Kept in Dev builds as regression gyms | **100% Agent-Generated in C++** (zero external files). |
| **Particle Presets (`.vfx.json`) & Simple Flipbooks/Decals** | Procedural soft radial/spark/ring sprites + `.vfx.json` curves | Tuned in `ParticleEditorPanel` + procedural/Blender-baked smoke & shockwave sprites | **Agent-Generated** (Python/Blender procedural bakes + `.vfx.json`). |
| **Modular Architecture Kits, Obelisks, Gates & Pickups** | Parametric Greybox blocks | **Hybrid:** Either **User-Provided Royalty-Free / CC0 Modular Desert/Sci-Fi Packs** *OR* **Agent-Modeled Stylized Low/Mid-Poly `.glb` Modules via Blender MCP** + CC0 PBR sandstone/basalt texture sets (e.g., AmbientCG / PolyHaven CC0) | **Shared:** User provides preferred store kit *or* Agent models clean architectural `.glb` blocks in Blender + CC0 PBR materials. |
| **Rigged & Animated Enemies (x5) + Sanctum Titan Boss** | Color-coded geometric capsules/articulated proxy `.glb` rigs | **User-Provided / Curated Store or CC0 Packs** (e.g., Quaternius CC0, KayKit, Fab/Unity/CGTrader/itch.io royalty-free monster packs, Mixamo animations) | **User Sources Packs → Agent Integrates** (Agent rescales, packs ORM textures, normalizes skeletons in Blender MCP, authors `.animmeta.json` sockets/events, and logs licenses). |
| **1st-Person Animated View Weapons (x6)** | Clean low-poly geometric proxy `.glb` weapons | **User-Provided Royalty-Free / CC0 FPS Weapon Pack** (or Blender-kitbashed stylized meshes animated in Blender for rigid mechanical parts like minigun barrels / shotgun break-action) | **User Sources Packs** (organic hands/hero guns) **→ Agent Rigs Muzzle Sockets & `.animmeta.json`**. |
| **UI Icons, Fonts & Level Cards** | Built-in crisp procedural `ImDrawList` vector geometry | Open-Font-License (`OFL-1.1`) geometric display/HUD fonts + custom vector HUD icons; optional `image-generator` splash art *(only if you opt into itch.io's Generative-AI tag; otherwise 100% in-engine Path-Traced Photo Mode renders!)* | **Agent-Authored Vector HUD + In-Engine Path-Traced Photo Mode Renders** (avoids AI-art stigma on itch.io!). |
| **SFX, Peace/War Music & Hal Voice** | `AudioEngine` procedural synth waveforms (`ProceduralSoundDesc`) | **User-Provided Royalty-Free Audio Packs** (e.g., Sonniss GDC Commercial-Free Archive, Ovani Sound, Kenney CC0, Freesound CC0) + recorded/licensed voice lines for Hal | **User Sources Audio Stems → Agent Wires `AudioBank.json` Priority & Crossfades**. |

> **Key Store-Tag Recommendation (Zero Generative-AI Stigma on itch.io):** By using **in-engine Path-Traced Photo Mode renders** of your actual 3D arenas for level splash cards and itch.io store key art — combined with CC0/royalty-free 3D/audio packs and Blender-modeled architecture — *Humorless Hal* can ship on itch.io with **zero AI-generated assets**, avoiding mandatory Generative-AI store disclosures and maximizing indie community goodwill.

---

## 4. Copyright, Cleanroom Asset Quarantine & Third-Party Library License Audit

Even for a **100% free** public release on itch.io, redistributing unlicensed assets or violating software license notice clauses creates legal takedown liability. The following compliance controls are mandatory:

### 4.1 Quarantine of Existing Root `RTRT/Assets/` Directory
- The existing root `RTRT/Assets/` folder contains rendering research benchmarks and test scenes (`bedroom`, `ajax`, `veach`, `ccity`, etc.) whose redistribution rights are academic, non-commercial, or unverified.
- **Hard Quarantine Rule:** `HumorlessHal` **must never reference, load, or package any file from root `RTRT/Assets/`**. Only files inside `HumorlessHal/Assets/` are packaged, and every single file in `HumorlessHal/Assets/` is validated on every CTest run by `unit_hal_asset_license_audit` against `HumorlessHal/Assets/CREDITS_LICENSES.json`.
- **Forbidden Store Licenses:** "Editorial Use Only", "Non-Commercial (CC-BY-NC)", "No Derivatives (CC-BY-ND)" when modified, or raw ripped game assets are strictly rejected. Note: Standard Unity Asset Store / Fab **Standard EULA** generally permits shipping assets embedded inside a compiled/packaged standalone game, whereas shipping *raw loose extractable asset-pack folders* can violate store EULAs if redistributed as an open asset dump — therefore, `RTRT_SHIPPING` will bundle `HumorlessHal/Assets/` into a simple read-only **`Assets.rtrtpak`** container (not as DRM, simply standard game resource archiving as required by standard asset-store EULAs!).

### 4.2 Verified RTRT Third-Party Software License Audit
Audited directly against root `CMakeLists.txt` and `Dependencies/`:

| Library / SDK | Usage in Humorless Hal | Verified SPDX License | Shipping Obligation for itch.io (`THIRD_PARTY_LICENSES.txt`) |
|---|---|---|---|
| **GLFW** (`Dependencies/glfw`) | Windowing & input | `Zlib` | Permissive; include copyright notice. |
| **GLM** (`Dependencies/glm`) | Vector/matrix math | `MIT` / Happy Bunny | Permissive; include MIT copyright notice. |
| **Jolt Physics v5.2.0** (FetchContent) | `RTRT::Physics` collision | `MIT` | Permissive; include copyright & permission notice. |
| **volk** & **VulkanMemoryAllocator** | Vulkan 1.3 loader & VMA | `MIT` | Permissive; include copyright & permission notices. |
| **Dear ImGui** & **ImGuizmo** | Vector HUD/menus (Editor stripped in Shipping) | `MIT` | Permissive; include copyright & permission notices. |
| **nlohmann_json** | Config/Save/Level JSON | `MIT` | Permissive; include copyright & permission notice. |
| **tinygltf**, **tinyobjloader**, **tinybvh** | `.glb` loading & Compute BVH | `MIT` | Permissive; include copyright & permission notices. |
| **RadeonRays** (`Dependencies/RadeonRays`) | Legacy math/BVH utility in `RTRTCore` | `MIT` (AMD) | Permissive; include AMD MIT copyright notice. |
| **miniaudio** (`Dependencies/miniaudio`) | Cross-platform audio mixing | `MIT-0` / `Unlicense` | Public-domain equivalent; attribution optional (included for completeness). |
| **stb** (`stb_image`, `stb_image_write`, `stb_image_resize`) | Image decode/encode | `MIT` / `Unlicense` | Public-domain equivalent; include notice. |
| **tinydir** (`Dependencies/tinydir`) | Directory enumeration | `BSD-2-Clause` | Permissive; reproduce BSD-2 copyright notice in binary docs. |
| **Intel OIDN 2.5.1** (`OpenImageDenoise.dll/.dylib`) | Photo Mode AI denoiser | `Apache-2.0` | Permissive; include full Apache-2.0 `LICENSE` and OIDN `NOTICE` text. |
| **Apple `metal-cpp`** (macOS build) | Metal 3.2+ C++ headers | `Apache-2.0` | Permissive; include Apache-2.0 notice in macOS bundle. |
| **Slang Compiler** (`slang.dll/.dylib`) | Offline shader compilation (`RTRTShaderPacker`) | `Apache-2.0 WITH LLVM-exception` | **Not shipped in `RTRT_SHIPPING` builds** (shaders are precompiled to `Shaders.rtrtpack` at build time!). |
| **nativefiledialog**, **ENet**, **miniupnpc** | Dev file dialogs & multiplayer (`TetrisGame`) | `Zlib`, `MIT`, `BSD-3-Clause` | **`nativefiledialog` omitted in `RTRT_SHIPPING`** (`#if !RTRT_SHIPPING` & conditional CMake link); `ENet`/`miniupnpc` kept `PRIVATE` inside unified `RTRTFramework` and dead-stripped by Release linkers from single-player games. |
| **NVIDIA Streamline / DLSS SDK** (`sl.*.dll`, `nvngx_dlss.dll`) | Optional Windows RTX DLSS-SR/RR | **Proprietary NVIDIA RTX SDK EULA** | **Special Care Required:** Redistribution of NGX/Streamline DLLs is permitted in end-user games *only* when following NVIDIA's mandatory UI naming ("NVIDIA DLSS"), copyright attribution in Credits/EULA, and unmodified signed DLL rules. **Fallback Option:** Building with `-DRTRT_ENABLE_DLSS=OFF` produces a **100% pure Open-Source-licensed distribution** with zero proprietary DLLs! |

### 4.3 Automated Release-Gate Compliance Checks (`CTest`)
1. **`unit_third_party_license_bundle`:** Verifies `THIRD_PARTY_LICENSES.txt` exists, includes every active CMake dependency's copyright/notice text (including conditional NVIDIA DLSS notice if `RTRT_HAS_DLSS=1` and Intel OIDN Apache-2.0 `NOTICE` if `RTRT_HAS_OIDN=1`), and is copied into the CPack output root.
2. **`unit_hal_asset_license_audit`:** Verifies 100% of files under `HumorlessHal/Assets/` match an approved entry in `CREDITS_LICENSES.json`, verifies zero file paths point outside `HumorlessHal/Assets/` (enforcing the `RTRT/Assets/` quarantine), and generates the in-game Credits roll automatically.
