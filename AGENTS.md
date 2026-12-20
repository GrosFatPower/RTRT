# AGENTS.md

## Project Context

This repository is a C++20 game & rendering engine built on **Vulkan 1.3** (`volk` + `VMA` + Dynamic Rendering + Bindless Descriptor Indexing), **Slang** SPIR-V 1.6 shaders, **Dual Ray Tracing** (`VK_KHR_ray_query` hardware RT + portable Compute BVH fallback via a shared `IRayTracer` interface), **Jolt Physics**, **Intel OIDN 2.5**, and a sparse-set **ECS (`World::EntityWorld`)**.

It powers three standalone applications built on a shared `Framework::AppHost` lifecycle:
- **RenderLab** (`Apps/RenderLab/`): Interactive Vulkan 1.3 rendering workbench & scene editor (`VulkanRenderLabApp`).
- **FpsGame** (`Games/FpsGame/`): Standalone tactical FPS with Jolt physics, animated glTF view weapons, 3D level editor, and zero-reload Vulkan PathTracer + OIDN Photo Mode.
- **TetrisGame** (`Games/TetrisGame/`): Standalone 3D Guideline Tetris with local/online ENet multiplayer, procedural audio, and live renderer hot-swap (Hybrid RT Deferred, Compute PathTracer, CPU SoftwareRasterizer).

## Quick Codebase Map

Use this as the fast navigation guide (see `Docs/CODEBASE_MAP.md` for full details):

- **Core Containers & Handles**: `Engine/include/RTRT/Core/` (`Handle.h`, `SparseSet.h`)
- **Asset Registry & Unified Loader**: `Engine/include/RTRT/Assets/` (`AssetTypes.h`, `Registry.h`, `Loader.h`) + legacy `Engine/src/Scene.{h,cpp}`, `Loader.{h,cpp}`
- **ECS World & Serialization**: `Engine/include/RTRT/World/` (`Components.h`, `EntityWorld.h`, `Serializer.h`)
- **Physics (Jolt v5.2.0)**: `Engine/include/RTRT/Physics/` (`PhysicsComponents.h`, `PhysicsWorld.h`)
- **Vulkan 1.3 GPU Abstraction & Slang**: `Engine/include/RTRT/Gpu/` (`GpuTypes.h`, `Device.h`, `CommandList.h`, `Swapchain.h`, `RenderGraph.h`, `SlangCompiler.h`)
- **Vulkan Render Pipelines & Dual-RT**: `Engine/include/RTRT/Render/` (`GpuScene.h`, `GpuAccelStruct.h`, `DeferredPipeline.h`, `PathTracerPipeline.h`, `OidnDenoiser.h`, `NrdDenoiser.h`, `SoftwareBlitPass.h`, `VulkanLegacyRenderer.h`, `Extractor.h`, `FramePacket.h`)
- **CPU Software Rasterizer**: `Engine/src/SoftwareRasterizer.{h,cpp}`, `Engine/include/RTRT/Render/ISoftwarePresenter.h`, `Engine/src/Render/NullSoftwarePresenter.cpp`
- **Application Framework & Editor**: `Framework/include/RTRT/Framework/` (`App/AppHost.h`, `App/IApplication.h`, `Editor/SceneEditor.h`, `Editor/EditorPanels.h`, `Simulation/BoidWorldBinding.h`) + `Framework/src/` (`KeyInput`, `MouseInput`, `GamepadInput`, `AudioEngine`, `GameMenuUI`, `RenderStatsUI`, `NetSession`)
- **Apps & Games**:
  - `Apps/RenderLab/src/main.cpp` and `VulkanRenderLabApp.{h,cpp}`
  - `Games/FpsGame/src/main.cpp`, `FpsGameApp.{h,cpp}`, `FpsGame.{h,cpp}`, `FpsGameEditor.{h,cpp}`
  - `Games/TetrisGame/src/main.cpp`, `TetrisGameApp.{h,cpp}`, `TetrisGameLogic.{h,cpp}`
- **Slang Shaders**: `Shaders/Slang/{Core,Deferred,PathTracer,PostProcess}/*.slang`
- **Automated Tests**: `Tests/RenderRegressionMain.cpp`, `Tests/RenderTestFramework.cpp`, and `Tests/Unit/*.cpp` (63 unit tests)
- **Assets & Docs**: `Assets/`, `Docs/ARCHITECTURE_REVAMP_SPEC.md`, `Docs/CODEBASE_MAP.md`

## House Style

Follow the existing project style unless the user explicitly asks for a different direction.

- Prefer classic `.h` / `.cpp` separation with include guards such as `_RTRT_Gpu_Device_` (or `_Camera_` in legacy files) rather than `#pragma once`.
- Keep third-party headers (`volk`, `vk_mem_alloc`, `slang`, `Jolt`, `OpenImageDenoise`) strictly out of public headers under `Engine/include/` and `Framework/include/`; use PIMPL or opaque handles.
- Use `PascalCase` for types and methods, `camelCase` for local variables, and leading-underscore member names such as `_Scene`, `_GpuDevice`, `_RenderResolution`.
- Keep the existing parameter naming convention:
  `iFoo` for input, `oFoo` for output, `ioFoo` for in/out.
- Match the repo's spacing and brace style:
  spaces inside parentheses (`if ( cond )`), space before braces, compact one-line getters when trivial.
- Preserve the section-banner convention in implementation files when editing substantial code blocks:
  `// ----------------------------------------------------------------------------`
- Prefer direct, readable, imperative control flow over clever abstractions.
- Keep comments sparse and purposeful. Use them mainly for section labels, intent, or non-obvious rendering steps.
- Favor explicit loops and indexing over dense STL-heavy rewrites unless there is a clear benefit.
- For engine-style data containers such as render settings, materials, and GPU resource descriptors, prefer the repo's existing plain-struct/public-field style.

## Working Preferences

- Optimize for debuggability and explicitness.
- Keep rendering stages easy to follow: load, sync, extract, build/refit accel, record RenderGraph passes, submit & present.
- Keep domain logic close to usage unless abstraction clearly improves the code.
- When extending architecture, follow the `RTRT::{Core,Assets,World,Physics,Gpu,Render,Framework}` layout and `RenderGraph` pass model.
