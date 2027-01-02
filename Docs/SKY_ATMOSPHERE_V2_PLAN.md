# Implementation Plan: Sky Atmosphere v2 (Night Sky, Lightweight Clouds, Height Fog & Sun Shafts)

## Goal Description

Upgrade the existing Hillaire 2020 Physically-Based Sky Atmosphere system across **Vulkan Deferred**, **Vulkan PathTracer**, and **CPU SoftwareRasterizer** with four performance-prioritized atmospheric features:

1. **Full Night Sky & Moonlight Handoff**: Procedural 3D-sphere starfield (with color temperature, twinkle, and horizon atmospheric extinction), subtle tilted Milky Way band, analytical phased Moon disk, and automatic Sun→Moon cross-fade on the injected `DistantLight` (GPU light slot `0`) so night scenes in FpsGame and RenderLab remain naturally lit with dynamic moonlight shadows at zero extra light cost.
2. **Lightweight Dual Curved-Dome Procedural Clouds**: Fast spherical-shell cumulus + high cirrus layers with wind animation, 1-tap directional self-shadowing, Henyey-Greenstein silver-lining scattering, projected ground shadows on direct sun/moon lighting (Deferred & PathTracer), and throttled SkyLight IBL integration.
3. **Atmosphere-Coupled Exponential Height Fog**: Analytical ground-level height fog auto-tinted by the Sky-View LUT and directional Sun/Moon inscattering (with optional manual tint multiplier), evaluated across Deferred (`Lighting`, `OceanWater`, `TransparentForward`), PathTracer primary hits, and SoftwareRasterizer.
4. **Screen-Space Sun Shafts (God Rays)**: Half-resolution occlusion mask + radial blur pass in `DeferredPipeline` composited additively into HDR before tonemapping (zero overhead on PathTracer and SoftwareRasterizer).

```mermaid
flowchart LR
  subgraph Sky["SkyAtmosphere (Per-Frame / Dirty)"]
    LUTs["Transmittance / MultiScat / SkyView LUTs"]
    AP["32x32x32 Aerial Perspective Atlas"]
    IBL["SkyLight 256x128 Bake (Sky + Clouds + Night) -> Mips + CDF"]
  end

  subgraph Def["DeferredPipeline"]
    GBuf["GBuffer + Depth"]
    Light["Deferred_Lighting\n(Sky + Stars/Moon + Clouds\n+ Cloud Ground Shadow\n+ Aerial Persp + Height Fog)"]
    Fwd["OceanWater & TransparentForward\n(+ Aerial Persp + Height Fog)"]
    Shafts["Half-Res SunShaftsMask\n-> Additive Radial Blur"]
    Tone["DLSS / Tonemap / FXAA"]
    GBuf --> Light --> Fwd --> Shafts --> Tone
  end

  subgraph PT["PathTracerPipeline"]
    PTMain["PathTraceCompute\n(Sky + Stars/Moon + Clouds\n+ Moon/Sun NEE + Cloud Shadow\n+ Aerial Persp + Height Fog)"]
  end

  LUTs --> Light
  LUTs --> IBL
  AP --> Light
  AP --> Fwd
  AP --> PTMain
  IBL --> Light
  IBL --> PTMain
```

---

## User Review Required

> [!IMPORTANT]
> **Defaults for Existing Clear-Sky Behavior**: Per our design review, **Night Sky** (auto-activates at twilight/night), **light Clouds** (`_CloudsEnabled = true`, coverage `0.38`), and **subtle Sun Shafts** (`_SunShaftsEnabled = true`, intensity `0.35`) will be enabled by default when `SkyMode::Atmosphere` is active, while **Exponential Height Fog** defaults to opt-in (`_FogEnabled = false`, enabled in the new *Misty Dawn* preset). Existing unit tests in `SkyAtmosphereTests.cpp` will explicitly disable clouds where testing pure Rayleigh/Mie LUT parity so existing assertions remain strict and deterministic.

> [!NOTE]
> **PathTracer Accumulation with Animated Clouds**: When `_CloudWindSpeed > 0`, cloud positions animate with `_SkyTimeSeconds`. To avoid constantly resetting PathTracer accumulation on static Photo Mode frames, `SkyAtmosphere` will throttle SkyLight IBL re-bakes to meaningful wind travel intervals and `VulkanSceneBridge` will only reset PathTracer accumulation when the SkyLight/LUT version increments (or when `_CloudWindSpeed == 0`, accumulation is completely uninterrupted).

---

## Proposed Changes

### Phase 1: Settings, Astronomy, Moonlight Handoff & Presets

Extend `SkyAtmosphereSettings` with Night/Moon, Clouds, Height Fog, and Sun Shafts parameters, plus runtime `_SkyTimeSeconds`, Moon direction computation, Sun→Moon light handoff, and two new presets (*Moonlit Night* and *Misty Dawn*).

#### [MODIFY] [SkyAtmosphereSettings.h](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/SkyAtmosphereSettings.h)
- Add `MoonlitNight` and `MistyDawn` to `SkyAtmospherePreset`.
- Add new fields to `SkyAtmosphereSettings`:
  - **Runtime animation clock** (not serialized): `float _SkyTimeSeconds = 0.0f;`
  - **Night Sky & Moon**:
    - `bool _NightEnabled = true;`
    - `bool _MoonLightEnabled = true;`
    - `float _StarIntensity = 1.0f;`
    - `float _StarTwinkleSpeed = 1.5f;`
    - `float _MilkyWayIntensity = 0.35f;`
    - `float _MoonPhase = 0.55f;` (`0` = new moon, `0.5` = full moon, `1` = new moon)
    - `float _MoonAngularRadiusDeg = 0.9f;`
    - `float _MoonLightIntensity = 0.85f;`
    - `Vec3 _MoonTint = Vec3(0.68f, 0.78f, 1.0f);`
  - **Lightweight Procedural Clouds**:
    - `bool _CloudsEnabled = true;`
    - `float _CloudCoverage = 0.38f;` (`0..1`)
    - `float _CloudDensity = 0.85f;`
    - `float _CloudAltitudeKm = 2.2f;`
    - `float _CloudScale = 0.14f;`
    - `float _CloudWindSpeed = 0.04f;`
    - `float _CloudWindDirectionDeg = 45.0f;`
    - `float _CirrusCoverage = 0.25f;`
    - `float _CloudShadowStrength = 0.55f;`
  - **Exponential Height Fog**:
    - `bool _FogEnabled = false;`
    - `float _FogDensity = 0.012f;`
    - `float _FogHeightFalloff = 0.08f;`
    - `float _FogBaseHeight = 0.0f;`
    - `float _FogStartDistance = 8.0f;`
    - `float _FogMaxOpacity = 0.85f;`
    - `Vec3 _FogTint = Vec3(1.0f, 1.0f, 1.0f);`
    - `float _FogSunInscattering = 0.35f;`
  - **Screen-Space Sun Shafts (Deferred)**:
    - `bool _SunShaftsEnabled = true;`
    - `float _SunShaftIntensity = 0.35f;`
    - `float _SunShaftDecay = 0.94f;`
    - `float _SunShaftDensity = 0.85f;`
- Declare new helper functions:
  - `Vec3 ComputeMoonDirection( const SkyAtmosphereSettings & iSettings );`
  - `void AdvanceSkyAnimation( SkyAtmosphereSettings & ioSettings, float iDeltaSeconds );`
  - `void EvaluateCpuHeightFog( const SkyAtmosphereSettings & iSettings, const Vec3 & iCameraPos, const Vec3 & iWorldPos, const Vec3 & iViewDir, float iViewDist, Vec3 & oFogColor, float & oFogFactor );`

#### [MODIFY] [SkyAtmosphereSettings.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/SkyAtmosphereSettings.cpp)
- Implement `ComputeMoonDirection`: opposes the sun arc with a slight orbital inclination (`~12°`) so the Moon arcs cleanly overhead at midnight.
- Update `BuildAtmosphereSunLight`:
  - Compute smooth `sunFade` across `[-2°, +0.5°]`.
  - When `_NightEnabled && _MoonLightEnabled` and `sunFade < 1.0f` and `moonDir.y > -0.02f`, cross-fade to the Moon directional light (`moonFade = (1 - sunFade) * smoothstep(-0.02, 0.06, moonDir.y)`), scaled by lunar phase brightness (`0.2 + 0.8 * sin(pi * _MoonPhase)`), `_MoonTint`, and `_MoonLightIntensity`.
  - Ensures slot `0` smoothly transitions between warm sunlight and cool moonlight with zero extra light entries.
- Update `ApplySkyAtmospherePreset`:
  - Add `SkyAtmospherePreset::MoonlitNight` (`_TimeOfDayHours = 23.0f`, full moon `_MoonPhase = 0.5f`, crisp stars & Milky Way, light wispy clouds).
  - Add `SkyAtmospherePreset::MistyDawn` (`_TimeOfDayHours = 6.35f`, `_FogEnabled = true`, `_FogDensity = 0.018f`, `_FogHeightFalloff = 0.12f`, `_SunShaftIntensity = 0.55f`, `_CloudCoverage = 0.48f`).
- Update `EvaluateCpuAnalyticalSky` and add `EvaluateCpuHeightFog` (used in Phase 6 for `SoftwareRasterizer`).

---

### Phase 2: Shared GPU Sky Shader Math (`SkyAtmosphereCommon.slang` & `SkyLightBake.slang`)

Extend the GPU parameter block and implement all procedural night, cloud, cloud-shadow, and height-fog helpers in a single shared Slang module so Deferred, PathTracer, and SkyLight IBL share identical math.

#### [MODIFY] [SkyAtmosphereCommon.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/Sky/SkyAtmosphereCommon.slang)
- Extend `SkyAtmosphereGpuParams` (matching C++ `SkyAtmosphereGpuParamsCpu` with `static_assert` size check):
  - `_MoonDir`, `_MoonCosAngularRadius`, `_MoonTint`, `_MoonPhase`, `_MoonLightIntensity`
  - `_StarIntensity`, `_StarTwinkleSpeed`, `_MilkyWayIntensity`, `_SkyTimeSeconds`
  - `_CloudCoverage`, `_CloudDensity`, `_CloudAltitudeKm`, `_CloudScale`
  - `_CloudWindOffset` (2D), `_CirrusCoverage`, `_CloudShadowStrength`
  - `_FogDensity`, `_FogHeightFalloff`, `_FogBaseHeight`, `_FogStartDistance`
  - `_FogTint`, `_FogMaxOpacity`, `_FogSunInscattering`, `_SunShaftIntensity`
  - Extend `_ActiveFlags` bitmask:
    - bit 0: Atmosphere active
    - bit 1: Aerial Perspective enabled
    - bit 2: Night Sky enabled
    - bit 3: Clouds enabled
    - bit 4: Cloud Ground Shadows enabled
    - bit 5: Exponential Height Fog enabled
    - bit 6: Sun Shafts enabled
- Add fast procedural noise primitives (`Hash31`, `Hash21`, `ValueNoise2D`, `Fbm2D_4`, `Fbm2D_2`, `ValueNoise3D`).
- Add `EvaluateNightSky(iP, iDir, iHeightR, iIncludeMoonDisk)`:
  - Twilight/night visibility factor from `iP._SunDir.y`.
  - **Starfield**: 2-layer 3D spherical cell grid (bright + faint stars), per-cell jitter, power-law luminance, blue-to-warm color temperature, sinusoidal twinkle, multiplied by `SampleTransmittanceLut` for horizon extinction.
  - **Milky Way**: Tilted galactic plane band modulated by 3D noise for soft nebula + dark dust lanes.
  - **Phased Moon Disk**: Analytical lunar sphere intersection when `dot(iDir, iP._MoonDir) >= iP._MoonCosAngularRadius`, phase terminator shading from `_MoonPhase`, subtle procedural maria albedo, and atmospheric transmittance.
- Add `EvaluateCloudLayers(iP, iDir, iHeightR, out float3 oScat, out float oTrans)`:
  - Ray-sphere intersection against curved cumulus shell (`planetR + _CloudAltitudeKm`), horizon fade (`smoothstep(0.005, 0.08, iDir.y)`).
  - 4-octave FBM cumulus density + 1-tap directional offset toward dominant light (Sun by day, Moon by night) for Beer-Lambert self-shadowing, powder term, Henyey-Greenstein silver-lining (`g = 0.72`), and ambient sky bounce.
  - Optional 2-octave high cirrus layer at `8.0 km` altitude blended behind cumulus.
- Update `EvaluateSkyRadiance(iP, iViewDir, iIncludeSunDisk)`:
  - Base Sky-View LUT + Sun Disk (when `iIncludeSunDisk`) + Night Sky (stars, Milky Way, Moon disk when `iIncludeSunDisk`).
  - Composite dual cloud layers over sky (`sky = sky * cloudTrans + cloudScat`) so clouds naturally occlude stars, Moon, and Sun!
- Add `EvaluateCloudShadow(iP, iWorldPos, iLightDir)` -> `float` visibility in `[1 - _CloudShadowStrength, 1]`.
- Add `EvaluateHeightFog(iP, iCameraPos, iWorldPos, iViewDir, iViewDist)` -> `float4(fogColor, fogFactor)` using analytical exponential height integral + Sky-View LUT horizon tint + directional Sun/Moon inscattering.

#### [MODIFY] [SkyLightBake.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/Sky/SkyLightBake.slang)
- No structural change needed: `EvaluateSkyRadiance(p, dir, false)` automatically bakes night ambient glow and cloud coverage into the `256×128` SkyLight IBL + CDF while excluding sharp Sun/Moon disks!

---

### Phase 3: GPU Subsystem Dirty-Tracking & Parameter Upload (`SkyAtmosphere`)

#### [MODIFY] [SkyAtmosphere.h](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/include/RTRT/Render/SkyAtmosphere.h)
- Extend `SkyAtmosphereGpuInfo` with:
  - `bool _SunShaftsEnabled = false;`
  - `float _SunShaftIntensity = 0.0f;`
  - `float _SunShaftDecay = 0.94f;`
  - `float _SunShaftDensity = 0.85f;`
  - `Vec3 _DominantLightDir = Vec3(0.0f, 1.0f, 0.0f);`
  - `Vec3 _DominantLightColor = Vec3(1.0f);`
- Add throttled cloud IBL tracking (`_LastCloudIblTime`, `NeedsCloudIblRebuild`).

#### [MODIFY] [SkyAtmosphere.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/Render/SkyAtmosphere.cpp)
- Expand `SkyAtmosphereGpuParamsCpu` with matching fields and `static_assert` size check.
- Pack Moon direction (`ComputeMoonDirection`), night/cloud/fog/shaft fields, and `_ActiveFlags` bits each frame.
- Trigger `SkyLight` IBL + CDF re-bake when cloud coverage/density/cirrus changes or when animated cloud wind offset drifts past a threshold (`0.5` world noise units) so overcast skies dynamically affect ambient reflections without per-frame re-bake overhead.

---

### Phase 4: Deferred Pipeline Integration & Screen-Space Sun Shafts

#### [MODIFY] [Lighting.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/Deferred/Lighting.slang)
- For primary directional light (`i == 0u`), multiply `vis` by `EvaluateCloudShadow(skyP, worldPos, L)` when sky atmosphere & cloud shadows are active.
- After `EvaluateAerialPerspective`, evaluate `EvaluateHeightFog` and blend `color = lerp(color, fog.rgb, fog.a)`.

#### [MODIFY] [OceanWater.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/Deferred/OceanWater.slang) & [TransparentForward.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/Deferred/TransparentForward.slang)
- Apply `EvaluateHeightFog` right after `EvaluateAerialPerspective` for full visual consistency across water and transparent meshes.

#### [NEW] [SunShafts.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/PostProcess/SunShafts.slang)
- Two entry points (graphics fullscreen triangle):
  - `PSMask` (half-res `RGBA16Float`): reads `Depth` and `rtHdr`; emits occluded sky/sun/moon luminance around the projected light screen position (zero where `depth < 0.99999`, radial falloff around light UV).
  - `PSComposite` (full-res additive blend into `rtHdr`): 24-tap radial blur stepping from pixel UV toward projected light screen UV with exponential decay (`_Decay`), density (`_Density`), and intensity (`_Intensity`), faded smoothly to zero as the camera looks away from the light (`saturate(dot(camForward, lightDir) * 2.5)`).

#### [MODIFY] [DeferredPipeline.h](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/include/RTRT/Render/DeferredPipeline.h) & [DeferredPipeline.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/Render/DeferredPipeline.cpp)
- Compile `_SunShaftsMaskPipeline` and `_SunShaftsCompositePipeline` (with additive color blend `One + One`) in `Initialize`.
- In `RecordFrame`, right after `Deferred_Particles` and before DLSS / Tonemap:
  - Project `skyInfo._DominantLightDir` via `iCamera._ViewProj` to screen UV.
  - When `useSkyAtmo && skyInfo._SunShaftsEnabled && (camFacingWeight > 0.01f)`:
    - Create half-res transient texture `DeferredSunShaftsMask` (`w/2 × h/2`, `RGBA16Float`).
    - Add `Deferred_SunShaftsMask` pass -> `Deferred_SunShaftsComposite` pass (additive onto `rtHdr`).

---

### Phase 5: PathTracer Pipeline Integration

#### [MODIFY] [PathTraceCompute.slang](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Shaders/Slang/PathTracer/PathTraceCompute.slang)
- Primary miss rays already call `EvaluateSkyRadiance(skyP, ray._Direction, true)`, which automatically gains Stars, Milky Way, phased Moon, and Dual Clouds!
- In direct light NEE (`LightType::DistantLight` at index `0`), multiply sun/moon visibility by `EvaluateCloudShadow(skyP, hitPos, L)` so PathTracer ground shadows match Deferred.
- On primary hits (where `EvaluateAerialPerspective` is applied), also apply `EvaluateHeightFog` for full Deferred/PathTracer parity.

---

### Phase 6: SoftwareRasterizer CPU Parity

#### [MODIFY] [SkyAtmosphereSettings.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/SkyAtmosphereSettings.cpp)
- Extend `EvaluateCpuAnalyticalSky`:
  - Add fast 3D-grid procedural stars + subtle Milky Way + phased Moon disk when `_NightEnabled`.
  - Add fast 2-octave curved-dome procedural clouds (with simple sun/moon dot lighting) when `_CloudsEnabled`.
- Implement `EvaluateCpuHeightFog`: analytical exponential height fog tinted by `EvaluateCpuHorizonHazeColor` + directional sun/moon glow.

#### [MODIFY] [SoftwareFragmentShader.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/SoftwareFragmentShader.cpp)
- Apply `EvaluateCpuHeightFog` when `_SkyAtmosphere._FogEnabled && _SkyAtmosphere._FogDensity > 0.0f` alongside the existing lightweight horizon haze.

---

### Phase 7: Animation Tick, Editor UI & Serialization

#### [MODIFY] [VulkanLegacyRenderer.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/Render/VulkanLegacyRenderer.cpp), [FpsGameApp.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Games/FpsGame/src/FpsGameApp.cpp), [VulkanRenderLabApp.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Apps/RenderLab/src/VulkanRenderLabApp.cpp)
- Advance `_SkyTimeSeconds` each frame via `AdvanceSkyAnimation(skySettings, deltaSeconds)` so cloud drift and star twinkle animate smoothly even when `_DayCycleSpeed == 0`.

#### [MODIFY] [EditorPanels.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Framework/src/Editor/EditorPanels.cpp)
- Update `DrawSkyAtmosphereControls`:
  - Add **Moonlit Night** and **Misty Dawn** buttons to the Presets row.
  - Add compact collapsible subsections: **Night Sky & Moon**, **Clouds**, **Exponential Height Fog**, and **Sun Shafts**.

#### [MODIFY] [FpsGameMap.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Games/FpsGame/src/FpsGameMap.cpp) & [Serializer.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Engine/src/World/Serializer.cpp)
- Persist all new Night/Moon, Clouds, Height Fog, and Sun Shafts fields with full backward compatibility (older `.fpsmap` and scene files fall back cleanly to struct defaults).

---

### Phase 8: Automated Validation Tests

#### [MODIFY] [SkyAtmosphereTests.h](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Tests/Unit/SkyAtmosphereTests.h), [SkyAtmosphereTests.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Tests/Unit/SkyAtmosphereTests.cpp), [RenderTestFramework.cpp](file:///d:/Users/GRIFFON/Documents/Dev/RTRT/Tests/RenderTestFramework.cpp)
- Keep all 6 existing sky tests passing (explicitly disabling clouds where testing pure Rayleigh/Mie LUT parity).
- Add 4 new unit tests:
  1. `unit_sky_night_moonlight_handoff`: Verifies `ComputeMoonDirection`, Sun→Moon `DistantLight` handoff at midnight (cool blue moonlight, positive Y direction, phase scaling), and star/Moon rendering in Deferred & PathTracer without NaNs.
  2. `unit_sky_clouds_and_ground_shadows`: Verifies clouds visibly alter sky luminance, animate with `_SkyTimeSeconds`, and cast measurable ground shadows in Deferred & PathTracer.
  3. `unit_sky_height_fog_and_sun_shafts`: Verifies Exponential Height Fog attenuates distant geometry identically in Deferred & PathTracer, and Screen-Space Sun Shafts boost HDR luminance around an occluded sun in Deferred without NaNs.
  4. `unit_sky_software_v2_and_serialization`: Verifies CPU `SoftwareRasterizer` renders night stars/moon, 2D clouds, and height fog cleanly, and verifies round-trip `FpsGameMap` serialization of all new fields.

---

## Verification Plan

### Automated Tests
1. Build all affected targets (Release):
   ```powershell
   cmake --build Build --config Release --target RenderRegression RenderLab FpsGame
   ```
2. Run the full unit test suite (73 existing + 4 new = 77 unit tests):
   ```powershell
   .\Build\Release\RenderRegression.exe --unit
   ```

### Manual Verification
1. Launch `Build\Release\FpsGame.exe`:
   - Open the Sky & Time of Day panel and scrub Time-of-Day through **6:00 → 12:00 → 18:00 → 0:00**: confirm smooth sunset, stars + Milky Way + phased Moon appearing at night, and cool moonlight shadows taking over automatically.
   - Toggle **Clouds** and adjust coverage/wind/shadow strength: confirm drifting clouds overhead and moving dappled shadows on the arena.
   - Click **Misty Dawn** and **Moonlit Night** presets: confirm atmosphere-tinted ground fog and sun shafts through arena geometry.
   - Switch to **Photo Mode (PathTracer)** and confirm visual parity for night sky, clouds, cloud shadows, and height fog.
2. Launch `Build\Release\RenderLab.exe`:
   - Verify Deferred, PathTracer, and SoftwareRasterizer all reflect Night Sky, Clouds, and Height Fog cleanly.
