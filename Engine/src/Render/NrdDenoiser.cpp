#include "RTRT/Render/NrdDenoiser.h"

namespace RTRT::Render
{

namespace
{

struct alignas(16) HybridTemporalParamsGpu
{
  uint32_t _Width                 = 0u;
  uint32_t _Height                = 0u;
  uint32_t _NormalRoughTexIdx     = 0u;
  uint32_t _EmissionViewZTexIdx   = 0u;

  uint32_t _MotionTexIdx          = 0u;
  uint32_t _SamplerIdx            = 0u;
  uint32_t _ResetHistory          = 1u;
  uint32_t _Pad0                  = 0u;

  uint64_t _RawGiInAddr           = 0u;
  uint64_t _PrevGiInAddr          = 0u;
  uint64_t _CurGiOutAddr          = 0u;
  uint64_t _PrevNormalViewZInAddr = 0u;
  uint64_t _CurNormalViewZOutAddr = 0u;
  uint64_t _PrevHistoryVarInAddr  = 0u;
  uint64_t _CurHistoryVarOutAddr  = 0u;
  uint64_t _PrevMomentsInAddr     = 0u;
  uint64_t _CurMomentsOutAddr     = 0u;
  uint64_t _Pad1                  = 0u;
};
static_assert(sizeof(HybridTemporalParamsGpu) == 112u, "HybridTemporalParamsGpu layout check");

struct alignas(16) HybridDenoiserParamsGpu
{
  uint32_t _Width               = 0u;
  uint32_t _Height              = 0u;
  uint32_t _NormalRoughTexIdx   = 0u;
  uint32_t _EmissionViewZTexIdx = 0u;

  uint32_t _SamplerIdx          = 0u;
  uint32_t _StepSize            = 1u;
  uint32_t _FilterShadow        = 0u;
  uint32_t _FilterGiRefl        = 0u;

  uint64_t _ShadowInAddr        = 0u;
  uint64_t _ShadowOutAddr       = 0u;
  uint64_t _DiffuseGiInAddr     = 0u;
  uint64_t _DiffuseGiOutAddr    = 0u;
  uint64_t _SpecularReflInAddr  = 0u;
  uint64_t _SpecularReflOutAddr = 0u;
  uint64_t _HistoryVarAddr      = 0u;
  uint64_t _Pad0                = 0u;
};
static_assert(sizeof(HybridDenoiserParamsGpu) == 96u, "HybridDenoiserParamsGpu layout check");

struct HybridDenoiserPush
{
  uint64_t _ParamsAddr = 0u;
};
static_assert(sizeof(HybridDenoiserPush) == 8u, "HybridDenoiserPush layout check");

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

NrdDenoiser::~NrdDenoiser()
{
  Shutdown();
}

bool NrdDenoiser::Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler, std::string * oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "NrdDenoiser::Initialize failed: Gpu::Device not initialized.";
    return false;
  }

  Shutdown();
  _Device = &iDevice;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const auto tempRes = compiler->CompileFile(
    "Shaders/Slang/Deferred/HybridTemporal.slang",
    "CSMain",
    Gpu::ShaderStage::Compute,
    { "Shaders/Slang/Core", "Shaders/Slang/Deferred" });
  if ( !tempRes._Success )
  {
    if ( oError )
      *oError = "NrdDenoiser: HybridTemporal.slang compile failed: " + tempRes._Diagnostics;
    Shutdown();
    return false;
  }

  Gpu::ComputePipelineDesc tempDesc;
  tempDesc._Shader           = tempRes.ToShaderBlob();
  tempDesc._PushConstantSize = sizeof(HybridDenoiserPush);
  tempDesc._UseBindlessSet   = true;
  tempDesc._DebugName        = "NrdDenoiser_Temporal";
  _TemporalPipeline = _Device->CreateComputePipeline(tempDesc, oError);
  if ( !_TemporalPipeline.IsValid() )
  {
    Shutdown();
    return false;
  }

  const auto res = compiler->CompileFile(
    "Shaders/Slang/Deferred/HybridDenoiser.slang",
    "CSMain",
    Gpu::ShaderStage::Compute,
    { "Shaders/Slang/Core", "Shaders/Slang/Deferred" });
  if ( !res._Success )
  {
    if ( oError )
      *oError = "NrdDenoiser: HybridDenoiser.slang compile failed: " + res._Diagnostics;
    Shutdown();
    return false;
  }

  Gpu::ComputePipelineDesc pipeDesc;
  pipeDesc._Shader           = res.ToShaderBlob();
  pipeDesc._PushConstantSize = sizeof(HybridDenoiserPush);
  pipeDesc._UseBindlessSet   = true;
  pipeDesc._DebugName        = "NrdDenoiser_Spatial";
  _DenoisePipeline = _Device->CreateComputePipeline(pipeDesc, oError);
  if ( !_DenoisePipeline.IsValid() )
  {
    Shutdown();
    return false;
  }

  Gpu::BufferDesc tempBufDesc;
  tempBufDesc._Size        = sizeof(HybridTemporalParamsGpu);
  tempBufDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  tempBufDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;

  Gpu::BufferDesc bufDesc;
  bufDesc._Size        = sizeof(HybridDenoiserParamsGpu);
  bufDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  bufDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;

  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _TemporalParamsBuffers[i] = _Device->CreateBuffer(tempBufDesc);
    _ParamsBuffers[i]         = _Device->CreateBuffer(bufDesc);
    if ( !_TemporalParamsBuffers[i].IsValid() || !_ParamsBuffers[i].IsValid() )
    {
      Shutdown();
      return false;
    }
  }
  _TemporalRingIndex = 0u;
  _ParamRingIndex    = 0u;
  _HistoryParity     = 0u;
  _HistoryValid      = false;

  _Initialized = true;
  return true;
}

void NrdDenoiser::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _TemporalPipeline.IsValid() ) _Device->DestroyPipeline(_TemporalPipeline);
    if ( _DenoisePipeline.IsValid() )  _Device->DestroyPipeline(_DenoisePipeline);
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      if ( _TemporalParamsBuffers[i].IsValid() ) _Device->DestroyBuffer(_TemporalParamsBuffers[i]);
      if ( _ParamsBuffers[i].IsValid() )         _Device->DestroyBuffer(_ParamsBuffers[i]);
    }
    for ( uint32_t i = 0u; i < 2u; ++i )
    {
      if ( _GiHistoryBuffers[i].IsValid() )          _Device->DestroyBuffer(_GiHistoryBuffers[i]);
      if ( _NormalViewZHistoryBuffers[i].IsValid() ) _Device->DestroyBuffer(_NormalViewZHistoryBuffers[i]);
      if ( _HistoryVarBuffers[i].IsValid() )         _Device->DestroyBuffer(_HistoryVarBuffers[i]);
      if ( _MomentsHistoryBuffers[i].IsValid() )     _Device->DestroyBuffer(_MomentsHistoryBuffers[i]);
    }
    if ( _GiPingBuffer.IsValid() ) _Device->DestroyBuffer(_GiPingBuffer);
  }

  _TemporalPipeline = Gpu::PipelineHandle::Invalid();
  _DenoisePipeline  = Gpu::PipelineHandle::Invalid();
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _TemporalParamsBuffers[i] = Gpu::BufferHandle::Invalid();
    _ParamsBuffers[i]         = Gpu::BufferHandle::Invalid();
  }
  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    _GiHistoryBuffers[i]          = Gpu::BufferHandle::Invalid();
    _NormalViewZHistoryBuffers[i] = Gpu::BufferHandle::Invalid();
    _HistoryVarBuffers[i]         = Gpu::BufferHandle::Invalid();
    _MomentsHistoryBuffers[i]     = Gpu::BufferHandle::Invalid();
  }
  _GiPingBuffer      = Gpu::BufferHandle::Invalid();
  _TemporalRingIndex = 0u;
  _ParamRingIndex    = 0u;
  _HistoryWidth      = 0u;
  _HistoryHeight     = 0u;
  _HistoryParity     = 0u;
  _HistoryValid      = false;
  _Device            = nullptr;
  _Initialized       = false;
}

bool NrdDenoiser::EnsureHistoryBuffers( uint32_t iWidth, uint32_t iHeight )
{
  if ( ( _HistoryWidth == iWidth ) && ( _HistoryHeight == iHeight ) && _GiHistoryBuffers[0].IsValid() )
    return true;

  if ( _GiHistoryBuffers[0].IsValid() || _GiPingBuffer.IsValid() )
    _Device->WaitIdle();

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    if ( _GiHistoryBuffers[i].IsValid() )          _Device->DestroyBuffer(_GiHistoryBuffers[i]);
    if ( _NormalViewZHistoryBuffers[i].IsValid() ) _Device->DestroyBuffer(_NormalViewZHistoryBuffers[i]);
    if ( _HistoryVarBuffers[i].IsValid() )         _Device->DestroyBuffer(_HistoryVarBuffers[i]);
    if ( _MomentsHistoryBuffers[i].IsValid() )     _Device->DestroyBuffer(_MomentsHistoryBuffers[i]);
  }
  if ( _GiPingBuffer.IsValid() ) _Device->DestroyBuffer(_GiPingBuffer);

  const uint64_t pixels = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight);
  auto makeGpuBuf = [&]( uint64_t iBytes ) {
    Gpu::BufferDesc d;
    d._Size        = iBytes;
    d._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
    d._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    return _Device->CreateBuffer(d);
  };

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    _GiHistoryBuffers[i]          = makeGpuBuf(pixels * sizeof(float) * 4u);
    _NormalViewZHistoryBuffers[i] = makeGpuBuf(pixels * sizeof(float) * 4u);
    _HistoryVarBuffers[i]         = makeGpuBuf(pixels * sizeof(float) * 2u);
    _MomentsHistoryBuffers[i]     = makeGpuBuf(pixels * sizeof(float) * 2u);
  }
  _GiPingBuffer = makeGpuBuf(pixels * sizeof(float) * 4u);

  _HistoryWidth  = iWidth;
  _HistoryHeight = iHeight;
  _HistoryParity = 0u;
  _HistoryValid  = false;

  return _GiHistoryBuffers[0].IsValid() && _GiHistoryBuffers[1].IsValid()
      && _MomentsHistoryBuffers[0].IsValid() && _GiPingBuffer.IsValid();
}

// ----------------------------------------------------------------------------
// RecordDenoise
// ----------------------------------------------------------------------------

void NrdDenoiser::RecordDenoise( Gpu::RenderGraph & ioGraph, const NrdDenoiserInputs & iInputs )
{
  if ( !_Initialized || !_Device || ( iInputs._Width == 0u ) || ( iInputs._Height == 0u ) )
    return;
  if ( !iInputs._DenoiseShadow && !iInputs._DenoiseGiRefl )
    return;

  const uint32_t gx = ( iInputs._Width  + 7u ) / 8u;
  const uint32_t gy = ( iInputs._Height + 7u ) / 8u;

  const bool doShadow = iInputs._DenoiseShadow && iInputs._ShadowIn.IsValid() && iInputs._ShadowOut.IsValid();
  const bool doGiRefl = iInputs._DenoiseGiRefl && iInputs._DiffuseGiIn.IsValid() && iInputs._DiffuseGiOut.IsValid();

  Gpu::BufferHandle giSpatialSrc = iInputs._DiffuseGiIn;
  Gpu::BufferHandle curHistVarBuf;

  // Stage 1: SVGF Bilinear Temporal Reprojection + Luminance Moment Tracking
  const bool useTemporal = doGiRefl && iInputs._MotionTexture.IsValid() && EnsureHistoryBuffers(iInputs._Width, iInputs._Height);
  if ( useTemporal )
  {
    const uint32_t prevSlot = _HistoryParity;
    const uint32_t curSlot  = 1u - _HistoryParity;

    HybridTemporalParamsGpu tp;
    tp._Width                 = iInputs._Width;
    tp._Height                = iInputs._Height;
    tp._NormalRoughTexIdx     = _Device->GetBindlessTextureIndex(iInputs._NormalRoughTexture);
    tp._EmissionViewZTexIdx   = _Device->GetBindlessTextureIndex(iInputs._EmissionViewZTexture);
    tp._MotionTexIdx          = _Device->GetBindlessTextureIndex(iInputs._MotionTexture);
    tp._SamplerIdx            = _Device->GetBindlessSamplerIndex(iInputs._PointSampler);
    tp._ResetHistory          = ( !_HistoryValid || iInputs._ResetHistory ) ? 1u : 0u;
    tp._RawGiInAddr           = _Device->GetBufferDeviceAddress(iInputs._DiffuseGiIn);
    tp._PrevGiInAddr          = _Device->GetBufferDeviceAddress(_GiHistoryBuffers[prevSlot]);
    tp._CurGiOutAddr          = _Device->GetBufferDeviceAddress(_GiHistoryBuffers[curSlot]);
    tp._PrevNormalViewZInAddr = _Device->GetBufferDeviceAddress(_NormalViewZHistoryBuffers[prevSlot]);
    tp._CurNormalViewZOutAddr = _Device->GetBufferDeviceAddress(_NormalViewZHistoryBuffers[curSlot]);
    tp._PrevHistoryVarInAddr  = _Device->GetBufferDeviceAddress(_HistoryVarBuffers[prevSlot]);
    tp._CurHistoryVarOutAddr  = _Device->GetBufferDeviceAddress(_HistoryVarBuffers[curSlot]);
    tp._PrevMomentsInAddr     = _Device->GetBufferDeviceAddress(_MomentsHistoryBuffers[prevSlot]);
    tp._CurMomentsOutAddr     = _Device->GetBufferDeviceAddress(_MomentsHistoryBuffers[curSlot]);

    const uint32_t ringSlot = _TemporalRingIndex;
    _TemporalRingIndex = ( _TemporalRingIndex + 1u ) % kParamRingSize;
    const Gpu::BufferHandle tempParamsBuf = _TemporalParamsBuffers[ringSlot];
    _Device->UploadBuffer(tempParamsBuf, &tp, sizeof(tp));

    HybridDenoiserPush push;
    push._ParamsAddr = _Device->GetBufferDeviceAddress(tempParamsBuf);

    std::vector<Gpu::PassResourceAccess> accesses = {
      Gpu::PassResourceAccess::ReadTexture(iInputs._NormalRoughTexture,         Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(iInputs._EmissionViewZTexture,       Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(iInputs._MotionTexture,              Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(iInputs._DiffuseGiIn,                 Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(_GiHistoryBuffers[prevSlot],          Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(_NormalViewZHistoryBuffers[prevSlot], Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(_HistoryVarBuffers[prevSlot],         Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(_MomentsHistoryBuffers[prevSlot],     Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteBuffer(_GiHistoryBuffers[curSlot],          Gpu::ResourceState::StorageReadWrite),
      Gpu::PassResourceAccess::WriteBuffer(_NormalViewZHistoryBuffers[curSlot], Gpu::ResourceState::StorageReadWrite),
      Gpu::PassResourceAccess::WriteBuffer(_HistoryVarBuffers[curSlot],         Gpu::ResourceState::StorageReadWrite),
      Gpu::PassResourceAccess::WriteBuffer(_MomentsHistoryBuffers[curSlot],     Gpu::ResourceState::StorageReadWrite)
    };

    const Gpu::PipelineHandle pipe = _TemporalPipeline;
    ioGraph.AddComputePass(
      "HybridRT_Temporal",
      std::move(accesses),
      [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Dispatch(gx, gy, 1u);
      });

    giSpatialSrc   = _GiHistoryBuffers[curSlot];
    curHistVarBuf  = _HistoryVarBuffers[curSlot];
    _HistoryParity = curSlot;
    _HistoryValid  = true;
  }

  // Stage 2: 4-Pass Variance-Guided À-Trous Edge-Stopping Spatial Filter
  // When Diffuse GI + ping buffer are active (4 passes, ending in DiffuseGiOut):
  //   Pass 0 (step=1): Shadow + SpecularRefl + DiffuseGI (giSpatialSrc -> GiPing)
  //   Pass 1 (step=2): DiffuseGI only (GiPing -> DiffuseGiOut)
  //   Pass 2 (step=4): DiffuseGI only (DiffuseGiOut -> GiPing)
  //   Pass 3 (step=8): DiffuseGI only (GiPing -> DiffuseGiOut)
  auto recordSpatialPass = [&](
    const char *      iName,
    uint32_t          iStepSize,
    bool              iFilterShadow,
    uint32_t          iFilterGiReflMask,
    Gpu::BufferHandle iGiIn,
    Gpu::BufferHandle iGiOut )
  {
    HybridDenoiserParamsGpu params;
    params._Width               = iInputs._Width;
    params._Height              = iInputs._Height;
    params._NormalRoughTexIdx   = _Device->GetBindlessTextureIndex(iInputs._NormalRoughTexture);
    params._EmissionViewZTexIdx = _Device->GetBindlessTextureIndex(iInputs._EmissionViewZTexture);
    params._SamplerIdx          = _Device->GetBindlessSamplerIndex(iInputs._PointSampler);
    params._StepSize            = iStepSize;
    params._FilterShadow        = iFilterShadow ? 1u : 0u;
    params._FilterGiRefl        = iFilterGiReflMask;
    params._ShadowInAddr        = iInputs._ShadowIn.IsValid()        ? _Device->GetBufferDeviceAddress(iInputs._ShadowIn)        : 0u;
    params._ShadowOutAddr       = iInputs._ShadowOut.IsValid()       ? _Device->GetBufferDeviceAddress(iInputs._ShadowOut)       : 0u;
    params._DiffuseGiInAddr     = iGiIn.IsValid()                    ? _Device->GetBufferDeviceAddress(iGiIn)                    : 0u;
    params._DiffuseGiOutAddr    = iGiOut.IsValid()                   ? _Device->GetBufferDeviceAddress(iGiOut)                   : 0u;
    params._SpecularReflInAddr  = iInputs._SpecularReflIn.IsValid()  ? _Device->GetBufferDeviceAddress(iInputs._SpecularReflIn)  : 0u;
    params._SpecularReflOutAddr = iInputs._SpecularReflOut.IsValid() ? _Device->GetBufferDeviceAddress(iInputs._SpecularReflOut) : 0u;
    params._HistoryVarAddr      = curHistVarBuf.IsValid()            ? _Device->GetBufferDeviceAddress(curHistVarBuf)            : 0u;

    const uint32_t ringSlot = _ParamRingIndex;
    _ParamRingIndex = ( _ParamRingIndex + 1u ) % kParamRingSize;
    const Gpu::BufferHandle paramsBuf = _ParamsBuffers[ringSlot];
    _Device->UploadBuffer(paramsBuf, &params, sizeof(params));

    HybridDenoiserPush push;
    push._ParamsAddr = _Device->GetBufferDeviceAddress(paramsBuf);

    std::vector<Gpu::PassResourceAccess> accesses;
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iInputs._NormalRoughTexture,   Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iInputs._EmissionViewZTexture, Gpu::ResourceState::ShaderRead));
    if ( iFilterShadow )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iInputs._ShadowIn,  Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iInputs._ShadowOut, Gpu::ResourceState::StorageReadWrite));
    }
    if ( ( iFilterGiReflMask & 1u ) != 0u )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iGiIn,  Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iGiOut, Gpu::ResourceState::StorageReadWrite));
      if ( curHistVarBuf.IsValid() )
        accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(curHistVarBuf, Gpu::ResourceState::ShaderRead));
    }
    if ( ( iFilterGiReflMask & 2u ) != 0u )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iInputs._SpecularReflIn,  Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iInputs._SpecularReflOut, Gpu::ResourceState::StorageReadWrite));
    }

    const Gpu::PipelineHandle pipe = _DenoisePipeline;
    ioGraph.AddComputePass(
      iName,
      std::move(accesses),
      [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Dispatch(gx, gy, 1u);
      });
  };

  const uint32_t pass0GiReflMask = doGiRefl
    ? ( 1u | ( ( iInputs._SpecularReflIn.IsValid() && iInputs._SpecularReflOut.IsValid() ) ? 2u : 0u ) )
    : 0u;

  if ( doGiRefl && _GiPingBuffer.IsValid() )
  {
    recordSpatialPass("HybridRT_Denoise",         1u, doShadow, pass0GiReflMask, giSpatialSrc,          _GiPingBuffer);
    recordSpatialPass("HybridRT_Denoise_ATrous2", 2u, false,    1u,              _GiPingBuffer,         iInputs._DiffuseGiOut);
    recordSpatialPass("HybridRT_Denoise_ATrous4", 4u, false,    1u,              iInputs._DiffuseGiOut, _GiPingBuffer);
    recordSpatialPass("HybridRT_Denoise_ATrous8", 8u, false,    1u,              _GiPingBuffer,         iInputs._DiffuseGiOut);
  }
  else
  {
    recordSpatialPass("HybridRT_Denoise", 1u, doShadow, pass0GiReflMask, giSpatialSrc, iInputs._DiffuseGiOut);
  }
}

} // namespace RTRT::Render
