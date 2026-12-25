# RTRT

A modular **C++20** real-time rendering and game engine powered by **Vulkan 1.3** and **Metal 3.2+**, **Slang** shaders, **Dual Ray Tracing** (hardware ray query + portable compute BVH), **Jolt Physics**, **Intel OIDN 2.5**, and **NVIDIA DLSS**.

---

## Highlights

- **Multi-Backend GPU Layer (`RTRT::Gpu`)**
  - **Vulkan 1.3** (`volk` + `VMA` + Dynamic Rendering + Bindless Descriptor Indexing) on Windows and macOS.
  - **Metal 3.2+** (`CAMetalLayer`, bindless argument buffers, `MTLAccelerationStructure`) on Apple Silicon macOS (`-DRTRT_GPU_BACKEND=METAL`).
  - Automatic `RenderGraph` layout transitions, barrier insertion, transient resource pooling, and per-pass GPU timestamps.
- **Unified Slang Shader Pipeline**
  - Shaders under `Shaders/Slang/` are compiled in-process to SPIR-V 1.6 or MSL via `Gpu::SlangCompiler`.
- **Three Live Hot-Swappable Renderers** (sharing a single `GpuScene` and `GpuAccelStruct` with zero scene reload):
  1. **Hybrid RT Deferred Renderer**: MRT G-Buffer, dual-RT shadows, reflections & temporal GI, edge-aware temporal + À-Trous denoiser, **NVIDIA DLSS Super Resolution & DLSS Ray Reconstruction** (Streamline SDK on Windows x64), Hillaire-style **Sky Atmosphere** (transmittance, multi-scattering, sky-view & aerial perspective LUTs), Tessendorf **FFT Ocean Water** (displaced grid, Beer-Lambert refraction, shoreline & crest foam), back-to-front forward glass/transparency, and screen-space selection silhouette outlines.
  2. **Compute Path Tracer**: Unbiased PBR/Disney BSDF path tracer with dielectric refraction, stochastic alpha shadows/pass-through, HDR environment/atmosphere importance sampling, and **Intel Open Image Denoise (OIDN 2.5)** with albedo & normal guide buffers.
  3. **CPU Software Rasterizer**: Multithreaded SIMD (**AVX2** / **ARM NEON**) software rasterizer with Phong/PBR shading and sky atmosphere support.
- **Dual Ray Tracing (`IRayTracer`)**: Hardware ray query (`VK_KHR_ray_query` / Metal RT) and portable compute BVH (`tinybvh`) fallback, switchable live.
- **Engine & Framework Subsystems**: Sparse-set **ECS** (`World::EntityWorld`), deduplicated **Asset Registry** (`.scene`, `.world.json`, `.gltf`, `.glb`, `.obj`), GPU compute skinning, **Jolt Physics v5.2.0**, `ImGui` / `ImGuizmo` scene editor, procedural/file audio, and **ENet** + UPnP networking.

---

## Applications

| Application | Path | Description |
| --- | --- | --- |
| **RenderLab** | `Apps/RenderLab/` | Interactive rendering workbench & 3D scene editor with live renderer switching, transform gizmos, silhouette selection outlines, atmosphere/ocean/material controls, and screenshot capture. |
| **FpsGame** | `Games/FpsGame/` | Standalone tactical FPS featuring Jolt physics, animated glTF view weapons, projectiles & decals, an in-game 3D level editor, and zero-reload PathTracer + OIDN Photo Mode. |
| **TetrisGame** | `Games/TetrisGame/` | Standalone 3D Guideline Tetris with local and ENet online multiplayer, smoked-glass board rendering, procedural audio, and live renderer hot-swap. |
| **RenderRegression** | `Tests/` | Automated unit test suite and headless render regression runner. |

---

## Repository Layout

```text
Engine/          RTRTCore library (Core, Assets, World, Physics, Gpu, Render, SoftwareRasterizer)
Framework/       RTRTFramework library (AppHost, ImGui/ImGuizmo Editor, Input, Audio, Networking)
Apps/RenderLab/  RenderLab interactive workbench & scene editor
Games/FpsGame/   Standalone FPS game & 3D level editor
Games/TetrisGame/ Standalone 3D multiplayer Tetris
Shaders/Slang/   Unified Slang shaders (Core, Deferred, PathTracer, PostProcess, Sky, Ocean)
Tests/           Unit & render regression tests
Assets/          Scenes, glTF/OBJ models, textures, and HDR environment maps
Docs/            Architecture specs & navigation map (see Docs/CODEBASE_MAP.md)
```

For a detailed module-by-module guide and performance benchmarks, see [Docs/CODEBASE_MAP.md](Docs/CODEBASE_MAP.md).

---

## Building

### Prerequisites

- **C++20** compiler (Visual Studio 2022 or Apple Clang)
- **CMake 3.20+**
- **Vulkan SDK** (with Slang included, or set `SLANG_SDK_DIR`) for `RTRT_GPU_BACKEND=VULKAN`
- **Xcode / macOS SDK** for `RTRT_GPU_BACKEND=METAL` on Apple Silicon
- Optional SDKs fetched automatically via CMake `FetchContent`:
  - **Intel OIDN 2.5.1** (`-DRTRT_ENABLE_OIDN=ON`, default `ON`)
  - **NVIDIA Streamline 2.14.16** for DLSS-SR & DLSS-RR on Windows x64 (`-DRTRT_ENABLE_DLSS=ON`, default `ON`)

### Windows (Visual Studio 2022)

```powershell
cmake -B Build -G "Visual Studio 17 2022" -A x64
cmake --build Build --config Release --target RenderLab FpsGame TetrisGame RenderRegression
```

### macOS (Apple Silicon — Native Metal 3.2+ or Vulkan)

```bash
# Native Metal backend
cmake -B build-metal -DCMAKE_BUILD_TYPE=Release -DRTRT_GPU_BACKEND=METAL
cmake --build build-metal -j --target RenderLab FpsGame TetrisGame RenderRegression

# Or Vulkan (MoltenVK) backend
cmake -B Build -DCMAKE_BUILD_TYPE=Release -DRTRT_GPU_BACKEND=VULKAN
cmake --build Build -j --target RenderLab FpsGame TetrisGame RenderRegression
```

### Running & Testing

```powershell
# Interactive workbench (optional --scene <path>)
.\Build\Release\RenderLab.exe --scene Assets/bedroom.scene

# Standalone games
.\Build\Release\FpsGame.exe
.\Build\Release\TetrisGame.exe

# Unit tests
.\Build\Release\RenderRegression.exe --unit
```

---

## Render Gallery

### RenderLab — Renderer Comparison

| Path Tracer | Software Rasterizer | Deferred Renderer |
| --- | --- | --- |
| ![ABeautifulGame_PT](./Captures/PathTracer_ABeautifulGame.png) | ![ABeautifulGame_Rast](./Captures/Rasterizer__Phong_ABeautifulGame.png) | ![ABeautifulGame_GPU](./Captures/Deferred_ABeautifulGame.png) |
| ![ToyCar_PT](./Captures/PathTracer_ToyCar.png) | ![ToyCar_Rast](./Captures/Rasterizer_Phong_ToyCar.png) | ![ToyCar_GPU](./Captures/Deferred_ToyCar.png) |

### Path Tracer Showcase

![DragonAttenuation_PT](./Captures/PathTracer_DragonAttenuation.png)

![Mustang_PT](./Captures/PathTracer_mustang.scene_70717frames.png)

![Sponza_PT](./Captures/PathTracer_Sponza_28606frames.png)

![slum_house_Persp_PT](./Captures/PathTracer_slum_house_Persp.png)

![slum_house_Ortho_PT](./Captures/PathTracer_slum_house_Ortho.png)

### FpsGame

| Path Tracer (Photo Mode) | Software Rasterizer | Deferred Renderer |
| --- | --- | --- |
| ![FPSGame_PT](./Captures/Test6_FPSGame_PathTracer.png) | ![FPSGame_Rast](./Captures/Test6_FPSGame_Software.png) | ![FPSGame_GPU](./Captures/Test6_FPSGame_Deferred.png) |

### CPU Software Rasterizer

| ![CashRegister](./Captures/Rasterizer_CashRegister_01_4k.gltf.png) | ![BarberShopChair](./Captures/Rasterizer_BarberShopChair_01.scene.png) |
| --- | --- |
| ![mustang_red](./Captures/Rasterizer_mustang_red.scene.png) | ![rank3police](./Captures/Rasterizer_rank3police.scene.png) |
| ![spaceship_Rast](./Captures/Rasterizer_spaceship.scene.png) | ![Sponza_Rast](./Captures/Rasterizer_Sponza.png) |

---

## References & Credits

- Path tracer originally inspired by [GLSL-PathTracer](https://github.com/knightcrawler25/GLSL-PathTracer)
- Software rasterizer originally inspired by [CPURasterizer](https://github.com/Zielon/CPURasterizer)
- [Scratchapixel](https://www.scratchapixel.com/) rendering fundamentals
- Third-party libraries: [Slang](https://shader-slang.org/), [volk](https://github.com/zeux/volk), [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator), [Jolt Physics](https://github.com/jrouwe/JoltPhysics), [Intel OIDN](https://www.openimagedenoise.org/), [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline), [tinybvh](https://github.com/jbikker/tinybvh), [Dear ImGui](https://github.com/ocornut/imgui), [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo), [GLFW](https://www.glfw.org/), [GLM](https://github.com/g-truc/glm), and [ENet](https://github.com/lsalzman/enet)
