#ifndef _RTRT_Render_SoftwareBlitPass_
#define _RTRT_Render_SoftwareBlitPass_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/ISoftwarePresenter.h"

#include <cstdint>
#include <string>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// SoftwareBlitPass
// Vulkan 1.3 presenter for CPU SoftwareRasterizer: double-buffered staging
// upload + fullscreen bindless blit via Shaders/Slang/PostProcess/FullscreenBlit.slang.
// ----------------------------------------------------------------------------

class SoftwareBlitPass final : public ISoftwarePresenter
{
public:

  explicit SoftwareBlitPass( Gpu::Device * iDevice = nullptr, Gpu::SlangCompiler * iCompiler = nullptr );
  ~SoftwareBlitPass() override;

  bool InitializeVulkan(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler = nullptr,
    Gpu::Format          iTargetFormat = Gpu::Format::RGBA8Unorm,
    std::string *        oError = nullptr );

  // ISoftwarePresenter interface
  int  Initialize( int iRenderWidth, int iRenderHeight ) override;
  void Shutdown() override;
  int  Resize( int iRenderWidth, int iRenderHeight ) override;

  int UploadColorBuffer( const RGBA8 * iPixels, int iWidth, int iHeight, bool iEnablePBO ) override;
  int PresentToTexture( int iRenderWidth, int iRenderHeight ) override;
  int PresentToScreen( const RenderSettings & iSettings ) override;
  int RenderToFile( const std::filesystem::path & iFilePath,
                    const RGBA8 * iPixels,
                    int iRenderWidth,
                    int iRenderHeight,
                    const RenderSettings & iSettings ) override;
  void UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec ) override;

  // Explicit Vulkan RenderGraph blit into a target texture (swapchain or offscreen)
  void RecordBlit(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iDstTarget,
    uint32_t           iDstWidth,
    uint32_t           iDstHeight,
    bool               iFlipY            = false,
    float              iExposure         = 1.0f,
    bool               iApplyPostProcess = false,
    bool               iToneMapping      = false );

  // Asynchronous RenderGraph staging upload + blit (avoids per-frame ExecuteImmediate CPU-GPU stall)
  void RecordUploadAndBlit(
    Gpu::RenderGraph & ioGraph,
    const RGBA8 *      iPixels,
    uint32_t           iSrcWidth,
    uint32_t           iSrcHeight,
    Gpu::TextureHandle iDstTarget,
    uint32_t           iDstWidth,
    uint32_t           iDstHeight,
    bool               iFlipY            = false,
    float              iExposure         = 1.0f,
    bool               iApplyPostProcess = false,
    bool               iToneMapping      = false );

  Gpu::TextureHandle GetUploadedTexture() const { return _ColorTexture; }
  bool IsInitialized() const { return _Initialized; }

private:

  bool EnsureUploadResources( uint32_t iWidth, uint32_t iHeight );

  Gpu::Device *        _Device         = nullptr;
  Gpu::SlangCompiler * _Compiler       = nullptr;
  Gpu::Format          _TargetFormat   = Gpu::Format::RGBA8Unorm;
  bool                 _Initialized    = false;

  uint32_t             _Width          = 0u;
  uint32_t             _Height         = 0u;
  uint32_t             _StagingIndex   = 0u;

  Gpu::BufferHandle    _StagingBuffers[2];
  Gpu::TextureHandle   _ColorTexture;
  Gpu::SamplerHandle   _LinearSampler;
  Gpu::PipelineHandle  _BlitPipeline;

  double               _LastUploadSec  = 0.0;
  double               _LastBlitSec    = 0.0;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_SoftwareBlitPass_
