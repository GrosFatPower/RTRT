# Codebase Map

This document records the architecture and navigation map of the revamped RTRT C++20 / Vulkan 1.3 engine.

## Top-Level Architecture

The repository is organized into modular layers with strict header isolation (zero Vulkan, Slang, Jolt, or OIDN header leakage into public `include/` headers):

- **`Engine/` (`RTRTCore`)**: Core engine library (`RTRT::Core`, `RTRT::Assets`, `RTRT::World`, `RTRT::Physics`, `RTRT::Gpu`, `RTRT::Render`, plus shared `Scene`/`SoftwareRasterizer`). Zero dependency on ImGui or game code.
- **`Framework/` (`RTRTFramework`)**: Shared runtime host (`AppHost` + `IApplication`), ImGui/ImGuizmo scene editor (`SceneEditor`, `EditorPanels`), input (`KeyInput`, `MouseInput`, `GamepadInput`), procedural/file audio (`AudioEngine`), localization, networking (`NetSession`, `UpnpService`), and `BoidWorldBinding`.
- **`Apps/RenderLab/` (`RenderLab.exe`)**: Interactive Vulkan 1.3 rendering workbench & scene editor (`VulkanRenderLabApp`).
- **`Games/FpsGame/` (`FpsGameCore` & `FpsGame.exe`)**: Standalone tactical FPS with Jolt physics, animated glTF weapons, in-game 3D level editor, and zero-reload Vulkan PathTracer + OIDN 2.5 Photo Mode.
- **`Games/TetrisGame/` (`TetrisGameCore` & `TetrisGame.exe`)**: Standalone 3D Guideline Tetris with local & ENet online multiplayer, smoked-glass board rendering, and live renderer switching (Hybrid RT Deferred, PathTracer, SoftwareRasterizer).
- **`Shaders/Slang/`**: Unified Slang shaders compiled at runtime to SPIR-V 1.6 via `Gpu::SlangCompiler`.
- **`Tests/` (`RenderRegression.exe`)**: Automated unit test suite (63 tests across Core, Assets, World, Physics, Slang, Vulkan 1.3, Dual-RT parity, OIDN, Hybrid RT, and AppHost) plus headless Vulkan render regression runner.

## Entry Flow

1. `Apps/RenderLab/src/main.cpp`, `Games/FpsGame/src/main.cpp`, `Games/TetrisGame/src/main.cpp`
   Configure `Framework::AppHostConfig` and launch `Framework::AppHost::Run(IApplication &)`.
2. `Framework/src/App/AppHost.cpp`
   Creates a `GLFW_NO_API` window, initializes `Gpu::Device` (Vulkan 1.3 via `volk` + `VMA`), `Gpu::SlangCompiler`, `Gpu::Swapchain` (double-buffered frames-in-flight with per-image present semaphores), `Gpu::RenderGraph`, and `imgui_impl_vulkan` (Dynamic Rendering), then drives the fixed-timestep update + Vulkan frame loop.
3. `Engine/src/Render/VulkanLegacyRenderer.cpp` (`VulkanSceneBridge`, `VulkanDeferredRenderer`, `VulkanPathTracerRenderer`)
   Adapts `Scene` + `RenderSettings` onto a single shared `Render::GpuScene` and `Render::GpuAccelStruct` so real-time gameplay and Photo Mode / PathTracer switch instantaneously with zero scene reload.

## Engine Subsystems (`Engine/include/RTRT/` & `Engine/src/`)

### Core, Assets & ECS World
- `Core/Handle.h`, `Core/SparseSet.h`: Generational typed handles (`MeshHandle`, `MaterialHandle`, `TextureHandle`, `EntityId`, etc.) and cache-friendly sparse sets.
- `Assets/AssetTypes.h`, `Assets/Registry.h`, `Assets/Loader.h`: Content-deduplicated asset storage and unified `.scene` / `.world.json` / `.gltf` / `.glb` / `.obj` loading.
- `World/Components.h`, `World/EntityWorld.h`, `World/Serializer.h`: Hierarchical transform graph (`PreviousWorld` for motion vectors), independent per-entity skeletal animation (`SkeletonInstance`), and JSON world/prefab serialization.
- `Render/Extractor.h`, `Render/FramePacket.h`, `Render/RenderConfig.h`: Extracts renderable instances, lights, and camera data from `EntityWorld` into immutable per-frame packets.

### Physics (Jolt Physics v5.2.0)
- `Physics/PhysicsComponents.h`, `Physics/PhysicsWorld.h`: Rigid bodies, static heightfields, raycasts, and `EntityWorld` transform synchronization.

### Vulkan 1.3 Backend & Slang Compiler
- `Gpu/GpuTypes.h`, `Gpu/Device.h`: Vulkan 1.3 instance/device creation (`volk`), `VMA` buffer/texture allocation, automatic GPU mipmap generation (`vkCmdBlitImage`), bindless descriptor table (`VK_EXT_descriptor_indexing`), and `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` detection.
- `Gpu/CommandList.h`: Dynamic Rendering (`vkCmdBeginRendering`), compute/graphics pipeline binding, push constants, ray-tracing barriers, and GPU timestamp queries.
- `Gpu/Swapchain.h`: Ring-buffered frames-in-flight (`kFramesInFlight = 2`), per-swapchain-image render-finished semaphores, and resize handling.
- `Gpu/RenderGraph.h`: Automatic layout transitions, barrier insertion, transient resource pooling, and per-pass GPU timing collection.
- `Gpu/SlangCompiler.h`: In-process Slang compiler producing SPIR-V 1.6 with compile-time `IRayTracer` specialization (`HwRayQueryTracer` vs `ComputeBvhTracer`).

### Render Pipelines & Dual Ray Tracing
- `Render/GpuScene.h`, `Render/GpuSceneTypes.h`: Bindless GPU scene upload, 64-bit FNV-1a vertex content hashing for partial mesh updates, GPU compute skinning (`Core/Skinning.slang`), and transparent/glass instance flagging.
- `Render/GpuAccelStruct.h`: Dual acceleration structure builder:
  - **HW RT**: Batched `VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR` (BLAS) + persistent zero-churn in-place TLAS updates.
  - **Compute BVH**: Portable `tinybvh` SSBO hierarchy (lazily built when HW RT is available, selectable live for parity testing).
- `Render/DeferredPipeline.h`: Multi-pass Vulkan 1.3 Hybrid RT Deferred renderer:
  1. `Deferred_GBuffer` (`Deferred/GBuffer.slang`): MRT Depth + Normal/Roughness + Albedo/Metal (`RGBA16Float`) + Emission + Motion Vectors, with sRGB-to-linear decode and tangent-space normal mapping.
  2. `Deferred_HybridRTShadows` (`Deferred/HybridRTShadows.slang`): Dual-RT hard/soft shadows (opaque mask `0x01`, camera-distance-scaled bias, `RectLight` / `PointLight` / `DistantLight`).
  3. `Deferred_HybridRTReflectionsGI` (`Deferred/HybridRTReflectionsGI.slang`): Dual-RT sharp specular reflections for glossy surfaces (`roughness < 0.42`).
  4. `Deferred_HybridDenoiser` (`Deferred/HybridDenoiser.slang` via `Render/NrdDenoiser.h`): Edge-aware temporal + spatial À-Trous denoiser.
  5. `Deferred_Lighting` (`Deferred/Lighting.slang`): PBR direct lighting + roughness-aware Fresnel sky IBL + denoised RT shadow/reflection compositing + equirectangular HDR skybox.
  6. `Deferred_Transparent` (`Deferred/TransparentForward.slang`): Back-to-front sorted premultiplied-alpha forward pass with Fresnel glass reflections.
  7. `Deferred_PostProcess` (`Deferred/PostProcess.slang`): Exposure, ACES tone mapping, and sRGB output.
- `Render/PathTracerPipeline.h` & `Render/OidnDenoiser.h`:
  - `PathTracer/PathTraceCompute.slang` + `PathTracer/PresentAccum.slang`: Unified compute path tracer sharing `GpuScene` + `IRayTracer` (dielectric Fresnel/Snell glass refraction, glossy/diffuse BSDF, stochastic alpha pass-through, tangent-space normal maps, roughness-filtered env-map mips, indirect luminance clamping).
  - `OidnDenoiser`: Intel Open Image Denoise 2.5 integration with albedo & normal guide buffers.
- `SoftwareRasterizer.{h,cpp}` & `Render/SoftwareBlitPass.h`:
  - Multithreaded AVX2/NEON CPU rasterizer decoupled from GPU APIs via `Render::ISoftwarePresenter` (`SoftwareBlitPass` for Vulkan display, `NullSoftwarePresenter` for headless tests).

## Slang Shaders (`Shaders/Slang/`)

- `Core/`: `GpuScene.slang`, `PBR.slang`, `RayTracing.slang`, `HwRayQueryTracer.slang`, `ComputeBvhTracer.slang`, `Sampling.slang`, `Skinning.slang`, `ToneMapping.slang`, `RayTraceParityTest.slang`
- `Deferred/`: `GBuffer.slang`, `HybridRTShadows.slang`, `HybridRTReflectionsGI.slang`, `HybridDenoiser.slang`, `Lighting.slang`, `TransparentForward.slang`, `PostProcess.slang`
- `PathTracer/`: `PathTraceCompute.slang`, `PresentAccum.slang`
- `PostProcess/`: `FullscreenBlit.slang`

## Vulkan 1.3 Performance Benchmarks

Measured in `Release` (`1280x720`, VSync disabled via `--smoke-frames` warmed steady-state delta) on **NVIDIA GeForce RTX 4070 SUPER** (Vulkan 1.4.357, `VK_KHR_ray_query` active, Intel OIDN 2.5.1):

| Application & Scene | Pipeline | Steady-State Frame Time | Throughput |
|---|---|---|---|
| `RenderLab` (`Assets/bedroom.scene`) | Vulkan 1.3 Hybrid RT Deferred + RT Shadows + RT Reflections + Forward Glass | **0.48 ms/frame** | **2,079 FPS** |
| `TetrisGame` (3D smoked-glass board + HDR skybox) | Vulkan 1.3 Hybrid RT Deferred + RT Reflections + Forward Glass | **1.11 ms/frame** | **898 FPS** |
| `FpsGame` (`ccity` map, Jolt Physics + animated weapons + decals) | Vulkan 1.3 Hybrid RT Deferred + RT Shadows + RT Reflections | **1.61 ms/frame** | **620 FPS** |
| `RenderRegression` (`unit_dual_ray_tracer_hw_vs_compute_parity`) | `HwRayQueryTracer` vs `ComputeBvhTracer` | 256/256 exact ray parity | MAE = 0 |
| `RenderRegression` (`unit_vulkan_pathtracer_dual_rt_parity`, 16 spp) | Compute PathTracer (`HwRT` vs `ComputeBVH`) | 1.45 s total | MAE = 1.8e-8 |

## Fast Navigation Guide

- **RenderLab workbench / UI**: `Apps/RenderLab/src/VulkanRenderLabApp.cpp`
- **FPS gameplay, weapons, decals, Photo Mode**: `Games/FpsGame/src/FpsGameApp.cpp` and `Games/FpsGame/src/FpsGame.cpp`
- **Tetris gameplay, multiplayer, 3D board**: `Games/TetrisGame/src/TetrisGameApp.cpp` and `Games/TetrisGame/src/TetrisGameLogic.cpp`
- **Vulkan device, swapchain, or RenderGraph**: `Engine/src/Gpu/{Device,Swapchain,RenderGraph,CommandList}.cpp`
- **GPU scene upload, skinning, or BLAS/TLAS**: `Engine/src/Render/{GpuScene,GpuAccelStruct}.cpp`
- **Deferred / Hybrid RT lighting & glass**: `Engine/src/Render/DeferredPipeline.cpp` and `Shaders/Slang/Deferred/`
- **Compute PathTracer & OIDN**: `Engine/src/Render/{PathTracerPipeline,OidnDenoiser}.cpp` and `Shaders/Slang/PathTracer/`
- **CPU software rasterizer**: `Engine/src/SoftwareRasterizer.cpp` and `Engine/src/Render/SoftwareBlitPass.cpp`
- **Unit & regression tests**: `Tests/RenderRegressionMain.cpp` and `Tests/Unit/`
- **Build configuration**: Root `CMakeLists.txt` and per-module `CMakeLists.txt`
