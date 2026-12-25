#ifndef _RTRT_Gpu_Device_
#define _RTRT_Gpu_Device_

#include "RTRT/Gpu/GpuTypes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace RTRT
{
namespace Gpu
{

class CommandList;

// ----------------------------------------------------------------------------
// Device (Vulkan 1.3 Thin Wrapper, PIMPL-isolated)
// ----------------------------------------------------------------------------

struct VulkanNativeHandles
{
  void *   _Instance            = nullptr;
  void *   _PhysicalDevice      = nullptr;
  void *   _Device              = nullptr;
  void *   _GraphicsQueue       = nullptr;
  uint32_t _GraphicsQueueFamily = 0u;
};

struct GpuNativeHandles
{
  GpuBackendApi _BackendApi          = GpuBackendApi::None;
  void *        _Instance            = nullptr;
  void *        _PhysicalDevice      = nullptr;
  void *        _Device              = nullptr;
  void *        _CommandQueue        = nullptr;
  uint32_t      _GraphicsQueueFamily = 0u;
};

class Device
{
public:

  static constexpr uint32_t kInvalidBindlessIndex = 0xFFFFFFFFu;

  Device();
  ~Device();

  Device( const Device & ) = delete;
  Device & operator=( const Device & ) = delete;

  Device( Device && iOther ) noexcept;
  Device & operator=( Device && iOther ) noexcept;

  static bool IsGpuAvailable();
  static bool IsVulkanAvailable();

  bool Initialize( const DeviceCreateInfo & iInfo, std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const;
  void WaitIdle() const;

  const DeviceFeatures & GetFeatures() const;
  VulkanNativeHandles    GetNativeHandles() const;
  GpuNativeHandles       GetGpuNativeHandles() const;
  bool                   ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const;

  // --- Buffers ---
  BufferHandle CreateBuffer( const BufferDesc & iDesc, const void * iInitialData = nullptr );
  void         DestroyBuffer( BufferHandle iHandle );
  uint64_t     GetBufferDeviceAddress( BufferHandle iHandle ) const;
  uint64_t     GetBufferSize( BufferHandle iHandle ) const;
  void *       MapBuffer( BufferHandle iHandle );
  void         UnmapBuffer( BufferHandle iHandle );
  bool         UploadBuffer( BufferHandle iHandle, const void * iData, size_t iSize, size_t iOffset = 0 );
  bool         ReadbackBuffer( BufferHandle iHandle, void * oData, size_t iSize, size_t iOffset = 0 );

  // --- Textures ---
  TextureHandle CreateTexture( const TextureDesc & iDesc, const void * iInitialData = nullptr, size_t iDataSize = 0 );
  void          DestroyTexture( TextureHandle iHandle );
  uint32_t      GetBindlessTextureIndex( TextureHandle iHandle ) const;
  TextureDesc   GetTextureDesc( TextureHandle iHandle ) const;

  // --- Samplers ---
  SamplerHandle CreateSampler( const SamplerDesc & iDesc );
  void          DestroySampler( SamplerHandle iHandle );
  uint32_t      GetBindlessSamplerIndex( SamplerHandle iHandle ) const;

  // --- Pipelines ---
  PipelineHandle CreateComputePipeline( const ComputePipelineDesc & iDesc, std::string * oError = nullptr );
  PipelineHandle CreateGraphicsPipeline( const GraphicsPipelineDesc & iDesc, std::string * oError = nullptr );
  void           DestroyPipeline( PipelineHandle iHandle );

  // --- Command Execution ---
  bool ExecuteImmediate( const std::function<void(CommandList &)> & iRecordFn );

  // Internal access for Engine/src/Gpu and Engine/src/Render implementation files
  struct Impl;
  Impl *       GetImpl() { return _Impl.get(); }
  const Impl * GetImpl() const { return _Impl.get(); }

private:

  std::unique_ptr<Impl> _Impl;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_Device_
