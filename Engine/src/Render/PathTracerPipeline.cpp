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
  uint32_t _Pad0                  = 0u;
  uint32_t _Pad1                  = 0u;
  uint32_t _Pad2                  = 0u;
};
static_assert(sizeof(PathTracerParamsGpu) == 320u, "PathTracerParamsGpu layout check");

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
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  std::string *        oError,
  Gpu::Format          iPresentFormat )
{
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

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/PathTracer" };

  // 1. Always compile permanent ComputeBvhTracer variant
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
    desc._Spirv            = compRes._Spirv;
    desc._EntryPoint       = "main";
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
    desc._Spirv            = hwRes._Spirv;
    desc._EntryPoint       = "main";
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
    desc._Spirv            = denoiseRes._Spirv;
    desc._EntryPoint       = "main";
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
    desc._VertexSpirv      = vs._Spirv;
    desc._FragmentSpirv    = fs._Spirv;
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
    if ( _DenoisePipeline.IsValid() )     _Device->DestroyPipeline(_DenoisePipeline);
    if ( _PresentPipeline.IsValid() )     _Device->DestroyPipeline(_PresentPipeline);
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
    }
    if ( _DenoisedRadianceBuf.IsValid() ) _Device->DestroyBuffer(_DenoisedRadianceBuf);
    if ( _DenoisePingBuf.IsValid() )      _Device->DestroyBuffer(_DenoisePingBuf);
    if ( _AlbedoAovBuf.IsValid() )        _Device->DestroyBuffer(_AlbedoAovBuf);
  }

  _ComputePipeline     = Gpu::PipelineHandle::Invalid();
  _HwPipeline          = Gpu::PipelineHandle::Invalid();
  _DenoisePipeline     = Gpu::PipelineHandle::Invalid();
  _PresentPipeline     = Gpu::PipelineHandle::Invalid();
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
  }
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
  uint32_t                     iHeight )
{
  if ( !_Initialized || !_Device || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  if ( !EnsureFilmBuffers(iWidth, iHeight) )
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
  params._EnvMapTexIdx       = iCamera._EnableSkybox ? sceneAddr._EnvMapTexIdx : 0xFFFFFFFFu;
  params._SkyRotationRad     = iCamera._SkyRotationRadians;
  params._Orthographic       = iCamera._Orthographic ? 1u : 0u;
  params._OrthoHeight        = iCamera._OrthoHeight;
  params._EnvMapCdfTexIdx    = iCamera._EnableSkybox ? sceneAddr._EnvMapCdfTexIdx : 0xFFFFFFFFu;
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
  if ( useReprojHistory )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_AccumRadianceBuf[prevIdx], Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_NormalAovBuf[prevIdx],     Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(_WorldPosAovBuf[prevIdx],   Gpu::ResourceState::ShaderRead));
  }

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
  std::vector<uint8_t> *       oSrgbRgba8 )
{
  if ( !_Initialized || !_Device || ( iFrameCount == 0u ) )
    return false;

  ResetAccumulation();

  for ( uint32_t f = 0u; f < iFrameCount; ++f )
  {
    Gpu::RenderGraph graph;
    if ( !RecordFrame(graph, iScene, iAccel, iCamera, iSettings, iWidth, iHeight) )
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
