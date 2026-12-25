#ifndef _RTRT_Gpu_VulkanInternal_
#define _RTRT_Gpu_VulkanInternal_

#include "RTRT/Core/Handle.h"
#include "RTRT/Core/SparseSet.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN

#include <volk.h>
#include <vk_mem_alloc.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace RTRT
{
namespace Gpu
{

class StreamlineContext;

// ----------------------------------------------------------------------------
// Internal Vulkan Resource Records
// ----------------------------------------------------------------------------

struct GpuBufferRecord
{
  VkBuffer        _Buffer        = VK_NULL_HANDLE;
  VmaAllocation   _Allocation    = VK_NULL_HANDLE;
  uint64_t        _Size          = 0;
  uint64_t        _DeviceAddress = 0;
  BufferUsage     _Usage         = BufferUsage::None;
  MemoryUsage     _MemoryUsage   = MemoryUsage::GpuOnly;
  void *          _MappedPtr     = nullptr;
};

struct GpuTextureRecord
{
  VkImage         _Image         = VK_NULL_HANDLE;
  VkImageView     _ImageView     = VK_NULL_HANDLE;
  VmaAllocation   _Allocation    = VK_NULL_HANDLE;
  TextureDesc     _Desc;
  uint32_t        _BindlessIndex = Device::kInvalidBindlessIndex;
  bool            _OwnsImage     = true;
};

struct GpuSamplerRecord
{
  VkSampler       _Sampler       = VK_NULL_HANDLE;
  uint32_t        _BindlessIndex = Device::kInvalidBindlessIndex;
};

struct GpuPipelineRecord
{
  VkPipeline          _Pipeline         = VK_NULL_HANDLE;
  VkPipelineLayout    _Layout           = VK_NULL_HANDLE;
  VkPipelineBindPoint _BindPoint        = VK_PIPELINE_BIND_POINT_COMPUTE;
  VkShaderStageFlags  _PushStageFlags   = 0;
  uint32_t            _PushConstantSize = 0;
};

// ----------------------------------------------------------------------------
// Device::Impl
// ----------------------------------------------------------------------------

struct Device::Impl
{
  static constexpr uint32_t kMaxBindlessTextures  = 4096u;
  static constexpr uint32_t kMaxBindlessSamplers  = 64u;
  static constexpr uint32_t kMaxTimestampQueries  = 256u;

  VkInstance               _Instance               = VK_NULL_HANDLE;
  VkPhysicalDevice         _PhysicalDevice         = VK_NULL_HANDLE;
  VkDevice                 _Device                 = VK_NULL_HANDLE;
  VkQueue                  _GraphicsQueue          = VK_NULL_HANDLE;
  uint32_t                 _GraphicsQueueFamily    = 0;
  VmaAllocator             _Allocator              = VK_NULL_HANDLE;

  VkCommandPool            _ImmediateCmdPool       = VK_NULL_HANDLE;
  VkCommandBuffer          _ImmediateCmdBuffer     = VK_NULL_HANDLE;
  VkFence                  _ImmediateFence         = VK_NULL_HANDLE;

  // Global Bindless Descriptor Set (Set 0: Binding 0 = Sampled Textures, Binding 1 = Samplers)
  VkDescriptorSetLayout    _BindlessSetLayout      = VK_NULL_HANDLE;
  VkDescriptorPool         _BindlessDescriptorPool = VK_NULL_HANDLE;
  VkDescriptorSet          _BindlessDescriptorSet  = VK_NULL_HANDLE;
  std::vector<uint32_t>    _FreeBindlessTextureSlots;
  uint32_t                 _NextBindlessTextureSlot = 0;
  std::vector<uint32_t>    _FreeBindlessSamplerSlots;
  uint32_t                 _NextBindlessSamplerSlot = 0;

  // GPU Timestamp Query Pool for RenderGraph
  VkQueryPool              _TimestampQueryPool     = VK_NULL_HANDLE;

  DeviceFeatures                    _Features;
  bool                              _Initialized            = false;
  std::unique_ptr<StreamlineContext> _Streamline;

  Core::HandleAllocator<BufferTag>                _BufferAlloc;
  Core::SparseSet<GpuBufferRecord, BufferTag>     _Buffers;

  Core::HandleAllocator<TextureTag>               _TextureAlloc;
  Core::SparseSet<GpuTextureRecord, TextureTag>   _Textures;

  Core::HandleAllocator<SamplerTag>               _SamplerAlloc;
  Core::SparseSet<GpuSamplerRecord, SamplerTag>   _Samplers;

  Core::HandleAllocator<PipelineTag>              _PipelineAlloc;
  Core::SparseSet<GpuPipelineRecord, PipelineTag> _Pipelines;

  // Helpers for external Swapchain image registration
  TextureHandle RegisterExternalTexture( VkImage iImage, VkImageView iView, const TextureDesc & iDesc );
  void          UnregisterExternalTexture( TextureHandle iHandle );

  // Bind TLAS to global bindless descriptor set (Set 0, Binding 2) when HW RT is available
  void          UpdateBindlessTlas( VkAccelerationStructureKHR iTlas );

  bool ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const;
};

// ----------------------------------------------------------------------------
// Vulkan Enum Conversion Helpers
// ----------------------------------------------------------------------------

inline VkFormat ToVkFormat( Format iFormat )
{
  switch ( iFormat )
  {
    case Format::R8Unorm:        return VK_FORMAT_R8_UNORM;
    case Format::RG8Unorm:       return VK_FORMAT_R8G8_UNORM;
    case Format::RGBA8Unorm:     return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::RGBA8Srgb:      return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::BGRA8Unorm:     return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::BGRA8Srgb:      return VK_FORMAT_B8G8R8A8_SRGB;
    case Format::R16Float:       return VK_FORMAT_R16_SFLOAT;
    case Format::RG16Float:      return VK_FORMAT_R16G16_SFLOAT;
    case Format::RGBA16Float:    return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::R32Float:       return VK_FORMAT_R32_SFLOAT;
    case Format::RG32Float:      return VK_FORMAT_R32G32_SFLOAT;
    case Format::RGBA32Float:    return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Format::R32Uint:        return VK_FORMAT_R32_UINT;
    case Format::D32Float:       return VK_FORMAT_D32_SFLOAT;
    case Format::D24UnormS8Uint: return VK_FORMAT_D24_UNORM_S8_UINT;
    case Format::Undefined:
    default:                     return VK_FORMAT_UNDEFINED;
  }
}

inline Format FromVkFormat( VkFormat iFormat )
{
  switch ( iFormat )
  {
    case VK_FORMAT_R8_UNORM:           return Format::R8Unorm;
    case VK_FORMAT_R8G8_UNORM:         return Format::RG8Unorm;
    case VK_FORMAT_R8G8B8A8_UNORM:     return Format::RGBA8Unorm;
    case VK_FORMAT_R8G8B8A8_SRGB:      return Format::RGBA8Srgb;
    case VK_FORMAT_B8G8R8A8_UNORM:     return Format::BGRA8Unorm;
    case VK_FORMAT_B8G8R8A8_SRGB:      return Format::BGRA8Srgb;
    case VK_FORMAT_R16_SFLOAT:         return Format::R16Float;
    case VK_FORMAT_R16G16_SFLOAT:      return Format::RG16Float;
    case VK_FORMAT_R16G16B16A16_SFLOAT:return Format::RGBA16Float;
    case VK_FORMAT_R32_SFLOAT:         return Format::R32Float;
    case VK_FORMAT_R32G32_SFLOAT:      return Format::RG32Float;
    case VK_FORMAT_R32G32B32A32_SFLOAT:return Format::RGBA32Float;
    case VK_FORMAT_R32_UINT:           return Format::R32Uint;
    case VK_FORMAT_D32_SFLOAT:         return Format::D32Float;
    case VK_FORMAT_D24_UNORM_S8_UINT:  return Format::D24UnormS8Uint;
    default:                           return Format::Undefined;
  }
}

inline bool IsDepthFormat( Format iFormat )
{
  return ( iFormat == Format::D32Float ) || ( iFormat == Format::D24UnormS8Uint );
}

inline VkImageAspectFlags GetImageAspectMask( Format iFormat )
{
  if ( iFormat == Format::D32Float )
    return VK_IMAGE_ASPECT_DEPTH_BIT;
  if ( iFormat == Format::D24UnormS8Uint )
    return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
  return VK_IMAGE_ASPECT_COLOR_BIT;
}

struct SyncStateInfo
{
  VkPipelineStageFlags2 _StageMask  = VK_PIPELINE_STAGE_2_NONE;
  VkAccessFlags2        _AccessMask = VK_ACCESS_2_NONE;
  VkImageLayout         _Layout     = VK_IMAGE_LAYOUT_UNDEFINED;
};

inline SyncStateInfo ToSyncStateInfo( ResourceState iState )
{
  switch ( iState )
  {
    case ResourceState::Undefined:
      return { VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, VK_ACCESS_2_NONE, VK_IMAGE_LAYOUT_UNDEFINED };
    case ResourceState::General:
      return { VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL };
    case ResourceState::TransferSrc:
      return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL };
    case ResourceState::TransferDst:
      return { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL };
    case ResourceState::ShaderRead:
      return { VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    case ResourceState::StorageReadWrite:
      return { VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL };
    case ResourceState::ColorAttachment:
      return { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    case ResourceState::DepthStencilRead:
      return { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL };
    case ResourceState::DepthStencilWrite:
      return { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    case ResourceState::IndirectArgument:
      return { VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT, VK_IMAGE_LAYOUT_UNDEFINED };
    case ResourceState::Present:
      return { VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, VK_ACCESS_2_NONE, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR };
    default:
      return { VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL };
  }
}

} // namespace Gpu
} // namespace RTRT

#endif // RTRT_HAS_VULKAN

#endif // _RTRT_Gpu_VulkanInternal_
