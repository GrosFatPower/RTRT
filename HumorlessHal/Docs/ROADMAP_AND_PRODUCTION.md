# HUMORLESS HAL — Development Roadmap, Production Pipeline & itch.io Shipping Plan

**Status:** Locked Execution & Production Specification  
**Goal:** Take *Humorless Hal* from initial repository scaffolding on branch `HumorlessHal` to a **Public itch.io Vertical-Slice Demo** and a **Commercial itch.io Version 1.0 Release** (Windows x64 Primary + macOS Apple Silicon Secondary).  
**Companion Documents:** `GDD_v1.0.md` • `TDD_v1.0.md`

---

## 1. Master Phased Strategy

To prevent the classic indie FPS trap of spending months on art before combat feels electric — or building a tech prototype that lacks commercial tooling to finish — development is organized into **4 Phases (10 Concrete Milestones)**, each with objective functional, automated-test, and frame-time exit criteria:

```mermaid
flowchart LR
  subgraph P1["Phase 1: Core & 200-Enemy Prototype"]
    M1["M1: App Scaffold & Jolt Player Movement"] --> M2["M2: Combat Core, Pistol & Rocket Launcher"]
    M2 --> M3["M3: Flow-Field AI, 2 Enemies & Gibs"]
    M3 --> M4["M4: 200+ Horde Scalability & Editor"]
  end
  subgraph P2["Phase 2: Public itch.io Demo"]
    M4 --> M5["M5: Demo Arsenal, 4 Enemies & Audio/Music"]
    M5 --> M6["M6: Level 1, Commercial UX & HAL_SHIPPING"]
  end
  subgraph P3["Phase 3: Full Episode & Boss"]
    M6 --> M7["M7: Full 6-Weapon & 5-Enemy Roster"]
    M7 --> M8["M8: Levels 2–4, Sanctum Titan Boss & Survival"]
  end
  subgraph P4["Phase 4: Polish & itch.io v1.0"]
    M8 --> M9["M9: Localization, Photo Mode, RT/DLSS & Balance"]
    M9 --> M10["M10: Cross-Platform QA & itch.io v1.0 Launch"]
  end
```

---

## 2. Detailed Milestone Breakdown & Exit Criteria

### Phase 1 — Core Feel & 200-Enemy Technical Prototype (Greybox + Synth Audio)

#### **M1 — Module Scaffolding, Engine Hooks & Serious Movement**
- **Scope:**
  - Create top-level `HumorlessHal/` CMake module (`HumorlessHalCore` + `HumorlessHal` target + `HalUnitTests`), wired into root `CMakeLists.txt`.
  - Implement `EntityWorld` destroy callback & render transform interpolation alpha (`RTRTCore`).
  - Extend `RTRT::Physics::PhysicsWorld` (PIMPL) with `CollisionLayer` masks, `AddStaticMesh` (`JPH::MeshShape`), `CharacterVirtual` wrapper, `SweepSphere`, and `OverlapSphere`.
  - Implement `HalPlayerController` (`10.5 m/s` omnidirectional speed, snappy accel/decel, `65%` air control, stair step-up, crouch, zero fall damage) in a **Greybox Movement & Stairs Test Gym**.
- **Exit Gate:**
  - Player kiting backward up stairs, across slopes, and off high terraces at 60+ FPS feels effortless and snag-free.
  - Unit tests pass for movement acceleration curves, coyote/jump buffering, and Jolt `CharacterVirtual` stair/slope collision.

#### **M2 — Combat Pipeline, Heavy Pistol, Rocket Launcher & Overcharge Pickups**
- **Scope:**
  - Implement `HalWorld` `SparseSet` pools, `Config/GameplayConfig.json` + `Weapons.json` + `Pickups.json` loader, and `HalDamageSystem` (`100/200` Health & Armor, `66%` armor absorption, rocket-jump self-impulse).
  - Implement `HalWeaponSystem` (direct reserve ammo, `0.18 s` quick-swap), `HalViewWeaponRig` (procedural bob/recoil/muzzle flash), **Heavy Service Pistol** (hitscan), and **Goliath Rocket Launcher** (`SweepSphere` projectile + `OverlapSphere` explosion + LOS check).
  - Implement `HalPickupSystem` (pills/shards up to 200, medkits/armor up to 100, rocket crates) and minimal vector combat HUD.
  - Add initial GPU billboard particle & ring-buffered decal pass in `RTRT::Render::DeferredPipeline`.
- **Exit Gate:**
  - Both weapons fire, swap, knock back, gib dummy targets, and interact cleanly with health/armor/ammo pickups; 100% deterministic damage/armor unit tests pass.

#### **M3 — Flow-Field Navigation, First Two Enemy Archetypes & Arcade Gibs**
- **Scope:**
  - Implement `HalSpatialGrid` (zero-alloc counting-sort 2D grid) and `HalFlowField` (`1.0 m` 2.5D walkable grid baker + 15 Hz Dijkstra solver).
  - Upgrade `World::AnimatorComponent` with clip crossfading and non-looping completion flags.
  - Implement `HalEnemySystem` FSM (`SpawnIn`, `Idle`, `Approach`, `Windup`, `Attack`, `Stunned`, `Dead`), stagger thresholds, and **Overkill Arcade Gibbing** (`3.5 s` bouncing chunk fade-out).
  - Build **Anubis Jackal-Fiend** (fast melee swarmer) and **Solar Cultist** (emerald projectile caster) with proxy `.glb` rigs and procedural `AudioEngine` SFX.
- **Exit Gate:**
  - Mixed groups of 30–50 Swarmers + Casters navigate around temple pillars and up ramps smoothly without snagging or collapsing into one point; projectiles are clearly readable and dodgeable.

#### **M4 — 200+ Horde Scalability, In-Engine `HalLevelEditor` & Greybox Prototype Arena**
- **Scope:**
  - Implement `DeferredPipeline` CPU SIMD frustum culling, distance/frustum 60/30/15 Hz skeletal animation & GPU skinning LOD, and Hybrid-RT horde proxy BLAS path.
  - Build **`HalLevelEditor` (`F1` in `HAL_DEV`)** extending `Framework::SceneEditor`: place modular `.glb` blocks, author Spawn Zones, Trigger Volumes, Sliding Gates, Bait Pickups, Wave Scripts, one-click **"Bake Flow Grid"**, and instant **Play-From-Here**.
  - Implement `HalWaveDirector` (`≤ 25%` alive wave-overlap rule + per-tick `≤ 16` spawn throttle) and `HalHordeBenchmark` (`--horde-bench 200`).
  - Assemble the **Prototype Sandstone Greybox Arena** (repeatable 3-wave encounter + restart).
- **Exit Gate (Go/No-Go Fun & Performance Gate):**
  - **100+ active enemies** sustained comfortably above 60 FPS; **200+ active enemies** benchmarked within `< 16.67 ms` p99 on Tier-1 hardware with zero mid-wave heap-spike stalls.
  - Core loop (backpedal-kiting, rocket crowd-gibbing, dodging caster volleys, grabbing perimeter pickups) is demonstrably fun before full art production begins.

---

### Phase 2 — Public itch.io Vertical-Slice Demo

#### **M5 — Demo Arsenal (4 Weapons), 4 Enemy Archetypes & Dynamic Peace/War Audio**
- **Scope:**
  - Add **Double-Barrel Coach Shotgun** and **M-600 Rotary Minigun**.
  - Add **Overload Zealot** (audio-telegraphed suicidal bomb-runner with chain-detonation!) and **Bronze Minotaur** (telegraphed bull-charger + heavy drop).
  - Upgrade `RTRT::AudioEngine` with priority voice caps and Dual-Deck **Peace ↔ War ↔ Victory Sting** music crossfading; integrate Hal's initial dry deadpan voice callouts.
  - Replace greybox weapon/enemy proxies for the Demo quartet with stylized production `.glb` models, PBR ORM textures, and curated SFX.
- **Exit Gate:**
  - Overload Zealot scream is 100% audible over 150 active enemies + Minigun fire; chain-detonating a Bomb-Runner inside a Jackal pack works reliably and feels thrilling.

#### **M6 — Level 1 (*The Sunlit Colonnade*), Commercial UX, `HAL_SHIPPING` & itch.io Demo Launch**
- **Scope:**
  - Author **Level 1 (*The Sunlit Colonnade*)** end-to-end with modular Sandstone `.glb` kit, 4 escalating arenas, 6 secrets (including 1 deadpan bait-pill ambush), per-arena checkpoints, and End-of-Level Tally Screen + **1 Endless Survival Arena (*Sandstone Arena*)**.
  - Build custom vector **Title Screen, Pause Menu, Options (Video/Audio/Controls/Accessibility), Save/Profile system, and H.A.L.-TAC Field Dossier (`Tab`)**.
  - Implement **Offline Precompiled Shader Pack** + **`HAL_SHIPPING` CMake configuration** + automated CPack / itch.io `butler` packaging + `CREDITS_LICENSES.json` validator.
- **Exit Gate (Public Milestone):**
  - Standalone `HAL_SHIPPING` ZIP boots in `< 1.5 s` on a clean Windows PC **without Vulkan SDK installed**; zero raw ImGui debug windows reachable.
  - **Publish Free Public Demo (`v0.5`) on itch.io** to gather player telemetry, movement/difficulty feedback, and wishlists/followers.

---

### Phase 3 — Full Content Production (Episode Levels 2–4, Full Roster & Final Boss)

#### **M7 — Complete 6-Weapon & 5-Enemy Roster + Demo Feedback Tuning**
- **Scope:**
  - Integrate player feedback from the itch.io Public Demo into movement, HUD clarity, and wave pacing.
  - Implement **Dual Heavy Pistols** upgrade, **Jackal Bounce Grenade Launcher**, and **Star-Priest Laser Repeater** (completing all 6 weapons).
  - Implement **Winged Sand-Gargoyle** (`HalFlyingComponent` aerial harasser, completing all 5 horde archetypes).
- **Exit Gate:**
  - All 6 weapons and 5 horde archetypes validated together in `HalHordeBenchmark` at 200+ active entities with full production `.glb` assets, animations, VFX, and audio.

#### **M8 — Episode Levels 2–4, Sanctum Titan Final Boss & 3-Arena Endless Survival**
- **Scope:**
  - Build modular environment kits and author **Level 2 (*Oasis of the Sunken Gods*)**, **Level 3 (*Catacombs of the Star-Priests*)**, and **Level 4 (*The Great Pyramid Sanctum*)**, each with 5–8 secrets, H.A.L.-TAC lore tablets, and distinct combat geometry.
  - Implement `HalBossSystem` and the 3-phase **Sanctum Titan (Khnum-Omega)** final boss encounter (shockwave jump-rings, weak-point shoulder pylons, shootable homing meteors, chest core climax + horde waves).
  - Expand **Endless Survival Mode** to all 3 biome arenas (*Sandstone*, *Oasis*, *Sanctum*) with Bronze/Silver/Gold/Humorless medals.
- **Exit Gate:**
  - Full 4-level Episode + Boss + 3 Survival Arenas playable start-to-finish with persistent profile unlocks, checkpoints, and end-credits roll.

---

### Phase 4 — Commercial Polish, Cross-Platform QA & itch.io v1.0 Release

#### **M9 — EN/FR Localization, Path-Traced Photo Mode, Hybrid RT/DLSS & 4-Difficulty Balance**
- **Scope:**
  - Complete **English (EN)** and **French (FR)** localization across all UI, subtitles, H.A.L.-TAC entries, and level tallies.
  - Integrate **Zero-Reload Path-Traced Photo Mode (`F9`)** using RTRT's `PathTracerPipeline` + Intel OIDN 2.5 (builds full posed BLAS on freeze, orbit camera, exposure/FOV controls, PNG export).
  - Tune and capability-gate optional **Hybrid RT Shadows/GI + NVIDIA DLSS** graphics presets (`Low / Medium / High / Ultra-RT`).
  - Balance all **4 Difficulty Tiers (`Tourist`, `Normal`, `Hard`, `Humorless`)** and Gamepad aim-magnetism/deadzone ergonomics.
- **Exit Gate:**
  - Full playthrough verified in both EN and FR across `Tourist` and `Humorless` difficulties; Photo Mode exports crisp denoised screenshots mid-explosion without state corruption on resume.

#### **M10 — Windows x64 + macOS Apple Silicon Release Candidates & itch.io v1.0 Launch**
- **Scope:**
  - Clean-machine compatibility testing across NVIDIA, AMD, and Intel GPUs on Windows 10/11 (`Vulkan 1.3`, both HW Ray Query and Compute BVH fallback) and Apple Silicon M-series Macs (`Metal 3.2+` `.app` bundle).
  - Final `CREDITS_LICENSES.json` audit, itch.io store page assets (trailer captured in gameplay + Photo Mode key art, localized EN/FR store description, hardware specs), and `butler` channel deployment (`windows-x64`, `macos-arm64`).
- **Exit Gate:**
  - Zero P0/P1 crashes, zero missing textures/glyphs/licenses, `< 16.67 ms` p99 frame-time target met on reference specs → **Ship v1.0 on itch.io**.

---

## 3. 3D Art, Animation & Audio Asset Pipeline Standards

To ensure consistent visual readability, 200-enemy GPU performance, and legal compliance on itch.io, every asset imported into `HumorlessHal/Assets/` must obey the following technical specs:

### 3.1 3D Geometry & Texture Budgets (`.glb` Binary glTF 2.0)
| Asset Category | Triangle Budget | Texture Resolution & Packing | Rig / Collision Requirements |
|---|---|---|---|
| **1st-Person View Weapon (x6)** | `4,000 – 10,000` tris | `1024²` or `2048²` (`BaseColor` sRGB + `Normal` + `ORM` Occlusion/Roughness/Metallic + optional `Emissive`) | Root + Muzzle socket + animated slide/barrels/hands (`Draw`, `Idle`, `Fire`). |
| **Light/Medium Horde Enemy (x4)** | **`1,500 – 3,200` tris** | `1024²` (`BaseColor` + `Normal` + `ORM` + `Emissive` eyes/cores) | `≤ 28` bones! Shared humanoid/biped rig where possible (`Idle`, `Run`, `Attack`, `Stun`, `Death`). |
| **Bronze Minotaur Brute (x1)** | **`3,500 – 5,000` tris** | `1024² – 2048²` | `≤ 35` bones (`Idle`, `Walk`, `ChargeRoar`, `ChargeRun`, `Recover`, `MeleeSmash`, `Death`). |
| **Sanctum Titan Boss (x1)** | `12,000 – 20,000` tris | `2048²` x 2 material sets | `≤ 48` bones + destructible pylon sub-meshes / weak-point hitboxes. |
| **Modular Temple Kit Piece** | `100 – 2,500` tris/module | Trim-sheet & tileable `1024² – 2048²` sandstone/basalt/alien PBR textures | Grid-snapped pivots (`1 m` / `2 m` / `4 m` increments); clean manifold geometry for Jolt `MeshShape`. |
| **Gibs, Projectiles & Pickups** | `80 – 450` tris | Shared `512² – 1024²` atlas + bright unlit/emissive core | Simple sphere/capsule collision radius in JSON. |

### 3.2 Mandatory Licensing & Attribution Gate (`CREDITS_LICENSES.json`)
Every external CC0, Royalty-Free commercial pack, font, SFX, or music stem placed in `HumorlessHal/Assets/` **must** be logged at import time in `HumorlessHal/Assets/CREDITS_LICENSES.json`:
- Fields: `assetPathPattern`, `sourceName`, `author`, `url`, `licenseType` (`Original`, `CC0-1.0`, `CC-BY-4.0`, `RoyaltyFreeCommercial`), `attributionText`, `aiGenerated` (`false` by policy for clean non-AI store tagging unless explicitly flagged).
- **Automated CMake/CTest Check (`unit_hal_asset_license_audit`):** Scans `HumorlessHal/Assets/` and **fails the build** if any shipped `.glb`, `.png`, `.ogg`, `.wav`, or `.ttf` file is uncovered by a valid redistributable license entry, and auto-generates the in-game **Credits** screen text!

---

## 4. Quality Assurance, Testing & Regression Matrix

Following RTRT's established engineering culture (63 automated engine tests in `Tests/`), `HumorlessHal` maintains four automated verification tiers:

1. **Fast Headless Gameplay Unit Tests (`HalUnitTests`, `< 1 s`, runs on every build):**
   - Movement accel/decel/air-control kinematics.
   - `66%` armor absorption, `100` base cap vs `200` overcharge cap, overkill gib threshold arithmetic.
   - Weapon direct-reserve ammo consumption, quick-swap timing, explosion linear falloff, and self-damage reduction.
   - `HalSpatialGrid` neighbor accuracy, `HalFlowField` obstacle/stair routing, and `HalWaveDirector` `≤ 25%` overlap & per-tick spawn throttling.
   - JSON config schema validation + `EN`/`FR` localization key parity check (`Locale_EN` keys == `Locale_FR` keys) + `CREDITS_LICENSES.json` coverage check.
2. **Headless Deterministic Horde Stress Simulation (`HumorlessHal --horde-bench 250 --headless --frames 3600`):**
   - Simulates 60 full seconds (`3,600` fixed ticks) of 250 active enemies, projectiles, explosions, gibs, and deferred entity destruction **without a GPU**, verifying zero crashes, zero dangling `EntityHandle` dereferences, stable memory footprint, and `< 4.5 ms/tick` CPU simulation time.
3. **GPU Render & Frame-Time Regression (`HumorlessHal --horde-bench 200 --frames 1200`):**
   - Validates `DeferredPipeline` + GPU skinning + frustum culling + particles/decals + optional Hybrid RT proxy BLAS, asserting `p99 <= 16.67 ms` on reference hardware.
4. **Shipping Package Smoke Test (`HalPackageSmoke`):**
   - Extracts the CPack-generated `HAL_SHIPPING` archive into an isolated temp directory (with `VULKAN_SDK` unset in environment!), boots `HumorlessHal.exe --smoke-frames 120`, and verifies clean startup from precompiled shaders, audio init, level load, and zero-error exit.

---

## 5. itch.io Packaging & Distribution Checklist

### 5.1 Automated Build & `butler` Deployment
- **Windows x64 (`humorless-hal-win64` channel):**
  - Portable self-contained folder: `HumorlessHal.exe`, precompiled `Shaders.pack`, `Assets/`, `Config/`, `CREDITS.txt`, `README.txt`, plus optional runtime DLLs (`OpenImageDenoise.dll` + Streamline DLSS DLLs dynamically loaded only if present/supported; zero Visual C++ debug DLL dependencies).
  - Deployed via `butler push build/package/win64 <user>/humorless-hal:windows-x64 --userversion <X.Y.Z>` (enabling tiny delta patches for itch.io app users!).
- **macOS Apple Silicon (`humorless-hal-macos-arm64` channel):**
  - Self-contained `HumorlessHal.app` bundle (`RTRT_GPU_BACKEND=METAL`, precompiled Metal shader pack, bundled `libOpenImageDenoise.dylib` with `@executable_path/../Frameworks` rpath, ad-hoc or Developer ID signed).

### 5.2 Key Project Risks & Mitigations
| Risk | Impact | Mitigation Baked Into Specs |
|---|---|---|
| **3D Content & Animation Bottleneck** | Stalls progress between M4 Prototype and v1.0. | Strict `1.5k–5k` tri stylized spec, shared biped rigs, modular trim-sheet temple kits, and early Public Demo (`M6`) validating 1 level + 4 enemies before building Levels 2–4. |
| **200-Enemy Frame-Time Spikes** | Breaks fast-FPS aiming feel even if average FPS is 90+. | Max `16` spawns/tick cap, prewarmed level assets (zero mid-combat disk I/O), zero-alloc `HalSpatialGrid`, 15 Hz flow field, distance/frustum animation LOD, and proxy BLAS for Hybrid RT. |
| **Arena Visual Clutter at 200+ Monsters** | Player loses track of projectiles or gets stuck on corpses. | Saturated warm-sand vs neon-projectile color separation, zero enemy hitscan attacks, and `3.5 s` fading gibs/corpses. |
| **Clean-PC Driver / Missing SDK Failures on itch.io** | Bad day-1 player reviews on non-dev machines. | Offline precompiled shader pack (`HAL_SHIPPING`), `ComputeBvh` automatic fallback on GPUs without `VK_KHR_ray_query`, and automated `HalPackageSmoke` test with `VULKAN_SDK` stripped. |
