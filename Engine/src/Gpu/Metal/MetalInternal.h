#ifndef _RTRT_Gpu_Metal_MetalInternal_
#define _RTRT_Gpu_Metal_MetalInternal_

#include "RTRT/Core/Handle.h"
#include "RTRT/Core/SparseSet.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

#include <Foundation/Foundation.hpp>
#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace RTRT
{
namespace Gpu
{

// ----------------------------------------------------------------------------
// Internal Metal Resource Records
// ----------------------------------------------------------------------------

struct GpuBufferRecord
{
  MTL::Buffer * _Buffer        = nullptr;
  uint64_t      _Size          = 0u;
  uint64_t      _DeviceAddress = 0u;
  BufferUsage   _Usage         = BufferUsage::None;
  MemoryUsage   _MemoryUsage   = MemoryUsage::GpuOnly;
  void *        _MappedPtr     = nullptr;
};

struct GpuTextureRecord
{
  MTL::Texture * _Texture       = nullptr;
  TextureDesc    _Desc;
  uint32_t       _BindlessIndex = Device::kInvalidBindlessIndex;
  bool           _OwnsTexture   = true;
};

struct GpuSamplerRecord
{
  MTL::SamplerState * _Sampler       = nullptr;
  uint32_t            _BindlessIndex = Device::kInvalidBindlessIndex;
};

struct GpuPipelineRecord
{
  MTL::ComputePipelineState * _ComputePipeline       = nullptr;
  MTL::RenderPipelineState *  _RenderPipeline        = nullptr;
  MTL::DepthStencilState *    _DepthStencilState     = nullptr;
  MTL::CullMode               _CullMode              = MTL::CullModeNone;
  bool                        _IsCompute             = true;
  bool                        _UseBindlessSet        = true;
  uint32_t                    _PushConstantSize      = 0u;
  uint32_t                    _ThreadgroupSize[3]    = { 1u, 1u, 1u };
  uint32_t                    _BindlessBufferIndex   = 0u;
  uint32_t                    _PushConstantBufferIndex = 1u;
  uint32_t                    _VsBindlessBufferIndex = 0u;
  uint32_t                    _VsPushConstantBufferIndex = 1u;
  uint32_t                    _FsBindlessBufferIndex = 0u;
  uint32_t                    _FsPushConstantBufferIndex = 1u;
};

// ----------------------------------------------------------------------------
// Bindless Argument Buffer Layout (matches Shaders/Slang/Core/Bindless.slang)
// ----------------------------------------------------------------------------

struct MetalBindlessTableGpu
{
  static constexpr uint32_t kMaxTextures = 4096u;
  static constexpr uint32_t kMaxSamplers = 64u;

  uint64_t _Textures[kMaxTextures];
  uint64_t _Samplers[kMaxSamplers];
  uint64_t _Tlas;
};

// ----------------------------------------------------------------------------
// Active Command Encoding State (passed as CommandList::_NativeCmd)
// ----------------------------------------------------------------------------

enum class ActiveEncoderKind : uint8_t
{
  None = 0,
  Render,
  Compute,
  Blit
};

struct MetalCommandContext
{
  MTL::CommandBuffer *         _CmdBuf           = nullptr;
  ActiveEncoderKind            _ActiveKind       = ActiveEncoderKind::None;
  MTL::RenderCommandEncoder *  _RenderEncoder    = nullptr;
  MTL::ComputeCommandEncoder * _ComputeEncoder   = nullptr;
  MTL::BlitCommandEncoder *    _BlitEncoder      = nullptr;

  const GpuPipelineRecord *    _BoundPipeline    = nullptr;
  MTL::Buffer *                _IndexBuffer      = nullptr;
  uint64_t                     _IndexOffset      = 0u;
  MTL::IndexType               _IndexType        = MTL::IndexTypeUInt32;
  bool                         _NeedsBarrier          = false;
  bool                         _ResidencyApplied      = false;
  uint32_t                     _PendingStartTimestamp = 0xFFFFFFFFu;
  uint32_t                     _PendingEndTimestamp   = 0xFFFFFFFFu;
  uint8_t                      _PushStaging[256]      = {};

  void EndActiveEncoder()
  {
    if ( _RenderEncoder )
    {
      _RenderEncoder->endEncoding();
      _RenderEncoder->release();
      _RenderEncoder = nullptr;
    }
    if ( _ComputeEncoder )
    {
      _ComputeEncoder->endEncoding();
      _ComputeEncoder->release();
      _ComputeEncoder = nullptr;
    }
    if ( _BlitEncoder )
    {
      _BlitEncoder->endEncoding();
      _BlitEncoder->release();
      _BlitEncoder = nullptr;
    }
    _ActiveKind       = ActiveEncoderKind::None;
    _ResidencyApplied = false;
  }
};

// ----------------------------------------------------------------------------
// Device::Impl (Metal 3.2+)
// ----------------------------------------------------------------------------

struct Device::Impl
{
  static constexpr uint32_t kMaxBindlessTextures = MetalBindlessTableGpu::kMaxTextures;
  static constexpr uint32_t kMaxBindlessSamplers = MetalBindlessTableGpu::kMaxSamplers;
  static constexpr uint32_t kMaxTimestampQueries = 256u;

  MTL::Device *              _Device               = nullptr;
  MTL::CommandQueue *        _CommandQueue         = nullptr;
  MTL::Fence *               _PassFence            = nullptr;

  // Tier-2 Bindless Argument Buffer
  MTL::Buffer *              _BindlessArgBuffer    = nullptr;
  MetalBindlessTableGpu *    _BindlessTable        = nullptr;
  std::vector<uint32_t>      _FreeBindlessTextureSlots;
  uint32_t                   _NextBindlessTextureSlot = 0u;
  std::vector<uint32_t>      _FreeBindlessSamplerSlots;
  uint32_t                   _NextBindlessSamplerSlot = 0u;

  // Indirect Resource Residency (BDA buffers + Argument Buffer textures + HW RT accel structs)
  std::vector<const MTL::Resource *> _ResidentResources;
  std::vector<const MTL::Resource *> _ExternalAccelResources;
  MTL::AccelerationStructure *       _BoundTlas = nullptr;
  bool                               _ResidencyDirty = true;

  // GPU Timestamp Counter Sample Buffer
  MTL::CounterSampleBuffer * _TimestampSampleBuffer = nullptr;

  DeviceFeatures             _Features;
  bool                       _Initialized = false;

  Core::HandleAllocator<BufferTag>                _BufferAlloc;
  Core::SparseSet<GpuBufferRecord, BufferTag>     _Buffers;

  Core::HandleAllocator<TextureTag>               _TextureAlloc;
  Core::SparseSet<GpuTextureRecord, TextureTag>   _Textures;

  Core::HandleAllocator<SamplerTag>               _SamplerAlloc;
  Core::SparseSet<GpuSamplerRecord, SamplerTag>   _Samplers;

  Core::HandleAllocator<PipelineTag>              _PipelineAlloc;
  Core::SparseSet<GpuPipelineRecord, PipelineTag> _Pipelines;

  // Swapchain external texture registration
  TextureHandle RegisterExternalTexture( MTL::Texture * iTexture, const TextureDesc & iDesc );
  void          UnregisterExternalTexture( TextureHandle iHandle );

  // Bindless TLAS & HW RT residency registration
  void UpdateBindlessTlas( MTL::AccelerationStructure * iTlas, const std::vector<MTL::AccelerationStructure *> & iBlasList );

  // Residency list rebuild & application
  void RebuildResidencyListIfNeeded();
  void ApplyResidency( MTL::RenderCommandEncoder * iEncoder );
  void ApplyResidency( MTL::ComputeCommandEncoder * iEncoder );

  bool ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const;
};

// ----------------------------------------------------------------------------
// Metal Format & Enum Helpers
// ----------------------------------------------------------------------------

inline MTL::PixelFormat ToMtlPixelFormat( Format iFormat )
{
  switch ( iFormat )
  {
    case Format::R8Unorm:        return MTL::PixelFormatR8Unorm;
    case Format::RG8Unorm:       return MTL::PixelFormatRG8Unorm;
    case Format::RGBA8Unorm:     return MTL::PixelFormatRGBA8Unorm;
    case Format::RGBA8Srgb:      return MTL::PixelFormatRGBA8Unorm_sRGB;
    case Format::BGRA8Unorm:     return MTL::PixelFormatBGRA8Unorm;
    case Format::BGRA8Srgb:      return MTL::PixelFormatBGRA8Unorm_sRGB;
    case Format::R16Float:       return MTL::PixelFormatR16Float;
    case Format::RG16Float:      return MTL::PixelFormatRG16Float;
    case Format::RGBA16Float:    return MTL::PixelFormatRGBA16Float;
    case Format::R32Float:       return MTL::PixelFormatR32Float;
    case Format::RG32Float:      return MTL::PixelFormatRG32Float;
    case Format::RGBA32Float:    return MTL::PixelFormatRGBA32Float;
    case Format::R32Uint:        return MTL::PixelFormatR32Uint;
    case Format::D32Float:       return MTL::PixelFormatDepth32Float;
    case Format::D24UnormS8Uint: return MTL::PixelFormatDepth32Float_Stencil8;
    case Format::Undefined:
    default:                     return MTL::PixelFormatInvalid;
  }
}

inline Format FromMtlPixelFormat( MTL::PixelFormat iFormat )
{
  switch ( iFormat )
  {
    case MTL::PixelFormatR8Unorm:              return Format::R8Unorm;
    case MTL::PixelFormatRG8Unorm:             return Format::RG8Unorm;
    case MTL::PixelFormatRGBA8Unorm:           return Format::RGBA8Unorm;
    case MTL::PixelFormatRGBA8Unorm_sRGB:      return Format::RGBA8Srgb;
    case MTL::PixelFormatBGRA8Unorm:           return Format::BGRA8Unorm;
    case MTL::PixelFormatBGRA8Unorm_sRGB:      return Format::BGRA8Srgb;
    case MTL::PixelFormatR16Float:             return Format::R16Float;
    case MTL::PixelFormatRG16Float:            return Format::RG16Float;
    case MTL::PixelFormatRGBA16Float:          return Format::RGBA16Float;
    case MTL::PixelFormatR32Float:             return Format::R32Float;
    case MTL::PixelFormatRG32Float:            return Format::RG32Float;
    case MTL::PixelFormatRGBA32Float:          return Format::RGBA32Float;
    case MTL::PixelFormatR32Uint:              return Format::R32Uint;
    case MTL::PixelFormatDepth32Float:         return Format::D32Float;
    case MTL::PixelFormatDepth32Float_Stencil8:return Format::D24UnormS8Uint;
    default:                                   return Format::Undefined;
  }
}

inline uint32_t GetFormatBytesPerPixel( Format iFormat )
{
  switch ( iFormat )
  {
    case Format::R8Unorm:        return 1u;
    case Format::RG8Unorm:       return 2u;
    case Format::R16Float:       return 2u;
    case Format::RGBA8Unorm:
    case Format::RGBA8Srgb:
    case Format::BGRA8Unorm:
    case Format::BGRA8Srgb:
    case Format::RG16Float:
    case Format::R32Float:
    case Format::R32Uint:
    case Format::D32Float:
    case Format::D24UnormS8Uint: return 4u;
    case Format::RGBA16Float:
    case Format::RG32Float:      return 8u;
    case Format::RGBA32Float:    return 16u;
    case Format::Undefined:
    default:                     return 4u;
  }
}

inline bool IsDepthFormat( Format iFormat )
{
  return ( iFormat == Format::D32Float ) || ( iFormat == Format::D24UnormS8Uint );
}

inline MTL::CullMode ToMtlCullMode( CullMode iMode )
{
  switch ( iMode )
  {
    case CullMode::Front: return MTL::CullModeFront;
    case CullMode::Back:  return MTL::CullModeBack;
    case CullMode::None:
    default:              return MTL::CullModeNone;
  }
}

inline MTL::CompareFunction ToMtlCompareOp( CompareOp iOp )
{
  switch ( iOp )
  {
    case CompareOp::Never:          return MTL::CompareFunctionNever;
    case CompareOp::Less:           return MTL::CompareFunctionLess;
    case CompareOp::Equal:          return MTL::CompareFunctionEqual;
    case CompareOp::LessOrEqual:    return MTL::CompareFunctionLessEqual;
    case CompareOp::Greater:        return MTL::CompareFunctionGreater;
    case CompareOp::NotEqual:       return MTL::CompareFunctionNotEqual;
    case CompareOp::GreaterOrEqual: return MTL::CompareFunctionGreaterEqual;
    case CompareOp::Always:
    default:                        return MTL::CompareFunctionAlways;
  }
}

} // namespace Gpu
} // namespace RTRT

#endif // RTRT_HAS_METAL

#endif // _RTRT_Gpu_Metal_MetalInternal_
