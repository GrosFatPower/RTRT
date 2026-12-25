#ifndef _RTRT_Gpu_CommandList_
#define _RTRT_Gpu_CommandList_

#include "RTRT/Gpu/GpuTypes.h"

#include <cstdint>
#include <vector>

namespace RTRT
{
namespace Gpu
{

class Device;

// ----------------------------------------------------------------------------
// CommandList (Thin Explicit Wrapper over an Active VkCommandBuffer)
// ----------------------------------------------------------------------------

class CommandList
{
public:

  CommandList() = default;
  CommandList( Device * iDevice, void * iNativeCommandBuffer );

  bool IsValid() const { return ( _Device != nullptr ) && ( _NativeCmd != nullptr ); }
  void * GetNativeHandle() const { return _NativeCmd; }
  void * GetNativeCommandBuffer() const;
  void * GetNativeRenderEncoder() const;

  // --- Vulkan 1.3 Dynamic Rendering ---
  void BeginRendering(
    uint32_t                                      iWidth,
    uint32_t                                      iHeight,
    const std::vector<RenderPassColorAttachment> & iColorAttachments,
    const RenderPassDepthAttachment *             iDepthAttachment = nullptr );
  void EndRendering();

  void SetViewport( float iX, float iY, float iWidth, float iHeight, float iMinDepth = 0.0f, float iMaxDepth = 1.0f );
  void SetScissor( int32_t iX, int32_t iY, uint32_t iWidth, uint32_t iHeight );

  // --- Pipeline & Resource Binding ---
  void BindPipeline( PipelineHandle iPipeline );
  void BindBindlessSet( PipelineHandle iPipeline, uint32_t iSetIndex = 0 );
  void PushConstants( PipelineHandle iPipeline, const void * iData, uint32_t iSize, uint32_t iOffset = 0 );
  void BindVertexBuffer( BufferHandle iBuffer, uint32_t iBinding = 0, uint64_t iOffset = 0 );
  void BindIndexBuffer( BufferHandle iBuffer, bool iUint16 = false, uint64_t iOffset = 0 );

  // --- Draw & Dispatch ---
  void Draw( uint32_t iVertexCount, uint32_t iInstanceCount = 1, uint32_t iFirstVertex = 0, uint32_t iFirstInstance = 0 );
  void DrawIndexed( uint32_t iIndexCount, uint32_t iInstanceCount = 1, uint32_t iFirstIndex = 0, int32_t iVertexOffset = 0, uint32_t iFirstInstance = 0 );
  void Dispatch( uint32_t iGroupCountX, uint32_t iGroupCountY = 1, uint32_t iGroupCountZ = 1 );

  // --- Transfers ---
  void CopyBuffer( BufferHandle iSrc, BufferHandle iDst, uint64_t iSize, uint64_t iSrcOffset = 0, uint64_t iDstOffset = 0 );
  void CopyBufferToTexture( BufferHandle iSrcBuffer, TextureHandle iDstTexture, uint64_t iBufferOffset = 0 );
  void CopyTextureToBuffer( TextureHandle iSrcTexture, BufferHandle iDstBuffer, uint64_t iBufferOffset = 0 );
  // Generates mip levels 1..N-1 from mip 0 (expects all mips in TransferDst and leaves all mips in TransferDst).
  void GenerateMipmaps( TextureHandle iTexture );

  // --- Synchronization2 Barriers ---
  void Barrier( TextureHandle iTexture, ResourceState iBefore, ResourceState iAfter );
  void Barrier( BufferHandle iBuffer, ResourceState iBefore, ResourceState iAfter );
  void FullMemoryBarrier();

  // --- Timestamp Queries (internal index into Device's timestamp query pool) ---
  void ResetTimestampQueries( uint32_t iFirstQuery, uint32_t iQueryCount );
  void WriteTimestamp( uint32_t iQueryIndex, bool iBottomOfPipe );

private:

  Device * _Device    = nullptr;
  void *   _NativeCmd = nullptr;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_CommandList_
