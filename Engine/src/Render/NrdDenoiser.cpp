#include "RTRT/Render/NrdDenoiser.h"

namespace RTRT::Render
{

namespace
{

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
};
static_assert(sizeof(HybridDenoiserParamsGpu) == 80u, "HybridDenoiserParamsGpu layout check");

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

  Gpu::BufferDesc bufDesc;
  bufDesc._Size        = sizeof(HybridDenoiserParamsGpu);
  bufDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  bufDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _ParamsBuffers[i] = _Device->CreateBuffer(bufDesc);
    if ( !_ParamsBuffers[i].IsValid() )
    {
      Shutdown();
      return false;
    }
  }
  _ParamRingIndex = 0u;

  _Initialized = true;
  return true;
}

void NrdDenoiser::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _DenoisePipeline.IsValid() ) _Device->DestroyPipeline(_DenoisePipeline);
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      if ( _ParamsBuffers[i].IsValid() ) _Device->DestroyBuffer(_ParamsBuffers[i]);
    }
  }
  _DenoisePipeline = Gpu::PipelineHandle::Invalid();
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    _ParamsBuffers[i] = Gpu::BufferHandle::Invalid();
  _ParamRingIndex  = 0u;
  _Device          = nullptr;
  _Initialized     = false;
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

  HybridDenoiserParamsGpu params;
  params._Width               = iInputs._Width;
  params._Height              = iInputs._Height;
  params._NormalRoughTexIdx   = _Device->GetBindlessTextureIndex(iInputs._NormalRoughTexture);
  params._EmissionViewZTexIdx = _Device->GetBindlessTextureIndex(iInputs._EmissionViewZTexture);
  params._SamplerIdx          = _Device->GetBindlessSamplerIndex(iInputs._PointSampler);
  params._StepSize            = 1u;
  params._FilterShadow        = ( iInputs._DenoiseShadow && iInputs._ShadowIn.IsValid() && iInputs._ShadowOut.IsValid() ) ? 1u : 0u;
  params._FilterGiRefl        = ( iInputs._DenoiseGiRefl && iInputs._DiffuseGiIn.IsValid() && iInputs._DiffuseGiOut.IsValid() ) ? 1u : 0u;
  params._ShadowInAddr        = iInputs._ShadowIn.IsValid()        ? _Device->GetBufferDeviceAddress(iInputs._ShadowIn)        : 0u;
  params._ShadowOutAddr       = iInputs._ShadowOut.IsValid()       ? _Device->GetBufferDeviceAddress(iInputs._ShadowOut)       : 0u;
  params._DiffuseGiInAddr     = iInputs._DiffuseGiIn.IsValid()     ? _Device->GetBufferDeviceAddress(iInputs._DiffuseGiIn)     : 0u;
  params._DiffuseGiOutAddr    = iInputs._DiffuseGiOut.IsValid()    ? _Device->GetBufferDeviceAddress(iInputs._DiffuseGiOut)    : 0u;
  params._SpecularReflInAddr  = iInputs._SpecularReflIn.IsValid()  ? _Device->GetBufferDeviceAddress(iInputs._SpecularReflIn)  : 0u;
  params._SpecularReflOutAddr = iInputs._SpecularReflOut.IsValid() ? _Device->GetBufferDeviceAddress(iInputs._SpecularReflOut) : 0u;

  const uint32_t ringSlot = _ParamRingIndex;
  _ParamRingIndex = ( _ParamRingIndex + 1u ) % kParamRingSize;
  const Gpu::BufferHandle paramsBuf = _ParamsBuffers[ringSlot];

  _Device->UploadBuffer(paramsBuf, &params, sizeof(params));

  HybridDenoiserPush push;
  push._ParamsAddr = _Device->GetBufferDeviceAddress(paramsBuf);

  std::vector<Gpu::PassResourceAccess> accesses;
  accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iInputs._NormalRoughTexture,   Gpu::ResourceState::ShaderRead));
  accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iInputs._EmissionViewZTexture, Gpu::ResourceState::ShaderRead));
  if ( params._FilterShadow )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iInputs._ShadowIn,  Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iInputs._ShadowOut, Gpu::ResourceState::StorageReadWrite));
  }
  if ( params._FilterGiRefl )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iInputs._DiffuseGiIn,     Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iInputs._DiffuseGiOut,    Gpu::ResourceState::StorageReadWrite));
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iInputs._SpecularReflIn,  Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(iInputs._SpecularReflOut, Gpu::ResourceState::StorageReadWrite));
  }

  const Gpu::PipelineHandle pipe = _DenoisePipeline;
  const uint32_t gx = ( iInputs._Width  + 7u ) / 8u;
  const uint32_t gy = ( iInputs._Height + 7u ) / 8u;

  ioGraph.AddComputePass(
    "HybridRT_Denoise",
    std::move(accesses),
    [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Dispatch(gx, gy, 1u);
    });
}

} // namespace RTRT::Render
