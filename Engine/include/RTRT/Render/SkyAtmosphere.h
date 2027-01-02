#ifndef _RTRT_Render_SkyAtmosphere_
#define _RTRT_Render_SkyAtmosphere_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"

#include "MathUtil.h"
#include "SkyAtmosphereSettings.h"

#include <cstdint>
#include <string>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// SkyAtmosphereGpuInfo
// Lightweight handle/index snapshot consumed by DeferredPipeline and
// PathTracerPipeline on each frame.
// ----------------------------------------------------------------------------
struct SkyAtmosphereGpuInfo
{
  bool               _Active              = false;
  uint64_t           _ParamsBufAddr       = 0u;
  uint32_t           _TransmittanceLutIdx = 0xFFFFFFFFu;
  uint32_t           _MultiScatLutIdx     = 0xFFFFFFFFu;
  uint32_t           _SkyViewLutIdx       = 0xFFFFFFFFu;
  uint32_t           _AerialPerspLutIdx   = 0xFFFFFFFFu;
  uint32_t           _SkyLightEnvTexIdx   = 0xFFFFFFFFu;
  uint32_t           _SkyLightCdfTexIdx   = 0xFFFFFFFFu;
  uint32_t           _ClampSamplerIdx     = 0u;
  uint32_t           _EnvSamplerIdx       = 0u;
  uint64_t           _Version             = 0u;

  Gpu::TextureHandle _TransmittanceLutTex;
  Gpu::TextureHandle _MultiScatLutTex;
  Gpu::TextureHandle _SkyViewLutTex;
  Gpu::TextureHandle _AerialPerspLutTex;
  Gpu::TextureHandle _SkyLightEnvTex;
  Gpu::TextureHandle _SkyLightCdfTex;

  bool               _SunShaftsEnabled   = false;
  float              _SunShaftIntensity  = 0.0f;
  float              _SunShaftDecay      = 0.94f;
  float              _SunShaftDensity    = 0.85f;
  Vec3               _DominantLightDir   = Vec3(0.0f, 1.0f, 0.0f);
  Vec3               _DominantLightColor = Vec3(1.0f, 1.0f, 1.0f);
};

// ----------------------------------------------------------------------------
// SkyAtmosphere
// Vulkan 1.3 / Metal Hillaire 2020 Physically-Based Sky Atmosphere subsystem.
// Owns Transmittance, Multi-Scattering, Sky-View, Aerial Perspective (32x32x32
// slice atlas), and dynamic equirectangular SkyLight + CDF textures.
// ----------------------------------------------------------------------------
class SkyAtmosphere
{
public:

  static constexpr uint32_t kTransmittanceW = 256u;
  static constexpr uint32_t kTransmittanceH = 64u;
  static constexpr uint32_t kMultiScatRes   = 32u;
  static constexpr uint32_t kSkyViewW       = 192u;
  static constexpr uint32_t kSkyViewH       = 108u;
  static constexpr uint32_t kAerialAtlasW   = 256u; // 8 cols x 32 px
  static constexpr uint32_t kAerialAtlasH   = 128u; // 4 rows x 32 px
  static constexpr uint32_t kSkyLightW      = 256u;
  static constexpr uint32_t kSkyLightH      = 128u;

  SkyAtmosphere() = default;
  ~SkyAtmosphere();

  SkyAtmosphere( const SkyAtmosphere & ) = delete;
  SkyAtmosphere & operator=( const SkyAtmosphere & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler = nullptr,
    std::string *        oError    = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  // Records dirty LUT rebuilds (Transmittance, MultiScat, SkyView, SkyLight+Mips+CDF)
  // and per-frame Aerial Perspective Camera Volume update into ioGraph.
  bool RecordUpdate(
    Gpu::RenderGraph &            ioGraph,
    const SkyAtmosphereSettings & iSettings,
    const Mat4x4 &                iInvViewProj,
    const Vec3 &                  iCameraPos,
    bool                          iForceRebuild = false );

  void SetInactive() { _Active = false; }
  bool IsActive() const { return _Initialized && _Active && _HasValidLuts; }
  uint64_t GetVersion() const { return _Version; }

  SkyAtmosphereGpuInfo GetGpuInfo() const;

private:

  bool NeedsAtmosphereRebuild( const SkyAtmosphereSettings & iSettings ) const;
  bool NeedsSunOrAltRebuild( const SkyAtmosphereSettings & iSettings, const Vec3 & iSunDir, float iAltKm ) const;
  bool NeedsSkyLightIblRebuild(
    const SkyAtmosphereSettings & iSettings,
    const Vec3 &                  iMoonDir,
    const Vec2 &                  iWindOffset ) const;

  static constexpr uint32_t kParamRingSize = 4u;

  Gpu::Device *       _Device       = nullptr;
  bool                _Initialized  = false;
  bool                _Active       = false;
  bool                _HasValidLuts = false;
  uint64_t            _Version      = 0u;

  // Pipelines
  Gpu::PipelineHandle _TransmittancePipe;
  Gpu::PipelineHandle _MultiScatPipe;
  Gpu::PipelineHandle _SkyViewPipe;
  Gpu::PipelineHandle _AerialPerspPipe;
  Gpu::PipelineHandle _SkyLightBakePipe;
  Gpu::PipelineHandle _CdfRowPrefixPipe;
  Gpu::PipelineHandle _CdfFinalizePipe;

  // Samplers
  Gpu::SamplerHandle  _ClampLinearSampler;
  Gpu::SamplerHandle  _EnvRepeatSampler;

  // Textures
  Gpu::TextureHandle  _TransmittanceLutTex;
  Gpu::TextureHandle  _MultiScatLutTex;
  Gpu::TextureHandle  _SkyViewLutTex;
  Gpu::TextureHandle  _AerialPerspLutTex;
  Gpu::TextureHandle  _SkyLightEnvTex;
  Gpu::TextureHandle  _SkyLightCdfTex;

  // Buffers (ring-buffered uniform/params + SkyLight/CDF compute scratch)
  Gpu::BufferHandle   _ParamsBuffers[kParamRingSize];
  Gpu::BufferHandle   _AerialCamBuffers[kParamRingSize];
  uint32_t            _ParamRingIndex = 0u;
  uint64_t            _LastParamsAddr = 0u;

  Gpu::BufferHandle   _SkyLightRgba16Buf;
  Gpu::BufferHandle   _SkyLightWeightsBuf;
  Gpu::BufferHandle   _SkyLightRowPrefixBuf;
  Gpu::BufferHandle   _SkyLightRowTotalsBuf;
  Gpu::BufferHandle   _SkyLightCdfBuf;

  // Cached dirty-tracking state
  SkyAtmosphereSettings _CachedSettings;
  Vec3                  _CachedSunDir           = Vec3(0.0f, 1.0f, 0.0f);
  Vec3                  _CachedMoonDir          = Vec3(0.0f, -1.0f, 0.0f);
  float                 _CachedAltKm            = -1.0f;
  Vec2                  _LastIblWindOffset      = Vec2(0.0f, 0.0f);
  bool                  _LastSunShaftsEnabled   = false;
  float                 _LastSunShaftIntensity  = 0.0f;
  float                 _LastSunShaftDecay      = 0.94f;
  float                 _LastSunShaftDensity    = 0.85f;
  Vec3                  _LastDominantLightDir   = Vec3(0.0f, 1.0f, 0.0f);
  Vec3                  _LastDominantLightColor = Vec3(1.0f, 1.0f, 1.0f);
};

} // namespace RTRT::Render

#endif // _RTRT_Render_SkyAtmosphere_
