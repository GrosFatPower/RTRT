#ifndef _RTRT_Render_OceanSimulation_
#define _RTRT_Render_OceanSimulation_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"

#include "WaterSettings.h"

#include <cstdint>
#include <string>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// OceanSimulation
// Vulkan 1.3 + Slang GPU Compute Jerry Tessendorf FFT Ocean Simulation.
// Shared between VulkanDeferredRenderer (displaced grid) and
// VulkanPathTracerRenderer (normal/foam maps on fallback quad).
// ----------------------------------------------------------------------------

struct OceanSurfaceGpuInfo
{
  bool               _Valid               = false;
  uint32_t           _DispTexIdx[2]       = { 0xFFFFFFFFu, 0xFFFFFFFFu };
  uint32_t           _NormalFoamTexIdx[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
  uint32_t           _RepeatSamplerIdx    = 0u;
  float              _PatchSize[2]        = { 64.0f, 17.28f };

  Gpu::TextureHandle _DispTex[2];
  Gpu::TextureHandle _NormalFoamTex[2];

  uint64_t           _GridUvBufAddr       = 0u;
  Gpu::BufferHandle  _GridIndexBuffer;
  uint32_t           _GridIndexCount      = 0u;
};

class OceanSimulation
{
public:

  static constexpr int kCascadeCount = 2;

  OceanSimulation() = default;
  ~OceanSimulation();

  OceanSimulation( const OceanSimulation & ) = delete;
  OceanSimulation & operator=( const OceanSimulation & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler = nullptr,
    std::string *        oError    = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  // Records spectrum init (lazy), time evolution, 2D Radix-2 IFFT, and
  // displacement/normal/Jacobian combine passes into ioGraph.
  bool RecordUpdate(
    Gpu::RenderGraph &          ioGraph,
    const RTRT::WaterSurface &  iSurface,
    bool                        iForceInit = false );

  OceanSurfaceGpuInfo GetGpuInfo() const;

private:

  struct CascadeResources
  {
    Gpu::BufferHandle  _H0Buf;
    Gpu::BufferHandle  _SpectrumDyDxBuf;
    Gpu::BufferHandle  _SpectrumDzBuf;
    Gpu::BufferHandle  _SpatialDyDxBuf;
    Gpu::BufferHandle  _SpatialDzBuf;

    Gpu::TextureHandle _DisplacementTex;
    Gpu::TextureHandle _NormalFoamTex;

    float              _PatchSize = 64.0f;
  };

  bool AllocateFftResources( int iResolution );
  void ReleaseFftResources();

  bool EnsureGridMesh( int iMeshResolution );
  void ReleaseGridMesh();

  bool NeedsSpectrumReinit( const RTRT::WaterSettings & iSettings ) const;

  Gpu::Device *       _Device       = nullptr;
  bool                _Initialized  = false;

  Gpu::PipelineHandle _SpectrumInitPipe;
  Gpu::PipelineHandle _SpectrumTimePipe;
  Gpu::PipelineHandle _FftPipe;
  Gpu::PipelineHandle _CombinePipe;

  Gpu::SamplerHandle  _RepeatLinearSampler;

  int                 _FftResolution = 0;
  int                 _Log2N         = 0;
  Gpu::BufferHandle   _TwiddleBuf;
  Gpu::BufferHandle   _FftPingBuf;
  Gpu::BufferHandle   _FftPongBuf;

  CascadeResources    _Cascades[kCascadeCount];

  // Subdivided water grid mesh (for DeferredPipeline vertex displacement)
  int                 _GridResolution = 0;
  uint32_t            _GridIndexCount = 0u;
  Gpu::BufferHandle   _GridUvBuffer;
  Gpu::BufferHandle   _GridIndexBuffer;

  // Cached spectrum & temporal state
  bool                _HasCachedSpectrum   = false;
  bool                _HasValidOutput      = false;
  float               _CachedPatchSize     = 0.0f;
  float               _CachedDetailScale   = 0.0f;
  float               _CachedWindSpeed     = 0.0f;
  float               _CachedWindDirection = 0.0f;
  float               _CachedAmplitude     = 0.0f;
  float               _CachedSmallWaveDamp = 0.0f;
  int                 _CachedSeed          = 0;
  float               _LastSimTime         = -1.0f;
  float               _LastChoppiness      = -1.0f;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_OceanSimulation_
