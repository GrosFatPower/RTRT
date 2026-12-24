#ifndef _RTRT_Render_NrdDenoiser_
#define _RTRT_Render_NrdDenoiser_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"

#include <cstdint>
#include <string>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// NrdDenoiserInputs
// Follows NVIDIA NRD SIGMA (shadows) / REBLUR (diffuse GI + specular) contract.
// ----------------------------------------------------------------------------

struct NrdDenoiserInputs
{
  uint32_t           _Width               = 0u;
  uint32_t           _Height              = 0u;
  Gpu::TextureHandle _NormalRoughTexture;
  Gpu::TextureHandle _EmissionViewZTexture;
  Gpu::TextureHandle _MotionTexture;
  Gpu::SamplerHandle _PointSampler;

  Gpu::BufferHandle  _ShadowIn;
  Gpu::BufferHandle  _ShadowOut;
  Gpu::BufferHandle  _DiffuseGiIn;
  Gpu::BufferHandle  _DiffuseGiOut;
  Gpu::BufferHandle  _SpecularReflIn;
  Gpu::BufferHandle  _SpecularReflOut;

  bool               _DenoiseShadow       = false;
  bool               _DenoiseGiRefl       = false;
};

// ----------------------------------------------------------------------------
// NrdDenoiser
// Real-time Hybrid RT denoiser pass on RenderGraph (edge-stopping bilateral
// compute pass matching the NRD input/output contract).
// ----------------------------------------------------------------------------

class NrdDenoiser
{
public:

  NrdDenoiser() = default;
  ~NrdDenoiser();

  NrdDenoiser( const NrdDenoiser & ) = delete;
  NrdDenoiser & operator=( const NrdDenoiser & ) = delete;

  bool Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler = nullptr, std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void RecordDenoise( Gpu::RenderGraph & ioGraph, const NrdDenoiserInputs & iInputs );

private:

  static constexpr uint32_t kParamRingSize = 4u;

  Gpu::Device *       _Device      = nullptr;
  bool                _Initialized = false;
  Gpu::PipelineHandle _DenoisePipeline;
  Gpu::BufferHandle   _ParamsBuffers[kParamRingSize];
  uint32_t            _ParamRingIndex = 0u;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_NrdDenoiser_
