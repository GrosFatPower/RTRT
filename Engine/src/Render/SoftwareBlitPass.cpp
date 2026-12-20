#include "RTRT/Render/SoftwareBlitPass.h"

#include <chrono>
#include <cstring>

namespace RTRT::Render
{

namespace
{

struct BlitPushParams
{
  uint32_t _TextureIdx  = 0u;
  uint32_t _SamplerIdx  = 0u;
  uint32_t _FlipY       = 0u;
  uint32_t _PostProcess = 0u;
  float    _Exposure    = 1.0f;
  uint32_t _Pad0        = 0u;
  uint32_t _Pad1        = 0u;
  uint32_t _Pad2        = 0u;
};
static_assert(sizeof(BlitPushParams) == 32u, "BlitPushParams layout check");

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

SoftwareBlitPass::SoftwareBlitPass( Gpu::Device * iDevice, Gpu::SlangCompiler * iCompiler )
  : _Device(iDevice)
  , _Compiler(iCompiler)
{
}

SoftwareBlitPass::~SoftwareBlitPass()
{
  Shutdown();
}

bool SoftwareBlitPass::InitializeVulkan(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  Gpu::Format          iTargetFormat,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "SoftwareBlitPass::InitializeVulkan failed: Gpu::Device not initialized.";
    return false;
  }

  Shutdown();
  _Device       = &iDevice;
  _Compiler     = iCompiler;
  _TargetFormat = iTargetFormat;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = _Compiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/PostProcess" };
  const auto vs = compiler->CompileFile("Shaders/Slang/PostProcess/FullscreenBlit.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
  const auto fs = compiler->CompileFile("Shaders/Slang/PostProcess/FullscreenBlit.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
  if ( !vs._Success || !fs._Success )
  {
    if ( oError )
      *oError = "SoftwareBlitPass: FullscreenBlit.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
    Shutdown();
    return false;
  }

  Gpu::GraphicsPipelineDesc pipeDesc;
  pipeDesc._VertexSpirv      = vs._Spirv;
  pipeDesc._FragmentSpirv    = fs._Spirv;
  pipeDesc._ColorFormats     = { _TargetFormat };
  pipeDesc._CullMode         = Gpu::CullMode::None;
  pipeDesc._DepthTestEnable  = false;
  pipeDesc._DepthWriteEnable = false;
  pipeDesc._PushConstantSize = sizeof(BlitPushParams);
  pipeDesc._UseBindlessSet   = true;
  pipeDesc._DebugName        = "SoftwareBlitPass";

  _BlitPipeline = _Device->CreateGraphicsPipeline(pipeDesc, oError);
  if ( !_BlitPipeline.IsValid() )
  {
    Shutdown();
    return false;
  }

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Linear;
  sampDesc._MagFilter = Gpu::FilterMode::Linear;
  sampDesc._MipFilter = Gpu::FilterMode::Nearest;
  sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
  _LinearSampler = _Device->CreateSampler(sampDesc);

  if ( !_LinearSampler.IsValid() )
  {
    Shutdown();
    return false;
  }

  _Initialized = true;
  return true;
}

int SoftwareBlitPass::Initialize( int iRenderWidth, int iRenderHeight )
{
  if ( !_Initialized && _Device )
  {
    if ( !InitializeVulkan(*_Device, _Compiler, _TargetFormat) )
      return 1;
  }
  if ( ( iRenderWidth > 0 ) && ( iRenderHeight > 0 ) )
    return EnsureUploadResources(static_cast<uint32_t>(iRenderWidth), static_cast<uint32_t>(iRenderHeight)) ? 0 : 1;
  return 0;
}

void SoftwareBlitPass::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _StagingBuffers[0].IsValid() || _StagingBuffers[1].IsValid() || _ColorTexture.IsValid() )
    _Device->WaitIdle();

  for ( int i = 0; i < 2; ++i )
    {
      if ( _StagingBuffers[i].IsValid() )
        _Device->DestroyBuffer(_StagingBuffers[i]);
    }
    if ( _ColorTexture.IsValid() )  _Device->DestroyTexture(_ColorTexture);
    if ( _LinearSampler.IsValid() ) _Device->DestroySampler(_LinearSampler);
    if ( _BlitPipeline.IsValid() )  _Device->DestroyPipeline(_BlitPipeline);
  }

  _StagingBuffers[0] = Gpu::BufferHandle::Invalid();
  _StagingBuffers[1] = Gpu::BufferHandle::Invalid();
  _ColorTexture      = Gpu::TextureHandle::Invalid();
  _LinearSampler     = Gpu::SamplerHandle::Invalid();
  _BlitPipeline      = Gpu::PipelineHandle::Invalid();
  _Width             = 0u;
  _Height            = 0u;
  _StagingIndex      = 0u;
  _Initialized       = false;
}

int SoftwareBlitPass::Resize( int iRenderWidth, int iRenderHeight )
{
  if ( ( iRenderWidth <= 0 ) || ( iRenderHeight <= 0 ) )
    return 0;
  return EnsureUploadResources(static_cast<uint32_t>(iRenderWidth), static_cast<uint32_t>(iRenderHeight)) ? 0 : 1;
}

// ----------------------------------------------------------------------------
// Double-Buffered Staging Upload & Fullscreen Blit
// ----------------------------------------------------------------------------

bool SoftwareBlitPass::EnsureUploadResources( uint32_t iWidth, uint32_t iHeight )
{
  if ( !_Device || !_Device->IsInitialized() || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  if ( ( _Width == iWidth ) && ( _Height == iHeight ) && _ColorTexture.IsValid() )
    return true;

  if ( _StagingBuffers[0].IsValid() || _StagingBuffers[1].IsValid() || _ColorTexture.IsValid() )
    _Device->WaitIdle();

  for ( int i = 0; i < 2; ++i )
  {
    if ( _StagingBuffers[i].IsValid() )
    {
      _Device->DestroyBuffer(_StagingBuffers[i]);
      _StagingBuffers[i] = Gpu::BufferHandle::Invalid();
    }
  }
  if ( _ColorTexture.IsValid() )
  {
    _Device->DestroyTexture(_ColorTexture);
    _ColorTexture = Gpu::TextureHandle::Invalid();
  }

  const uint64_t byteSize = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight) * 4u;
  if ( _StagingBuffers[0].IsValid() || _StagingBuffers[1].IsValid() || _ColorTexture.IsValid() )
    _Device->WaitIdle();

  for ( int i = 0; i < 2; ++i )
  {
    Gpu::BufferDesc stagingDesc;
    stagingDesc._Size        = byteSize;
    stagingDesc._Usage       = Gpu::BufferUsage::TransferSrc;
    stagingDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    _StagingBuffers[i] = _Device->CreateBuffer(stagingDesc);
    if ( !_StagingBuffers[i].IsValid() )
      return false;
  }

  Gpu::TextureDesc texDesc;
  texDesc._Width     = iWidth;
  texDesc._Height    = iHeight;
  texDesc._Format    = Gpu::Format::RGBA8Unorm;
  texDesc._Usage     = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst;
  texDesc._DebugName = "SoftwareRasterizerColor";
  _ColorTexture = _Device->CreateTexture(texDesc);
  if ( !_ColorTexture.IsValid() )
    return false;

  _Width  = iWidth;
  _Height = iHeight;
  return true;
}

int SoftwareBlitPass::UploadColorBuffer( const RGBA8 * iPixels, int iWidth, int iHeight, bool iEnablePBO )
{
  (void)iEnablePBO;
  if ( !_Initialized || !_Device || !iPixels || ( iWidth <= 0 ) || ( iHeight <= 0 ) )
    return 1;

  const auto t0 = std::chrono::steady_clock::now();

  const uint32_t w = static_cast<uint32_t>(iWidth);
  const uint32_t h = static_cast<uint32_t>(iHeight);
  if ( !EnsureUploadResources(w, h) )
    return 1;

  const size_t byteSize = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
  Gpu::BufferHandle staging = _StagingBuffers[_StagingIndex];
  _StagingIndex = 1u - _StagingIndex;

  if ( !_Device->UploadBuffer(staging, iPixels, byteSize, 0u) )
    return 1;

  const bool ok = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    ioCmd.Barrier(_ColorTexture, Gpu::ResourceState::Undefined, Gpu::ResourceState::TransferDst);
    ioCmd.CopyBufferToTexture(staging, _ColorTexture, 0u);
    ioCmd.Barrier(_ColorTexture, Gpu::ResourceState::TransferDst, Gpu::ResourceState::ShaderRead);
  });

  const auto t1 = std::chrono::steady_clock::now();
  _LastUploadSec = std::chrono::duration<double>(t1 - t0).count();
  return ok ? 0 : 1;
}

int SoftwareBlitPass::PresentToTexture( int iRenderWidth, int iRenderHeight )
{
  (void)iRenderWidth;
  (void)iRenderHeight;
  return 0;
}

int SoftwareBlitPass::PresentToScreen( const RenderSettings & iSettings )
{
  (void)iSettings;
  return 0;
}

int SoftwareBlitPass::RenderToFile(
  const std::filesystem::path & iFilePath,
  const RGBA8 *                 iPixels,
  int                           iRenderWidth,
  int                           iRenderHeight,
  const RenderSettings &        iSettings )
{
  NullSoftwarePresenter fallback;
  return fallback.RenderToFile(iFilePath, iPixels, iRenderWidth, iRenderHeight, iSettings);
}

void SoftwareBlitPass::UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec )
{
  oCopyToRenderTargetSec = _LastUploadSec;
  oCompositeScreenSec    = _LastBlitSec;
}

void SoftwareBlitPass::RecordBlit(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iDstTarget,
  uint32_t           iDstWidth,
  uint32_t           iDstHeight,
  bool               iFlipY,
  float              iExposure,
  bool               iApplyPostProcess,
  bool               iToneMapping )
{
  if ( !_Initialized || !_Device || !_ColorTexture.IsValid() || !iDstTarget.IsValid() )
    return;

  const Gpu::PipelineHandle pipe = _BlitPipeline;
  BlitPushParams push;
  push._TextureIdx  = _Device->GetBindlessTextureIndex(_ColorTexture);
  push._SamplerIdx  = _Device->GetBindlessSamplerIndex(_LinearSampler);
  push._FlipY       = iFlipY ? 1u : 0u;
  push._PostProcess = iApplyPostProcess ? ( iToneMapping ? 2u : 1u ) : 0u;
  push._Exposure    = iExposure;

  ioGraph.AddGraphicsPass(
    "SoftwareBlit",
    {
      Gpu::PassResourceAccess::ReadTexture(_ColorTexture, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(iDstTarget,   Gpu::ResourceState::ColorAttachment)
    },
    [pipe, push, iDstTarget, iDstWidth, iDstHeight]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment att;
      att._Texture = iDstTarget;
      att._LoadOp  = Gpu::LoadOp::DontCare;

      ioCmd.BeginRendering(iDstWidth, iDstHeight, { att });
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iDstWidth), static_cast<float>(iDstHeight));
      ioCmd.SetScissor(0, 0, iDstWidth, iDstHeight);
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Draw(3u);
      ioCmd.EndRendering();
    });
}

void SoftwareBlitPass::RecordUploadAndBlit(
  Gpu::RenderGraph & ioGraph,
  const RGBA8 *      iPixels,
  uint32_t           iSrcWidth,
  uint32_t           iSrcHeight,
  Gpu::TextureHandle iDstTarget,
  uint32_t           iDstWidth,
  uint32_t           iDstHeight,
  bool               iFlipY,
  float              iExposure,
  bool               iApplyPostProcess,
  bool               iToneMapping )
{
  if ( !_Initialized || !_Device || !iPixels || ( iSrcWidth == 0u ) || ( iSrcHeight == 0u ) || !iDstTarget.IsValid() )
    return;

  const auto t0 = std::chrono::steady_clock::now();

  if ( !EnsureUploadResources(iSrcWidth, iSrcHeight) )
    return;

  const size_t byteSize = static_cast<size_t>(iSrcWidth) * static_cast<size_t>(iSrcHeight) * 4u;
  const Gpu::BufferHandle staging = _StagingBuffers[_StagingIndex];
  _StagingIndex = 1u - _StagingIndex;

  if ( !_Device->UploadBuffer(staging, iPixels, byteSize, 0u) )
    return;

  const Gpu::TextureHandle colorTex = _ColorTexture;
  ioGraph.ImportTexture("SoftwareColorTexture", colorTex, Gpu::ResourceState::Undefined);
  ioGraph.AddTransferPass(
    "SoftwareUpload",
    {
      Gpu::PassResourceAccess::ReadBuffer(staging,   Gpu::ResourceState::TransferSrc),
      Gpu::PassResourceAccess::WriteTexture(colorTex, Gpu::ResourceState::TransferDst)
    },
    [staging, colorTex]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyBufferToTexture(staging, colorTex, 0u);
    });

  const auto t1 = std::chrono::steady_clock::now();
  _LastUploadSec = std::chrono::duration<double>(t1 - t0).count();

  RecordBlit(ioGraph, iDstTarget, iDstWidth, iDstHeight, iFlipY, iExposure, iApplyPostProcess, iToneMapping);
}

} // namespace RTRT::Render
