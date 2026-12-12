#include "RTRT/Render/DeferredPipeline.h"

#include <cstring>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GPU-aligned Camera & Push Constant Layouts (match Shaders/Slang/Deferred/*.slang)
// ----------------------------------------------------------------------------

namespace
{

struct alignas(16) DeferredCameraGpu
{
  Mat4x4   _ViewProj        = Mat4x4(1.0f);
  Mat4x4   _InvViewProj     = Mat4x4(1.0f);
  Mat4x4   _PrevViewProj    = Mat4x4(1.0f);
  float    _CameraPos[3]    = { 0.0f, 0.0f, 3.0f };
  float    _Near            = 0.1f;
  float    _BackgroundColor[3] = { 0.05f, 0.08f, 0.14f };
  float    _Far             = 200.0f;
  float    _Exposure        = 1.0f;
  uint32_t _ToneMapping     = 1u;
  uint32_t _Pad0            = 0u;
  uint32_t _Pad1            = 0u;
};
static_assert(sizeof(DeferredCameraGpu) == 240u, "DeferredCameraGpu layout check");

struct GBufferPushParams
{
  uint64_t _VerticesAddr     = 0u;
  uint64_t _InstancesAddr    = 0u;
  uint64_t _MaterialsAddr    = 0u;
  uint64_t _CameraAddr       = 0u;
  uint32_t _InstanceIndex    = 0u;
  uint32_t _DefaultSamplerIdx = 0u;
};
static_assert(sizeof(GBufferPushParams) == 40u, "GBufferPushParams layout check");

struct LightingPushParams
{
  uint64_t _LightsAddr         = 0u;
  uint64_t _CameraAddr         = 0u;
  uint32_t _LightCount         = 0u;
  uint32_t _AlbedoMetalTexIdx  = 0u;
  uint32_t _NormalRoughTexIdx  = 0u;
  uint32_t _EmissionViewZTexIdx = 0u;
  uint32_t _DepthTexIdx        = 0u;
  uint32_t _SamplerIdx         = 0u;
};
static_assert(sizeof(LightingPushParams) == 40u, "LightingPushParams layout check");

struct PostProcessPushParams
{
  uint32_t _HdrTexIdx   = 0u;
  uint32_t _SamplerIdx  = 0u;
  float    _Exposure    = 1.0f;
  uint32_t _ToneMapping = 1u;
};
static_assert(sizeof(PostProcessPushParams) == 16u, "PostProcessPushParams layout check");

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

DeferredPipeline::~DeferredPipeline()
{
  Shutdown();
}

bool DeferredPipeline::Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler, std::string * oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "DeferredPipeline::Initialize failed: Gpu::Device is not initialized.";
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

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/Deferred" };

  // 1. G-Buffer MRT Pipeline
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: GBuffer.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexSpirv      = vs._Spirv;
    desc._FragmentSpirv    = fs._Spirv;
    desc._ColorFormats     = {
      Gpu::Format::RGBA8Unorm,   // RT0: Albedo + Metallic
      Gpu::Format::RGBA16Float,  // RT1: Normal + Roughness
      Gpu::Format::RGBA16Float,  // RT2: Emission + LinearViewZ
      Gpu::Format::RG16Float     // RT3: Motion Vectors
    };
    desc._DepthFormat      = Gpu::Format::D32Float;
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = true;
    desc._DepthWriteEnable = true;
    desc._DepthCompareOp   = Gpu::CompareOp::LessOrEqual;
    desc._PushConstantSize = sizeof(GBufferPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_GBuffer";

    _GBufferPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_GBufferPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 2. Deferred PBR Lighting Pipeline
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/Lighting.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/Lighting.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: Lighting.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexSpirv      = vs._Spirv;
    desc._FragmentSpirv    = fs._Spirv;
    desc._ColorFormats     = { Gpu::Format::RGBA16Float };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(LightingPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_Lighting";

    _LightingPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_LightingPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 3. Post-Process Pipeline
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: PostProcess.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexSpirv      = vs._Spirv;
    desc._FragmentSpirv    = fs._Spirv;
    desc._ColorFormats     = { Gpu::Format::RGBA8Unorm };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(PostProcessPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_PostProcess";

    _PostProcessPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_PostProcessPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // Camera BDA buffer & nearest clamp sampler for G-Buffer reads
  Gpu::BufferDesc camBufDesc;
  camBufDesc._Size        = sizeof(DeferredCameraGpu);
  camBufDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  camBufDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
  _CameraBuffer = _Device->CreateBuffer(camBufDesc);

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Nearest;
  sampDesc._MagFilter = Gpu::FilterMode::Nearest;
  sampDesc._MipFilter = Gpu::FilterMode::Nearest;
  sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
  _PointSampler = _Device->CreateSampler(sampDesc);

  if ( !_CameraBuffer.IsValid() || !_PointSampler.IsValid() )
  {
    if ( oError )
      *oError = "DeferredPipeline: failed to create camera buffer or sampler.";
    Shutdown();
    return false;
  }

  _Initialized = true;
  return true;
}

void DeferredPipeline::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _GBufferPipeline.IsValid() )     _Device->DestroyPipeline(_GBufferPipeline);
    if ( _LightingPipeline.IsValid() )    _Device->DestroyPipeline(_LightingPipeline);
    if ( _PostProcessPipeline.IsValid() ) _Device->DestroyPipeline(_PostProcessPipeline);
    if ( _CameraBuffer.IsValid() )        _Device->DestroyBuffer(_CameraBuffer);
    if ( _PointSampler.IsValid() )        _Device->DestroySampler(_PointSampler);
  }

  _GBufferPipeline     = Gpu::PipelineHandle::Invalid();
  _LightingPipeline    = Gpu::PipelineHandle::Invalid();
  _PostProcessPipeline = Gpu::PipelineHandle::Invalid();
  _CameraBuffer        = Gpu::BufferHandle::Invalid();
  _PointSampler        = Gpu::SamplerHandle::Invalid();
  _Device              = nullptr;
  _Initialized         = false;
}

// ----------------------------------------------------------------------------
// Frame Recording
// ----------------------------------------------------------------------------

void DeferredPipeline::RecordFrame(
  Gpu::RenderGraph &         ioGraph,
  GpuScene &                 iScene,
  const DeferredCameraData & iCamera,
  uint32_t                   iWidth,
  uint32_t                   iHeight,
  Gpu::TextureHandle         iFinalOutput )
{
  if ( !_Initialized || !_Device || !iFinalOutput.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return;

  // Upload per-frame camera block
  DeferredCameraGpu camGpu;
  camGpu._ViewProj           = iCamera._ViewProj;
  camGpu._InvViewProj        = iCamera._InvViewProj;
  camGpu._PrevViewProj       = iCamera._PrevViewProj;
  camGpu._CameraPos[0]       = iCamera._CameraPos.x;
  camGpu._CameraPos[1]       = iCamera._CameraPos.y;
  camGpu._CameraPos[2]       = iCamera._CameraPos.z;
  camGpu._Near               = iCamera._Near;
  camGpu._BackgroundColor[0] = iCamera._BackgroundColor.x;
  camGpu._BackgroundColor[1] = iCamera._BackgroundColor.y;
  camGpu._BackgroundColor[2] = iCamera._BackgroundColor.z;
  camGpu._Far                = iCamera._Far;
  camGpu._Exposure           = iCamera._Exposure;
  camGpu._ToneMapping        = iCamera._ToneMapping ? 1u : 0u;
  _Device->UploadBuffer(_CameraBuffer, &camGpu, sizeof(camGpu));

  // Optional GPU skinning compute pass before G-Buffer
  iScene.RecordSkinningPasses(ioGraph);

  // Allocate / reuse transient G-Buffer + HDR targets
  auto makeTargetDesc = [&]( Gpu::Format iFmt, Gpu::TextureUsage iUsage, const char * iName ) {
    Gpu::TextureDesc d;
    d._Width     = iWidth;
    d._Height    = iHeight;
    d._Format    = iFmt;
    d._Usage     = iUsage | Gpu::TextureUsage::Sampled;
    d._DebugName = iName;
    return d;
  };

  const Gpu::TextureHandle rtAlbedoMetal   = ioGraph.CreateTransientTexture(*_Device, "GBufferAlbedoMetal",   makeTargetDesc(Gpu::Format::RGBA8Unorm,  Gpu::TextureUsage::ColorAttachment,        "GBufferAlbedoMetal"));
  const Gpu::TextureHandle rtNormalRough   = ioGraph.CreateTransientTexture(*_Device, "GBufferNormalRough",   makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferNormalRough"));
  const Gpu::TextureHandle rtEmissionViewZ = ioGraph.CreateTransientTexture(*_Device, "GBufferEmissionViewZ", makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferEmissionViewZ"));
  const Gpu::TextureHandle rtMotion        = ioGraph.CreateTransientTexture(*_Device, "GBufferMotion",        makeTargetDesc(Gpu::Format::RG16Float,   Gpu::TextureUsage::ColorAttachment,        "GBufferMotion"));
  const Gpu::TextureHandle rtDepth         = ioGraph.CreateTransientTexture(*_Device, "GBufferDepth",         makeTargetDesc(Gpu::Format::D32Float,    Gpu::TextureUsage::DepthStencilAttachment, "GBufferDepth"));
  const Gpu::TextureHandle rtHdr           = ioGraph.CreateTransientTexture(*_Device, "DeferredHDR",          makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "DeferredHDR"));

  const GpuSceneAddresses & addr = iScene.GetAddresses();
  const uint64_t cameraAddr      = _Device->GetBufferDeviceAddress(_CameraBuffer);
  const uint32_t pointSamplerIdx = _Device->GetBindlessSamplerIndex(_PointSampler);

  // Pass 1: G-Buffer MRT
  {
    const std::vector<GpuInstanceData> instances = iScene.GetCpuInstances();
    const Gpu::BufferHandle indexBuffer          = iScene.GetIndexBuffer();
    const Gpu::PipelineHandle pipe               = _GBufferPipeline;

    ioGraph.AddGraphicsPass(
      "Deferred_GBuffer",
      {
        Gpu::PassResourceAccess::WriteTexture(rtAlbedoMetal,   Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtNormalRough,   Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtEmissionViewZ, Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtMotion,        Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtDepth,         Gpu::ResourceState::DepthStencilWrite)
      },
      [pipe, addr, cameraAddr, indexBuffer, instances, iWidth, iHeight,
       rtAlbedoMetal, rtNormalRough, rtEmissionViewZ, rtMotion, rtDepth]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0; c0._Texture = rtAlbedoMetal;   c0._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c1; c1._Texture = rtNormalRough;   c1._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c2; c2._Texture = rtEmissionViewZ; c2._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c3; c3._Texture = rtMotion;        c3._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassDepthAttachment depthAtt;
        depthAtt._Texture    = rtDepth;
        depthAtt._LoadOp     = Gpu::LoadOp::Clear;
        depthAtt._ClearDepth = 1.0f;

        ioCmd.BeginRendering(iWidth, iHeight, { c0, c1, c2, c3 }, &depthAtt);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);

        if ( indexBuffer.IsValid() && !instances.empty() )
        {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.BindIndexBuffer(indexBuffer, false, 0u);

          for ( uint32_t idx = 0u; idx < static_cast<uint32_t>(instances.size()); ++idx )
          {
            const GpuInstanceData & inst = instances[idx];
            if ( ( inst._Visible == 0u ) || ( inst._IndexCount == 0u ) )
              continue;

            GBufferPushParams push;
            push._VerticesAddr      = addr._VerticesAddr;
            push._InstancesAddr     = addr._InstancesAddr;
            push._MaterialsAddr     = addr._MaterialsAddr;
            push._CameraAddr        = cameraAddr;
            push._InstanceIndex     = idx;
            push._DefaultSamplerIdx = addr._DefaultSamplerIdx;

            ioCmd.PushConstants(pipe, &push, sizeof(push));
            ioCmd.DrawIndexed(inst._IndexCount, 1u, inst._IndexOffset, 0, 0u);
          }
        }

        ioCmd.EndRendering();
      });
  }

  // Pass 2: Deferred PBR Lighting
  {
    const Gpu::PipelineHandle pipe = _LightingPipeline;
    LightingPushParams push;
    push._LightsAddr          = addr._LightsAddr;
    push._CameraAddr          = cameraAddr;
    push._LightCount          = addr._LightCount;
    push._AlbedoMetalTexIdx   = _Device->GetBindlessTextureIndex(rtAlbedoMetal);
    push._NormalRoughTexIdx   = _Device->GetBindlessTextureIndex(rtNormalRough);
    push._EmissionViewZTexIdx = _Device->GetBindlessTextureIndex(rtEmissionViewZ);
    push._DepthTexIdx         = _Device->GetBindlessTextureIndex(rtDepth);
    push._SamplerIdx          = pointSamplerIdx;

    ioGraph.AddGraphicsPass(
      "Deferred_Lighting",
      {
        Gpu::PassResourceAccess::ReadTexture(rtAlbedoMetal,   Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtNormalRough,   Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtEmissionViewZ, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtDepth,         Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(rtHdr,          Gpu::ResourceState::ColorAttachment)
      },
      [pipe, push, iWidth, iHeight, rtHdr]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0;
        c0._Texture = rtHdr;
        c0._LoadOp  = Gpu::LoadOp::DontCare;

        ioCmd.BeginRendering(iWidth, iHeight, { c0 });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Draw(3u);
        ioCmd.EndRendering();
      });
  }

  // Pass 3: Post-Process (Exposure + ACES ToneMapping + Linear->sRGB)
  {
    const Gpu::PipelineHandle pipe = _PostProcessPipeline;
    PostProcessPushParams push;
    push._HdrTexIdx   = _Device->GetBindlessTextureIndex(rtHdr);
    push._SamplerIdx  = pointSamplerIdx;
    push._Exposure    = iCamera._Exposure;
    push._ToneMapping = iCamera._ToneMapping ? 1u : 0u;

    ioGraph.AddGraphicsPass(
      "Deferred_PostProcess",
      {
        Gpu::PassResourceAccess::ReadTexture(rtHdr,         Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(iFinalOutput, Gpu::ResourceState::ColorAttachment)
      },
      [pipe, push, iWidth, iHeight, iFinalOutput]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0;
        c0._Texture = iFinalOutput;
        c0._LoadOp  = Gpu::LoadOp::DontCare;

        ioCmd.BeginRendering(iWidth, iHeight, { c0 });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Draw(3u);
        ioCmd.EndRendering();
      });
  }
}

// ----------------------------------------------------------------------------
// Headless CPU Image Readback Helper
// ----------------------------------------------------------------------------

bool DeferredPipeline::RenderToCpuImage(
  GpuScene &                 iScene,
  const DeferredCameraData & iCamera,
  uint32_t                   iWidth,
  uint32_t                   iHeight,
  std::vector<uint8_t> &     oRgba8 )
{
  if ( !_Initialized || !_Device || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  Gpu::TextureDesc outDesc;
  outDesc._Width     = iWidth;
  outDesc._Height    = iHeight;
  outDesc._Format    = Gpu::Format::RGBA8Unorm;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  outDesc._DebugName = "DeferredHeadlessOut";
  Gpu::TextureHandle outTex = _Device->CreateTexture(outDesc);
  if ( !outTex.IsValid() )
    return false;

  const size_t byteSize = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight) * 4u;
  Gpu::BufferDesc readbackDesc;
  readbackDesc._Size        = byteSize;
  readbackDesc._Usage       = Gpu::BufferUsage::TransferDst;
  readbackDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle readbackBuf = _Device->CreateBuffer(readbackDesc);
  if ( !readbackBuf.IsValid() )
  {
    _Device->DestroyTexture(outTex);
    return false;
  }

  Gpu::RenderGraph graph;
  graph.ImportTexture("FinalOut", outTex, Gpu::ResourceState::Undefined);
  RecordFrame(graph, iScene, iCamera, iWidth, iHeight, outTex);
  graph.AddTransferPass(
    "ReadbackCopy",
    { Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc) },
    [outTex, readbackBuf]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyTextureToBuffer(outTex, readbackBuf, 0u);
    });
  graph.Compile();

  const bool execOk = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(*_Device, ioCmd, true);
  });

  if ( execOk )
  {
    graph.CollectTimestamps(*_Device);
    _LastTimings = graph.GetLastPassTimings();

    oRgba8.resize(byteSize);
    _Device->ReadbackBuffer(readbackBuf, oRgba8.data(), byteSize);
  }

  graph.DestroyTransientResources(*_Device);
  _Device->DestroyBuffer(readbackBuf);
  _Device->DestroyTexture(outTex);
  return execOk;
}

} // namespace RTRT::Render
