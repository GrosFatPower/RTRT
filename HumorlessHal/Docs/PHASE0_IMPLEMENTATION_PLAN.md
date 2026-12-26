# HUMORLESS HAL — Phase 0 Implementation Plan (`E1–E4`: RTRT Engine & Editor Foundations)

**Status:** Approved Phase 0 Execution Plan  
**Companion Documents:** `GDD_v1.0.md` • `TDD_v1.0.md` • `ROADMAP_AND_PRODUCTION.md`

---

## Goal Description

Before writing any *Humorless Hal* gameplay code, Phase 0 upgrades **`RTRTCore` (`Engine/`)** and **`RTRTFramework` (`Framework/`)** into a self-contained, game-agnostic C++20 3D game engine, dockable visual authoring workspace, and SDK-free shipping pipeline. Every subsystem honors `AGENTS.md` house style (classic `.h`/`.cpp` include guards, PIMPL isolation of `volk`/`VMA`/`slang`/`Jolt`/`OIDN`/`miniaudio`/`enet`/`miniupnpc`/`nfd`, `iFoo`/`oFoo`/`ioFoo` parameters, spaces inside parentheses) and preserves 100% compatibility with `RenderLab`, `FpsGame`, `TetrisGame`, and all 63 existing unit and render regression tests.

### Execution Pacing (Locked)
Execution proceeds **one milestone checkpoint at a time (`E1 → Review/Commit → E2 → Review/Commit → E3 → Review/Commit → E4`)**. At the end of each milestone, all targets (`RenderLab`, `FpsGame`, `TetrisGame`, `RenderRegression`) are built and verified against both existing and newly added regression tests before pausing for inspection and git commit.

```mermaid
flowchart LR
  S1["Checkpoint E1: Extensible ECS, Greybox/Collider Components, Jolt Character/Mesh & DebugDraw"] --> S2["Checkpoint E2: AI FlowField/SpatialGrid, Anim Blend/Sockets/LOD, Mesh+Billboard Particles & GBuffer Decals"]
  S2 --> S3["Checkpoint E3: Geometry Mesh LOD + QEM Simplifier, Dockable EditorWorkspace, Audio & InputActionMap"]
  S3 --> S4["Checkpoint E4: Offline ShaderPack (+Metal MSL Check), PakArchive VFS, PRIVATE Framework Isolation & RTRT_SHIPPING"]
```

---

## Locked Architectural Decisions & Pitfall Mitigations

| # | Area | Locked Decision & Pitfall Mitigation |
|---|---|---|
| **1** | **Native Extensible ECS (`EntityWorld`)** | `World::EntityWorld` gains generic type-erased `RegisterComponentPool<T>(iTypeName, ComponentHooks<T>)` backed by `Core::SparseSet<T, Core::EntityTag>`. Both new engine components and future game components serialize, clone, and restore automatically across `.world.json`, `.prefab.json`, GUID-keyed Undo/Redo, and Play-In-Editor (PIE). |
| **2** | **Declarative + Imperative Physics/Audio** | First-class serialized `GreyboxBrushComponent`, `Physics::ColliderComponent` (including `AutoStaticMesh` from entity renderables/brushes & `TriggerVolume`), and `Framework::AudioSourceComponent` enable zero-code map authoring, alongside the low-level imperative `PhysicsWorld` (`CharacterVirtual`, raycasts, sweeps, overlaps) and `AudioEngine` APIs. |
| **3** | **Mesh Multi-Index & `greybox://` URIs** | `Assets::Mesh::_Indices` uses 3 `Vec3i(v, n, uv)` corners per triangle (`TriangleCount() == _Indices.size() / 3`). `GreyboxPrimitives` emits matching 3-entry triangles under canonical `greybox://...` URIs reconstructed automatically by `World::Serializer` with zero temp disk files. |
| **4** | **GPU-First Skinning & Named Bone Sockets** | `EntityWorld::UpdateSkinning(iAssets, bool iComputeCpuVertices = false)` skips ~750k CPU per-vertex `mat3` inversions/frame on GPU pipelines; `Assets::Loader` populates `Skeleton::_JointNames` & `_JointParents`, and `<Asset>.animmeta.json` sidecars persist Bone Sockets and AnimEvents across Blender `.glb` re-exports. |
| **5** | **Jolt `kQueryOnly` Broadphase (`300+` Hitboxes)** | `PhysicsWorld` adds a 3rd Jolt broadphase tree `BroadPhaseLayers::kQueryOnly(2)` for `KinematicHitbox` and `TriggerVolume`: zero `O(N²)` contact pairs during `Step()`, while narrowphase `Raycast` / `SweepSphere` / `OverlapSphere` query `kQueryOnly` at full SIMD speed. |
| **6** | **SoA CPU Particles (Billboards + 3D Meshes)** | `Render::ParticleSystem` runs deterministic AVX2/NEON SoA CPU simulation (`16k–32k` cap, optional plane/floor bounce) rendering **both** soft-depth HDR billboards (fire, smoke, plasma) **and** instanced 3D mesh particles (bouncing gib chunks, stone debris, brass shell casings) with zero ECS entity churn. |
| **7** | **Deferred OBB Decals + `MotionDielF0.w` Mask** | `GBuffer.slang` writes a `DecalReceiverMask` (`1.0` static/world, `0.0` dynamic skinned characters by default) into the reserved `SV_Target3.w` (`_MotionDielF0.w`) channel. `Decals.slang` projects OBB decals against `GBufferDepth` before `Deferred_Lighting` (receiving full PBR lighting & RT shadows) while masking out character feet so floor craters never swim across moving enemies. |
| **8** | **Hybrid-RT Crowd Proxy vs. Photo-Mode BLAS** | Fixes `GpuAccelStruct` skinned leaf-AABB mismatch: real-time Hybrid RT uses consistent padded bind-pose/proxy BLAS via fast `UpdateTlas`, while `BuildExactSkinnedBlas` builds exact posed BLASes on freeze-frame for Path-Traced Photo Mode. |
| **9** | **Cross-Backend Thick 3D `DebugDrawPass`** | Pulls line segments via `SV_VertexID` (`6` verts/segment) into camera-facing pixel-width quads sampling normalized-UV `GBufferDepth` (full alpha unoccluded, configurable X-ray alpha occluded) — works identically on Vulkan (even under DLSS upscaling) and macOS Metal (where hardware `lineWidth > 1` is unsupported). |
| **10** | **Geometry Mesh LOD + QEM Auto-Simplifier** | `World::LodGroupComponent` (`LOD0..LOD3` + optional `_MaxDrawDistance`) evaluates distance thresholds with a `±10%` hysteresis band inside `EntityWorld::UpdateLodGroups` and marks renderables dirty **strictly on LOD transitions** (zero per-frame `FramePacket` churn). `Assets::MeshSimplifier` provides a built-in Quadric Error Metric (QEM) simplifier preserving UV seams, normals, and 4-bone skeletal `Joints`/`Weights` under deterministic `lod://<BaseKey>?ratio=...` URIs, while `GpuScene` tracks per-entity `_EntityToSkinnedVertexCapacity` so charging enemies transitioning `LOD2 → LOD0` never overflow their GPU-skinned vertex slice. |
| **11** | **Unified Dockable `Framework::EditorWorkspace`** | Enables `ImGuiConfigFlags_DockingEnable` (supported by vendored Dear ImGui `1.92.9`) inside a reusable `EditorWorkspace` mounted by default in `RenderLab` **and** toggleable via `F1` in Dev game builds with `F5` Play-In-Editor. |
| **12** | **Cross-Backend `ShaderPack` + Metal MSL Check** | `Shaders.rtrtpack` serializes complete `Gpu::ShaderBlob` structs (including Metal reflection indices) inside `SlangCompiler`, AND Windows unit tests cross-compile all engine `.slang` shaders to `MetalSource` (MSL) via Slang so Windows commits never silently break macOS Metal. |
| **13** | **`PakArchive` VFS, Unified `RTRTFramework` & Orthogonal DLSS** | `Assets::Vfs` mounts `Assets.rtrtpak` across loaders and `AudioEngine`; `RTRTFramework` remains a single cohesive engine target (leaving `TetrisGame` untouched) while tightening `enet`, `miniupnpc`, `miniaudio`, and `nativefiledialog` from `PUBLIC` to `PRIVATE` and exposing clean `Framework/include/RTRT/Framework/{Net,Audio,Input}/` headers (with forwarding headers in `Framework/src/`); `RTRT_ENABLE_DLSS` stays orthogonal in `RTRT_SHIPPING`. |

---

## Proposed Changes

### Checkpoint 1 (`E1`) — Extensible ECS, Greybox/Collider Components, Jolt Physics & `DebugDrawPass`

#### [NEW] `Engine/include/RTRT/World/ComponentPool.h`, [MODIFY] `Engine/include/RTRT/World/Components.h`, `Engine/include/RTRT/World/EntityWorld.h` & `Engine/src/World/EntityWorld.cpp`
- Define type-erased `IComponentPool` + templated `SparseComponentPool<T>` (wrapping `Core::SparseSet<T, Core::EntityTag>`) with JSON archive hooks (`JsonArchiveWriter` / `JsonArchiveReader` PIMPL keeping `nlohmann_json` out of public `Engine/include/` headers).
- Add `EntityWorld` generic pool API & destroy listeners:
  ```cpp
  template <typename T>
  Core::SparseSet<T> & RegisterComponentPool( const std::string & iTypeName, ComponentHooks<T> iHooks = {} );

  template <typename T, typename... Args>
  T &       AddComponent( Core::EntityHandle iEntity, Args &&... iArgs );
  template <typename T>
  T *       GetComponent( Core::EntityHandle iEntity ) noexcept;
  template <typename T>
  const T * GetComponent( Core::EntityHandle iEntity ) const noexcept;
  template <typename T>
  bool      RemoveComponent( Core::EntityHandle iEntity );
  template <typename T>
  Core::SparseSet<T> * TryGetPool() noexcept;
  ```
- Add `GreyboxBrushComponent` (`GreyboxShapeType`: `Box`, `Ramp`, `Stairs`, `Cylinder`, `Arch`; `_Dimensions`, `_StepCount`, `_ArchOpening`, `_GridColor`, `_AutoCollider = true`) and `bool _ReceivesDecals = true` on `RenderableComponent` (default `false` when `SkinInstanceComponent` is attached).
- Add `_PrevLocalPos`, `_PrevLocalRot`, `_PrevLocalScale` to `TransformComponent` + `UpdateTransformHierarchyInterpolated( float iAlpha )`.
- Add `bool iComputeCpuVertices = false` parameter to `EntityWorld::UpdateSkinning`.

#### [NEW] `Engine/include/RTRT/Assets/GreyboxPrimitives.h` & `Engine/src/Assets/GreyboxPrimitives.cpp`
- Procedural world-space metric-UV (`1 UV = 1.0 m`) manifold generators for Box, Ramp, Stairs, Cylinder, and Arch + procedural mipmapped `1 m / 5 m` Metric Grid PBR material builder + `TryResolveProceduralUri("greybox://...", ioAssets)` and `RebuildEntityGreyboxBrush( ioWorld, ioAssets, iEntity )`.

#### [MODIFY] `Engine/include/RTRT/World/Serializer.h` & `Engine/src/World/Serializer.cpp`
- Serialize and deserialize all registered `IComponentPool` instances under `"customComponents"` per entity (and in prefabs), resolve `greybox://` URIs on load, and add `SaveWorldToString` / `LoadWorldFromString` for zero-disk Play-In-Editor snapshots.

#### [MODIFY] `Engine/include/RTRT/Physics/PhysicsComponents.h`, `Engine/include/RTRT/Physics/PhysicsWorld.h` & `Engine/src/Physics/PhysicsWorld.cpp`
- Add 16-bit `CollisionLayer` / `CollisionLayerMask` (`StaticWorld`, `Character`, `KinematicHitbox`, `DynamicProp`, `Projectile`, `TriggerVolume`, `Debris`), `BroadPhaseLayers::kQueryOnly(2)`, `ShapeType::StaticMesh`, `ShapeType::ConvexHull`, and `ShapeType::AutoStaticMesh`.
- Add declarative `Physics::ColliderComponent` (registered in `EntityWorld`) + `PhysicsWorld::SyncCollidersFromWorld( World::EntityWorld & ioWorld, const Assets::Registry & iAssets )` (auto-creating/updating/removing Jolt bodies when entities or `GreyboxBrushComponent` dimensions change).
- Add `CharacterId` PIMPL wrapper over `JPH::CharacterVirtual` (`CreateCharacter`, `DestroyCharacter`, `MoveCharacter`, `SetCharacterPosition`, `SetCharacterHeight`, `GetCharacterState`).
- Add layer-filtered `Raycast`, `RaycastAll`, `SweepSphere`, `SweepCapsule`, `OverlapSphere`, `OverlapBox`, and `CollectDebugLines`.

#### [NEW] `Engine/include/RTRT/Render/DebugDrawPass.h`, `Engine/src/Render/DebugDrawPass.cpp` & `Shaders/Slang/PostProcess/DebugDraw.slang`
- Cross-backend thick-quad 3D debug line renderer (`AddLine`, `AddWireBox`, `AddWireObb`, `AddWireSphere`, `AddWireCapsule`, `AddArrow`, `AddXZGrid`, `AddWorldLabel`) sampling `GBufferDepth` for solid + X-ray occluded rendering; compiles to zero-cost no-ops when `RTRT_SHIPPING=1`.

---

### Checkpoint 2 (`E2`) — `RTRT::AI` Crowd Navigation, Animation Blend/Sockets/LOD, Mesh+Billboard Particles & G-Buffer Decals

#### [NEW] `Engine/include/RTRT/AI/SpatialHashGrid.h` / `Engine/src/AI/SpatialHashGrid.cpp` & `Engine/include/RTRT/AI/FlowField2D.h` / `Engine/src/AI/FlowField2D.cpp`
- `AI::SpatialHashGrid`: Zero-allocation counting-sort 2D/2.5D grid (`Rebuild`, `QueryDisk`, `ComputeSeparation`).
- `AI::FlowField2D`: `BakeFromPhysics` (floor height, wall-clearance cost, bi-directional stairs/ramps, safe one-way ledge drop-offs), `< 0.15 ms` multi-target Dijkstra `Solve`, `SampleFlow`, `.rtrt_flow` persistence, and `EmitDebugPrimitives( DebugDrawPass & )`.

#### [MODIFY] `Engine/include/RTRT/Assets/AssetTypes.h`, `Engine/src/Assets/Loader.cpp`, `Engine/include/RTRT/World/Components.h` & `Engine/src/World/EntityWorld.cpp`
- Populate `Skeleton::_JointNames` and `Skeleton::_JointParents` on glTF load; add `SkeletonSocket` and `AnimEvent` + `<Asset>.animmeta.json` sidecar load/save.
- Upgrade `AnimatorComponent` with `CrossfadeTo`, one-shot `_Finished`, `AnimEventOccurrence` output buffer, `GetSocketWorldMatrix`, and `60/30/15 Hz` distance/frustum **Animation LOD** (`UpdateAnimationsLod`).

#### [NEW] `Engine/include/RTRT/Render/ParticleSystem.h` / `Engine/src/Render/ParticleSystem.cpp`, `Engine/include/RTRT/Render/DecalSystem.h` / `Engine/src/Render/DecalSystem.cpp`, `Shaders/Slang/Deferred/Particles.slang` & `Shaders/Slang/Deferred/Decals.slang`
- **`ParticleSystem`:** `.vfx.json` presets + serialized `ParticleEmitterComponent` + imperative `SpawnBurst`; deterministic SoA CPU update (`16k–32k` cap, gravity, drag, optional plane/floor bounce + spin) supporting **both** soft-depth HDR billboards/velocity-streaks (`Particles.slang` into `DeferredHDR`) **and** GPU-instanced 3D mesh particles (gibs, rubble, shell casings).
- **`DecalSystem`:** Ring-buffered (`max 512`) OBB projected decals (`Decals.slang`) blending albedo/normal/roughness into G-Buffer prior to `Deferred_Lighting` and respecting the `MotionDielF0.w` receiver mask.

#### [MODIFY] `Shaders/Slang/Deferred/GBuffer.slang`, `Engine/include/RTRT/Render/GpuSceneTypes.h`, `Engine/include/RTRT/Render/DeferredPipeline.h` / `Engine/src/Render/DeferredPipeline.cpp` & `Engine/include/RTRT/Render/GpuAccelStruct.h` / `Engine/src/Render/GpuAccelStruct.cpp`
- Encode `DecalReceiverMask` bit on `GpuInstanceData::_Flags` -> output `1.0f` or `0.0f` in `GBuffer.slang` `_MotionDielF0.w`.
- Add 6-plane **Frustum Culling**, optional `DecalSystem *` + `ParticleSystem *` passes, and `GetLastDepthTexture()` in `DeferredPipeline`.
- Add `SkinnedAccelMode::FastBindPoseProxy` (consistent padded AABBs + `UpdateTlas`) vs `BuildExactSkinnedBlas` (Photo Mode) in `GpuAccelStruct`.

---

### Checkpoint 3 (`E3`) — Geometry Mesh LOD + QEM Simplifier, Dockable `Framework::EditorWorkspace`, Audio Priority/Crossfader & `InputActionMap`

#### [NEW] `Engine/include/RTRT/Assets/MeshSimplifier.h` / `Engine/src/Assets/MeshSimplifier.cpp` & [MODIFY] `Engine/include/RTRT/World/{Components,EntityWorld}.h`, `Engine/src/World/{EntityWorld,Serializer}.cpp`, `Engine/src/Render/{Extractor,GpuScene}.cpp`
- **`Assets::MeshSimplifier` (QEM Auto-LOD Generator):**
  - Quadric Error Metric edge-collapse simplifier (`Simplify`, `GenerateLodChain`) operating on `Assets::Mesh` (3 `Vec3i` corners/tri) while locking/penalizing UV seams & open borders, rejecting normal-flipping collapses, and smoothly interpolating normals, UVs, and normalized 4-joint skeletal `(Joints, Weights)` so single-LOD asset-store `.glb` characters and props generate clean `LOD1 (50%)` / `LOD2 (20%)` meshes sharing the same `SkeletonHandle` and `MaterialHandle`.
  - Canonical `lod://<BaseMeshKey>?ratio=<r>` URI resolver in `World::Serializer` so generated LOD chains round-trip across `.world.json`, `.prefab.json`, and PIE snapshots with zero temp mesh files on disk (alongside explicit artist-authored LOD mesh paths).
- **`World::LodGroupComponent` & Dynamic GPU Skinning Slice Growth:**
  - Serialized custom component pool (`"lodGroup"`) supporting up to 4 levels (`_Meshes[4]`, `_MaxDistances[4]`, `_MaxDrawDistance`, `_ForcedLevel` for editor preview, runtime `_ActiveLevel`).
  - `EntityWorld::UpdateLodGroups(const Vec3 & iViewerPos, float iHysteresisRatio = 0.10f)` evaluates distance bands with `±10%` hysteresis and calls `MarkRenderableDirty(entity)` strictly when `_ActiveLevel` or distance-cull visibility transitions.
  - `Render::Extractor` emits the active LOD's `Core::MeshHandle`, and `Render::GpuScene` tracks `_EntityToSkinnedVertexCapacity` so an enemy charging from `LOD2` up to `LOD0` safely resizes/reuses its posed vertex slice without buffer overrun.

#### [NEW] `Framework/include/RTRT/Framework/Editor/{EditorWorkspace,EditorCommandHistory,ParticleEditorPanel,AnimationEditorPanel,DebugTelemetryUI}.h` & [MODIFY] `Framework/src/App/AppHost.cpp`, `Framework/include/RTRT/Framework/Editor/SceneEditor.h`
- Enable `ImGuiConfigFlags_DockingEnable` in `AppHost` (when `!RTRT_SHIPPING`) and build `Framework::EditorWorkspace` uniting:
  1. **Map & Greybox Editor (`SceneEditor`):** GUID-keyed Undo/Redo (`Ctrl+Z`/`Y`), multi-select, duplicate (`Ctrl+D`), grid/surface snap, **Greybox Brush Palette** (live parametric editing + auto Jolt collider sync), **`LodGroupComponent` Inspector** (1-click QEM LOD chain generator, distance sliders, triangle-count stats, and forced `LOD0..LOD3` viewport preview), `ColliderComponent` & `AudioSourceComponent` inspectors, extensible custom game-component inspector registry, **Flow-Field Baker & 3D Visualizer**, and **Play-In-Editor (`F5` Play / `Shift+F5` Stop)**.
  2. **`ParticleEditorPanel`:** Live `.vfx.json` billboard & 3D mesh-particle authoring + repeating test burst.
  3. **`AnimationEditorPanel`:** Skeleton joint tree, timeline scrubber, **A → B Crossfade previewer**, `ImGuizmo` 3D **Bone Socket** placement, **AnimEvent** marker authoring, and `.animmeta.json` export.
  4. **`DebugTelemetryUI` (`F3`):** Rolling 1,000-frame `p50/p95/p99` CPU & GPU pass profiler, frustum-cull / active-LOD-tier / particle / decal / voice counters, and 3D physics/AI/skeleton debug toggles.
- Mount `EditorWorkspace` inside `Apps/RenderLab/src/VulkanRenderLabApp.{h,cpp}`.

#### [MODIFY] `Framework/src/AudioEngine.{h,cpp}` & [NEW] `Framework/include/RTRT/Framework/Audio/AudioSourceComponent.h`, `Framework/include/RTRT/Framework/Input/InputActionMap.h`
- Upgrade `AudioEngine` to `64` voices with `(Priority, AttenuatedGain, Age)` voice stealing, retrigger cooldowns, `AudioSourceComponent` world sync, and a **Dual-Deck Streaming Music Crossfader** (`PlayMusic`, `StopMusic`, `UpdateMusic`).
- Implement JSON-serializable `Framework::InputActionMap` unifying Keyboard, Mouse (`GLFW_RAW_MOUSE_MOTION` + wheel + buttons), and `GamepadInput` (radial deadzones, response curves, action press buffering).

---

### Checkpoint 4 (`E4`) — Offline `ShaderPack` (+ Metal MSL Check), `PakArchive` VFS, `RTRTFramework` PRIVATE Isolation & `RTRT_SHIPPING`

#### [NEW] `Engine/include/RTRT/Assets/Vfs.h` / `Engine/src/Assets/PakArchive.cpp`, `Engine/include/RTRT/Gpu/ShaderPack.h` / `Engine/src/Gpu/ShaderPack.cpp`, `Tools/RTRTPakBuilderMain.cpp` & `Tools/RTRTShaderPackerMain.cpp`
- Implement `Assets::Vfs` + `.rtrtpak` archive reader/builder wired into `World::Serializer`, `Assets::Loader` (memory-buffered glTF/textures), `.vfx.json`/`.animmeta.json`, and `AudioEngine` (`ma_decoder_init_memory`).
- Implement `Gpu::ShaderPack` (`Shaders.rtrtpack`) serializing full `Gpu::ShaderBlob` entries inside `SlangCompiler` so Shipping builds initialize and create all pipelines in `< 250 ms` without `VULKAN_SDK` or `slang.dll`.

#### [MODIFY] `CMakeLists.txt`, `Framework/CMakeLists.txt` & [NEW] `Framework/include/RTRT/Framework/{Net,Audio,Input}/*.h`
- Keep `RTRTFramework` as a single unified engine target (zero changes to `Games/TetrisGame/CMakeLists.txt`; Release linkers dead-strip unreferenced net symbols from single-player games automatically) while moving `enet`, `miniupnpc`, `miniaudio`, and `nativefiledialog` include paths and link libraries from `PUBLIC` to `PRIVATE` in `Framework/CMakeLists.txt`.
- Promote `NetSession.h`, `UpnpService.h`, `RoomCode.h`, `AudioEngine.h`, `KeyInput.h`, `MouseInput.h`, and `GamepadInput.h` to clean public headers under `Framework/include/RTRT/Framework/{Net,Audio,Input}/`, keeping thin forwarding headers in `Framework/src/` so `TetrisGame` and `FpsGame` compile untouched.
- Add `option(RTRT_SHIPPING "Build end-user shipping configuration" OFF)` (stripping `EditorWorkspace`, `DebugDrawPass`, and `nativefiledialog`, auto-mounting `Shaders.rtrtpack` & `Assets.rtrtpak`), keep `RTRT_ENABLE_DLSS` orthogonal, and add `rtrt_generate_third_party_notices()` CMake generator for `THIRD_PARTY_LICENSES.txt`.

---

## Verification Plan

### Automated Regression Suites (17 New Suites Added Across `E1–E4`)

Every checkpoint adds permanent tests to `Tests/Unit/` executed via `.\Build\Release\RenderRegression.exe --unit` and `ctest`:

- **Checkpoint `E1` (`Phase0E1Tests.cpp`):**
  1. `unit_entity_world_extensible_pools_serialization_and_interp` — Custom `RegisterComponentPool<T>` lifecycle, `.world.json` + `.prefab.json` + in-memory PIE string round-trip, and `UpdateTransformHierarchyInterpolated`.
  2. `unit_greybox_brushes_and_uri_persistence` — Manifold geometry/metric-UV checks for all 5 greybox shapes + `GreyboxBrushComponent` `.world.json` reload with zero disk mesh files.
  3. `unit_physics_character_virtual_stairs_slopes_crouch` — Forward & blind-backward `0.40 m` stair climbing, `35°` walkable slope, `55°` wall slide, crouch tunnel, and `ColliderComponent` auto-sync.
  4. `unit_physics_query_layers_sweeps_and_300_hitboxes` — 300 `kQueryOnly` hitboxes (`< 0.3 ms` `Step()`), layer-filtered `RaycastAll`, `SweepSphere`, and `OverlapSphere`.
  5. `unit_vulkan_debug_draw_pass_headless` — Headless Vulkan render verifying thick-quad debug lines and X-ray occluded alpha against depth.

- **Checkpoint `E2` (`Phase0E2Tests.cpp`):**
  6. `unit_ai_spatial_hash_grid_300_separation` — Zero-heap-alloc rebuilds, disk queries, and 300-agent crowd separation convergence.
  7. `unit_ai_flow_field_bake_obstacles_stairs_dropoffs` — Jolt-baked `FlowField2D` routing agents around pillars, up stairs, and across safe one-way drop-offs (`160x160` solve `< 1.0 ms`).
  8. `unit_animation_crossfade_sockets_events_and_lod` — Clip crossfade TRS blending, `.animmeta.json` persistence, `GetSocketWorldMatrix("Muzzle")`, `AnimEvent` emission, and `60/30/15 Hz` LOD + GPU-only skinning fast path.
  9. `unit_render_frustum_culling_mesh_billboard_particles_and_decals` — Headless Vulkan `DeferredPipeline` verifying frustum culling, `MotionDielF0.w`-masked floor decals (confirming character mesh exclusion!), soft HDR billboards, 3D mesh particles, and `GpuAccelStruct` proxy vs. posed BLAS ray hits.

- **Checkpoint `E3` (`Phase0E3Tests.cpp`):**
  10. `unit_mesh_simplifier_and_lod_group_hysteresis` — QEM simplification on both UV-textured static meshes and 4-bone skinned meshes (verifying triangle reduction, manifold bounds, normalized skin weights, `lod://` `.world.json` persistence, `±10%` distance hysteresis, and `GpuScene` `LOD2 → LOD0` skinned vertex slice growth without overrun).
  11. `unit_editor_command_history_guid_undo_redo_and_pie` — GUID-keyed Undo/Redo across create/transform/brush-resize/delete and full Play-In-Editor world + custom-component restoration.
  12. `unit_input_action_map_bindings_deadzones_and_json` — KBM + Gamepad bindings, `0.12 s` buffered presses, radial deadzones, and JSON persistence.
  13. `unit_audio_priority_stealing_components_and_music_crossfade` — `64`-voice priority stealing, retrigger cooldowns, `AudioSourceComponent` sync, and dual-deck crossfade curve verification.

- **Checkpoint `E4` (`Phase0E4Tests.cpp`):**
  14. `unit_shader_cross_backend_metal_msl_validation` — Uses Slang on Windows to compile all engine `.slang` shaders (including `DebugDraw`, `Particles`, `Decals`) to `ShaderBinaryFormat::MetalSource` (MSL), preventing macOS Metal regressions.
  15. `unit_vfs_pak_archive_mount_and_asset_load` — Packages `.world.json` + textures + audio into `.rtrtpak`, deletes loose files, and loads full scene & sound via `Assets::Vfs`.
  16. `unit_shader_pack_offline_boot_without_slang` — Boots headless Vulkan `DeferredPipeline` + `DebugDrawPass` strictly from `Shaders.rtrtpack` with live Slang compilation disabled.
  17. `unit_third_party_license_notice_and_pure_oss_build_audit` — Audits generated `THIRD_PARTY_LICENSES.txt` notices and verifies `-DRTRT_SHIPPING=ON` build hygiene.

### Verification Commands Run at Each Checkpoint
```powershell
cmake -S . -B Build -DRTRT_BUILD_RENDER_REGRESSION_TESTS=ON
cmake --build Build --config Release --parallel
.\Build\Release\RenderRegression.exe --unit
ctest --test-dir Build -C Release --output-on-failure
```

### Manual Verification in `RenderLab` (at Checkpoint `E3` / `E4`)
Launch `.\Build\Release\RenderLab.exe` to dogfood the dockable `EditorWorkspace`: place & resize Greybox Stairs/Arches with auto-colliders, test `Ctrl+Z`/`Y` Undo/Redo, bake & visualize 3D `FlowField2D` vectors, author a `.vfx.json` burst with both billboards and bouncing 3D mesh chunks in `ParticleEditorPanel`, attach a 3D `Muzzle` socket in `AnimationEditorPanel`, toggle `F5` Play-In-Editor, and inspect `F3` `p50/p95/p99` pass timings.
