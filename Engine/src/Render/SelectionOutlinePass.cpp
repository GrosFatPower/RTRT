#include "RTRT/Render/SelectionOutlinePass.h"

#include <algorithm>
#include <cmath>

namespace RTRT::Render
{

namespace
{

struct alignas(16) SelectionMaskPushParams
{
  uint64_t _VerticesAddr  = 0u;
  uint64_t _InstancesAddr = 0u;
  Mat4x4   _ViewProj      = Mat4x4(1.0f);
  uint32_t _InstanceIndex = 0u;
  uint32_t _Pad0          = 0u;
  uint32_t _Pad1          = 0u;
  uint32_t _Pad2          = 0u;
};
static_assert(sizeof(SelectionMaskPushParams) == 96u, "SelectionMaskPushParams layout check");

struct alignas(16) SelectionOutlinePushParams
{
  uint32_t _MaskTexIdx  = 0u;
  uint32_t _SamplerIdx  = 0u;
  uint32_t _Width       = 1u;
  uint32_t _Height      = 1u;
  float    _ColorR      = 1.0f;
  float    _ColorG      = 0.55f;
  float    _ColorB      = 0.08f;
  float    _Alpha       = 1.0f;
  float    _ThicknessPx = 2.5f;
  float    _Pad0        = 0.0f;
  uint32_t _Pad1        = 0u;
  uint32_t _Pad2        = 0u;
};
static_assert(sizeof(SelectionOutlinePushParams) == 48u, "SelectionOutlinePushParams layout check");

float SrgbChannelToLinear( float iVal )
{
  const float c = std::clamp(iVal, 0.0f, 1.0f);
  return ( c <= 0.04045f ) ? ( c / 12.92f ) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

SelectionOutlinePass::~SelectionOutlinePass()
{
  Shutdown();
}

bool SelectionOutlinePass::Initialize(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  Gpu::Format          iTargetFormat,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "SelectionOutlinePass::Initialize failed: Gpu::Device not initialized.";
    return false;
  }

  Shutdown();
  _Device       = &iDevice;
  _TargetFormat = iTargetFormat;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/PostProcess" };

  // 1. Mask rasterization pipeline (R8Unorm, no culling, no depth test)
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/PostProcess/SelectionMask.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/PostProcess/SelectionMask.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "SelectionOutlinePass: SelectionMask.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc pipeDesc;
    pipeDesc._VertexShader     = vs.ToShaderBlob();
    pipeDesc._FragmentShader   = fs.ToShaderBlob();
    pipeDesc._ColorFormats     = { Gpu::Format::R8Unorm };
    pipeDesc._CullMode         = Gpu::CullMode::None;
    pipeDesc._DepthTestEnable  = false;
    pipeDesc._DepthWriteEnable = false;
    pipeDesc._BlendMode        = Gpu::BlendMode::None;
    pipeDesc._PushConstantSize = sizeof(SelectionMaskPushParams);
    pipeDesc._UseBindlessSet   = true;
    pipeDesc._DebugName        = "SelectionMaskPipeline";

    _MaskPipeline = _Device->CreateGraphicsPipeline(pipeDesc, oError);
    if ( !_MaskPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 2. Fullscreen silhouette edge composite pipeline (AlphaBlend onto target)
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/PostProcess/SelectionOutline.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/PostProcess/SelectionOutline.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "SelectionOutlinePass: SelectionOutline.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc pipeDesc;
    pipeDesc._VertexShader     = vs.ToShaderBlob();
    pipeDesc._FragmentShader   = fs.ToShaderBlob();
    pipeDesc._ColorFormats     = { _TargetFormat };
    pipeDesc._CullMode         = Gpu::CullMode::None;
    pipeDesc._DepthTestEnable  = false;
    pipeDesc._DepthWriteEnable = false;
    pipeDesc._BlendMode        = Gpu::BlendMode::AlphaBlend;
    pipeDesc._PushConstantSize = sizeof(SelectionOutlinePushParams);
    pipeDesc._UseBindlessSet   = true;
    pipeDesc._DebugName        = "SelectionOutlinePipeline";

    _OutlinePipeline = _Device->CreateGraphicsPipeline(pipeDesc, oError);
    if ( !_OutlinePipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Nearest;
  sampDesc._MagFilter = Gpu::FilterMode::Nearest;
  sampDesc._MipFilter = Gpu::FilterMode::Nearest;
  sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
  sampDesc._DebugName = "SelectionOutlinePointSampler";
  _PointSampler = _Device->CreateSampler(sampDesc);
  if ( !_PointSampler.IsValid() )
  {
    Shutdown();
    return false;
  }

  _Initialized = true;
  return true;
}

void SelectionOutlinePass::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _MaskPipeline.IsValid() )    _Device->DestroyPipeline(_MaskPipeline);
    if ( _OutlinePipeline.IsValid() ) _Device->DestroyPipeline(_OutlinePipeline);
    if ( _PointSampler.IsValid() )    _Device->DestroySampler(_PointSampler);
  }

  _MaskPipeline    = Gpu::PipelineHandle::Invalid();
  _OutlinePipeline = Gpu::PipelineHandle::Invalid();
  _PointSampler    = Gpu::SamplerHandle::Invalid();
  _Device          = nullptr;
  _Initialized     = false;
}

// ----------------------------------------------------------------------------
// Frame Recording
// ----------------------------------------------------------------------------

void SelectionOutlinePass::RecordPass(
  Gpu::RenderGraph &               ioGraph,
  const GpuScene &                 iScene,
  const Mat4x4 &                   iViewProj,
  const std::vector<uint32_t> &    iSelectedInstances,
  Gpu::TextureHandle               iDstTarget,
  uint32_t                         iWidth,
  uint32_t                         iHeight,
  const SelectionOutlineSettings & iSettings )
{
  if ( !_Initialized || !_Device || !iSettings._Enabled || iSelectedInstances.empty() ||
       !iDstTarget.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
  {
    return;
  }

  const Gpu::BufferHandle indexBuffer = iScene.GetIndexBuffer();
  const GpuSceneAddresses & addr      = iScene.GetAddresses();
  const auto & cpuInstances           = iScene.GetCpuInstances();
  if ( !indexBuffer.IsValid() || ( addr._VerticesAddr == 0u ) || ( addr._InstancesAddr == 0u ) || cpuInstances.empty() )
    return;

  struct DrawItem
  {
    uint32_t _InstanceIdx = 0u;
    uint32_t _IndexOffset = 0u;
    uint32_t _IndexCount  = 0u;
  };

  std::vector<DrawItem> draws;
  draws.reserve(iSelectedInstances.size());
  for ( uint32_t idx : iSelectedInstances )
  {
    if ( idx >= static_cast<uint32_t>(cpuInstances.size()) )
      continue;
    const GpuInstanceData & inst = cpuInstances[idx];
    if ( ( inst._Visible == 0u ) || ( inst._IndexCount == 0u ) )
      continue;
    draws.push_back(DrawItem{ idx, inst._IndexOffset, inst._IndexCount });
  }

  if ( draws.empty() )
    return;

  Gpu::TextureDesc maskDesc;
  maskDesc._Width     = iWidth;
  maskDesc._Height    = iHeight;
  maskDesc._Format    = Gpu::Format::R8Unorm;
  maskDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::Sampled;
  maskDesc._DebugName = "SelectionOutlineMask";
  const Gpu::TextureHandle maskTex = ioGraph.CreateTransientTexture(*_Device, "SelectionOutlineMask", maskDesc);
  if ( !maskTex.IsValid() )
    return;

  // Pass 1: Rasterize selected mesh instance(s) into R8Unorm mask
  {
    const Gpu::PipelineHandle maskPipe = _MaskPipeline;
    const uint64_t verticesAddr        = addr._VerticesAddr;
    const uint64_t instancesAddr       = addr._InstancesAddr;

    ioGraph.AddGraphicsPass(
      "Selection_Mask",
      {
        Gpu::PassResourceAccess::WriteTexture(maskTex, Gpu::ResourceState::ColorAttachment)
      },
      [maskPipe, indexBuffer, verticesAddr, instancesAddr, iViewProj, draws, maskTex, iWidth, iHeight]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment att;
        att._Texture       = maskTex;
        att._LoadOp        = Gpu::LoadOp::Clear;
        att._StoreOp       = Gpu::StoreOp::Store;
        att._ClearColor[0] = 0.0f;
        att._ClearColor[1] = 0.0f;
        att._ClearColor[2] = 0.0f;
        att._ClearColor[3] = 0.0f;

        ioCmd.BeginRendering(iWidth, iHeight, { att });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);
        ioCmd.BindPipeline(maskPipe);
        ioCmd.BindBindlessSet(maskPipe, 0u);
        ioCmd.BindIndexBuffer(indexBuffer, false, 0u);

        SelectionMaskPushParams push;
        push._VerticesAddr  = verticesAddr;
        push._InstancesAddr = instancesAddr;
        push._ViewProj      = iViewProj;

        for ( const DrawItem & item : draws )
        {
          push._InstanceIndex = item._InstanceIdx;
          ioCmd.PushConstants(maskPipe, &push, sizeof(push));
          ioCmd.DrawIndexed(item._IndexCount, 1u, item._IndexOffset, 0, 0u);
        }

        ioCmd.EndRendering();
      });
  }

  // Pass 2: Fullscreen silhouette edge detection + alpha-blend onto target
  {
    const Gpu::PipelineHandle outlinePipe = _OutlinePipeline;
    const bool isSrgbTarget = ( _TargetFormat == Gpu::Format::RGBA8Srgb ) || ( _TargetFormat == Gpu::Format::BGRA8Srgb );

    SelectionOutlinePushParams push;
    push._MaskTexIdx  = _Device->GetBindlessTextureIndex(maskTex);
    push._SamplerIdx  = _Device->GetBindlessSamplerIndex(_PointSampler);
    push._Width       = iWidth;
    push._Height      = iHeight;
    push._ColorR      = isSrgbTarget ? SrgbChannelToLinear(iSettings._Color.x) : iSettings._Color.x;
    push._ColorG      = isSrgbTarget ? SrgbChannelToLinear(iSettings._Color.y) : iSettings._Color.y;
    push._ColorB      = isSrgbTarget ? SrgbChannelToLinear(iSettings._Color.z) : iSettings._Color.z;
    push._Alpha       = std::clamp(iSettings._Alpha, 0.0f, 1.0f);
    push._ThicknessPx = std::clamp(iSettings._ThicknessPx, 1.0f, 6.0f);

    ioGraph.AddGraphicsPass(
      "Selection_Outline",
      {
        Gpu::PassResourceAccess::ReadTexture(maskTex,    Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(iDstTarget, Gpu::ResourceState::ColorAttachment)
      },
      [outlinePipe, push, iDstTarget, iWidth, iHeight]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment att;
        att._Texture = iDstTarget;
        att._LoadOp  = Gpu::LoadOp::Load;
        att._StoreOp = Gpu::StoreOp::Store;

        ioCmd.BeginRendering(iWidth, iHeight, { att });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);
        ioCmd.BindPipeline(outlinePipe);
        ioCmd.BindBindlessSet(outlinePipe, 0u);
        ioCmd.PushConstants(outlinePipe, &push, sizeof(push));
        ioCmd.Draw(3u);
        ioCmd.EndRendering();
      });
  }
}

} // namespace RTRT::Render
