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
};
static_assert(sizeof(PathTracerParamsGpu) == 192u, "PathTracerParamsGpu layout check");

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

  // 3. Fullscreen GPU presentation pipeline (PresentAccum.slang)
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
    if ( _PresentPipeline.IsValid() )     _Device->DestroyPipeline(_PresentPipeline);
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      if ( _ParamsBuffers[i].IsValid() )  _Device->DestroyBuffer(_ParamsBuffers[i]);
      if ( _BvhAddrBuffers[i].IsValid() ) _Device->DestroyBuffer(_BvhAddrBuffers[i]);
    }
    if ( _AccumRadianceBuf.IsValid() )    _Device->DestroyBuffer(_AccumRadianceBuf);
    if ( _DenoisedRadianceBuf.IsValid() ) _Device->DestroyBuffer(_DenoisedRadianceBuf);
    if ( _AlbedoAovBuf.IsValid() )        _Device->DestroyBuffer(_AlbedoAovBuf);
    if ( _NormalAovBuf.IsValid() )        _Device->DestroyBuffer(_NormalAovBuf);
  }

  _ComputePipeline     = Gpu::PipelineHandle::Invalid();
  _HwPipeline          = Gpu::PipelineHandle::Invalid();
  _PresentPipeline     = Gpu::PipelineHandle::Invalid();
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _ParamsBuffers[i]  = Gpu::BufferHandle::Invalid();
    _BvhAddrBuffers[i] = Gpu::BufferHandle::Invalid();
  }
  _ParamRingIndex      = 0u;
  _AccumRadianceBuf    = Gpu::BufferHandle::Invalid();
  _DenoisedRadianceBuf = Gpu::BufferHandle::Invalid();
  _AlbedoAovBuf        = Gpu::BufferHandle::Invalid();
  _NormalAovBuf        = Gpu::BufferHandle::Invalid();

  _FilmWidth       = 0u;
  _FilmHeight      = 0u;
  _FrameIndex      = 0u;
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
  if ( ( _FilmWidth == iWidth ) && ( _FilmHeight == iHeight ) && _AccumRadianceBuf.IsValid() )
    return true;

  if ( _AccumRadianceBuf.IsValid() || _DenoisedRadianceBuf.IsValid() || _AlbedoAovBuf.IsValid() || _NormalAovBuf.IsValid() )
    _Device->WaitIdle();

  if ( _AccumRadianceBuf.IsValid() )    _Device->DestroyBuffer(_AccumRadianceBuf);
  if ( _DenoisedRadianceBuf.IsValid() ) _Device->DestroyBuffer(_DenoisedRadianceBuf);
  if ( _AlbedoAovBuf.IsValid() )        _Device->DestroyBuffer(_AlbedoAovBuf);
  if ( _NormalAovBuf.IsValid() )        _Device->DestroyBuffer(_NormalAovBuf);

  const uint64_t bytes = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight) * sizeof(float) * 4u;
  Gpu::BufferDesc desc;
  desc._Size        = bytes;
  desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst;
  desc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;

  _AccumRadianceBuf    = _Device->CreateBuffer(desc);
  _DenoisedRadianceBuf = _Device->CreateBuffer(desc);
  _AlbedoAovBuf        = _Device->CreateBuffer(desc);
  _NormalAovBuf        = _Device->CreateBuffer(desc);

  if ( !_AccumRadianceBuf.IsValid() || !_DenoisedRadianceBuf.IsValid() || !_AlbedoAovBuf.IsValid() || !_NormalAovBuf.IsValid() )
    return false;

  _FilmWidth       = iWidth;
  _FilmHeight      = iHeight;
  _FrameIndex      = 0u;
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
  params._AccumRadianceAddr  = _Device->GetBufferDeviceAddress(_AccumRadianceBuf);
  params._AlbedoAovAddr      = _Device->GetBufferDeviceAddress(_AlbedoAovBuf);
  params._NormalAovAddr      = _Device->GetBufferDeviceAddress(_NormalAovBuf);
  params._EnvMapTexIdx       = iCamera._EnableSkybox ? sceneAddr._EnvMapTexIdx : 0xFFFFFFFFu;
  params._SkyRotationRad     = iCamera._SkyRotationRadians;
  params._Orthographic       = iCamera._Orthographic ? 1u : 0u;
  params._OrthoHeight        = iCamera._OrthoHeight;
  params._EnvMapCdfTexIdx    = iCamera._EnableSkybox ? sceneAddr._EnvMapCdfTexIdx : 0xFFFFFFFFu;
  params._ShowLights         = iSettings._ShowLights ? 1u : 0u;

  _Device->UploadBuffer(paramsBuf, &params, sizeof(params));

  PathTracerPush push;
  push._ParamsAddr = _Device->GetBufferDeviceAddress(paramsBuf);

  const uint32_t gx = ( iWidth  + 7u ) / 8u;
  const uint32_t gy = ( iHeight + 7u ) / 8u;

  ioGraph.AddComputePass(
    ( backend == RayTraceBackend::HardwareRayQuery ) ? "PathTrace_HwRT" : "PathTrace_ComputeBVH",
    {
      Gpu::PassResourceAccess::WriteBuffer(_AccumRadianceBuf, Gpu::ResourceState::StorageReadWrite),
      Gpu::PassResourceAccess::WriteBuffer(_AlbedoAovBuf,     Gpu::ResourceState::StorageReadWrite),
      Gpu::PassResourceAccess::WriteBuffer(_NormalAovBuf,     Gpu::ResourceState::StorageReadWrite)
    },
    [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Dispatch(gx, gy, 1u);
    });

  ++_FrameIndex;
  _HasDenoisedFilm = false;
  return true;
}

void PathTracerPipeline::RecordPresent(
  Gpu::RenderGraph & ioGraph,
  Gpu::TextureHandle iDstTarget,
  uint32_t           iDstWidth,
  uint32_t           iDstHeight,
  float              iExposure,
  bool               iToneMapping )
{
  if ( !_Initialized || !_Device || !_PresentPipeline.IsValid() || !iDstTarget.IsValid() || !_AccumRadianceBuf.IsValid() )
    return;

  const Gpu::BufferHandle srcBuf = ( _HasDenoisedFilm && _DenoisedRadianceBuf.IsValid() )
    ? _DenoisedRadianceBuf
    : _AccumRadianceBuf;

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
  if ( !_Initialized || !_Device || !_AccumRadianceBuf.IsValid() || ( _FilmWidth == 0u ) || ( _FilmHeight == 0u ) )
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

  if ( !_Device->ReadbackBuffer(_AccumRadianceBuf, beauty.data(), byteSize)
    || !_Device->ReadbackBuffer(_AlbedoAovBuf, albedo.data(), byteSize)
    || !_Device->ReadbackBuffer(_NormalAovBuf, normal.data(), byteSize) )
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

  const Gpu::BufferHandle srcBuf = _HasDenoisedFilm ? _DenoisedRadianceBuf : _AccumRadianceBuf;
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
          Gpu::PassResourceAccess::ReadBuffer(_AccumRadianceBuf, Gpu::ResourceState::TransferSrc),
          Gpu::PassResourceAccess::ReadBuffer(_AlbedoAovBuf,     Gpu::ResourceState::TransferSrc),
          Gpu::PassResourceAccess::ReadBuffer(_NormalAovBuf,     Gpu::ResourceState::TransferSrc)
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
  if ( !_Device->ReadbackBuffer(_AccumRadianceBuf, oLinearRgba32f.data(), byteSize) )
    return false;

  if ( iSettings._EnableOidn && OidnDenoiser::IsAvailable() )
  {
    if ( _Oidn.IsInitialized() || _Oidn.Initialize() )
    {
      std::vector<float> albedo(pixelCount * 4u);
      std::vector<float> normal(pixelCount * 4u);
      _Device->ReadbackBuffer(_AlbedoAovBuf, albedo.data(), byteSize);
      _Device->ReadbackBuffer(_NormalAovBuf, normal.data(), byteSize);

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
