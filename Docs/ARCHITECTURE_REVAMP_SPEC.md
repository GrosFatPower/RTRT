# RTRT Architecture Revamp Specification

**Status:** Approved Design Specification  
**Scope:** Evolving RTRT from a viewer-centric OpenGL 4.1 sandbox into a versatile, hardware-ray-tracing-capable C++ game engine.  
**Migration Strategy:** Incremental, in-place phased migration with `Tests/RenderRegressionTests` kept green at every phase.

---

## 1. Vision & Locked Design Decisions

RTRT started as a lightweight GPU ray-tracing viewer and grew into a multi-renderer workbench (`PathTracer`, `DeferredRenderer`, `SoftwareRasterizer`) powering full games (`FpsGame`, `TetrisGame`). This specification defines the target architecture that resolves the core bottlenecks of the legacy viewer design (monolithic `Scene`, index-coupled game bindings, OpenGL 4.1 ceiling, duplicated app glue) while preserving RTRT's explicit, debuggable C++ house style and automated visual regression suite.

### Architectural Decisions Summary

| Area | Locked Decision |
|---|---|
| **Platforms** | Windows & Linux primary (Vulkan 1.3); macOS best-effort via MoltenVK (`VK_KHR_ray_query` on Metal 3). |
| **Renderers & Apps** | Keep `DeferredRenderer` (evolving to Hybrid RT), `PathTracer` (Compute + Dual RT), `SoftwareRasterizer` (decoupled CPU + Vulkan blit), `RenderLab` (`Test5`), `FpsGame`, `TetrisGame`, and `RenderRegressionTests`. Retire `Test1`–`Test4` and OpenGL 4.1 once migrated. |
| **GPU Backend** | Thin, explicit Vulkan 1.3 wrapper (`volk` + `VMA` + Dynamic Rendering + Bindless Descriptor Indexing + Synchronization2) behind clean Engine handle types. No multi-API virtual RHI layer. |
| **Shader Toolchain** | **Slang** compiled to SPIR-V (`libslang`) supporting both build-time compilation and runtime hot-reload. |
| **Ray Tracing** | **Permanent dual RT paths**: Hardware RT (`VK_KHR_ray_query`) AND a maintained Compute-shader BVH path for every RT feature, unified via a Slang `IRayTracer` interface. |
| **World & Scene Graph** | Custom lightweight handle-based `World` (generational `EntityHandle`, sparse-set component pools, explicit parent/child `TransformComponent` with `prevWorldMatrix`, per-entity `AnimatorComponent` & `SkinInstance`). |
| **Engine Subsystems** | Promote `Framework::AppHost`, reusable Scene Editor (ImGuizmo), `Engine::PhysicsWorld` (**Jolt Physics**), unified JSON World/Prefab serialization (+ legacy `.scene` loader), and first-class `Terrain` & `Water` components. Pure C++ gameplay modules (no embedded scripting). |
| **Denoising** | **NVIDIA NRD** (REBLUR/RELAX + SIGMA) in Vulkan Compute for real-time Hybrid Deferred & interactive PathTracer; **Intel OIDN 2.5** (zero-copy GPU interop where available) for offline renders & Photo Mode. |
| **Migration** | Incremental, in-place across 5 phases; PFM regression baselines & white-furnace tests must pass at every phase gate. |

---

## 2. High-Level Target Architecture

```mermaid
flowchart LR
    subgraph Apps["Apps & Games (Thin C++ Modules)"]
        RL["RenderLab (Test5)"]
        FPS["FpsGame"]
        TET["TetrisGame"]
        TESTS["RenderRegressionTests"]
    end

    subgraph FW["Framework"]
        HOST["AppHost<br/>(Window, Swapchain, Loop, Input, ImGui)"]
        ED["SceneEditor<br/>(Hierarchy, Inspector, ImGuizmo)"]
        SVC["Audio, NetSession, Localization, UI"]
    end

    subgraph ENG_WORLD["Engine :: World & Simulation (API-Agnostic)"]
        ASSETS["AssetRegistry<br/>(Handle-based Meshes, Mats, Tex, Anims)"]
        WORLD["World & SceneGraph<br/>(EntityHandle, Sparse-Set Components)"]
        PHYS["PhysicsWorld<br/>(Jolt Physics Backend)"]
        SER["WorldSerializer<br/>(JSON World/Prefabs + glTF + .scene)"]
        EXT["RenderExtractor<br/>(Dirty Deltas -> FramePacket)"]
    end

    subgraph ENG_GPU["Engine :: Rendering"]
        GPUSCENE["Shared GpuScene<br/>(Bindless Tex, SSBOs, GPU Skinning,<br/>HW BLAS/TLAS + Compute BVH)"]
        RG["RenderGraph<br/>(Passes, Barriers, Aliasing, Timings)"]
        VK["Vulkan 1.3 Core<br/>(volk, VMA, Dynamic Rendering, Slang)"]
        SW["SoftwareRasterizer<br/>(Pure CPU -> Staging Blit)"]
    end

    RL --> HOST
    FPS --> HOST
    TET --> HOST
    HOST --> ED
    HOST --> WORLD
    HOST --> PHYS
    WORLD --> ASSETS
    WORLD --> SER
    WORLD --> EXT
    EXT --> GPUSCENE
    EXT --> SW
    GPUSCENE --> RG
    RG --> VK
    SW --> VK
    TESTS --> EXT
```

### Target Module & Dependency Layout

```text
Engine/
  Core/         Handle.h, SparseSet.h, MathUtil.h, JobSystem, PathUtils, SIMDUtils
  Assets/       AssetRegistry, MeshAsset, MaterialAsset, TextureAsset, AnimationAsset, EnvMapAsset, Loader (glTF/OBJ/.scene)
  World/        World, Entity, TransformComponent, RenderableComponent, AnimatorComponent,
                LightComponent, CameraComponent, TerrainComponent, WaterSurfaceComponent, WorldSerializer
  Physics/      PhysicsWorld, PhysicsComponents (Jolt Physics backend)
  Gpu/          VkDevice, VkSwapchain, VkResources (Buffer/Texture/Sampler/Pipeline/AccelStruct),
                VkCommandList, SlangCompiler, RenderGraph
  Rendering/    RenderExtractor, RenderFramePacket, GpuScene, RenderSettings (split structs),
                DeferredHybridPipeline, PathTracerPipeline, NrdDenoiser, OidnDenoiser,
                OceanSimulationCompute, SoftwareRasterizer (CPU-only)
Framework/
  AppHost, SceneEditor, RenderStatsUI, GameMenuUI, AudioEngine, Input (Key/Mouse/Gamepad),
  NetSession, Localization, UserPreferences, NativeFileDialog, Boids
Shaders/
  Slang/        Core/ (IRayTracer, HwRayQueryTracer, ComputeBvhTracer, GpuScene, Sampling, DisneyBSDF)
                Deferred/ (GBuffer, HybridRTShadows, HybridRTReflections, HybridRTGI, Lighting, Transparent, Ocean)
                PathTracer/ (PathTraceCompute, Accumulate)
                PostProcess/ (ToneMapping, FXAA, Blit, Composite)
Apps/
  RenderLab/    Thin Test5 viewer/workbench host using AppHost + SceneEditor
Games/
  FpsGame/      Gameplay logic, weapons, AI/boids, HUD, Photo Mode (uses World + PhysicsWorld + AppHost)
  TetrisGame/   Gameplay logic, networking, HUD, board presentation (uses World + AppHost)
Tests/
  RenderRegressionTests (headless Vulkan + SoftwareRasterizer + white-furnace + unit tests)
```

---

## 3. Core Subsystem Specifications

### 3.1 Generational Handles & `AssetRegistry`

Raw integer indices into `std::vector` and raw owning pointers (`Texture*`, `Mesh*`) are replaced by typed 64-bit generational handles:

```cpp
template <typename Tag>
struct Handle
{
  uint32_t _Index      = 0;
  uint32_t _Generation = 0;

  bool IsValid() const { return _Generation != 0; }
  bool operator==( const Handle & iOther ) const { return _Index == iOther._Index && _Generation == iOther._Generation; }
  bool operator!=( const Handle & iOther ) const { return !(*this == iOther); }
};

using EntityHandle    = Handle<struct EntityTag>;
using MeshHandle      = Handle<struct MeshTag>;
using MaterialHandle  = Handle<struct MaterialTag>;
using TextureHandle   = Handle<struct TextureTag>;
using SkeletonHandle  = Handle<struct SkeletonTag>;
using AnimClipHandle  = Handle<struct AnimClipTag>;
using EnvMapHandle    = Handle<struct EnvMapTag>;
```

**`AssetRegistry` Rules:**
- Owns all immutable/shared assets (`MeshAsset`, `MaterialAsset`, `TextureAsset`, `SkeletonAsset`, `AnimationClipAsset`, `EnvMapAsset`) in slot-maps indexed by typed handles.
- **`MeshAsset` is never mutated by entity animation/skinning.** Bind-pose vertices, normals, tangents, UVs, joint indices, joint weights, submesh index ranges, and local-space AABB stay read-only.
- Supports deduplication by canonical asset path and reference-counted or explicit unloading.
- Emits lightweight dirty notifications (`_DirtyMaterials`, `_DirtyTextures`, `_NewMeshes`, `_RemovedMeshes`) consumed by `GpuScene`.

---

### 3.2 `World`, Scene Graph & Component Pools

`World` replaces the entity/instance/node/light/animation portions of legacy `Scene` using explicit sparse-set component pools (`SparseSet<T>` keyed by `EntityHandle._Index` with generation validation).

#### Core Components

| Component | Key Fields | Notes |
|---|---|---|
| `TagComponent` | `_Name`, `_Guid`, `_Flags` (Static, EditorOnly, etc.) | Used by Inspector, Serialization, lookup |
| `TransformComponent` | `_LocalPos`, `_LocalRot` (quat), `_LocalScale`, `_Parent`, `_FirstChild`, `_NextSibling`, `_WorldMatrix`, `_PrevWorldMatrix`, `_Dirty` | `_PrevWorldMatrix` is snapshotted at frame start for NRD motion vectors & temporal accumulation |
| `RenderableComponent` | `_Mesh`, `_Material` (or per-submesh overrides), `_Visible`, `_CastShadow`, `_RayTraceMask`, `_LayerMask` | O(1) spawn/despawn without invalidating sibling entities |
| `SkinInstanceComponent` | `_Skeleton`, `_JointEntities`, `_JointMatrices`, `_DynamicVertexBuffer` | Per-entity skinning! Multiple characters can share one `MeshAsset` with independent poses |
| `AnimatorComponent` | `_Clip`, `_Time`, `_Speed`, `_Playing`, `_Loop`, `_BlendWeight` | Replaces single global `Scene::_AnimationState` |
| `LightComponent` | `_Type` (Directional, Point/Sphere, Rect, Spot), `_Color`, `_Intensity`, `_Radius`, `_Size`, `_CastShadow` | Position/direction derived from `TransformComponent` |
| `CameraComponent` | `_FovY`, `_Near`, `_Far`, `_Ortho`, `_OrthoHeight`, `_Active`, `_PrevViewProj` | Multiple cameras supported (gameplay, title, photo mode, editor) |
| `TerrainComponent` | `_HeightmapTex`, `_WorldSize`, `_MaxHeight`, `_GridRes`, `_SplatMaterials` | Promoted from `FpsTerrain`; feeds both Renderer and `PhysicsWorld` heightfield |
| `WaterSurfaceComponent` | `_WaterSettings`, `_PatchSizes`, `_BoundTerrainEntity` | Promoted from `Scene::_WaterSurfaces` + `OceanSimulation` |
| `PhysicsBodyComponent` | `_MotionType` (Static, Kinematic, Dynamic), `_Mass`, `_Friction`, `_Restitution`, `_JoltBodyID` | Synced with `TransformComponent` each fixed physics tick |
| `ColliderComponent` | `_ShapeType` (Box, Sphere, Capsule, ConvexHull, Mesh, Compound, Heightfield), `_Extents` | Drives Jolt shape creation & debug wireframe visualization |

#### World Update Order (Per Frame)
1. **Snapshot previous transforms**: `TransformComponent::_PrevWorldMatrix = _WorldMatrix` (for entities that moved last frame or continuously).
2. **Fixed-timestep simulation** (accumulator, e.g. 60 Hz):
   - Gameplay tick (`FpsGame`, `TetrisGame`, `Boids`).
   - `PhysicsWorld::Step(fixedDt)` -> writes dynamic body poses back to `TransformComponent`.
3. **Variable-timestep presentation**:
   - `AnimatorSystem::Update(dt)` -> evaluates `AnimatorComponent`s onto target `TransformComponent`s.
   - `TransformSystem::UpdateHierarchy()` -> topological/DFS propagation of dirty subtrees into `_WorldMatrix`.
   - `SkinningSystem::ComputeJointPalettes()` -> computes per-`SkinInstanceComponent` joint matrices (uploaded to GPU for compute skinning).
4. **`RenderExtractor::Extract(world, assets)`** -> consumes dirty lists and produces `RenderFramePacket`.

---

### 3.3 `Engine::PhysicsWorld` (Jolt Physics Integration)

`PhysicsWorld` wraps **Jolt Physics** behind a clean Engine header (`PhysicsWorld.h`) so Jolt headers never leak into `Games/` or `Framework/`:
- **Capabilities**: Rigid bodies (static/kinematic/dynamic), Jolt `CharacterVirtual` (replaces custom `FpsGameWorld::MoveAxis` sliding & stair-stepping), `HeightFieldShape` (direct from `TerrainComponent`), `MeshShape` / `CompoundShape` (replaces `FpsCollisionObb` prop collision builders), raycasts & sphere/capsule casts (hitscan weapons, decals, editor object picking), and contact callbacks (projectile bounce/explosion audio events).
- **Threading**: Shares or bridges cleanly with `JobSystem`.
- **Debug Drawing**: Optional wireframe collider overlay submitted to the RenderGraph debug pass.

---

### 3.4 Unified World Serialization & Legacy Compatibility

- **New Engine Format (`.rtrt.json` / `.prefab.json`)**:
  - Human-readable JSON (`nlohmann_json`, already in `Dependencies/`) storing:
    - `assets`: table of referenced glTF/OBJ meshes, textures, HDRI envmaps, and material overrides.
    - `entities`: flat array of entities with stable GUIDs, parent GUIDs, and typed component blocks (`Transform`, `Renderable`, `Light`, `Camera`, `Terrain`, `Water`, `PhysicsBody`, `Collider`, `Animator`).
    - `renderSettings`: optional default quality/environment overrides.
  - Supports **Prefabs**: instantiating a `.prefab.json` subtree into `World` under a parent `EntityHandle` (used for FPS props, weapons, Tetris boards, etc.).
- **Legacy Compatibility**:
  - `Loader::LoadLegacyScene(".scene", world, assets, settings)` continues to parse all existing `Assets/*.scene` files into the new `World` + `AssetRegistry`, preserving 100% compatibility with `RenderLab` and `Tests/RenderRegressionTests`.
  - `FpsGameMap` migrates cleanly onto the unified World/Prefab schema.

---

### 3.5 Thin Vulkan 1.3 Core & Slang Shader Pipeline

#### Vulkan 1.3 Core (`Engine/Gpu/`)
- **Dependencies**: `volk` (meta-loader), `VulkanMemoryAllocator (VMA)`, `vk-bootstrap` (optional for device/swapchain init), `libslang` (shader compilation).
- **Required Vulkan 1.3 Core Features**:
  - `VK_KHR_dynamic_rendering` (zero `VkRenderPass` / `VkFramebuffer` management)
  - `VK_KHR_synchronization2` + Timeline Semaphores
  - `VK_EXT_descriptor_indexing` (Bindless sampled image array + storage buffer array + buffer device address `VK_KHR_buffer_device_address`)
  - Compute shaders & Indirect Draw (`vkCmdDrawIndexedIndirectCount`)
- **Optional (Detected at Startup) Hardware RT Extensions**:
  - `VK_KHR_acceleration_structure`
  - `VK_KHR_ray_query`
  - `VK_KHR_deferred_host_operations`
  - Queried into `GpuCapabilities::_HasHardwareRayQuery`. When false (or when user toggles "Compute BVH" mode for testing/benchmarking), the engine seamlessly selects the Compute BVH path.
- **moltenVK (macOS) Considerations**:
  - Use `VK_KHR_portability_enumeration` / `VK_KHR_portability_subset`.
  - Stick to `VK_KHR_ray_query` (avoiding `VK_KHR_ray_tracing_pipeline` / SBT) so Apple Silicon Metal 3 acceleration works through MoltenVK.
  - Keep bindless descriptor counts within MoltenVK/Metal argument-buffer limits (e.g., 4096 textures).

#### Slang Shader Pipeline & Unified `IRayTracer`

All GPU shaders are authored in **Slang** (`Shaders/Slang/`) and compiled to SPIR-V 1.6 via `libslang` (with a filesystem watcher / UI button for runtime hot-reload):

```slang
// Shaders/Slang/Core/RayTracing.slang
public struct RayDesc
{
  public float3 Origin;
  public float  TMin;
  public float3 Direction;
  public float  TMax;
};

public struct RayHit
{
  public bool   Hit;
  public float  T;
  public uint   InstanceID;
  public uint   PrimitiveID;
  public float2 Barycentrics;
  public bool   FrontFace;
};

public interface IRayTracer
{
  RayHit TraceClosest( RayDesc iRay, uint iMask );
  bool   TraceAnyHit( RayDesc iRay, uint iMask );
};
```

Two concrete implementations live side-by-side:
1. **`HwRayQueryTracer : IRayTracer`**: Uses Slang's `RayQuery<RAY_FLAG_NONE>` compiled to `SPV_KHR_ray_query` (`OpRayQueryProceedKHR`) against the Vulkan `TLAS`.
2. **`ComputeBvhTracer : IRayTracer`**: Traverses the GPU SSBO TLAS + BLAS nodes (e.g. wide BVH4/BVH8 built via `tinybvh` / GPU LBVH) using `BufferDeviceAddress` / `StructuredBuffer`.

Every RT shader (PathTracer integrator, Hybrid RT Shadows, Hybrid RT Reflections, Hybrid RT GI) is parameterized by `T : IRayTracer` and compiled into two SPIR-V variants (`*_HwRT.spv` and `*_ComputeBVH.spv`). **Zero shading/BSDF code is duplicated between Hardware RT and Compute BVH, or between PathTracer and Hybrid Deferred.**

---

### 3.6 Shared `GpuScene` & Delta Updates

`GpuScene` is the single source of truth on the GPU, updated incrementally from `RenderFramePacket`:

| GPU Resource | Layout / Purpose | Update Frequency |
|---|---|---|
| **Bindless Texture Table** | Single global descriptor set of `Texture2D` / `TextureCube` | Only when textures are loaded/unloaded (eliminates 5-bucket resizing!) |
| **Vertex / Index Mega-Buffers** | `BufferDeviceAddress` per `MeshAsset` (static) + per `SkinInstance` (dynamic) | Static on load; dynamic via GPU Skinning Compute Pass |
| **Instance SSBO** | `GpuInstanceData`: `worldMat`, `invWorldMat`, `prevWorldMat`, `meshAddr`, `materialID`, `flags` | Scatter-updated only for dirty/added/removed `EntityHandle`s |
| **Material SSBO** | Packed PBR/Disney material structs referencing bindless texture indices | Scatter-updated only for dirty `MaterialHandle`s |
| **Light SSBO + Alias Table** | Analytic lights + emissive triangle CDF for MIS | Rebuilt only when lights/emissives change |
| **HW Acceleration Structures** | Per-mesh `VkAccelerationStructureKHR` (BLAS) + single scene `TLAS` | Static BLAS once; skinned BLAS refit on GPU; TLAS updated/rebuilt on GPU when instances move |
| **Compute BVH Buffers** | Packed BLAS/TLAS node SSBOs (for `ComputeBvhTracer`) | Updated in lockstep when Compute BVH mode is active (or on demand) |

> **Key Win:** Switching from Deferred to PathTracer (or entering `FpsGame` Photo Mode) requires **zero scene reload**—only switching the active `RenderGraph` pass topology on the exact same `GpuScene`.

---

### 3.7 RenderGraph, Hybrid Deferred + NRD, and PathTracer + OIDN

A lightweight, explicit `RenderGraph` (`Engine/Gpu/RenderGraph.h`) manages transient attachments, automatic `VkImageMemoryBarrier2` layout transitions, resize propagation, and per-pass GPU timestamp queries (feeding `RenderStatsUI`).

#### Pipeline A: Hybrid Ray-Traced Deferred (Real-Time Games)

```mermaid
flowchart TD
    SKIN["1. GPU Skinning Compute<br/>(Dynamic Vertex Buffers)"] --> AS["2. AS / BVH Update<br/>(Refit Skinned BLAS + Update TLAS)"]
    AS --> CULL["3. GPU Frustum Cull + Indirect Draw Gen"]
    CULL --> GBUF["4. G-Buffer Pass (Depth, Normal+Roughness,<br/>Albedo+Metal, Emission, MotionVectors)"]
    GBUF --> RT_SH["5a. RT Shadows (RayQuery / ComputeBVH)"]
    GBUF --> RT_GI["5b. RT Diffuse GI (1-bounce)"]
    GBUF --> RT_RF["5c. RT Specular Reflections"]
    RT_SH --> NRD_S["6a. NVIDIA NRD SIGMA"]
    RT_GI --> NRD_R["6b. NVIDIA NRD REBLUR / RELAX"]
    RT_RF --> NRD_R
    NRD_S --> LIT["7. Deferred Lighting Composition"]
    NRD_R --> LIT
    LIT --> WATER["8. Ocean Compute + Water Surface Pass"]
    WATER --> TRANS["9. Forward Transparent / Transmission Pass"]
    TRANS --> POST["10. Post-Process (ToneMap, FXAA, Debug Views)"]
    POST --> UI["11. ImGui Overlay & Swapchain Present"]
```

- **G-Buffer Optimization**: Reconstruct world position from hardware Depth + `invViewProj` (eliminates `RGBA32F` `_GPositionTEX`), pack normal + roughness into NRD-compatible `RGBA16F` / octahedral format, and write screen-space **Motion Vectors** (`prevClipPos - curClipPos`) for NRD.
- **Graceful Degradation**: Each RT pass (Shadows, Reflections, GI) can be independently toggled in `HybridRTSettings` (falling back to shadow maps / IBL / SSAO when disabled for low-end presets).

#### Pipeline B: Unified PathTracer (Interactive & Photo Mode)
1. **GPU Skinning + AS/BVH Update** (shared with Pipeline A).
2. **PathTrace Compute Pass** (`HwRayQueryTracer` or `ComputeBvhTracer`):
   - Outputs HDR Radiance, Albedo, World Normal, Linear ViewZ, Motion Vectors, and Split Diffuse/Specular (when real-time NRD is active).
3. **Accumulation / Denoising**:
   - *Interactive mode*: Temporal accumulation (reprojected via Motion Vectors) + **NVIDIA NRD** (or classic accumulation on static camera).
   - *Offline / Photo Mode*: Progressive accumulation + **Intel OIDN 2.5** (using zero-copy GPU interop on CUDA/HIP/SYCL/Metal where available, with async staging fallback).
4. **Post-Process + ImGui Present** (shared with Pipeline A).

#### Pipeline C: Decoupled `SoftwareRasterizer`
- Consumes `RenderFramePacket` directly (no OpenGL dependency anywhere inside `SoftwareRasterizer`).
- Renders into CPU `RGBA8`/`RGBA32F` framebuffer using existing AVX2/NEON + tiled `JobSystem`.
- Uploads via double-buffered Vulkan staging buffer into a `VkImage` and runs the shared Post-Process / Blit + ImGui Present pass.

---

### 3.8 Modular `RenderSettings`

Replace the 80-field flat [RenderSettings.h](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/RenderSettings.h) with focused structs composed into `RenderConfig`:
- `DisplaySettings`: window resolution, render scale, VSync, fullscreen, target FPS.
- `PostProcessSettings`: tone mapping, exposure, gamma, FXAA, debug view enum.
- `DeferredSettings`: shadow map fallback settings, SSAO fallback, transparency, anisotropy, mipmaps.
- `HybridRTSettings`: `RayTraceBackend` (`Auto`, `HardwareRayQuery`, `ComputeBVH`), enable RT shadows/reflections/GI, rays per pixel, half-res toggle, NRD preset (`REBLUR`, `RELAX`, `Off`).
- `PathTracerSettings`: `RayTraceBackend`, bounces, SPP, Russian roulette, accumulation, tiled rendering, denoiser (`None`, `NRD`, `OIDN`).
- `SoftwareRasterizerSettings`: SIMD toggle, tile size, thread count, shading mode, sampling mode, W-buffer.

---

### 3.9 `Framework::AppHost` & Reusable `SceneEditor`

- **`Framework::AppHost`**:
  - Owns GLFW window creation (`GLFW_NO_API` for Vulkan), `VkDevice` + `VkSwapchain`, ImGui Vulkan/GLFW initialization, `KeyInput`/`MouseInput`/`GamepadInput`, fixed-timestep accumulator, frame/GPU timing collection, and renderer pipeline switching.
  - Exposes a clean `IApplication` lifecycle: `OnInit(AppContext&)`, `OnFixedUpdate(float)`, `OnUpdate(float)`, `OnRenderUI(AppContext&)`, `OnShutdown()`.
  - Eliminates hundreds of lines of duplicated window/ImGui/loop code across `RenderLab`, `FpsGameApp`, and `TetrisGameApp`.
- **`Framework::SceneEditor`**:
  - Generalized from `FpsGameEditor` + `Test5` UI panels.
  - Provides docked Entity Hierarchy tree, Component Inspector (Transform, Material, Light, Camera, Physics, Terrain, Water), ImGuizmo manipulation, asset browser, and Save/Load `.rtrt.json` World & Prefabs.
  - Reusable inside `RenderLab` *and* toggleable in-game (e.g., F1 editor mode in `FpsGame`).

---

## 4. Phased Implementation Roadmap

Each phase leaves the repository buildable, runnable, and verified by `Tests/RenderRegressionTests`.

### Phase 1 — `AssetRegistry`, `World` Scene Graph & `RenderExtractor` (On Existing OpenGL 4.1)
*Objective: Eliminate the monolithic `Scene` and raw index coupling before touching the graphics API.*
- **Deliverables**:
  - `Engine/Core/Handle.h`, `SparseSet.h`.
  - `Engine/Assets/AssetRegistry` (migrating `Mesh`, `Material`, `Texture`, `EnvMap`, `AnimationClip` off raw pointers; keeping `MeshAsset` immutable).
  - `Engine/World/World` + core components (`TransformComponent` with `prevWorldMatrix`, `RenderableComponent`, `AnimatorComponent`, `SkinInstanceComponent`, `LightComponent`, `CameraComponent`, `TerrainComponent`, `WaterSurfaceComponent`).
  - `Engine/Rendering/RenderExtractor` + `RenderFramePacket` + adapter feeding existing OpenGL `PathTracer`, `DeferredRenderer`, and `SoftwareRasterizer`.
  - Split `RenderSettings` into modular sub-structs.
  - `WorldSerializer` (JSON World/Prefabs) + legacy `.scene` loader targeting `World`.
  - Migrate `FpsGame` and `TetrisGame` off raw `_MeshInstances` index pools onto `EntityHandle`s.
- **Exit Gate**:
  - All existing `RenderRegressionTests` PFM baselines & white-furnace tests pass with zero visual regression.
  - Two instances of the same skinned glTF model animate independently in `RenderLab`.
  - `FpsGame` and `TetrisGame` dynamically spawn/despawn entities without pre-allocated instance pools.

### Phase 2 — `AppHost`, Jolt `PhysicsWorld`, `SceneEditor` & Slang Toolchain
*Objective: Promote game-engine subsystems and isolate OpenGL from apps and CPU rendering.*
- **Deliverables**:
  - `Framework::AppHost` (`IApplication`) — migrate `RenderLab` (`Test5`), `FpsGameApp`, and `TetrisGameApp` onto it; archive/retire `Test1`–`Test4`.
  - Integrate **Jolt Physics** via CMake `FetchContent` behind `Engine::PhysicsWorld`; migrate `FpsGame` player movement, terrain heightfield, prop colliders, projectiles, and hitscan raycasts to `PhysicsWorld`.
  - Generalize `FpsGameEditor` + `Test5` inspector into `Framework::SceneEditor`.
  - Decouple `SoftwareRasterizer` from OpenGL (pure CPU output buffer + separate presenter).
  - Integrate **Slang** (`libslang`) into CMake with a build-time validation target and runtime compiler wrapper.
- **Exit Gate**:
  - `FpsGame` and `TetrisGame` run on `AppHost` with Jolt Physics active in `FpsGame`.
  - `SoftwareRasterizer` compiles and passes its regression suite with zero OpenGL calls inside the rasterizer core.
  - Sample Slang shaders compile cleanly to SPIR-V in CI/local builds.

### Phase 3 — Vulkan 1.3 Core, `RenderGraph`, Shared `GpuScene` & Deferred Port
*Objective: Stand up the modern Vulkan 1.3 backend and break the OpenGL 4.1 ceiling.*
- **Deliverables**:
  - `Engine/Gpu/`: `VkDevice` (`volk` + `VMA` + Dynamic Rendering + Bindless + Sync2), `VkSwapchain`, `VkCommandList`, `RenderGraph`, headless Vulkan context for `RenderRegressionTests`.
  - `Engine/Rendering/GpuScene`: bindless textures (retiring 5-bucket texture arrays), SSBO instances/materials/lights, GPU skinning compute pass, GPU frustum culling + indirect draw.
  - Port `DeferredRenderer` (G-Buffer with depth-reconstructed position + motion vectors, PBR lighting, shadows, transparency, compute `OceanSimulation`) and `SoftwareRasterizer` Vulkan blit presenter.
  - Switch `AppHost` ImGui backend to `imgui_impl_vulkan`.
- **Exit Gate**:
  - Vulkan `DeferredRenderer` passes `RenderRegressionTests` against PFM baselines (within expected tolerance for improved bindless texture quality).
  - `FpsGame`, `TetrisGame`, and `RenderLab` run interactively on Vulkan 1.3 (Windows/Linux + MoltenVK check on macOS).

### Phase 4 — Dual Ray Tracing (`VK_KHR_ray_query` + Compute BVH), NRD & OIDN
*Objective: Unlock hardware ray tracing and real-time denoising across both PathTracer and Hybrid Deferred.*
- **Deliverables**:
  - `GpuScene` dual acceleration structure manager: Vulkan `BLAS`/`TLAS` (build + skinned refit + dynamic TLAS update) AND Compute BVH SSBO builder/updater.
  - Slang `IRayTracer` with `HwRayQueryTracer` and `ComputeBvhTracer` implementations.
  - Port `PathTracer` to Compute (`PathTraceCompute.slang`) with zero-copy GPU **OIDN 2.5** interop.
  - Add Hybrid RT passes to `DeferredRenderer` (RT shadows, RT reflections, 1-bounce RT GI).
  - Integrate **NVIDIA NRD** (SIGMA + REBLUR/RELAX) into the `RenderGraph` for real-time Hybrid Deferred and interactive PathTracer.
  - Wire `FpsGame` Photo Mode to switch `RenderGraph` pipelines on the shared `GpuScene` with zero scene reload.
- **Exit Gate**:
  - Both `HardwareRayQuery` and `ComputeBVH` modes pass all PathTracer white-furnace and PFM regression tests and produce matching results.
  - Hybrid RT Deferred + NRD runs in real time in `FpsGame` and `TetrisGame` with dynamic projectiles/pieces updating TLAS smoothly.

### Phase 5 — Legacy OpenGL Removal & Polish
*Objective: Remove legacy debt and finalize the engine baseline.*
- **Deliverables**:
  - Remove legacy OpenGL 4.1 backend (`GLUtil.h`, `GLEW`, legacy `ShaderProgram`, bucketed texture compilation, `imgui_impl_opengl3`).
  - Finalize `Docs/` and `AGENTS.md` to reflect the new architecture.
  - Benchmark suite comparing legacy OpenGL vs. Vulkan Hybrid RT / HW PathTracer across `RenderLab`, `FpsGame`, and `TetrisGame`.
- **Exit Gate**:
  - Clean CMake build with zero OpenGL/GLEW dependencies, full regression suite green on both HW RT and Compute BVH paths.

---

## 5. Key Risks & Mitigations

| Risk | Mitigation |
|---|---|
| **MoltenVK limitations on macOS** (descriptor limits, NRD compute shaders, `ray_query` quirks) | Keep bindless table bounded (<= 4096 textures), validate on macOS at Phase 3 & 4 gates, and rely on `ComputeBVH` fallback whenever `VK_KHR_ray_query` is unavailable. |
| **NRD integration complexity** (strict input packing, jitter, motion-vector sign conventions) | Build dedicated RenderGraph debug views for Motion Vectors, ViewZ, Normal+Roughness, and raw noisy RT radiance before enabling NRD; validate with static & orbiting camera tests. |
| **Visual drift during OpenGL -> Vulkan migration** | Run `RenderRegressionTests` (PFM MAE/max-error + white-furnace) in headless Vulkan mode and compare directly against existing baselines. |
| **Dual RT path divergence (`HwRayQueryTracer` vs `ComputeBvhTracer`)** | Enforce a single Slang `IRayTracer` contract and run the PathTracer regression suite on *both* backends in CI/local test runs. |
| **Scope creep during Phase 1–2** | Keep Phase 1 strictly focused on `World` + `AssetRegistry` + `RenderExtractor` while OpenGL stays untouched; defer Vulkan and NRD until Phase 1 tests are 100% green. |
