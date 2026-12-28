#include "RTRT/Render/PathTracerPipeline.h"

#include <algorithm>
#include <cmath>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GPU Parameter Layout (matches Shaders/Slang/PathTracer/PathTraceCompute.slang)
// ----------------------------------------------------------------------------

namespace
{

struct alignas(16) PathTracerParamsGpu
{
  float    _CameraPos[3]       = { 0.0f, 0.0f, 3.0f };
  float    _TanHalfFovY        = 0.57735f;

  float    _CameraForward[3]   = { 0.0f, 0.0f, -1.0f };
  float    _Aspect             = 1.0f;

  float    _CameraRight[3]     = { 1.0f, 0.0f, 0.0f };
  uint32_t _Width              = 0u;

  float    _CameraUp[3]        = { 0.0f, 1.0f, 0.0f };
  uint32_t _Height             = 0u;

  float    _BackgroundColor[3] = { 0.05f, 0.08f, 0.14f };
  uint32_t _FrameIndex         = 0u;

  uint32_t _MaxBounces         = 4u;
  uint32_t _SamplesPerFrame    = 1u;
  uint32_t _LightCount         = 0u;
  uint32_t _DefaultSamplerIdx  = 0u;

  uint64_t _VerticesAddr       = 0u;
  uint64_t _IndicesAddr        = 0u;
  uint64_t _InstancesAddr      = 0u;
  uint64_t _MaterialsAddr      = 0u;
  uint64_t _LightsAddr         = 0u;
  uint64_t _BvhAddr            = 0u;

  uint64_t _AccumRadianceAddr  = 0u;
  uint64_t _AlbedoAovAddr      = 0u;
  uint64_t _NormalAovAddr      = 0u;
  uint32_t _EnvMapTexIdx       = 0xFFFFFFFFu;
  float    _SkyRotationRad     = 0.0f;
  uint32_t _Orthographic       = 0u;
  float    _OrthoHeight        = 10.0f;
  uint32_t _EnvMapCdfTexIdx    = 0xFFFFFFFFu;
  uint32_t _ShowLights         = 0u;

  float    _PrevCameraPos[3]     = { 0.0f, 0.0f, 3.0f };
  float    _PrevTanHalfFovY      = 0.57735f;

  float    _PrevCameraForward[3] = { 0.0f, 0.0f, -1.0f };
  float    _PrevAspect           = 1.0f;

  float    _PrevCameraRight[3]   = { 1.0f, 0.0f, 0.0f };
  uint32_t _PrevOrthographic     = 0u;

  float    _PrevCameraUp[3]      = { 0.0f, 1.0f, 0.0f };
  float    _PrevOrthoHeight      = 10.0f;

  uint64_t _PrevAccumRadianceAddr = 0u;
  uint64_t _PrevNormalAovAddr     = 0u;
  uint64_t _PrevWorldPosAovAddr   = 0u;
  uint64_t _WorldPosAovAddr       = 0u;

  uint32_t _TemporalReprojection  = 0u;
  uint32_t _TemporalMaxHistory    = 8u;
  uint32_t _HasValidHistory       = 0u;
  uint32_t _SceneStatic           = 0u;

  uint32_t _RngFrameIndex         = 0u;
  uint32_t _DlssActive            = 0u;
  float    _DlssJitterX           = 0.0f;
  float    _DlssJitterY           = 0.0f;

  uint64_t _DlssGuide0Addr        = 0u;
  uint64_t _DlssGuide1Addr        = 0u;

  float    _CameraNear            = 0.05f;
  float    _CameraFar             = 500.0f;
  uint64_t _SkyParamsAddr         = 0u;

  uint32_t _OceanHasWater         = 0u;
  uint32_t _OceanNormFoamTexIdx0  = 0xFFFFFFFFu;
  uint32_t _OceanNormFoamTexIdx1  = 0xFFFFFFFFu;
  uint32_t _OceanRepeatSamplerIdx = 0u;

  float    _OceanPatchSize0       = 64.0f;
  float    _OceanPatchSize1       = 17.28f;
  float    _OceanTime             = 0.0f;
  float    _OceanRoughness        = 0.06f;

  float    _OceanShallowColor[3]  = { 0.14f, 0.48f, 0.52f };
  float    _OceanIOR              = 1.333f;

  float    _OceanDeepColor[3]     = { 0.02f, 0.10f, 0.18f };
  float    _OceanFoamThreshold    = 0.25f;

  float    _OceanAbsorption[3]    = { 0.45f, 0.12f, 0.08f };
  float    _OceanFoamShoreDepth   = 1.20f;

  float    _OceanDepthFade        = 1.50f;
  float    _OceanPad0             = 0.0f;
  float    _OceanPad1             = 0.0f;
  float    _OceanPad2             = 0.0f;
};
static_assert(sizeof(PathTracerParamsGpu) == 448u, "PathTracerParamsGpu layout check");

struct PackDlssPush
{
  uint64_t _RadianceBufAddr       = 0u;
  uint64_t _NormalRoughBufAddr    = 0u;
  uint64_t _MotionDepthHitBufAddr = 0u;
  uint64_t _DiffAlbedoBufAddr     = 0u;
  uint64_t _SpecAlbedoBufAddr     = 0u;
  uint32_t _Width                 = 0u;
  uint32_t _Height                = 0u;
};
static_assert(sizeof(PackDlssPush) == 48u, "PackDlssPush layout check");

struct PresentTexturePush
{
  uint32_t _HdrTexIdx   = 0u;
  uint32_t _SamplerIdx  = 0u;
  float    _Exposure    = 1.0f;
  uint32_t _ToneMapping = 1u;
};
static_assert(sizeof(PresentTexturePush) == 16u, "PresentTexturePush layout check");

bool CameraDataEquals( const PathTracerCameraData & iA, const PathTracerCameraData & iB )
{
  return ( glm::length(iA._CameraPos     - iB._CameraPos)     <= 1e-5f )
      && ( glm::length(iA._CameraForward - iB._CameraForward) <= 1e-5f )
      && ( glm::length(iA._CameraRight   - iB._CameraRight)   <= 1e-5f )
      && ( glm::length(iA._CameraUp      - iB._CameraUp)      <= 1e-5f )
      && ( std::abs(iA._FovYDegrees      - iB._FovYDegrees)   <= 1e-4f )
      && ( iA._Orthographic == iB._Orthographic )
      && ( !iA._Orthographic || ( std::abs(iA._OrthoHeight - iB._OrthoHeight) <= 1e-4f ) );
}

struct PathTracerPush
{
  uint64_t _ParamsAddr = 0u;
};
static_assert(sizeof(PathTracerPush) == 8u, "PathTracerPush layout check");

struct PresentAccumPush
{
  uint64_t _RadianceAddr = 0u;
  uint32_t _Width        = 0u;
  uint32_t _Height       = 0u;
  float    _Exposure     = 1.0f;
  uint32_t _ToneMapping  = 1u;
};
static_assert(sizeof(PresentAccumPush) == 24u, "PresentAccumPush layout check");

struct DenoisePush
{
  uint64_t _SrcRadianceAddr = 0u;
  uint64_t _DstRadianceAddr = 0u;
  uint64_t _AlbedoAovAddr   = 0u;
  uint64_t _NormalAovAddr   = 0u;
  uint32_t _Width           = 0u;
  uint32_t _Height          = 0u;
  uint32_t _Method          = 2u;
  int32_t  _StepSize        = 1;
  float    _Param0          = 0.9f;
  float    _Param1          = 0.3f;
  float    _Param2          = 0.6f;
  uint32_t _Reserved        = 0u;
};
static_assert(sizeof(DenoisePush) == 64u, "DenoisePush layout check");

float ToneMapAcesChannel( float iX )
{
  const float a = 2.51f;
  const float b = 0.03f;
  const float c = 2.43f;
  const float d = 0.59f;
  const float e = 0.14f;
  return std::clamp((iX * (a * iX + b)) / (iX * (c * iX + d) + e), 0.0f, 1.0f);
}

uint8_t LinearToSrgbU8( float iLinear )
{
  const float c = std::max(0.0f, iLinear);
  const float s = ( c <= 0.0031308f ) ? ( c * 12.92f ) : ( 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f );
  return static_cast<uint8_t>(std::clamp(s, 0.0f, 1.0f) * 255.0f + 0.5f);
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

PathTracerPipeline::~PathTracerPipeline()
{
  Shutdown();
}

bool PathTracerPipeline::Initialize(
  Gpu::Device &                iDevice,
  Gpu::SlangCompiler *         iCompiler,
  std::string *                oError,
  Gpu::Format                  iPresentFormat,
  const InitProgressCallback & iProgress )
{
  auto report = [&]( float iPct, const char * iMsg ) {
    if ( iProgress )
      iProgress(iPct, iMsg);
  };

  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "PathTracerPipeline::Initialize failed: Gpu::Device not initialized.";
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

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/PathTracer", "Shaders/Slang/Sky" };

  // 1. Always compile permanent ComputeBvhTracer variant
  report(0.0f, "Compiling path tracer shaders (Compute BVH)...");
  {
    const auto compRes = compiler->CompileFile(
      "Shaders/Slang/PathTracer/PathTraceCompute.slang",
      "CSMain",
      Gpu::ShaderStage::Compute,
      searchPaths,
      { { "USE_HW_RAY_QUERY", "0" } });
    if ( !compRes._Success )
    {
      if ( oError )
        *oError = "PathTracerPipeline: ComputeBvh compile failed: " + compRes._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::ComputePipelineDesc desc;
    desc._Shader           = compRes.ToShaderBlob();
    desc._PushConstantSize = sizeof(PathTracerPush);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "PathTracer_ComputeBVH";
    _ComputePipeline = _Device->CreateComputePipeline(desc, oError);
    if ( !_ComputePipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 2. Compile HwRayQueryTracer variant when GPU supports VK_KHR_ray_query
  if ( _Device->GetFeatures()._HasHardwareRayQuery )
  {
    report(0.28f, "Compiling path tracer shaders (Hardware RT)...");
    const auto hwRes = compiler->CompileFile(
      "Shaders/Slang/PathTracer/PathTraceCompute.slang",
      "CSMain",
      Gpu::ShaderStage::Compute,
      searchPaths,
      { { "USE_HW_RAY_QUERY", "1" } });
    if ( !hwRes._Success )
    {
      if ( oError )
        *oError = "PathTracerPipeline: HwRayQuery compile failed: " + hwRes._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::ComputePipelineDesc desc;
    desc._Shader           = hwRes.ToShaderBlob();
    desc._PushConstantSize = sizeof(PathTracerPush);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "PathTracer_HwRayQuery";
    _HwPipeline = _Device->CreateComputePipeline(desc, oError);
    if ( !_HwPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 3. Real-time GPU Denoiser pipeline (DenoiseCompute.slang)
  report(0.55f, "Compiling path tracer denoiser...");
  {
    const auto denoiseRes = compiler->CompileFile(
      "Shaders/Slang/PathTracer/DenoiseCompute.slang",
      "CSMain",
      Gpu::ShaderStage::Compute,
      searchPaths);
    if ( !denoiseRes._Success )
    {
      if ( oError )
        *oError = "PathTracerPipeline: DenoiseCompute.slang compile failed: " + denoiseRes._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::ComputePipelineDesc desc;
    desc._Shader           = denoiseRes.ToShaderBlob();
    desc._PushConstantSize = sizeof(DenoisePush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "PathTracer_Denoise";
    _DenoisePipeline = _Device->CreateComputePipeline(desc, oError);
    if ( !_DenoisePipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 4. Fullscreen GPU presentation pipeline (PresentAccum.slang)
  report(0.72f, "Compiling path tracer presentation...");
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/PathTracer/PresentAccum.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/PathTracer/PresentAccum.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "PathTracerPipeline: PresentAccum.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { iPresentFormat };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(PresentAccumPush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "PathTracer_Present";
    _PresentPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_PresentPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 5. Optional DLSS AOV Pack + Texture Present pipelines (compiled only when GPU supports DLSS)
  if ( _Device->GetFeatures()._HasDlssSr || _Device->GetFeatures()._HasDlssRr )
  {
    report(0.85f, "Compiling DLSS guide shaders...");
    const auto packVs = compiler->CompileFile("Shaders/Slang/PathTracer/PackDlssGuides.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto packFs = compiler->CompileFile("Shaders/Slang/PathTracer/PackDlssGuides.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( packVs._Success && packFs._Success )
    {
      Gpu::GraphicsPipelineDesc desc;
      desc._VertexShader     = packVs.ToShaderBlob();
      desc._FragmentShader   = packFs.ToShaderBlob();
      desc._ColorFormats     = {
        Gpu::Format::RGBA16Float,
        Gpu::Format::RG16Float,
        Gpu::Format::R32Float,
        Gpu::Format::RGBA16Float,
        Gpu::Format::RGBA16Float,
        Gpu::Format::RGBA16Float,
        Gpu::Format::R16Float
      };
      desc._CullMode         = Gpu::CullMode::None;
      desc._DepthTestEnable  = false;
      desc._DepthWriteEnable = false;
      desc._PushConstantSize = sizeof(PackDlssPush);
      desc._UseBindlessSet   = false;
      desc._DebugName        = "PathTracer_PackDlssGuides";
      _PackDlssPipeline = _Device->CreateGraphicsPipeline(desc, nullptr);
    }

    const auto postVs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto postFs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( postVs._Success && postFs._Success )
    {
      Gpu::GraphicsPipelineDesc desc;
      desc._VertexShader     = postVs.ToShaderBlob();
      desc._FragmentShader   = postFs.ToShaderBlob();
      desc._ColorFormats     = { iPresentFormat };
      desc._CullMode         = Gpu::CullMode::None;
      desc._DepthTestEnable  = false;
      desc._DepthWriteEnable = false;
      desc._PushConstantSize = sizeof(PresentTexturePush);
      desc._UseBindlessSet   = true;
      desc._DebugName        = "PathTracer_PresentTexture";
      _PresentTexturePipeline = _Device->CreateGraphicsPipeline(desc, nullptr);
    }

    Gpu::SamplerDesc sampDesc;
    sampDesc._MinFilter = Gpu::FilterMode::Nearest;
    sampDesc._MagFilter = Gpu::FilterMode::Nearest;
    sampDesc._MipFilter = Gpu::FilterMode::Nearest;
    sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
    sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
    sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
    _PointSampler = _Device->CreateSampler(sampDesc);
  }

  Gpu::BufferDesc paramsDesc;
  paramsDesc._Size        = sizeof(PathTracerParamsGpu);
  paramsDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  paramsDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;

  Gpu::BufferDesc bvhDesc;
  bvhDesc._Size        = sizeof(GpuComputeBvhAddresses);
  bvhDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  bvhDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;

  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _ParamsBuffers[i]  = _Device->CreateBuffer(paramsDesc);
    _BvhAddrBuffers[i] = _Device->CreateBuffer(bvhDesc);
    if ( !_ParamsBuffers[i].IsValid() || !_BvhAddrBuffers[i].IsValid() )
    {
      Shutdown();
      return false;
    }
  }
  _ParamRingIndex = 0u;

  _Initialized = true;
  return true;
}

void PathTracerPipeline::Shutdown()
{
  _Oidn.Shutdown();

  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _ComputePipeline.IsValid() )     _Device->DestroyPipeline(_ComputePipeline);
    if ( _HwPipeline.IsValid() )          _Device->DestroyPipeline(_HwPipeline);
    if ( _DenoisePipeline.IsValid() )        _Device->DestroyPipeline(_DenoisePipeline);
    if ( _PresentPipeline.IsValid() )        _Device->DestroyPipeline(_PresentPipeline);
    if ( _PackDlssPipeline.IsValid() )       _Device->DestroyPipeline(_PackDlssPipeline);
    if ( _PresentTexturePipeline.IsValid() ) _Device->DestroyPipeline(_PresentTexturePipeline);
    if ( _PointSampler.IsValid() )           _Device->DestroySampler(_PointSampler);
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      if ( _ParamsBuffers[i].IsValid() )  _Device->DestroyBuffer(_ParamsBuffers[i]);
      if ( _BvhAddrBuffers[i].IsValid() ) _Device->DestroyBuffer(_BvhAddrBuffers[i]);
    }
    for ( uint32_t i = 0u; i < 2u; ++i )
    {
      if ( _AccumRadianceBuf[i].IsValid() ) _Device->DestroyBuffer(_AccumRadianceBuf[i]);
      if ( _NormalAovBuf[i].IsValid() )     _Device->DestroyBuffer(_NormalAovBuf[i]);
      if ( _WorldPosAovBuf[i].IsValid() )   _Device->DestroyBuffer(_WorldPosAovBuf[i]);
      if ( _DlssGuideBuf[i].IsValid() )     _Device->DestroyBuffer(_DlssGuideBuf[i]);
    }
    if ( _DenoisedRadianceBuf.IsValid() ) _Device->DestroyBuffer(_DenoisedRadianceBuf);
    if ( _DenoisePingBuf.IsValid() )      _Device->DestroyBuffer(_DenoisePingBuf);
    if ( _AlbedoAovBuf.IsValid() )        _Device->DestroyBuffer(_AlbedoAovBuf);
  }

  _ComputePipeline        = Gpu::PipelineHandle::Invalid();
  _HwPipeline             = Gpu::PipelineHandle::Invalid();
  _DenoisePipeline        = Gpu::PipelineHandle::Invalid();
  _PresentPipeline        = Gpu::PipelineHandle::Invalid();
  _PackDlssPipeline       = Gpu::PipelineHandle::Invalid();
  _PresentTexturePipeline = Gpu::PipelineHandle::Invalid();
  _PointSampler           = Gpu::SamplerHandle::Invalid();
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _ParamsBuffers[i]  = Gpu::BufferHandle::Invalid();
    _BvhAddrBuffers[i] = Gpu::BufferHandle::Invalid();
  }
  _ParamRingIndex      = 0u;
  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    _AccumRadianceBuf[i] = Gpu::BufferHandle::Invalid();
    _NormalAovBuf[i]     = Gpu::BufferHandle::Invalid();
    _WorldPosAovBuf[i]   = Gpu::BufferHandle::Invalid();
    _DlssGuideBuf[i]     = Gpu::BufferHandle::Invalid();
  }
  _DlssGuideWidth      = 0u;
  _DlssGuideHeight     = 0u;
  _DenoisedRadianceBuf = Gpu::BufferHandle::Invalid();
  _DenoisePingBuf      = Gpu::BufferHandle::Invalid();
  _AlbedoAovBuf        = Gpu::BufferHandle::Invalid();

  _FilmWidth       = 0u;
  _FilmHeight      = 0u;
  _FrameIndex      = 0u;
  _RngFrameIndex   = 0u;
  _HistoryWriteIdx = 0u;
  _HasValidHistory = false;
  _HasDenoisedFilm = false;
  _Device      = nullptr;
  _Initialized = false;
}

RayTraceBackend PathTracerPipeline::ResolveBackend( RayTraceBackend iRequested, const GpuAccelStruct & iAccel ) const
{
  const bool hwReady = _HwPipeline.IsValid() && iAccel.HasHwTlas();
  if ( iRequested == RayTraceBackend::HardwareRayQuery )
    return hwReady ? RayTraceBackend::HardwareRayQuery : RayTraceBackend::ComputeBvh;
  if ( iRequested == RayTraceBackend::ComputeBvh )
    return RayTraceBackend::ComputeBvh;
  return hwReady ? RayTraceBackend::HardwareRayQuery : RayTraceBackend::ComputeBvh;
}

bool PathTracerPipeline::EnsureFilmBuffers( uint32_t iWidth, uint32_t iHeight )
{
  if ( ( _FilmWidth == iWidth ) && ( _FilmHeight == iHeight ) && _AccumRadianceBuf[0].IsValid() )
    return true;

  if ( _AccumRadianceBuf[0].IsValid() || _DenoisedRadianceBuf.IsValid() || _DenoisePingBuf.IsValid() || _AlbedoAovBuf.IsValid() || _NormalAovBuf[0].IsValid() )
    _Device->WaitIdle();

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    if ( _AccumRadianceBuf[i].IsValid() ) _Device->DestroyBuffer(_AccumRadianceBuf[i]);
    if ( _NormalAovBuf[i].IsValid() )     _Device->DestroyBuffer(_NormalAovBuf[i]);
    if ( _WorldPosAovBuf[i].IsValid() )   _Device->DestroyBuffer(_WorldPosAovBuf[i]);
  }
  if ( _DenoisedRadianceBuf.IsValid() ) _Device->DestroyBuffer(_DenoisedRadianceBuf);
  if ( _DenoisePingBuf.IsValid() )      _Device->DestroyBuffer(_DenoisePingBuf);
  if ( _AlbedoAovBuf.IsValid() )        _Device->DestroyBuffer(_AlbedoAovBuf);

  const uint64_t bytes = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight) * sizeof(float) * 4u;
  Gpu::BufferDesc desc;
  desc._Size        = bytes;
  desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst;
  desc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    _AccumRadianceBuf[i] = _Device->CreateBuffer(desc);
    _NormalAovBuf[i]     = _Device->CreateBuffer(desc);
    _WorldPosAovBuf[i]   = _Device->CreateBuffer(desc);
    if ( !_AccumRadianceBuf[i].IsValid() || !_NormalAovBuf[i].IsValid() || !_WorldPosAovBuf[i].IsValid() )
      return false;
  }
  _DenoisedRadianceBuf = _Device->CreateBuffer(desc);
  _DenoisePingBuf      = _Device->CreateBuffer(desc);
  _AlbedoAovBuf        = _Device->CreateBuffer(desc);

  if ( !_DenoisedRadianceBuf.IsValid() || !_DenoisePingBuf.IsValid() || !_AlbedoAovBuf.IsValid() )
    return false;

  _FilmWidth       = iWidth;
  _FilmHeight      = iHeight;
  _FrameIndex      = 0u;
  _HistoryWriteIdx = 0u;
  _HasValidHistory = false;
  _HasDenoisedFilm = false;
  return true;
}

bool PathTracerPipeline::EnsureDlssGuideBuffers( uint32_t iWidth, uint32_t iHeight )
{
  if ( ( _DlssGuideWidth == iWidth ) && ( _DlssGuideHeight == iHeight ) && _DlssGuideBuf[0].IsValid() && _DlssGuideBuf[1].IsValid() )
    return true;

  if ( _DlssGuideBuf[0].IsValid() || _DlssGuideBuf[1].IsValid() )
    _Device->WaitIdle();

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    if ( _DlssGuideBuf[i].IsValid() )
      _Device->DestroyBuffer(_DlssGuideBuf[i]);
  }

  const uint64_t bytes = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight) * sizeof(float) * 4u;
  Gpu::BufferDesc desc;
  desc._Size        = bytes;
  desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
  desc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;

  for ( uint32_t i = 0u; i < 2u; ++i )
  {
    _DlssGuideBuf[i] = _Device->CreateBuffer(desc);
    if ( !_DlssGuideBuf[i].IsValid() )
      return false;
  }

  _DlssGuideWidth  = iWidth;
  _DlssGuideHeight = iHeight;
  return true;
}

// ----------------------------------------------------------------------------
// Frame Recording
// ----------------------------------------------------------------------------

bool PathTracerPipeline::RecordFrame(
  Gpu::RenderGraph &           ioGraph,
  GpuScene &                   iScene,
  const GpuAccelStruct &       iAccel,
  const PathTracerCameraData & iCamera,
  const PathTracerSettings &   iSettings,
  uint32_t                     iWidth,
  uint32_t                     iHeight,
  OceanSimulation *            iOcean,
  SkyAtmosphere *              iSky )
{
  if ( !_Initialized || !_Device || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  const SkyAtmosphereGpuInfo skyInfo = ( iSky && iSky->IsActive() ) ? iSky->GetGpuInfo() : SkyAtmosphereGpuInfo{};
  const bool useSkyAtmo = skyInfo._Active;

  if ( !EnsureFilmBuffers(iWidth, iHeight) )
    return false;
  if ( iSettings._DlssActive && !EnsureDlssGuideBuffers(iWidth, iHeight) )
    return false;

  const RayTraceBackend backend = ResolveBackend(iSettings._Backend, iAccel);
  const Gpu::PipelineHandle pipe = ( backend == RayTraceBackend::HardwareRayQuery ) ? _HwPipeline : _ComputePipeline;
  if ( !pipe.IsValid() )
    return false;

  if ( backend == RayTraceBackend::ComputeBvh )
    iAccel.EnsureComputeBvh(iScene);

  const uint32_t ringSlot = _ParamRingIndex;
  _ParamRingIndex = ( _ParamRingIndex + 1u ) % kParamRingSize;
  const Gpu::BufferHandle paramsBuf  = _ParamsBuffers[ringSlot];
  const Gpu::BufferHandle bvhAddrBuf = _BvhAddrBuffers[ringSlot];

  const GpuComputeBvhAddresses bvhAddr = iAccel.GetComputeBvhAddresses();
  _Device->UploadBuffer(bvhAddrBuf, &bvhAddr, sizeof(bvhAddr));

  const bool useReproj        = iSettings._TemporalReprojection;
  const bool useReprojHistory = useReproj && _HasValidHistory;
  const uint32_t prevIdx      = _HistoryWriteIdx;
  const uint32_t curIdx       = useReprojHistory ? ( 1u - prevIdx ) : _HistoryWriteIdx;
  const bool sceneStatic      = useReprojHistory && !iSettings._InstancesMoved && CameraDataEquals(iCamera, _PrevCamera);

  const GpuSceneAddresses & sceneAddr = iScene.GetAddresses();
  PathTracerParamsGpu params;
  params._CameraPos[0]       = iCamera._CameraPos.x;
  params._CameraPos[1]       = iCamera._CameraPos.y;
  params._CameraPos[2]       = iCamera._CameraPos.z;
  params._TanHalfFovY        = std::tan(glm::radians(iCamera._FovYDegrees) * 0.5f);
  params._CameraForward[0]   = iCamera._CameraForward.x;
  params._CameraForward[1]   = iCamera._CameraForward.y;
  params._CameraForward[2]   = iCamera._CameraForward.z;
  params._Aspect             = static_cast<float>(iWidth) / static_cast<float>(iHeight);
  params._CameraRight[0]     = iCamera._CameraRight.x;
  params._CameraRight[1]     = iCamera._CameraRight.y;
  params._CameraRight[2]     = iCamera._CameraRight.z;
  params._Width              = iWidth;
  params._CameraUp[0]        = iCamera._CameraUp.x;
  params._CameraUp[1]        = iCamera._CameraUp.y;
  params._CameraUp[2]        = iCamera._CameraUp.z;
  params._Height             = iHeight;
  params._BackgroundColor[0] = iCamera._BackgroundColor.x;
  params._BackgroundColor[1] = iCamera._BackgroundColor.y;
  params._BackgroundColor[2] = iCamera._BackgroundColor.z;
  params._FrameIndex         = _FrameIndex;
  params._MaxBounces         = iSettings._MaxBounces;
  params._SamplesPerFrame    = std::max(1u, iSettings._SamplesPerFrame);
  params._LightCount         = sceneAddr._LightCount;
  params._DefaultSamplerIdx  = sceneAddr._DefaultSamplerIdx;
  params._VerticesAddr       = sceneAddr._VerticesAddr;
  params._IndicesAddr        = sceneAddr._IndicesAddr;
  params._InstancesAddr      = sceneAddr._InstancesAddr;
  params._MaterialsAddr      = sceneAddr._MaterialsAddr;
  params._LightsAddr         = sceneAddr._LightsAddr;
  params._BvhAddr            = _Device->GetBufferDeviceAddress(bvhAddrBuf);
  params._AccumRadianceAddr  = _Device->GetBufferDeviceAddress(_AccumRadianceBuf[curIdx]);
  params._AlbedoAovAddr      = _Device->GetBufferDeviceAddress(_AlbedoAovBuf);
  params._NormalAovAddr      = _Device->GetBufferDeviceAddress(_NormalAovBuf[curIdx]);
  params._EnvMapTexIdx       = useSkyAtmo ? skyInfo._SkyLightEnvTexIdx : ( iCamera._EnableSkybox ? sceneAddr._EnvMapTexIdx : 0xFFFFFFFFu );
  params._SkyRotationRad     = useSkyAtmo ? 0.0f : iCamera._SkyRotationRadians;
  params._Orthographic       = iCamera._Orthographic ? 1u : 0u;
  params._OrthoHeight        = iCamera._OrthoHeight;
  params._EnvMapCdfTexIdx    = useSkyAtmo ? skyInfo._SkyLightCdfTexIdx : ( iCamera._EnableSkybox ? sceneAddr._EnvMapCdfTexIdx : 0xFFFFFFFFu );
  params._ShowLights         = iSettings._ShowLights ? 1u : 0u;

  const PathTracerCameraData & prevCam = useReprojHistory ? _PrevCamera : iCamera;
  params._PrevCameraPos[0]       = prevCam._CameraPos.x;
  params._PrevCameraPos[1]       = prevCam._CameraPos.y;
  params._PrevCameraPos[2]       = prevCam._CameraPos.z;
  params._PrevTanHalfFovY        = std::tan(glm::radians(prevCam._FovYDegrees) * 0.5f);
  params._PrevCameraForward[0]   = prevCam._CameraForward.x;
  params._PrevCameraForward[1]   = prevCam._CameraForward.y;
  params._PrevCameraForward[2]   = prevCam._CameraForward.z;
  params._PrevAspect             = static_cast<float>(iWidth) / static_cast<float>(iHeight);
  params._PrevCameraRight[0]     = prevCam._CameraRight.x;
  params._PrevCameraRight[1]     = prevCam._CameraRight.y;
  params._PrevCameraRight[2]     = prevCam._CameraRight.z;
  params._PrevOrthographic       = prevCam._Orthographic ? 1u : 0u;
  params._PrevCameraUp[0]        = prevCam._CameraUp.x;
  params._PrevCameraUp[1]        = prevCam._CameraUp.y;
  params._PrevCameraUp[2]        = prevCam._CameraUp.z;
  params._PrevOrthoHeight        = prevCam._OrthoHeight;
  params._PrevAccumRadianceAddr  = _Device->GetBufferDeviceAddress(_AccumRadianceBuf[prevIdx]);
  params._PrevNormalAovAddr      = _Device->GetBufferDeviceAddress(_NormalAovBuf[prevIdx]);
  params._PrevWorldPosAovAddr    = _Device->GetBufferDeviceAddress(_WorldPosAovBuf[prevIdx]);
  params._WorldPosAovAddr        = _Device->GetBufferDeviceAddress(_WorldPosAovBuf[curIdx]);
  params._TemporalReprojection   = useReproj ? 1u : 0u;
  params._TemporalMaxHistory     = std::clamp(iSettings._TemporalMaxHistory, 2u, 32u);
  params._HasValidHistory        = useReprojHistory ? 1u : 0u;
  params._SceneStatic            = sceneStatic ? 1u : 0u;
  params._RngFrameIndex          = _RngFrameIndex;
  params._DlssActive             = iSettings._DlssActive ? 1u : 0u;
  params._DlssJitterX            = iSettings._DlssJitterPixels.x;
  params._DlssJitterY            = iSettings._DlssJitterPixels.y;
  params._DlssGuide0Addr         = iSettings._DlssActive ? _Device->GetBufferDeviceAddress(_DlssGuideBuf[0]) : 0u;
  params._DlssGuide1Addr         = iSettings._DlssActive ? _Device->GetBufferDeviceAddress(_DlssGuideBuf[1]) : 0u;
  params._CameraNear             = std::max(0.001f, iSettings._CameraNear);
  params._CameraFar              = std::max(params._CameraNear + 1.0f, iSettings._CameraFar);
  params._SkyParamsAddr          = useSkyAtmo ? skyInfo._ParamsBufAddr : 0u;

  OceanSurfaceGpuInfo oceanInfo;
  const RTRT::WaterSurface * activeWater = nullptr;
  for ( const RTRT::WaterSurface & ws : iScene.GetWaterSurfaces() )
  {
    if ( ws._Enabled )
    {
      activeWater = &ws;
      break;
    }
  }
  if ( activeWater && iOcean && iOcean->IsInitialized() && iOcean->RecordUpdate(ioGraph, *activeWater) )
  {
    oceanInfo = iOcean->GetGpuInfo();
    if ( oceanInfo._Valid )
    {
      const RTRT::WaterSettings & ws = activeWater->_Settings;
      params._OceanHasWater         = 1u;
      params._OceanNormFoamTexIdx0  = oceanInfo._NormalFoamTexIdx[0];
      params._OceanNormFoamTexIdx1  = oceanInfo._NormalFoamTexIdx[1];
      params._OceanRepeatSamplerIdx = oceanInfo._RepeatSamplerIdx;
      params._OceanPatchSize0       = oceanInfo._PatchSize[0];
      params._OceanPatchSize1       = oceanInfo._PatchSize[1];
      params._OceanTime             = activeWater->_SimulationTime;
      params._OceanRoughness        = ws._Roughness;
      params._OceanShallowColor[0]  = ws._ShallowColor.x;
      params._OceanShallowColor[1]  = ws._ShallowColor.y;
      params._OceanShallowColor[2]  = ws._ShallowColor.z;
      params._OceanIOR              = ws._IOR;
      params._OceanDeepColor[0]     = ws._DeepColor.x;
      params._OceanDeepColor[1]     = ws._DeepColor.y;
      params._OceanDeepColor[2]     = ws._DeepColor.z;
      params._OceanFoamThreshold    = ws._FoamThreshold;
      params._OceanAbsorption[0]    = ws._Absorption.x;
      params._OceanAbsorption[1]    = ws._Absorption.y;
      params._OceanAbsorption[2]    = ws._Absorption.z;
      params._OceanFoamShoreDepth   = ws._FoamShoreDepth;
      params._OceanDepthFade        = ws._DepthFade;
    }
  }

  _Device->UploadBuffer(paramsBuf, &params, sizeof(params));

  PathTracerPush push;
  push._ParamsAddr = _Device->GetBufferDeviceAddress(paramsBuf);

  const uint32_t gx = ( iWidth  + 7u ) / 8u;
  const uint32_t gy = ( iHeight + 7u ) / 8u;

  std::vector<Gpu::PassResourceAccess> accesses =
  {
    Gpu::PassResourceAccess::WriteBuffer(_AccumRadianceBuf[curIdx], Gpu::ResourceState::StorageReadWrite),
    Gpu::PassResourceAccess::WriteBuffer(_AlbedoAovBuf,             Gpu::ResourceState::StorageReadWrite),
    Gpu::PassResourceAccess::WriteBuffer(_NormalAovBuf[curIdx],     Gpu::ResourceState::StorageReadWrite),
    Gpu::PassResourceAccess::WriteBuffer(_WorldPosAovBuf[curIdx],   Gpu::ResourceState::StorageReadWrite)
  };
  if ( iSettings._DlssActive )
  {
    accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(_DlssGuideBuf[0], Gpu::ResourceState::StorageReadWrite));
    accesses.push_back(Gpu::PassResourceAccess::WriteBuffer(_DlssGuideBuf[1], Gpu::ResourceState::StorageReadWrite));
  }
  if ( useSkyAtmo )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._TransmittanceLutTex, Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyViewLutTex,       Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._AerialPerspLutTex,   Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyLightEnvTex,      Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyLightCdfTex,      Gpu::ResourceState::ShaderRead));
  }
  if ( useReprojHistory )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_AccumRadianceBuf[prevIdx], Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_NormalAovBuf[prevIdx],     Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_WorldPosAovBuf[prevIdx],   Gpu::ResourceState::ShaderRead));
  }
  if ( oceanInfo._Valid )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(oceanInfo._NormalFoamTex[0], Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(oceanInfo._NormalFoamTex[1], Gpu::ResourceState::ShaderRead));
  }

  if ( iScene.GetVertexBuffer().IsValid() )
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iScene.GetVertexBuffer(), Gpu::ResourceState::ShaderRead));
  if ( iScene.GetIndexBuffer().IsValid() )
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iScene.GetIndexBuffer(), Gpu::ResourceState::ShaderRead));

  iScene.RecordSkinningPasses(ioGraph);

  ioGraph.AddComputePass(
    ( backend == RayTraceBackend::HardwareRayQuery ) ? "PathTrace_HwRT" : "PathTrace_ComputeBVH",
    std::move(accesses),
    [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Dispatch(gx, gy, 1u);
    });

  _HistoryWriteIdx = curIdx;
  _PrevCamera      = iCamera;
  _HasValidHistory = true;
  ++_FrameIndex;
  ++_RngFrameIndex;
  _HasDenoisedFilm = false;
  return true;
}

void PathTracerPipeline::RecordDenoise(
  Gpu::RenderGraph &              ioGraph,
  const PathTracerDenoiseParams & iParams )
{
  const Gpu::BufferHandle curAccum  = _AccumRadianceBuf[_HistoryWriteIdx];
  const Gpu::BufferHandle curNormal = _NormalAovBuf[_HistoryWriteIdx];
  if ( !iParams._Enable || !_Initialized || !_Device || !_DenoisePipeline.IsValid()
    || !curAccum.IsValid() || !_DenoisedRadianceBuf.IsValid() || !_DenoisePingBuf.IsValid()
    || ( _FilmWidth == 0u ) || ( _FilmHeight == 0u ) )
    return;

  const uint32_t gpuMethod = ( iParams._Method >= 3u ) ? 2u : iParams._Method;
  uint32_t numPasses = 1u;
  if ( gpuMethod == 1u )
    numPasses = std::clamp(iParams._WaveletScale, 1u, 5u);
  else if ( gpuMethod == 2u )
    numPasses = 3u;

  const uint64_t albedoAddr = _Device->GetBufferDeviceAddress(_AlbedoAovBuf);
  const uint64_t normalAddr = _Device->GetBufferDeviceAddress(curNormal);
  const uint32_t gx = ( _FilmWidth  + 7u ) / 8u;
  const uint32_t gy = ( _FilmHeight + 7u ) / 8u;
  const Gpu::PipelineHandle pipe = _DenoisePipeline;

  // Choose initial output buffer so the final pass always lands in _DenoisedRadianceBuf
  Gpu::BufferHandle curSrc = curAccum;
  for ( uint32_t pass = 0u; pass < numPasses; ++pass )
  {
    const uint32_t remainingAfter = numPasses - 1u - pass;
    const Gpu::BufferHandle curDst = ( ( remainingAfter % 2u ) == 0u ) ? _DenoisedRadianceBuf : _DenoisePingBuf;

    DenoisePush push;
    push._SrcRadianceAddr = _Device->GetBufferDeviceAddress(curSrc);
    push._DstRadianceAddr = _Device->GetBufferDeviceAddress(curDst);
    push._AlbedoAovAddr   = albedoAddr;
    push._NormalAovAddr   = normalAddr;
    push._Width           = _FilmWidth;
    push._Height          = _FilmHeight;
    push._Method          = gpuMethod;
    push._StepSize        = ( gpuMethod == 0u ) ? 1 : ( 1 << pass );
    if ( gpuMethod == 0u )
    {
      push._Param0 = iParams._SigmaSpatial;
      push._Param1 = iParams._SigmaRange;
    }
    else if ( gpuMethod == 1u )
    {
      push._Param0 = iParams._Threshold;
    }
    else
    {
      push._Param0 = iParams._ColorPhi;
      push._Param1 = iParams._NormalPhi;
      push._Param2 = iParams._PositionPhi;
    }

    const Gpu::BufferHandle srcAccess = curSrc;
    const Gpu::BufferHandle dstAccess = curDst;
    ioGraph.AddComputePass(
      "PathTracer_Denoise",
      {
        Gpu::PassResourceAccess::ReadBuffer(srcAccess,     Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadBuffer(_AlbedoAovBuf, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadBuffer(curNormal,     Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteBuffer(dstAccess,    Gpu::ResourceState::StorageReadWrite)
      },
      [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
        ioCmd.BindPipeline(pipe);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Dispatch(gx, gy, 1u);
      });

    curSrc = curDst;
  }

  _HasDenoisedFilm = true;
}

void PathTracerPipeline::RecordPresent(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iDstTarget,
  uint32_t           iDstWidth,
  uint32_t           iDstHeight,
  float              iExposure,
  bool               iToneMapping )
{
  const Gpu::BufferHandle curAccum = _AccumRadianceBuf[_HistoryWriteIdx];
  if ( !_Initialized || !_Device || !_PresentPipeline.IsValid() || !iDstTarget.IsValid() || !curAccum.IsValid() )
    return;

  const Gpu::BufferHandle srcBuf = ( _HasDenoisedFilm && _DenoisedRadianceBuf.IsValid() )
    ? _DenoisedRadianceBuf
    : curAccum;

  const Gpu::PipelineHandle pipe = _PresentPipeline;
  PresentAccumPush push;
  push._RadianceAddr = _Device->GetBufferDeviceAddress(srcBuf);
  push._Width        = _FilmWidth;
  push._Height       = _FilmHeight;
  push._Exposure     = iExposure;
  push._ToneMapping  = iToneMapping ? 1u : 0u;

  ioGraph.AddGraphicsPass(
    "PathTracer_Present",
    {
      Gpu::PassResourceAccess::ReadBuffer(srcBuf,      Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(iDstTarget, Gpu::ResourceState::ColorAttachment)
    },
    [pipe, push, iDstTarget, iDstWidth, iDstHeight]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment att;
      att._Texture = iDstTarget;
      att._LoadOp  = Gpu::LoadOp::DontCare;

      ioCmd.BeginRendering(iDstWidth, iDstHeight, { att });
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iDstWidth), static_cast<float>(iDstHeight));
      ioCmd.SetScissor(0, 0, iDstWidth, iDstHeight);
      ioCmd.BindPipeline(pipe);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Draw(3u);
      ioCmd.EndRendering();
    });
}

Gpu::TextureHandle PathTracerPipeline::RecordDlssPass(
  Gpu::RenderGraph &           ioGraph,
  DlssUpscaler &               ioDlss,
  const PathTracerCameraData & iCamera,
  DlssMode                     iMode,
  bool                         iUseRayReconstruction,
  bool                         iReset,
  uint32_t                     iFrameIndex,
  const Vec2 &                 iJitterOffsetPixels,
  uint32_t                     iDisplayWidth,
  uint32_t                     iDisplayHeight,
  const Mat4x4 &               iViewMatrix,
  const Mat4x4 &               iProjMatrix,
  const Mat4x4 &               iPrevViewProj,
  float                        iNear,
  float                        iFar )
{
  if ( !_Initialized || !_Device || !_PackDlssPipeline.IsValid()
    || ( _FilmWidth == 0u ) || ( _FilmHeight == 0u )
    || !_DlssGuideBuf[0].IsValid() || !_DlssGuideBuf[1].IsValid() )
    return Gpu::TextureHandle::Invalid();

  auto makeRenderTex = [&]( Gpu::Format iFmt, const char * iName ) {
    Gpu::TextureDesc d;
    d._Width     = _FilmWidth;
    d._Height    = _FilmHeight;
    d._Format    = iFmt;
    d._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::Sampled;
    d._DebugName = iName;
    return ioGraph.CreateTransientTexture(*_Device, iName, d);
  };

  const Gpu::TextureHandle texColorIn   = makeRenderTex(Gpu::Format::RGBA16Float, "PT_DLSS_ColorIn");
  const Gpu::TextureHandle texMotion    = makeRenderTex(Gpu::Format::RG16Float,   "PT_DLSS_Motion");
  const Gpu::TextureHandle texDepth     = makeRenderTex(Gpu::Format::R32Float,    "PT_DLSS_Depth");
  const Gpu::TextureHandle texNrmRough  = makeRenderTex(Gpu::Format::RGBA16Float, "PT_DLSS_NormalRough");
  const Gpu::TextureHandle texDiffAlb   = makeRenderTex(Gpu::Format::RGBA16Float, "PT_DLSS_DiffAlbedo");
  const Gpu::TextureHandle texSpecAlb   = makeRenderTex(Gpu::Format::RGBA16Float, "PT_DLSS_SpecAlbedo");
  const Gpu::TextureHandle texHitDist   = makeRenderTex(Gpu::Format::R16Float,    "PT_DLSS_SpecHitDist");

  Gpu::TextureDesc outDesc;
  outDesc._Width     = iDisplayWidth;
  outDesc._Height    = iDisplayHeight;
  outDesc._Format    = Gpu::Format::RGBA16Float;
  outDesc._Usage     = Gpu::TextureUsage::Storage | Gpu::TextureUsage::Sampled;
  outDesc._DebugName = "PT_DLSS_ColorOut";
  const Gpu::TextureHandle texColorOut = ioGraph.CreateTransientTexture(*_Device, "PT_DLSS_ColorOut", outDesc);

  const Gpu::BufferHandle radBuf    = ( _HasDenoisedFilm && !iUseRayReconstruction && _DenoisedRadianceBuf.IsValid() )
    ? _DenoisedRadianceBuf
    : _AccumRadianceBuf[_HistoryWriteIdx];
  const Gpu::BufferHandle nrmBuf    = _NormalAovBuf[_HistoryWriteIdx];
  const Gpu::BufferHandle mvDepBuf  = _WorldPosAovBuf[_HistoryWriteIdx];
  const Gpu::BufferHandle diffBuf   = _DlssGuideBuf[0];
  const Gpu::BufferHandle specBuf   = _DlssGuideBuf[1];

  PackDlssPush push;
  push._RadianceBufAddr       = _Device->GetBufferDeviceAddress(radBuf);
  push._NormalRoughBufAddr    = _Device->GetBufferDeviceAddress(nrmBuf);
  push._MotionDepthHitBufAddr = _Device->GetBufferDeviceAddress(mvDepBuf);
  push._DiffAlbedoBufAddr     = _Device->GetBufferDeviceAddress(diffBuf);
  push._SpecAlbedoBufAddr     = _Device->GetBufferDeviceAddress(specBuf);
  push._Width                 = _FilmWidth;
  push._Height                = _FilmHeight;

  const Gpu::PipelineHandle packPipe = _PackDlssPipeline;
  const uint32_t rw = _FilmWidth;
  const uint32_t rh = _FilmHeight;

  ioGraph.AddGraphicsPass(
    "PathTracer_PackDlssGuides",
    {
      Gpu::PassResourceAccess::ReadBuffer(radBuf,   Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(nrmBuf,   Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(mvDepBuf, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(diffBuf,  Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(specBuf,  Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(texColorIn,  Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texMotion,   Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texDepth,    Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texNrmRough, Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texDiffAlb,  Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texSpecAlb,  Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(texHitDist,  Gpu::ResourceState::ColorAttachment)
    },
    [packPipe, push, rw, rh, texColorIn, texMotion, texDepth, texNrmRough, texDiffAlb, texSpecAlb, texHitDist]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment atts[7];
      atts[0]._Texture = texColorIn;  atts[0]._LoadOp = Gpu::LoadOp::DontCare;
      atts[1]._Texture = texMotion;   atts[1]._LoadOp = Gpu::LoadOp::DontCare;
      atts[2]._Texture = texDepth;    atts[2]._LoadOp = Gpu::LoadOp::DontCare;
      atts[3]._Texture = texNrmRough; atts[3]._LoadOp = Gpu::LoadOp::DontCare;
      atts[4]._Texture = texDiffAlb;  atts[4]._LoadOp = Gpu::LoadOp::DontCare;
      atts[5]._Texture = texSpecAlb;  atts[5]._LoadOp = Gpu::LoadOp::DontCare;
      atts[6]._Texture = texHitDist;  atts[6]._LoadOp = Gpu::LoadOp::DontCare;

      ioCmd.BeginRendering(rw, rh, { atts[0], atts[1], atts[2], atts[3], atts[4], atts[5], atts[6] });
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh));
      ioCmd.SetScissor(0, 0, rw, rh);
      ioCmd.BindPipeline(packPipe);
      ioCmd.PushConstants(packPipe, &push, sizeof(push));
      ioCmd.Draw(3u);
      ioCmd.EndRendering();
    });

  const Mat4x4 curVP      = iProjMatrix * iViewMatrix;
  const Mat4x4 clipToPrev = iPrevViewProj * glm::inverse(curVP);
  const Mat4x4 prevToClip = curVP * glm::inverse(iPrevViewProj);

  DlssEvaluateInputs dlssIn;
  dlssIn._RenderWidth          = _FilmWidth;
  dlssIn._RenderHeight         = _FilmHeight;
  dlssIn._DisplayWidth         = iDisplayWidth;
  dlssIn._DisplayHeight        = iDisplayHeight;
  dlssIn._Mode                 = iMode;
  dlssIn._UseRayReconstruction = iUseRayReconstruction;
  dlssIn._Reset                = iReset;
  dlssIn._FrameIndex           = iFrameIndex;
  dlssIn._JitterOffsetPixels   = iJitterOffsetPixels;
  dlssIn._MvecScale            = Vec2(1.0f, 1.0f); // PathTraceCompute writes prevUV - curUV directly
  dlssIn._DepthInverted        = false;
  dlssIn._Orthographic         = iCamera._Orthographic;
  dlssIn._CameraViewToClip     = iProjMatrix;
  dlssIn._ClipToCameraView     = glm::inverse(iProjMatrix);
  dlssIn._ClipToPrevClip       = clipToPrev;
  dlssIn._PrevClipToClip       = prevToClip;
  dlssIn._WorldToCameraView    = iViewMatrix;
  dlssIn._CameraViewToWorld    = glm::inverse(iViewMatrix);
  dlssIn._CameraPos            = iCamera._CameraPos;
  dlssIn._CameraRight          = iCamera._CameraRight;
  dlssIn._CameraUp             = iCamera._CameraUp;
  dlssIn._CameraForward        = iCamera._CameraForward;
  dlssIn._CameraNear           = iNear;
  dlssIn._CameraFar            = iFar;
  dlssIn._CameraFovYRad        = glm::radians(iCamera._FovYDegrees);
  dlssIn._CameraAspect         = static_cast<float>(iDisplayWidth) / static_cast<float>(std::max(1u, iDisplayHeight));
  dlssIn._ColorIn              = texColorIn;
  dlssIn._ColorOut             = texColorOut;
  dlssIn._Depth                = texDepth;
  dlssIn._MotionVectors        = texMotion;
  dlssIn._DiffuseAlbedo        = texDiffAlb;
  dlssIn._SpecularAlbedo       = texSpecAlb;
  dlssIn._NormalRoughness      = texNrmRough;
  dlssIn._SpecularHitDist      = texHitDist;

  if ( !ioDlss.RecordEvaluate(ioGraph, dlssIn) )
    return Gpu::TextureHandle::Invalid();

  return texColorOut;
}

void PathTracerPipeline::RecordPresentTexture(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iSrcHdrTexture,
  Gpu::TextureHandle iDstTarget,
  uint32_t           iDstWidth,
  uint32_t           iDstHeight,
  float              iExposure,
  bool               iToneMapping )
{
  if ( !_Initialized || !_Device || !_PresentTexturePipeline.IsValid()
    || !iSrcHdrTexture.IsValid() || !iDstTarget.IsValid() || !_PointSampler.IsValid() )
    return;

  PresentTexturePush push;
  push._HdrTexIdx   = _Device->GetBindlessTextureIndex(iSrcHdrTexture);
  push._SamplerIdx  = _Device->GetBindlessSamplerIndex(_PointSampler);
  push._Exposure    = iExposure;
  push._ToneMapping = iToneMapping ? 1u : 0u;

  const Gpu::PipelineHandle pipe = _PresentTexturePipeline;
  ioGraph.AddGraphicsPass(
    "PathTracer_PresentDlss",
    {
      Gpu::PassResourceAccess::ReadTexture(iSrcHdrTexture, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(iDstTarget,    Gpu::ResourceState::ColorAttachment)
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

bool PathTracerPipeline::RunOidnDenoiseOnGpuFilm( std::string * oError )
{
  const Gpu::BufferHandle curAccum  = _AccumRadianceBuf[_HistoryWriteIdx];
  const Gpu::BufferHandle curNormal = _NormalAovBuf[_HistoryWriteIdx];
  if ( !_Initialized || !_Device || !curAccum.IsValid() || ( _FilmWidth == 0u ) || ( _FilmHeight == 0u ) )
    return false;
  if ( !OidnDenoiser::IsAvailable() )
  {
    if ( oError ) *oError = "Intel OIDN is not available in this build.";
    return false;
  }
  if ( !_Oidn.IsInitialized() && !_Oidn.Initialize(oError) )
    return false;

  _Device->WaitIdle();

  const size_t pixelCount = static_cast<size_t>(_FilmWidth) * static_cast<size_t>(_FilmHeight);
  const size_t byteSize   = pixelCount * sizeof(float) * 4u;

  std::vector<float> beauty(pixelCount * 4u);
  std::vector<float> albedo(pixelCount * 4u);
  std::vector<float> normal(pixelCount * 4u);

  if ( !_Device->ReadbackBuffer(curAccum, beauty.data(), byteSize)
    || !_Device->ReadbackBuffer(_AlbedoAovBuf, albedo.data(), byteSize)
    || !_Device->ReadbackBuffer(curNormal, normal.data(), byteSize) )
    return false;

  std::vector<float> denoised;
  if ( !_Oidn.Denoise(_FilmWidth, _FilmHeight, beauty.data(), albedo.data(), normal.data(), denoised, oError) )
    return false;

  if ( !_Device->UploadBuffer(_DenoisedRadianceBuf, denoised.data(), byteSize) )
    return false;

  _HasDenoisedFilm = true;
  return true;
}

bool PathTracerPipeline::ReadbackPresentedRgba8(
  float                  iExposure,
  bool                   iToneMapping,
  uint32_t &             oWidth,
  uint32_t &             oHeight,
  std::vector<uint8_t> & oSrgbRgba8 ) const
{
  if ( !_Initialized || !_Device || ( _FilmWidth == 0u ) || ( _FilmHeight == 0u ) )
    return false;

  const Gpu::BufferHandle srcBuf = _HasDenoisedFilm ? _DenoisedRadianceBuf : _AccumRadianceBuf[_HistoryWriteIdx];
  if ( !srcBuf.IsValid() )
    return false;

  _Device->WaitIdle();

  const size_t pixelCount = static_cast<size_t>(_FilmWidth) * static_cast<size_t>(_FilmHeight);
  const size_t byteSize   = pixelCount * sizeof(float) * 4u;
  std::vector<float> linearRgba(pixelCount * 4u);
  if ( !_Device->ReadbackBuffer(srcBuf, linearRgba.data(), byteSize) )
    return false;

  oWidth  = _FilmWidth;
  oHeight = _FilmHeight;
  oSrgbRgba8.resize(pixelCount * 4u);

  for ( size_t i = 0u; i < pixelCount; ++i )
  {
    float r = linearRgba[i * 4u + 0u] * iExposure;
    float g = linearRgba[i * 4u + 1u] * iExposure;
    float b = linearRgba[i * 4u + 2u] * iExposure;
    if ( iToneMapping )
    {
      r = ToneMapAcesChannel(r);
      g = ToneMapAcesChannel(g);
      b = ToneMapAcesChannel(b);
    }
    oSrgbRgba8[i * 4u + 0u] = LinearToSrgbU8(r);
    oSrgbRgba8[i * 4u + 1u] = LinearToSrgbU8(g);
    oSrgbRgba8[i * 4u + 2u] = LinearToSrgbU8(b);
    oSrgbRgba8[i * 4u + 3u] = 255u;
  }

  return true;
}

// ----------------------------------------------------------------------------
// Headless Multi-Frame Render + OIDN 2.5 Denoising
// ----------------------------------------------------------------------------

bool PathTracerPipeline::RenderToCpuImage(
  GpuScene &                   iScene,
  const GpuAccelStruct &       iAccel,
  const PathTracerCameraData & iCamera,
  const PathTracerSettings &   iSettings,
  uint32_t                     iWidth,
  uint32_t                     iHeight,
  uint32_t                     iFrameCount,
  std::vector<float> &         oLinearRgba32f,
  std::vector<uint8_t> *       oSrgbRgba8,
  OceanSimulation *            iOcean,
  SkyAtmosphere *              iSky )
{
  if ( !_Initialized || !_Device || ( iFrameCount == 0u ) )
    return false;

  ResetAccumulation();

  for ( uint32_t f = 0u; f < iFrameCount; ++f )
  {
    Gpu::RenderGraph graph;
    if ( !RecordFrame(graph, iScene, iAccel, iCamera, iSettings, iWidth, iHeight, iOcean, iSky) )
      return false;

    if ( f + 1u == iFrameCount )
    {
      graph.AddTransferPass(
        "PrepareReadback",
        {
          Gpu::PassResourceAccess::ReadBuffer(_AccumRadianceBuf[_HistoryWriteIdx], Gpu::ResourceState::TransferSrc),
          Gpu::PassResourceAccess::ReadBuffer(_AlbedoAovBuf,                       Gpu::ResourceState::TransferSrc),
          Gpu::PassResourceAccess::ReadBuffer(_NormalAovBuf[_HistoryWriteIdx],     Gpu::ResourceState::TransferSrc)
        },
        []( Gpu::CommandList & ) {});
    }

    graph.Compile();
    if ( !_Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
      graph.Execute(*_Device, ioCmd, false);
    }) )
      return false;
  }

  const size_t pixelCount = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight);
  const size_t byteSize   = pixelCount * sizeof(float) * 4u;
  oLinearRgba32f.resize(pixelCount * 4u);
  if ( !_Device->ReadbackBuffer(_AccumRadianceBuf[_HistoryWriteIdx], oLinearRgba32f.data(), byteSize) )
    return false;

  if ( iSettings._EnableOidn && OidnDenoiser::IsAvailable() )
  {
    if ( _Oidn.IsInitialized() || _Oidn.Initialize() )
    {
      std::vector<float> albedo(pixelCount * 4u);
      std::vector<float> normal(pixelCount * 4u);
      _Device->ReadbackBuffer(_AlbedoAovBuf, albedo.data(), byteSize);
      _Device->ReadbackBuffer(_NormalAovBuf[_HistoryWriteIdx], normal.data(), byteSize);

      std::vector<float> denoised;
      if ( _Oidn.Denoise(iWidth, iHeight, oLinearRgba32f.data(), albedo.data(), normal.data(), denoised) )
        oLinearRgba32f = std::move(denoised);
    }
  }

  if ( oSrgbRgba8 )
  {
    oSrgbRgba8->resize(pixelCount * 4u);
    for ( size_t i = 0; i < pixelCount; ++i )
    {
      float r = oLinearRgba32f[i * 4u + 0u] * iCamera._Exposure;
      float g = oLinearRgba32f[i * 4u + 1u] * iCamera._Exposure;
      float b = oLinearRgba32f[i * 4u + 2u] * iCamera._Exposure;
      if ( iCamera._ToneMapping )
      {
        r = ToneMapAcesChannel(r);
        g = ToneMapAcesChannel(g);
        b = ToneMapAcesChannel(b);
      }
      (*oSrgbRgba8)[i * 4u + 0u] = LinearToSrgbU8(r);
      (*oSrgbRgba8)[i * 4u + 1u] = LinearToSrgbU8(g);
      (*oSrgbRgba8)[i * 4u + 2u] = LinearToSrgbU8(b);
      (*oSrgbRgba8)[i * 4u + 3u] = 255u;
    }
  }

  return true;
}

} // namespace RTRT::Render
