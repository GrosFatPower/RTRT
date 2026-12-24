#include "RTRT/Gpu/CommandList.h"
#include "Gpu/Metal/MetalInternal.h"

#include <algorithm>
#include <cstring>

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

namespace
{

MTL::LoadAction ToMtlLoadAction( LoadOp iOp )
{
  switch ( iOp )
  {
    case LoadOp::Clear:    return MTL::LoadActionClear;
    case LoadOp::DontCare: return MTL::LoadActionDontCare;
    case LoadOp::Load:
    default:               return MTL::LoadActionLoad;
  }
}

MTL::StoreAction ToMtlStoreAction( StoreOp iOp )
{
  return ( iOp == StoreOp::DontCare ) ? MTL::StoreActionDontCare : MTL::StoreActionStore;
}

void CloseEncoderWithFence( MetalCommandContext * ioCtx, Device::Impl * iImpl )
{
  if ( !ioCtx )
    return;

  if ( ioCtx->_RenderEncoder )
  {
    if ( iImpl && iImpl->_PassFence )
      ioCtx->_RenderEncoder->updateFence(iImpl->_PassFence, MTL::RenderStageFragment);
  }
  else if ( ioCtx->_ComputeEncoder )
  {
    if ( iImpl && iImpl->_PassFence )
      ioCtx->_ComputeEncoder->updateFence(iImpl->_PassFence);
  }
  else if ( ioCtx->_BlitEncoder )
  {
    if ( iImpl && iImpl->_PassFence )
      ioCtx->_BlitEncoder->updateFence(iImpl->_PassFence);
  }

  ioCtx->EndActiveEncoder();
}

MTL::ComputeCommandEncoder * EnsureComputeEncoder( MetalCommandContext * ioCtx, Device::Impl * iImpl )
{
  if ( !ioCtx || !ioCtx->_CmdBuf || !iImpl )
    return nullptr;

  if ( ( ioCtx->_ActiveKind == ActiveEncoderKind::Compute ) && ioCtx->_ComputeEncoder )
  {
    if ( ioCtx->_NeedsBarrier )
    {
      ioCtx->_ComputeEncoder->memoryBarrier(MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures);
      ioCtx->_NeedsBarrier = false;
    }
    return ioCtx->_ComputeEncoder;
  }

  CloseEncoderWithFence(ioCtx, iImpl);

  if ( iImpl->_TimestampSampleBuffer
    && ( ioCtx->_PendingStartTimestamp != 0xFFFFFFFFu )
    && iImpl->_Device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) )
  {
    NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
    MTL::ComputePassDescriptor * cpd = MTL::ComputePassDescriptor::computePassDescriptor();
    MTL::ComputePassSampleBufferAttachmentDescriptor * sb = cpd->sampleBufferAttachments()->object(0);
    sb->setSampleBuffer(iImpl->_TimestampSampleBuffer);
    sb->setStartOfEncoderSampleIndex(ioCtx->_PendingStartTimestamp);
    sb->setEndOfEncoderSampleIndex(ioCtx->_PendingEndTimestamp);
    ioCtx->_ComputeEncoder = ioCtx->_CmdBuf->computeCommandEncoder(cpd);
    if ( ioCtx->_ComputeEncoder )
      ioCtx->_ComputeEncoder->retain();
    pool->release();
  }
  else
  {
    ioCtx->_ComputeEncoder = ioCtx->_CmdBuf->computeCommandEncoder();
    if ( ioCtx->_ComputeEncoder )
      ioCtx->_ComputeEncoder->retain();
  }

  if ( !ioCtx->_ComputeEncoder )
    return nullptr;

  ioCtx->_ActiveKind = ActiveEncoderKind::Compute;
  if ( iImpl->_PassFence )
    ioCtx->_ComputeEncoder->waitForFence(iImpl->_PassFence);
  iImpl->ApplyResidency(ioCtx->_ComputeEncoder);
  ioCtx->_ResidencyApplied = true;
  ioCtx->_NeedsBarrier     = false;
  return ioCtx->_ComputeEncoder;
}

MTL::BlitCommandEncoder * EnsureBlitEncoder( MetalCommandContext * ioCtx, Device::Impl * iImpl )
{
  if ( !ioCtx || !ioCtx->_CmdBuf || !iImpl )
    return nullptr;

  if ( ( ioCtx->_ActiveKind == ActiveEncoderKind::Blit ) && ioCtx->_BlitEncoder )
    return ioCtx->_BlitEncoder;

  CloseEncoderWithFence(ioCtx, iImpl);

  if ( iImpl->_TimestampSampleBuffer
    && ( ioCtx->_PendingStartTimestamp != 0xFFFFFFFFu )
    && iImpl->_Device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) )
  {
    NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
    MTL::BlitPassDescriptor * bpd = MTL::BlitPassDescriptor::blitPassDescriptor();
    MTL::BlitPassSampleBufferAttachmentDescriptor * sb = bpd->sampleBufferAttachments()->object(0);
    sb->setSampleBuffer(iImpl->_TimestampSampleBuffer);
    sb->setStartOfEncoderSampleIndex(ioCtx->_PendingStartTimestamp);
    sb->setEndOfEncoderSampleIndex(ioCtx->_PendingEndTimestamp);
    ioCtx->_BlitEncoder = ioCtx->_CmdBuf->blitCommandEncoder(bpd);
    if ( ioCtx->_BlitEncoder )
      ioCtx->_BlitEncoder->retain();
    pool->release();
  }
  else
  {
    ioCtx->_BlitEncoder = ioCtx->_CmdBuf->blitCommandEncoder();
    if ( ioCtx->_BlitEncoder )
      ioCtx->_BlitEncoder->retain();
  }

  if ( !ioCtx->_BlitEncoder )
    return nullptr;

  ioCtx->_ActiveKind = ActiveEncoderKind::Blit;
  if ( iImpl->_PassFence )
    ioCtx->_BlitEncoder->waitForFence(iImpl->_PassFence);
  ioCtx->_NeedsBarrier = false;
  return ioCtx->_BlitEncoder;
}

} // namespace

// ----------------------------------------------------------------------------
// CommandList (Metal 3.2+ Lazy Encoder Wrapper)
// ----------------------------------------------------------------------------

CommandList::CommandList( Device * iDevice, void * iNativeCommandBuffer )
  : _Device(iDevice)
  , _NativeCmd(iNativeCommandBuffer)
{
}

void * CommandList::GetNativeCommandBuffer() const
{
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  return ctx ? ctx->_CmdBuf : nullptr;
}

void * CommandList::GetNativeRenderEncoder() const
{
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  return ctx ? ctx->_RenderEncoder : nullptr;
}

void CommandList::BeginRendering(
  uint32_t                                       iWidth,
  uint32_t                                       iHeight,
  const std::vector<RenderPassColorAttachment> & iColorAttachments,
  const RenderPassDepthAttachment *              iDepthAttachment )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !ctx->_CmdBuf )
    return;

  CloseEncoderWithFence(ctx, impl);

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::RenderPassDescriptor * rpd = MTL::RenderPassDescriptor::renderPassDescriptor();

  uint32_t colorIdx = 0u;
  for ( const RenderPassColorAttachment & att : iColorAttachments )
  {
    const GpuTextureRecord * tex = impl->_TextureAlloc.IsAlive(att._Texture)
      ? impl->_Textures.TryGet(att._Texture)
      : nullptr;
    if ( !tex || !tex->_Texture )
      continue;

    MTL::RenderPassColorAttachmentDescriptor * ca = rpd->colorAttachments()->object(colorIdx++);
    ca->setTexture(tex->_Texture);
    ca->setLoadAction(ToMtlLoadAction(att._LoadOp));
    ca->setStoreAction(ToMtlStoreAction(att._StoreOp));
    ca->setClearColor(MTL::ClearColor::Make(
      att._ClearColor[0],
      att._ClearColor[1],
      att._ClearColor[2],
      att._ClearColor[3]));
  }

  if ( iDepthAttachment && impl->_TextureAlloc.IsAlive(iDepthAttachment->_Texture) )
  {
    const GpuTextureRecord * dtex = impl->_Textures.TryGet(iDepthAttachment->_Texture);
    if ( dtex && dtex->_Texture )
    {
      MTL::RenderPassDepthAttachmentDescriptor * da = rpd->depthAttachment();
      da->setTexture(dtex->_Texture);
      da->setLoadAction(ToMtlLoadAction(iDepthAttachment->_LoadOp));
      da->setStoreAction(ToMtlStoreAction(iDepthAttachment->_StoreOp));
      da->setClearDepth(iDepthAttachment->_ClearDepth);

      if ( dtex->_Desc._Format == Format::D24UnormS8Uint )
      {
        MTL::RenderPassStencilAttachmentDescriptor * sa = rpd->stencilAttachment();
        sa->setTexture(dtex->_Texture);
        sa->setLoadAction(ToMtlLoadAction(iDepthAttachment->_LoadOp));
        sa->setStoreAction(ToMtlStoreAction(iDepthAttachment->_StoreOp));
        sa->setClearStencil(iDepthAttachment->_ClearStencil);
      }
    }
  }

  if ( impl->_TimestampSampleBuffer
    && ( ctx->_PendingStartTimestamp != 0xFFFFFFFFu )
    && impl->_Device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) )
  {
    MTL::RenderPassSampleBufferAttachmentDescriptor * sb = rpd->sampleBufferAttachments()->object(0);
    sb->setSampleBuffer(impl->_TimestampSampleBuffer);
    sb->setStartOfVertexSampleIndex(ctx->_PendingStartTimestamp);
    sb->setEndOfFragmentSampleIndex(ctx->_PendingEndTimestamp);
  }

  ctx->_RenderEncoder = ctx->_CmdBuf->renderCommandEncoder(rpd);
  if ( ctx->_RenderEncoder )
  {
    ctx->_RenderEncoder->retain();
    ctx->_ActiveKind = ActiveEncoderKind::Render;
    // ClipPosToApi() negates Y (flip #2) and Metal viewport maps Y-up to Y-down (flip #3),
    // matching Vulkan's single proj[1][1]*=-1 flip in framebuffer space -> CounterClockwise.
    ctx->_RenderEncoder->setFrontFacingWinding(MTL::WindingCounterClockwise);
    ctx->_RenderEncoder->setViewport(MTL::Viewport{
      0.0,
      0.0,
      static_cast<double>(std::max(1u, iWidth)),
      static_cast<double>(std::max(1u, iHeight)),
      0.0,
      1.0
    });
    ctx->_RenderEncoder->setScissorRect(MTL::ScissorRect{
      0u,
      0u,
      std::max(1u, iWidth),
      std::max(1u, iHeight)
    });

    if ( impl->_PassFence )
      ctx->_RenderEncoder->waitForFence(impl->_PassFence, MTL::RenderStageVertex | MTL::RenderStageFragment);

    impl->ApplyResidency(ctx->_RenderEncoder);
    ctx->_ResidencyApplied = true;
    ctx->_NeedsBarrier     = false;
  }

  pool->release();
}

void CommandList::EndRendering()
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx || ( ctx->_ActiveKind != ActiveEncoderKind::Render ) )
    return;

  CloseEncoderWithFence(ctx, impl);
  ctx->_BoundPipeline = nullptr;
}

void CommandList::SetViewport( float iX, float iY, float iWidth, float iHeight, float iMinDepth, float iMaxDepth )
{
  if ( !IsValid() )
    return;
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx || !ctx->_RenderEncoder )
    return;

  ctx->_RenderEncoder->setViewport(MTL::Viewport{
    static_cast<double>(iX),
    static_cast<double>(iY),
    static_cast<double>(std::max(1.0f, iWidth)),
    static_cast<double>(std::max(1.0f, iHeight)),
    static_cast<double>(iMinDepth),
    static_cast<double>(iMaxDepth)
  });
}

void CommandList::SetScissor( int32_t iX, int32_t iY, uint32_t iWidth, uint32_t iHeight )
{
  if ( !IsValid() )
    return;
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx || !ctx->_RenderEncoder )
    return;

  const NS::UInteger x = ( iX > 0 ) ? static_cast<NS::UInteger>(iX) : 0u;
  const NS::UInteger y = ( iY > 0 ) ? static_cast<NS::UInteger>(iY) : 0u;
  ctx->_RenderEncoder->setScissorRect(MTL::ScissorRect{ x, y, iWidth, iHeight });
}

void CommandList::BindPipeline( PipelineHandle iPipeline )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_PipelineAlloc.IsAlive(iPipeline) )
    return;

  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;

  if ( rec->_IsCompute )
  {
    MTL::ComputeCommandEncoder * enc = EnsureComputeEncoder(ctx, impl);
    if ( !enc || !rec->_ComputePipeline )
      return;
    enc->setComputePipelineState(rec->_ComputePipeline);
    ctx->_BoundPipeline = rec;
  }
  else
  {
    if ( !ctx->_RenderEncoder || !rec->_RenderPipeline )
      return;
    ctx->_RenderEncoder->setRenderPipelineState(rec->_RenderPipeline);
    if ( rec->_DepthStencilState )
      ctx->_RenderEncoder->setDepthStencilState(rec->_DepthStencilState);
    ctx->_RenderEncoder->setCullMode(rec->_CullMode);
    ctx->_BoundPipeline = rec;
  }
}

void CommandList::BindBindlessSet( PipelineHandle iPipeline, uint32_t iSetIndex )
{
  (void)iSetIndex;
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_BindlessArgBuffer || !impl->_PipelineAlloc.IsAlive(iPipeline) )
    return;

  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;

  if ( rec->_IsCompute )
  {
    if ( rec->_BindlessBufferIndex != ShaderBlob::kInvalidBufferIndex )
    {
      MTL::ComputeCommandEncoder * enc = EnsureComputeEncoder(ctx, impl);
      if ( enc )
        enc->setBuffer(impl->_BindlessArgBuffer, 0u, rec->_BindlessBufferIndex);
    }
  }
  else if ( ctx->_RenderEncoder )
  {
    if ( rec->_VsBindlessBufferIndex != ShaderBlob::kInvalidBufferIndex )
      ctx->_RenderEncoder->setVertexBuffer(impl->_BindlessArgBuffer, 0u, rec->_VsBindlessBufferIndex);
    if ( rec->_FsBindlessBufferIndex != ShaderBlob::kInvalidBufferIndex )
      ctx->_RenderEncoder->setFragmentBuffer(impl->_BindlessArgBuffer, 0u, rec->_FsBindlessBufferIndex);
  }
}

void CommandList::PushConstants( PipelineHandle iPipeline, const void * iData, uint32_t iSize, uint32_t iOffset )
{
  if ( !IsValid() || !iData || ( iSize == 0u ) )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_PipelineAlloc.IsAlive(iPipeline) )
    return;

  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;

  if ( ( iOffset + iSize ) > sizeof(ctx->_PushStaging) )
    return;

  std::memcpy(ctx->_PushStaging + iOffset, iData, iSize);
  const uint32_t totalSize = std::min<uint32_t>(
    static_cast<uint32_t>(sizeof(ctx->_PushStaging)),
    std::max(rec->_PushConstantSize, iOffset + iSize));

  if ( rec->_IsCompute )
  {
    if ( rec->_PushConstantBufferIndex != ShaderBlob::kInvalidBufferIndex )
    {
      MTL::ComputeCommandEncoder * enc = EnsureComputeEncoder(ctx, impl);
      if ( enc )
        enc->setBytes(ctx->_PushStaging, totalSize, rec->_PushConstantBufferIndex);
    }
  }
  else if ( ctx->_RenderEncoder )
  {
    if ( rec->_VsPushConstantBufferIndex != ShaderBlob::kInvalidBufferIndex )
      ctx->_RenderEncoder->setVertexBytes(ctx->_PushStaging, totalSize, rec->_VsPushConstantBufferIndex);
    if ( rec->_FsPushConstantBufferIndex != ShaderBlob::kInvalidBufferIndex )
      ctx->_RenderEncoder->setFragmentBytes(ctx->_PushStaging, totalSize, rec->_FsPushConstantBufferIndex);
  }
}

void CommandList::BindVertexBuffer( BufferHandle iBuffer, uint32_t iBinding, uint64_t iOffset )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !ctx->_RenderEncoder || !impl->_BufferAlloc.IsAlive(iBuffer) )
    return;

  const GpuBufferRecord * rec = impl->_Buffers.TryGet(iBuffer);
  if ( rec && rec->_Buffer )
    ctx->_RenderEncoder->setVertexBuffer(rec->_Buffer, static_cast<NS::UInteger>(iOffset), iBinding);
}

void CommandList::BindIndexBuffer( BufferHandle iBuffer, bool iUint16, uint64_t iOffset )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_BufferAlloc.IsAlive(iBuffer) )
    return;

  const GpuBufferRecord * rec = impl->_Buffers.TryGet(iBuffer);
  if ( !rec || !rec->_Buffer )
    return;

  ctx->_IndexBuffer = rec->_Buffer;
  ctx->_IndexOffset = iOffset;
  ctx->_IndexType   = iUint16 ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32;
}

void CommandList::Draw( uint32_t iVertexCount, uint32_t iInstanceCount, uint32_t iFirstVertex, uint32_t iFirstInstance )
{
  if ( !IsValid() || ( iVertexCount == 0u ) || ( iInstanceCount == 0u ) )
    return;

  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx || !ctx->_RenderEncoder )
    return;

  ctx->_RenderEncoder->drawPrimitives(
    MTL::PrimitiveTypeTriangle,
    static_cast<NS::UInteger>(iFirstVertex),
    static_cast<NS::UInteger>(iVertexCount),
    static_cast<NS::UInteger>(iInstanceCount),
    static_cast<NS::UInteger>(iFirstInstance));
}

void CommandList::DrawIndexed( uint32_t iIndexCount, uint32_t iInstanceCount, uint32_t iFirstIndex, int32_t iVertexOffset, uint32_t iFirstInstance )
{
  if ( !IsValid() || ( iIndexCount == 0u ) || ( iInstanceCount == 0u ) )
    return;

  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx || !ctx->_RenderEncoder || !ctx->_IndexBuffer )
    return;

  const NS::UInteger indexStride = ( ctx->_IndexType == MTL::IndexTypeUInt16 ) ? 2u : 4u;
  const NS::UInteger byteOffset  = static_cast<NS::UInteger>(ctx->_IndexOffset)
    + static_cast<NS::UInteger>(iFirstIndex) * indexStride;

  ctx->_RenderEncoder->drawIndexedPrimitives(
    MTL::PrimitiveTypeTriangle,
    static_cast<NS::UInteger>(iIndexCount),
    ctx->_IndexType,
    ctx->_IndexBuffer,
    byteOffset,
    static_cast<NS::UInteger>(iInstanceCount),
    static_cast<NS::Integer>(iVertexOffset),
    static_cast<NS::UInteger>(iFirstInstance));
}

void CommandList::Dispatch( uint32_t iGroupCountX, uint32_t iGroupCountY, uint32_t iGroupCountZ )
{
  if ( !IsValid() || ( iGroupCountX == 0u ) || ( iGroupCountY == 0u ) || ( iGroupCountZ == 0u ) )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !ctx->_BoundPipeline || !ctx->_BoundPipeline->_IsCompute )
    return;

  MTL::ComputeCommandEncoder * enc = EnsureComputeEncoder(ctx, impl);
  if ( !enc )
    return;

  const uint32_t tgX = std::max(1u, ctx->_BoundPipeline->_ThreadgroupSize[0]);
  const uint32_t tgY = std::max(1u, ctx->_BoundPipeline->_ThreadgroupSize[1]);
  const uint32_t tgZ = std::max(1u, ctx->_BoundPipeline->_ThreadgroupSize[2]);

  enc->dispatchThreadgroups(
    MTL::Size::Make(iGroupCountX, iGroupCountY, iGroupCountZ),
    MTL::Size::Make(tgX, tgY, tgZ));
}

void CommandList::CopyBuffer( BufferHandle iSrc, BufferHandle iDst, uint64_t iSize, uint64_t iSrcOffset, uint64_t iDstOffset )
{
  if ( !IsValid() || ( iSize == 0u ) )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_BufferAlloc.IsAlive(iSrc) || !impl->_BufferAlloc.IsAlive(iDst) )
    return;

  const GpuBufferRecord * src = impl->_Buffers.TryGet(iSrc);
  const GpuBufferRecord * dst = impl->_Buffers.TryGet(iDst);
  if ( !src || !dst || !src->_Buffer || !dst->_Buffer )
    return;

  MTL::BlitCommandEncoder * blit = EnsureBlitEncoder(ctx, impl);
  if ( blit )
  {
    blit->copyFromBuffer(
      src->_Buffer,
      static_cast<NS::UInteger>(iSrcOffset),
      dst->_Buffer,
      static_cast<NS::UInteger>(iDstOffset),
      static_cast<NS::UInteger>(iSize));
  }
}

void CommandList::CopyBufferToTexture( BufferHandle iSrcBuffer, TextureHandle iDstTexture, uint64_t iBufferOffset )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_BufferAlloc.IsAlive(iSrcBuffer) || !impl->_TextureAlloc.IsAlive(iDstTexture) )
    return;

  const GpuBufferRecord * src = impl->_Buffers.TryGet(iSrcBuffer);
  const GpuTextureRecord * dst = impl->_Textures.TryGet(iDstTexture);
  if ( !src || !dst || !src->_Buffer || !dst->_Texture )
    return;

  MTL::BlitCommandEncoder * blit = EnsureBlitEncoder(ctx, impl);
  if ( !blit )
    return;

  const uint32_t bpp = GetFormatBytesPerPixel(dst->_Desc._Format);
  const NS::UInteger bytesPerRow   = static_cast<NS::UInteger>(dst->_Desc._Width) * bpp;
  const NS::UInteger bytesPerImage = bytesPerRow * static_cast<NS::UInteger>(dst->_Desc._Height);

  blit->copyFromBuffer(
    src->_Buffer,
    static_cast<NS::UInteger>(iBufferOffset),
    bytesPerRow,
    bytesPerImage,
    MTL::Size::Make(dst->_Desc._Width, dst->_Desc._Height, std::max(1u, dst->_Desc._Depth)),
    dst->_Texture,
    0u,
    0u,
    MTL::Origin::Make(0u, 0u, 0u));
}

void CommandList::CopyTextureToBuffer( TextureHandle iSrcTexture, BufferHandle iDstBuffer, uint64_t iBufferOffset )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_TextureAlloc.IsAlive(iSrcTexture) || !impl->_BufferAlloc.IsAlive(iDstBuffer) )
    return;

  const GpuTextureRecord * src = impl->_Textures.TryGet(iSrcTexture);
  const GpuBufferRecord * dst = impl->_Buffers.TryGet(iDstBuffer);
  if ( !src || !dst || !src->_Texture || !dst->_Buffer )
    return;

  MTL::BlitCommandEncoder * blit = EnsureBlitEncoder(ctx, impl);
  if ( !blit )
    return;

  const uint32_t bpp = GetFormatBytesPerPixel(src->_Desc._Format);
  const NS::UInteger bytesPerRow   = static_cast<NS::UInteger>(src->_Desc._Width) * bpp;
  const NS::UInteger bytesPerImage = bytesPerRow * static_cast<NS::UInteger>(src->_Desc._Height);

  blit->copyFromTexture(
    src->_Texture,
    0u,
    0u,
    MTL::Origin::Make(0u, 0u, 0u),
    MTL::Size::Make(src->_Desc._Width, src->_Desc._Height, std::max(1u, src->_Desc._Depth)),
    dst->_Buffer,
    static_cast<NS::UInteger>(iBufferOffset),
    bytesPerRow,
    bytesPerImage);
}

void CommandList::GenerateMipmaps( TextureHandle iTexture )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_TextureAlloc.IsAlive(iTexture) )
    return;

  const GpuTextureRecord * rec = impl->_Textures.TryGet(iTexture);
  if ( !rec || !rec->_Texture || ( rec->_Desc._MipLevels <= 1u ) )
    return;

  MTL::BlitCommandEncoder * blit = EnsureBlitEncoder(ctx, impl);
  if ( blit )
    blit->generateMipmaps(rec->_Texture);
}

void CommandList::Barrier( TextureHandle iTexture, ResourceState iBefore, ResourceState iAfter )
{
  (void)iTexture; (void)iBefore; (void)iAfter;
  FullMemoryBarrier();
}

void CommandList::Barrier( BufferHandle iBuffer, ResourceState iBefore, ResourceState iAfter )
{
  (void)iBuffer; (void)iBefore; (void)iAfter;
  FullMemoryBarrier();
}

void CommandList::FullMemoryBarrier()
{
  if ( !IsValid() )
    return;

  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !ctx )
    return;

  if ( ( ctx->_ActiveKind == ActiveEncoderKind::Compute ) && ctx->_ComputeEncoder )
  {
    ctx->_ComputeEncoder->memoryBarrier(MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures);
    ctx->_NeedsBarrier = false;
  }
  else if ( ( ctx->_ActiveKind == ActiveEncoderKind::Render ) && ctx->_RenderEncoder )
  {
    ctx->_RenderEncoder->memoryBarrier(
      MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures,
      MTL::RenderStageFragment,
      MTL::RenderStageVertex);
    ctx->_NeedsBarrier = false;
  }
  else
  {
    ctx->_NeedsBarrier = true;
  }
}

void CommandList::ResetTimestampQueries( uint32_t iFirstQuery, uint32_t iQueryCount )
{
  (void)iFirstQuery;
  (void)iQueryCount;
  // Metal counter sample buffers overwrite entries directly on sampleCountersInBuffer.
}

void CommandList::WriteTimestamp( uint32_t iQueryIndex, bool iBottomOfPipe )
{
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  if ( !impl || !ctx || !impl->_TimestampSampleBuffer || ( iQueryIndex >= Device::Impl::kMaxTimestampQueries ) )
    return;

  // Apple Silicon GPUs are TBDR and support stage-boundary counter sampling on pass descriptors
  // rather than mid-encoder sampleCountersInBuffer calls.
  if ( impl->_Device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) )
  {
    if ( !iBottomOfPipe )
    {
      if ( ( ctx->_ActiveKind == ActiveEncoderKind::Compute ) || ( ctx->_ActiveKind == ActiveEncoderKind::Blit ) )
        CloseEncoderWithFence(ctx, impl);
      ctx->_PendingStartTimestamp = iQueryIndex;
      ctx->_PendingEndTimestamp   = std::min(iQueryIndex + 1u, Device::Impl::kMaxTimestampQueries - 1u);
    }
    else
    {
      if ( ( ctx->_ActiveKind == ActiveEncoderKind::Compute ) || ( ctx->_ActiveKind == ActiveEncoderKind::Blit ) )
        CloseEncoderWithFence(ctx, impl);
      ctx->_PendingStartTimestamp = 0xFFFFFFFFu;
      ctx->_PendingEndTimestamp   = 0xFFFFFFFFu;
    }
    return;
  }

  if ( !impl->_Device->supportsCounterSampling(MTL::CounterSamplingPointAtBlitBoundary) )
    return;

  if ( ( ctx->_ActiveKind == ActiveEncoderKind::Render ) && ctx->_RenderEncoder )
  {
    ctx->_RenderEncoder->sampleCountersInBuffer(impl->_TimestampSampleBuffer, iQueryIndex, true);
  }
  else if ( ( ctx->_ActiveKind == ActiveEncoderKind::Compute ) && ctx->_ComputeEncoder )
  {
    ctx->_ComputeEncoder->sampleCountersInBuffer(impl->_TimestampSampleBuffer, iQueryIndex, true);
  }
  else if ( ( ctx->_ActiveKind == ActiveEncoderKind::Blit ) && ctx->_BlitEncoder )
  {
    ctx->_BlitEncoder->sampleCountersInBuffer(impl->_TimestampSampleBuffer, iQueryIndex, true);
  }
  else if ( ctx->_CmdBuf )
  {
    if ( MTL::BlitCommandEncoder * blit = ctx->_CmdBuf->blitCommandEncoder() )
    {
      blit->sampleCountersInBuffer(impl->_TimestampSampleBuffer, iQueryIndex, true);
      blit->endEncoding();
    }
  }
}

#endif // RTRT_HAS_METAL

} // namespace Gpu
} // namespace RTRT
