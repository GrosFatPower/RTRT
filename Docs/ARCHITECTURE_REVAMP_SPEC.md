# RTRT Architecture Revamp Specification

**Status:** Approved Design Specification  
**Branch:** `engine-revamp` (branched from `main`)  
**C++ Standard:** C++20 (`CMAKE_CXX_STANDARD 20` / `cxx_std_20`)  
**Migration Strategy:** Atomic, step-by-step in-place migration (`Step 0` through `Step 5.2`) with commit + pause after each step and `Tests/RenderRegressionTests` kept green at every phase gate.

---

## 1. Vision & Locked Design Decisions

RTRT started as a lightweight GPU ray-tracing viewer and grew into a multi-renderer workbench (`PathTracer`, `DeferredRenderer`, `SoftwareRasterizer`) powering full real-time games (`FpsGame`, `TetrisGame`). This specification defines the target architecture that resolves the core bottlenecks of the legacy viewer design (monolithic `Scene`, index-coupled game bindings, OpenGL 4.1 ceiling, duplicated app glue) while preserving RTRT's explicit, debuggable C++ house style and automated visual regression suite.

| Area | Locked Decision |
|---|---|
| **Platforms** | Windows & Linux primary (Vulkan 1.3); macOS best-effort via MoltenVK (`VK_KHR_ray_query` on Metal 3). |
| **C++ Standard** | **C++20** across all CMake targets. |
| **Renderers & Apps** | Keep `DeferredRenderer` (evolving to Hybrid RT), `PathTracer` (Compute + Dual RT), `SoftwareRasterizer` (decoupled CPU + Vulkan blit), `RenderLab` (`Test5`), `FpsGame`, `TetrisGame`, and `RenderRegression`. Retire `Test1`–`Test4` and OpenGL 4.1 once migrated. |
| **GPU Backend** | Thin, explicit Vulkan 1.3 wrapper (`volk` + `VMA` + Dynamic Rendering + Bindless Descriptor Indexing + Synchronization2) under `RTRT::Gpu`. No multi-API virtual RHI layer. |
| **Shader Toolchain** | **Slang** compiled to SPIR-V (`libslang`) supporting both build-time compilation and runtime hot-reload. |
| **Ray Tracing** | **Permanent dual RT paths**: Hardware RT (`VK_KHR_ray_query`) AND a maintained Compute-shader BVH path for every RT feature, unified via a Slang `IRayTracer` interface. |
| **World & Scene Graph** | Custom lightweight handle-based `RTRT::World::EntityWorld` (generational `EntityHandle`, sparse-set component pools, explicit parent/child `TransformComponent` with `prevWorldMatrix`, per-entity `AnimatorComponent` & `SkinInstanceComponent`). |
| **Engine Subsystems** | Promote `RTRT::Framework::AppHost`, reusable `SceneEditor` (ImGuizmo), `RTRT::Physics::PhysicsWorld` (**Jolt Physics**), unified JSON World/Prefab serialization (`.world.json` / `.prefab.json` + legacy `.scene` loader), and first-class `Terrain` & `Water` components. Pure C++ gameplay modules (no embedded scripting). |
| **Denoising** | **NVIDIA NRD** (REBLUR/RELAX + SIGMA) in Vulkan Compute for real-time Hybrid Deferred & interactive PathTracer; **Intel OIDN 2.5** (zero-copy GPU interop where available) for offline renders & Photo Mode. |
| **Migration** | Dedicated branch `engine-revamp` from `main`; atomic step-by-step execution (`Step 0` -> `Step 5.2`) with commit & pause per step. |

---

## 2. Locked Naming, Namespace & Folder Conventions

All new and migrated code follows `STYLE.md` (`PascalCase` types & methods, `_Member`, `i`/`o`/`io` parameters, spaces inside parentheses, `// ---` section banners) with folder-aligned sub-namespaces under `RTRT`:

| Sub-Namespace | Primary Types | Notes |
|---|---|---|
| `RTRT::Core` | `Handle<Tag>`, `EntityHandle`, `MeshHandle`, `MaterialHandle`, `TextureHandle`, `SkeletonHandle`, `AnimClipHandle`, `EnvMapHandle`, `SparseSet<T>`, `JobSystem`, `MathUtil`, `PathUtils` | Generational 64-bit handles & core containers |
| `RTRT::Assets` | `Registry`, `Mesh`, `Material`, `Texture`, `Skeleton`, `AnimationClip`, `EnvMap`, `Loader` | Concise asset names; immutable shared data |
| `RTRT::World` | `EntityWorld`, `TagComponent`, `TransformComponent`, `RenderableComponent`, `SkinInstanceComponent`, `AnimatorComponent`, `LightComponent`, `CameraComponent`, `TerrainComponent`, `WaterSurfaceComponent`, `Serializer` | `EntityWorld` avoids `World::World` stutter and legacy `RTRT::Scene` collision |
| `RTRT::Physics` | `PhysicsWorld`, `BodyComponent`, `ColliderComponent`, `CharacterController` | Jolt Physics isolated strictly inside `.cpp` |
| `RTRT::Gpu` | `Device`, `Swapchain`, `Buffer`, `Texture`, `Sampler`, `Pipeline`, `CommandList`, `AccelStruct`, `RenderGraph`, `SlangCompiler` | Avoids Vulkan C `Vk*` collisions and `Gpu::Gpu*` stutter |
| `RTRT::Render` | `Extractor`, `FramePacket`, `GpuScene`, `DeferredPipeline`, `PathTracerPipeline`, `SoftwareRasterizer`, `SoftwareBlitPass`, `NrdDenoiser`, `OidnDenoiser`, `RenderConfig`, `*Settings` | Unified rendering & denoising layer |
| `RTRT::Framework` | `AppHost`, `IApplication`, `SceneEditor`, `AudioEngine`, `NetSession`, `KeyInput`, `MouseInput`, `GamepadInput`, `RenderStatsUI`, `GameMenuUI`, `Localization`, `UserPreferences`, `Boids` | Shared application & game framework |
| `FPS`, `Tetris`, `RTRT::Tests` | Unchanged | Game and test namespaces |

- **Include Guards**: Scoped format `_RTRT_<SubNamespace>_<FileName>_` (e.g., `_RTRT_World_EntityWorld_`, `_RTRT_Gpu_Texture_`).
- **Include Style**: Public headers included via angle brackets (`#include <RTRT/World/EntityWorld.h>`, `#include <RTRT/Framework/App/AppHost.h>`).
- **Serialization Extensions**: `.world.json` and `.prefab.json` (plus legacy `.scene` loader compatibility).
- **CMake Targets**: Preserve `RTRTCore`, `RTRTFramework`, `RenderLab`, `FpsGame`, `TetrisGame`, `RenderRegression`.

### Split Public/Private Folder Layout

```text
Engine/
  include/RTRT/
    Core/         Handle.h, SparseSet.h, ...
    Assets/       Registry.h, Mesh.h, Material.h, Texture.h, Loader.h, ...
    World/        Components.h, EntityWorld.h, Serializer.h
    Physics/      PhysicsWorld.h, PhysicsComponents.h
    Gpu/          Device.h, Swapchain.h, Resources.h, CommandList.h, RenderGraph.h, SlangCompiler.h
    Render/       FramePacket.h, Extractor.h, GpuScene.h, RenderConfig.h,
                  DeferredPipeline.h, PathTracerPipeline.h, SoftwareBlitPass.h,
                  NrdDenoiser.h, OidnDenoiser.h
  src/
    {Core,Assets,World,Physics,Gpu,Render}/  *.cpp (private Jolt/Vulkan/VMA/Slang/NRD headers stay here)
    *.{h,cpp}                                (legacy files remain in place until migrated/deleted in Phase 5)
Framework/
  include/RTRT/Framework/
    {App,Editor,Input,Audio,Net,UI,Simulation}/  *.h
  src/
    {App,Editor,Input,Audio,Net,UI,Locales,Simulation}/  *.cpp
Shaders/
  Slang/{Core,Deferred,PathTracer,PostProcess}/  *.slang
  *.glsl                                         (legacy until Phase 5)
Assets/
  Worlds/         *.world.json
  Prefabs/        *.prefab.json
Apps/
  RenderLab/      Thin Test5 viewer/workbench host using AppHost + SceneEditor
Games/
  FpsGame/        Gameplay logic, weapons, AI/boids, HUD, Photo Mode (uses EntityWorld + PhysicsWorld + AppHost)
  TetrisGame/     Gameplay logic, networking, HUD, board presentation (uses EntityWorld + AppHost)
Tests/
  Unit/           Unit tests (Handle, SparseSet, Registry, EntityWorld, Serializer, PhysicsWorld)
  (existing RenderRegression* and Baselines/ unchanged)
```

---

## 3. Core Subsystem Architecture

### 3.1 `RTRT::Core` & `RTRT::Assets::Registry`
- Typed 64-bit generational `Handle<Tag>` (`_Index`, `_Generation`) replaces raw `int` indices and owning raw pointers.
- `Assets::Registry` owns immutable shared `Mesh`, `Material`, `Texture`, `Skeleton`, `AnimationClip`, and `EnvMap` resources in slot-maps, tracking dirty asset handle deltas for `Render::GpuScene`.
- `Assets::Mesh` bind-pose geometry is never mutated by per-entity skinning.

### 3.2 `RTRT::World::EntityWorld` & Scene Graph
- Sparse-set component pools (`SparseSet<T>`) keyed by `EntityHandle`.
- `TransformComponent` maintains parent/firstChild/nextSibling handles, local TRS, `_WorldMatrix`, `_PrevWorldMatrix` (for NRD motion vectors & temporal accumulation), and dirty flags.
- Per-entity `AnimatorComponent` and `SkinInstanceComponent` allow multiple independent animated instances of the same `Assets::Mesh`.
- First-class `LightComponent`, `CameraComponent`, `TerrainComponent`, `WaterSurfaceComponent`, `Physics::BodyComponent`, and `Physics::ColliderComponent`.
- `World::Serializer` reads/writes `.world.json` and `.prefab.json`; `Assets::Loader` preserves legacy `.scene`, `.gltf/.glb`, and `.obj` loading.

### 3.3 `RTRT::Physics::PhysicsWorld` (Jolt Physics)
- Jolt Physics is integrated via CMake `FetchContent` and hidden strictly behind `Engine/include/RTRT/Physics/PhysicsWorld.h`.
- Supports static/kinematic/dynamic rigid bodies, `CharacterVirtual`, `HeightFieldShape` (from `TerrainComponent`), `MeshShape`/`CompoundShape`, raycasts/sweeps, and contact callbacks.

### 3.4 `RTRT::Gpu` (Vulkan 1.3 + Slang) & Permanent Dual Ray Tracing
- Vulkan 1.3 Core (`volk` + `VMA` + `VK_KHR_dynamic_rendering` + `VK_KHR_synchronization2` + Timeline Semaphores + `VK_EXT_descriptor_indexing` Bindless + `VK_KHR_buffer_device_address`) with optional `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` (+ `VK_KHR_portability_enumeration` for MoltenVK).
- **Slang** -> SPIR-V 1.6 (`libslang`) with build-time validation and runtime hot-reload.
- Unified Slang `IRayTracer` interface (`TraceClosest`, `TraceAnyHit`) with two permanent implementations:
  1. `HwRayQueryTracer` (`VK_KHR_ray_query` against Vulkan `TLAS`/`BLAS`)
  2. `ComputeBvhTracer` (SSBO BVH traversal via `BufferDeviceAddress` for non-RT GPUs & parity testing)
- Explicit `Gpu::RenderGraph` handles pass dependencies, `VkImageMemoryBarrier2` layout transitions, transient target sizing/aliasing, and per-pass GPU timestamp queries.

### 3.5 `RTRT::Render::GpuScene`, Hybrid Deferred + NRD, PathTracer + OIDN, CPU Rasterizer
- **Shared `GpuScene`**: Single GPU source of truth (bindless textures, vertex/index mega-buffers, instance/material/light SSBOs, GPU skinning compute pass, dual HW AS + Compute BVH) updated incrementally from `Render::FramePacket`.
- **Hybrid RT Deferred**: GPU frustum cull + indirect draw -> G-Buffer (Depth-reconstructed position, NRD Normal+Roughness, Albedo+Metal, Emission, Motion Vectors) -> RT Shadows/Reflections/1-bounce GI (`IRayTracer`) -> **NVIDIA NRD** (SIGMA + REBLUR/RELAX) -> Lighting -> Compute Ocean + Forward Transparency -> Post-Process.
- **Compute PathTracer**: Unified compute integrator on `GpuScene` + `IRayTracer` -> NRD (interactive) or **Intel OIDN 2.5** (offline / `FpsGame` Photo Mode, switching pipelines on the same `GpuScene` with zero scene reload).
- **Decoupled `SoftwareRasterizer`**: Pure CPU renderer consuming `Render::FramePacket`, presented via double-buffered Vulkan staging upload + shared Post-Process blit.

---

## 4. Atomic Step-by-Step Roadmap

Each step is implemented, built, verified, committed on `engine-revamp`, and paused for review before proceeding:

- **Step 0**: Create `engine-revamp` from `main`, sync spec, upgrade CMake targets to **C++20** + public `include/` directories, verify baseline build & tests.
- **Step 1.1**: `RTRT::Core::Handle<Tag>` & `SparseSet<T>` + unit tests.
- **Step 1.2**: `RTRT::Assets::Registry` (immutable assets + dirty tracking) + unit tests.
- **Step 1.3**: `RTRT::World::EntityWorld`, components, hierarchy, per-entity animation & skinning + unit tests.
- **Step 1.4**: `RTRT::World::Serializer` (`.world.json` / `.prefab.json`) & unified `Assets::Loader` + unit tests.
- **Step 1.5**: `RTRT::Render::Extractor`, `FramePacket`, modular `RenderConfig`, and legacy `Scene` adapter + full regression suite.
- **Step 1.6**: Migrate `RenderLab (Test5)` and `Boids` to `EntityWorld`.
- **Step 1.7**: Migrate `FpsGame` and `TetrisGame` off raw instance index pools onto `EntityHandle`s.
- **Step 2.1**: `RTRT::Framework::AppHost` (`IApplication`) + retire legacy `Test1`–`Test4`.
- **Step 2.2**: Jolt Physics (`RTRT::Physics::PhysicsWorld`) + migrate `FpsGame` collision/movement/projectiles/hitscan.
- **Step 2.3**: Reusable `RTRT::Framework::SceneEditor` (ImGuizmo).
- **Step 2.4**: Decouple `SoftwareRasterizer` from OpenGL.
- **Step 2.5**: Slang shader toolchain (`libslang` + `Gpu::SlangCompiler`).
- **Step 3.1**: Vulkan 1.3 Core (`Gpu::Device`, `Swapchain`, `Resources`, `CommandList`, `RenderGraph`, headless test context).
- **Step 3.2**: Shared `RTRT::Render::GpuScene` (bindless textures, mega-buffers, SSBOs, GPU skinning compute).
- **Step 3.3**: Port `DeferredPipeline`, Compute Ocean & `SoftwareBlitPass` to Vulkan + `RenderRegression` parity check.
- **Step 4.1**: Dual acceleration structures in `GpuScene` (Vulkan `BLAS`/`TLAS` + Compute BVH SSBO).
- **Step 4.2**: Slang `IRayTracer` (`HwRayQueryTracer` + `ComputeBvhTracer`).
- **Step 4.3**: Compute `PathTracerPipeline` + OIDN 2.5 + dual-RT white-furnace & PFM parity check.
- **Step 4.4**: Hybrid RT Deferred passes + NVIDIA NRD (SIGMA + REBLUR/RELAX) + zero-reload `FpsGame` Photo Mode.
- **Step 5.1**: Remove legacy OpenGL 4.1 backend (`GLUtil.h`, `GLEW`, legacy `.glsl`, `imgui_impl_opengl3`).
- **Step 5.2**: Final documentation (`AGENTS.md`, `Docs/CODEBASE_MAP.md`) and performance benchmarks.
