#include "RTRT/Gpu/CommandList.h"
#include "Gpu/Metal/MetalInternal.h"

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

// Step 4 minimal stub; full lazy Render/Compute/Blit encoder state machine implemented in Step 5.

CommandList::CommandList( Device * iDevice, void * iNativeCommandBuffer )
  : _Device(iDevice)
  , _NativeCmd(iNativeCommandBuffer)
{
}

void * CommandList::GetNativeRenderEncoder() const
{
  auto * ctx = static_cast<MetalCommandContext *>(_NativeCmd);
  return ctx ? ctx->_RenderEncoder : nullptr;
}

void CommandList::BeginRendering( uint32_t, uint32_t, const std::vector<RenderPassColorAttachment> &, const RenderPassDepthAttachment * ) {}
void CommandList::EndRendering() {}
void CommandList::SetViewport( float, float, float, float, float, float ) {}
void CommandList::SetScissor( int32_t, int32_t, uint32_t, uint32_t ) {}
void CommandList::BindPipeline( PipelineHandle ) {}
void CommandList::BindBindlessSet( PipelineHandle, uint32_t ) {}
void CommandList::PushConstants( PipelineHandle, const void *, uint32_t, uint32_t ) {}
void CommandList::BindVertexBuffer( BufferHandle, uint32_t, uint64_t ) {}
void CommandList::BindIndexBuffer( BufferHandle, bool, uint64_t ) {}
void CommandList::Draw( uint32_t, uint32_t, uint32_t, uint32_t ) {}
void CommandList::DrawIndexed( uint32_t, uint32_t, uint32_t, int32_t, uint32_t ) {}
void CommandList::Dispatch( uint32_t, uint32_t, uint32_t ) {}
void CommandList::CopyBuffer( BufferHandle, BufferHandle, uint64_t, uint64_t, uint64_t ) {}
void CommandList::CopyBufferToTexture( BufferHandle, TextureHandle, uint64_t ) {}
void CommandList::CopyTextureToBuffer( TextureHandle, BufferHandle, uint64_t ) {}
void CommandList::Barrier( TextureHandle, ResourceState, ResourceState ) {}
void CommandList::Barrier( BufferHandle, ResourceState, ResourceState ) {}
void CommandList::FullMemoryBarrier() {}
void CommandList::ResetTimestampQueries( uint32_t, uint32_t ) {}
void CommandList::WriteTimestamp( uint32_t, bool ) {}

#endif // RTRT_HAS_METAL

} // namespace Gpu
} // namespace RTRT
