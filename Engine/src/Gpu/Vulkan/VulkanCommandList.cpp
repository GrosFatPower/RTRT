#include "RTRT/Gpu/CommandList.h"
#include "Gpu/Vulkan/VulkanInternal.h"

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN

namespace
{

VkAttachmentLoadOp ToVkLoadOp( LoadOp iOp )
{
  switch ( iOp )
  {
    case LoadOp::Clear:    return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case LoadOp::DontCare: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    case LoadOp::Load:
    default:               return VK_ATTACHMENT_LOAD_OP_LOAD;
  }
}

VkAttachmentStoreOp ToVkStoreOp( StoreOp iOp )
{
  return ( iOp == StoreOp::DontCare ) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
}

} // namespace

#endif

// ----------------------------------------------------------------------------
// CommandList
// ----------------------------------------------------------------------------

CommandList::CommandList( Device * iDevice, void * iNativeCommandBuffer )
  : _Device(iDevice)
  , _NativeCmd(iNativeCommandBuffer)
{
}

void * CommandList::GetNativeCommandBuffer() const
{
  return _NativeCmd;
}

void * CommandList::GetNativeRenderEncoder() const
{
  return nullptr;
}

void CommandList::BeginRendering(
  uint32_t                                       iWidth,
  uint32_t                                       iHeight,
  const std::vector<RenderPassColorAttachment> & iColorAttachments,
  const RenderPassDepthAttachment *              iDepthAttachment )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;

  Device::Impl * impl = _Device->GetImpl();
  VkCommandBuffer cmd = static_cast<VkCommandBuffer>(_NativeCmd);

  std::vector<VkRenderingAttachmentInfo> colorInfos;
  colorInfos.reserve(iColorAttachments.size());

  for ( const RenderPassColorAttachment & att : iColorAttachments )
  {
    const GpuTextureRecord * tex = impl->_TextureAlloc.IsAlive(att._Texture)
      ? impl->_Textures.TryGet(att._Texture)
      : nullptr;
    if ( !tex )
      continue;

    VkRenderingAttachmentInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    info.imageView = tex->_ImageView;
    info.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    info.loadOp = ToVkLoadOp(att._LoadOp);
    info.storeOp = ToVkStoreOp(att._StoreOp);
    info.clearValue.color.float32[0] = att._ClearColor[0];
    info.clearValue.color.float32[1] = att._ClearColor[1];
    info.clearValue.color.float32[2] = att._ClearColor[2];
    info.clearValue.color.float32[3] = att._ClearColor[3];
    colorInfos.push_back(info);
  }

  VkRenderingAttachmentInfo depthInfo = {};
  bool hasDepth = false;
  if ( iDepthAttachment && impl->_TextureAlloc.IsAlive(iDepthAttachment->_Texture) )
  {
    const GpuTextureRecord * dtex = impl->_Textures.TryGet(iDepthAttachment->_Texture);
    if ( dtex )
    {
      depthInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      depthInfo.imageView = dtex->_ImageView;
      depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
      depthInfo.loadOp = ToVkLoadOp(iDepthAttachment->_LoadOp);
      depthInfo.storeOp = ToVkStoreOp(iDepthAttachment->_StoreOp);
      depthInfo.clearValue.depthStencil.depth = iDepthAttachment->_ClearDepth;
      depthInfo.clearValue.depthStencil.stencil = iDepthAttachment->_ClearStencil;
      hasDepth = true;
    }
  }

  VkRenderingInfo renderInfo = {};
  renderInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  renderInfo.renderArea = { { 0, 0 }, { iWidth, iHeight } };
  renderInfo.layerCount = 1;
  renderInfo.colorAttachmentCount = static_cast<uint32_t>(colorInfos.size());
  renderInfo.pColorAttachments = colorInfos.empty() ? nullptr : colorInfos.data();
  renderInfo.pDepthAttachment = hasDepth ? &depthInfo : nullptr;

  vkCmdBeginRendering(cmd, &renderInfo);
#else
  (void)iWidth; (void)iHeight; (void)iColorAttachments; (void)iDepthAttachment;
#endif
}

void CommandList::EndRendering()
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  vkCmdEndRendering(static_cast<VkCommandBuffer>(_NativeCmd));
#endif
}

void CommandList::SetViewport( float iX, float iY, float iWidth, float iHeight, float iMinDepth, float iMaxDepth )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  VkViewport vp = { iX, iY, iWidth, iHeight, iMinDepth, iMaxDepth };
  vkCmdSetViewport(static_cast<VkCommandBuffer>(_NativeCmd), 0, 1, &vp);
#else
  (void)iX; (void)iY; (void)iWidth; (void)iHeight; (void)iMinDepth; (void)iMaxDepth;
#endif
}

void CommandList::SetScissor( int32_t iX, int32_t iY, uint32_t iWidth, uint32_t iHeight )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  VkRect2D scissor = { { iX, iY }, { iWidth, iHeight } };
  vkCmdSetScissor(static_cast<VkCommandBuffer>(_NativeCmd), 0, 1, &scissor);
#else
  (void)iX; (void)iY; (void)iWidth; (void)iHeight;
#endif
}

void CommandList::BindPipeline( PipelineHandle iPipeline )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_PipelineAlloc.IsAlive(iPipeline) )
    return;
  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;
  vkCmdBindPipeline(static_cast<VkCommandBuffer>(_NativeCmd), rec->_BindPoint, rec->_Pipeline);
#else
  (void)iPipeline;
#endif
}

void CommandList::BindBindlessSet( PipelineHandle iPipeline, uint32_t iSetIndex )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_PipelineAlloc.IsAlive(iPipeline) || ( impl->_BindlessDescriptorSet == VK_NULL_HANDLE ) )
    return;
  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;
  vkCmdBindDescriptorSets(
    static_cast<VkCommandBuffer>(_NativeCmd),
    rec->_BindPoint,
    rec->_Layout,
    iSetIndex,
    1,
    &impl->_BindlessDescriptorSet,
    0,
    nullptr);
#else
  (void)iPipeline; (void)iSetIndex;
#endif
}

void CommandList::PushConstants( PipelineHandle iPipeline, const void * iData, uint32_t iSize, uint32_t iOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() || !iData || ( iSize == 0 ) )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_PipelineAlloc.IsAlive(iPipeline) )
    return;
  const GpuPipelineRecord * rec = impl->_Pipelines.TryGet(iPipeline);
  if ( !rec )
    return;
  vkCmdPushConstants(
    static_cast<VkCommandBuffer>(_NativeCmd),
    rec->_Layout,
    rec->_PushStageFlags,
    iOffset,
    iSize,
    iData);
#else
  (void)iPipeline; (void)iData; (void)iSize; (void)iOffset;
#endif
}

void CommandList::BindVertexBuffer( BufferHandle iBuffer, uint32_t iBinding, uint64_t iOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_BufferAlloc.IsAlive(iBuffer) )
    return;
  const GpuBufferRecord * rec = impl->_Buffers.TryGet(iBuffer);
  if ( !rec )
    return;
  vkCmdBindVertexBuffers(static_cast<VkCommandBuffer>(_NativeCmd), iBinding, 1, &rec->_Buffer, &iOffset);
#else
  (void)iBuffer; (void)iBinding; (void)iOffset;
#endif
}

void CommandList::BindIndexBuffer( BufferHandle iBuffer, bool iUint16, uint64_t iOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_BufferAlloc.IsAlive(iBuffer) )
    return;
  const GpuBufferRecord * rec = impl->_Buffers.TryGet(iBuffer);
  if ( !rec )
    return;
  vkCmdBindIndexBuffer(
    static_cast<VkCommandBuffer>(_NativeCmd),
    rec->_Buffer,
    iOffset,
    iUint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
#else
  (void)iBuffer; (void)iUint16; (void)iOffset;
#endif
}

void CommandList::Draw( uint32_t iVertexCount, uint32_t iInstanceCount, uint32_t iFirstVertex, uint32_t iFirstInstance )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsValid() )
    vkCmdDraw(static_cast<VkCommandBuffer>(_NativeCmd), iVertexCount, iInstanceCount, iFirstVertex, iFirstInstance);
#else
  (void)iVertexCount; (void)iInstanceCount; (void)iFirstVertex; (void)iFirstInstance;
#endif
}

void CommandList::DrawIndexed( uint32_t iIndexCount, uint32_t iInstanceCount, uint32_t iFirstIndex, int32_t iVertexOffset, uint32_t iFirstInstance )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsValid() )
    vkCmdDrawIndexed(static_cast<VkCommandBuffer>(_NativeCmd), iIndexCount, iInstanceCount, iFirstIndex, iVertexOffset, iFirstInstance);
#else
  (void)iIndexCount; (void)iInstanceCount; (void)iFirstIndex; (void)iVertexOffset; (void)iFirstInstance;
#endif
}

void CommandList::Dispatch( uint32_t iGroupCountX, uint32_t iGroupCountY, uint32_t iGroupCountZ )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsValid() )
    vkCmdDispatch(static_cast<VkCommandBuffer>(_NativeCmd), iGroupCountX, iGroupCountY, iGroupCountZ);
#else
  (void)iGroupCountX; (void)iGroupCountY; (void)iGroupCountZ;
#endif
}

void CommandList::CopyBuffer( BufferHandle iSrc, BufferHandle iDst, uint64_t iSize, uint64_t iSrcOffset, uint64_t iDstOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() || ( iSize == 0 ) )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_BufferAlloc.IsAlive(iSrc) || !impl->_BufferAlloc.IsAlive(iDst) )
    return;
  const GpuBufferRecord * src = impl->_Buffers.TryGet(iSrc);
  const GpuBufferRecord * dst = impl->_Buffers.TryGet(iDst);
  if ( !src || !dst )
    return;
  VkBufferCopy region = { iSrcOffset, iDstOffset, iSize };
  vkCmdCopyBuffer(static_cast<VkCommandBuffer>(_NativeCmd), src->_Buffer, dst->_Buffer, 1, &region);
#else
  (void)iSrc; (void)iDst; (void)iSize; (void)iSrcOffset; (void)iDstOffset;
#endif
}

void CommandList::CopyBufferToTexture( BufferHandle iSrcBuffer, TextureHandle iDstTexture, uint64_t iBufferOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_BufferAlloc.IsAlive(iSrcBuffer) || !impl->_TextureAlloc.IsAlive(iDstTexture) )
    return;
  const GpuBufferRecord * src = impl->_Buffers.TryGet(iSrcBuffer);
  const GpuTextureRecord * dst = impl->_Textures.TryGet(iDstTexture);
  if ( !src || !dst )
    return;

  VkBufferImageCopy region = {};
  region.bufferOffset = iBufferOffset;
  region.imageSubresource.aspectMask = GetImageAspectMask(dst->_Desc._Format);
  region.imageSubresource.mipLevel = 0;
  region.imageSubresource.baseArrayLayer = 0;
  region.imageSubresource.layerCount = 1;
  region.imageExtent = { dst->_Desc._Width, dst->_Desc._Height, dst->_Desc._Depth };

  vkCmdCopyBufferToImage(
    static_cast<VkCommandBuffer>(_NativeCmd),
    src->_Buffer,
    dst->_Image,
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
    1,
    &region);
#else
  (void)iSrcBuffer; (void)iDstTexture; (void)iBufferOffset;
#endif
}

void CommandList::CopyTextureToBuffer( TextureHandle iSrcTexture, BufferHandle iDstBuffer, uint64_t iBufferOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_TextureAlloc.IsAlive(iSrcTexture) || !impl->_BufferAlloc.IsAlive(iDstBuffer) )
    return;
  const GpuTextureRecord * src = impl->_Textures.TryGet(iSrcTexture);
  const GpuBufferRecord * dst = impl->_Buffers.TryGet(iDstBuffer);
  if ( !src || !dst )
    return;

  VkBufferImageCopy region = {};
  region.bufferOffset = iBufferOffset;
  region.imageSubresource.aspectMask = GetImageAspectMask(src->_Desc._Format);
  region.imageSubresource.mipLevel = 0;
  region.imageSubresource.baseArrayLayer = 0;
  region.imageSubresource.layerCount = 1;
  region.imageExtent = { src->_Desc._Width, src->_Desc._Height, src->_Desc._Depth };

  vkCmdCopyImageToBuffer(
    static_cast<VkCommandBuffer>(_NativeCmd),
    src->_Image,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
    dst->_Buffer,
    1,
    &region);
#else
  (void)iSrcTexture; (void)iDstBuffer; (void)iBufferOffset;
#endif
}

void CommandList::GenerateMipmaps( TextureHandle iTexture )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_TextureAlloc.IsAlive(iTexture) )
    return;
  const GpuTextureRecord * rec = impl->_Textures.TryGet(iTexture);
  if ( !rec || ( rec->_Desc._MipLevels <= 1u ) )
    return;

  VkCommandBuffer vkCmd = static_cast<VkCommandBuffer>(_NativeCmd);
  const VkImageAspectFlags aspect = GetImageAspectMask(rec->_Desc._Format);

  auto mipBarrier = [&]( uint32_t iMip, VkImageLayout iOld, VkImageLayout iNew,
                         VkPipelineStageFlags2 iSrcStage, VkAccessFlags2 iSrcAccess,
                         VkPipelineStageFlags2 iDstStage, VkAccessFlags2 iDstAccess )
  {
    VkImageMemoryBarrier2 b = {};
    b.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask                    = iSrcStage;
    b.srcAccessMask                   = iSrcAccess;
    b.dstStageMask                    = iDstStage;
    b.dstAccessMask                   = iDstAccess;
    b.oldLayout                       = iOld;
    b.newLayout                       = iNew;
    b.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    b.image                           = rec->_Image;
    b.subresourceRange.aspectMask     = aspect;
    b.subresourceRange.baseMipLevel   = iMip;
    b.subresourceRange.levelCount     = 1u;
    b.subresourceRange.baseArrayLayer = 0u;
    b.subresourceRange.layerCount     = 1u;
    VkDependencyInfo dep = {};
    dep.sType                    = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.imageMemoryBarrierCount  = 1u;
    dep.pImageMemoryBarriers     = &b;
    vkCmdPipelineBarrier2(vkCmd, &dep);
  };

  int32_t mipW = static_cast<int32_t>(rec->_Desc._Width);
  int32_t mipH = static_cast<int32_t>(rec->_Desc._Height);

  for ( uint32_t mip = 1u; mip < rec->_Desc._MipLevels; ++mip )
  {
    mipBarrier(mip - 1u, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

    const int32_t nextW = ( mipW > 1 ) ? ( mipW / 2 ) : 1;
    const int32_t nextH = ( mipH > 1 ) ? ( mipH / 2 ) : 1;

    VkImageBlit blit = {};
    blit.srcOffsets[0]                 = { 0, 0, 0 };
    blit.srcOffsets[1]                 = { mipW, mipH, 1 };
    blit.srcSubresource.aspectMask     = aspect;
    blit.srcSubresource.mipLevel       = mip - 1u;
    blit.srcSubresource.baseArrayLayer = 0u;
    blit.srcSubresource.layerCount     = 1u;
    blit.dstOffsets[0]                 = { 0, 0, 0 };
    blit.dstOffsets[1]                 = { nextW, nextH, 1 };
    blit.dstSubresource.aspectMask     = aspect;
    blit.dstSubresource.mipLevel       = mip;
    blit.dstSubresource.baseArrayLayer = 0u;
    blit.dstSubresource.layerCount     = 1u;

    vkCmdBlitImage(vkCmd, rec->_Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   rec->_Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &blit, VK_FILTER_LINEAR);

    mipBarrier(mip - 1u, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    mipW = nextW;
    mipH = nextH;
  }
#else
  (void)iTexture;
#endif
}

void CommandList::Barrier( TextureHandle iTexture, ResourceState iBefore, ResourceState iAfter )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_TextureAlloc.IsAlive(iTexture) )
    return;
  const GpuTextureRecord * rec = impl->_Textures.TryGet(iTexture);
  if ( !rec )
    return;

  const SyncStateInfo src = ToSyncStateInfo(iBefore);
  const SyncStateInfo dst = ToSyncStateInfo(iAfter);

  VkImageMemoryBarrier2 barrier = {};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  barrier.srcStageMask = src._StageMask;
  barrier.srcAccessMask = src._AccessMask;
  barrier.dstStageMask = dst._StageMask;
  barrier.dstAccessMask = dst._AccessMask;
  barrier.oldLayout = src._Layout;
  barrier.newLayout = dst._Layout;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = rec->_Image;
  barrier.subresourceRange.aspectMask = GetImageAspectMask(rec->_Desc._Format);
  barrier.subresourceRange.baseMipLevel = 0;
  barrier.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
  barrier.subresourceRange.baseArrayLayer = 0;
  barrier.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

  VkDependencyInfo dep = {};
  dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dep.imageMemoryBarrierCount = 1;
  dep.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(static_cast<VkCommandBuffer>(_NativeCmd), &dep);
#else
  (void)iTexture; (void)iBefore; (void)iAfter;
#endif
}

void CommandList::Barrier( BufferHandle iBuffer, ResourceState iBefore, ResourceState iAfter )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( !impl->_BufferAlloc.IsAlive(iBuffer) )
    return;
  const GpuBufferRecord * rec = impl->_Buffers.TryGet(iBuffer);
  if ( !rec )
    return;

  const SyncStateInfo src = ToSyncStateInfo(iBefore);
  const SyncStateInfo dst = ToSyncStateInfo(iAfter);

  VkBufferMemoryBarrier2 barrier = {};
  barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
  barrier.srcStageMask = src._StageMask;
  barrier.srcAccessMask = src._AccessMask;
  barrier.dstStageMask = dst._StageMask;
  barrier.dstAccessMask = dst._AccessMask;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.buffer = rec->_Buffer;
  barrier.offset = 0;
  barrier.size = VK_WHOLE_SIZE;

  VkDependencyInfo dep = {};
  dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dep.bufferMemoryBarrierCount = 1;
  dep.pBufferMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(static_cast<VkCommandBuffer>(_NativeCmd), &dep);
#else
  (void)iBuffer; (void)iBefore; (void)iAfter;
#endif
}

void CommandList::FullMemoryBarrier()
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  VkMemoryBarrier2 barrier = {};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
  barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

  VkDependencyInfo dep = {};
  dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dep.memoryBarrierCount = 1;
  dep.pMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(static_cast<VkCommandBuffer>(_NativeCmd), &dep);
#endif
}

void CommandList::ResetTimestampQueries( uint32_t iFirstQuery, uint32_t iQueryCount )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() || ( iQueryCount == 0 ) )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( impl->_TimestampQueryPool == VK_NULL_HANDLE )
    return;
  vkCmdResetQueryPool(static_cast<VkCommandBuffer>(_NativeCmd), impl->_TimestampQueryPool, iFirstQuery, iQueryCount);
#else
  (void)iFirstQuery; (void)iQueryCount;
#endif
}

void CommandList::WriteTimestamp( uint32_t iQueryIndex, bool iBottomOfPipe )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * impl = _Device->GetImpl();
  if ( impl->_TimestampQueryPool == VK_NULL_HANDLE )
    return;
  vkCmdWriteTimestamp2(
    static_cast<VkCommandBuffer>(_NativeCmd),
    iBottomOfPipe ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
    impl->_TimestampQueryPool,
    iQueryIndex);
#else
  (void)iQueryIndex; (void)iBottomOfPipe;
#endif
}

} // namespace Gpu
} // namespace RTRT
