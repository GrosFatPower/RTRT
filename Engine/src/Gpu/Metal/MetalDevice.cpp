#define NS_PRIVATE_IMPLEMENTATION
#define CA_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION

#include "Gpu/Metal/MetalInternal.h"
#include "RTRT/Gpu/CommandList.h"

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <iostream>

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

// ----------------------------------------------------------------------------
// Internal Helpers
// ----------------------------------------------------------------------------

namespace
{

MTL::SamplerMinMagFilter ToMtlMinMagFilter( FilterMode iMode )
{
  return ( iMode == FilterMode::Nearest )
    ? MTL::SamplerMinMagFilterNearest
    : MTL::SamplerMinMagFilterLinear;
}

MTL::SamplerMipFilter ToMtlMipFilter( FilterMode iMode )
{
  return ( iMode == FilterMode::Nearest )
    ? MTL::SamplerMipFilterNearest
    : MTL::SamplerMipFilterLinear;
}

MTL::SamplerAddressMode ToMtlAddressMode( AddressMode iMode )
{
  switch ( iMode )
  {
    case AddressMode::MirroredRepeat: return MTL::SamplerAddressModeMirrorRepeat;
    case AddressMode::ClampToEdge:    return MTL::SamplerAddressModeClampToEdge;
    case AddressMode::Repeat:
    default:                          return MTL::SamplerAddressModeRepeat;
  }
}

MTL::TextureUsage ToMtlTextureUsage( TextureUsage iUsage )
{
  MTL::TextureUsage usage = MTL::TextureUsageUnknown;
  if ( HasFlag(iUsage, TextureUsage::Sampled) )
    usage |= MTL::TextureUsageShaderRead;
  if ( HasFlag(iUsage, TextureUsage::Storage) )
    usage |= ( MTL::TextureUsageShaderRead | MTL::TextureUsageShaderWrite );
  if ( HasFlag(iUsage, TextureUsage::ColorAttachment) || HasFlag(iUsage, TextureUsage::DepthStencilAttachment) )
    usage |= MTL::TextureUsageRenderTarget;
  if ( usage == MTL::TextureUsageUnknown )
    usage = MTL::TextureUsageShaderRead;
  return usage;
}

MTL::Library * CompileMetalLibrary(
  MTL::Device *       iDevice,
  const std::string & iSource,
  std::string *       oError )
{
  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  NS::String * nsSrc = NS::String::string(iSource.c_str(), NS::UTF8StringEncoding);
  MTL::CompileOptions * opts = MTL::CompileOptions::alloc()->init();
  // Disable fast-math so IEEE-754 subnormals (e.g. asfloat(uint) instance IDs in AOVs)
  // and isfinite/isnan guards match Vulkan SPIR-V semantics.
  opts->setFastMathEnabled(false);
  opts->setLanguageVersion(MTL::LanguageVersion3_1);

  NS::Error * err = nullptr;
  MTL::Library * lib = iDevice->newLibrary(nsSrc, opts, &err);
  if ( !lib && oError )
  {
    if ( err && err->localizedDescription() )
      *oError = std::string("Metal library compile failed: ") + err->localizedDescription()->utf8String();
    else
      *oError = "Metal library compile failed: unknown error.";
  }

  opts->release();
  pool->release();
  return lib;
}

} // namespace

// ----------------------------------------------------------------------------
// Device::Impl Helpers
// ----------------------------------------------------------------------------

TextureHandle Device::Impl::RegisterExternalTexture( MTL::Texture * iTexture, const TextureDesc & iDesc )
{
  TextureHandle handle = _TextureAlloc.Allocate();
  GpuTextureRecord rec;
  rec._Texture       = iTexture;
  rec._Desc          = iDesc;
  rec._BindlessIndex = Device::kInvalidBindlessIndex;
  rec._OwnsTexture   = false;
  if ( rec._Texture )
    rec._Texture->retain();
  _Textures.Emplace(handle, rec);
  return handle;
}

void Device::Impl::UnregisterExternalTexture( TextureHandle iHandle )
{
  if ( !_TextureAlloc.IsAlive(iHandle) )
    return;
  if ( GpuTextureRecord * rec = _Textures.TryGet(iHandle) )
  {
    if ( rec->_Texture )
    {
      rec->_Texture->release();
      rec->_Texture = nullptr;
    }
  }
  _Textures.Remove(iHandle);
  _TextureAlloc.Release(iHandle);
}

void Device::Impl::UpdateBindlessTlas(
  MTL::AccelerationStructure *                         iTlas,
  const std::vector<MTL::AccelerationStructure *> &    iBlasList )
{
  if ( !_Initialized || !_BindlessTable )
    return;

  _BoundTlas = iTlas;
  _BindlessTable->_Tlas = iTlas ? iTlas->gpuResourceID()._impl : 0ull;

  _ExternalAccelResources.clear();
  if ( iTlas )
    _ExternalAccelResources.push_back(iTlas);
  for ( MTL::AccelerationStructure * blas : iBlasList )
  {
    if ( blas )
      _ExternalAccelResources.push_back(blas);
  }
  _ResidencyDirty = true;
}

void Device::Impl::RebuildResidencyListIfNeeded()
{
  if ( !_ResidencyDirty )
    return;

  _ResidentResources.clear();
  _ResidentResources.reserve(
    _Buffers.Data().size() + _Textures.Data().size() + _ExternalAccelResources.size() + 1u);

  if ( _BindlessArgBuffer )
    _ResidentResources.push_back(_BindlessArgBuffer);

  for ( const GpuBufferRecord & b : _Buffers.Data() )
  {
    if ( b._Buffer )
      _ResidentResources.push_back(b._Buffer);
  }
  for ( const GpuTextureRecord & t : _Textures.Data() )
  {
    if ( t._Texture && t._OwnsTexture )
      _ResidentResources.push_back(t._Texture);
  }
  for ( const MTL::Resource * r : _ExternalAccelResources )
  {
    if ( r )
      _ResidentResources.push_back(r);
  }

  _ResidencyDirty = false;
}

void Device::Impl::ApplyResidency( MTL::RenderCommandEncoder * iEncoder )
{
  if ( !iEncoder )
    return;
  RebuildResidencyListIfNeeded();
  if ( !_ResidentResources.empty() )
  {
    iEncoder->useResources(
      _ResidentResources.data(),
      static_cast<NS::UInteger>(_ResidentResources.size()),
      MTL::ResourceUsageRead | MTL::ResourceUsageWrite | MTL::ResourceUsageSample);
  }
}

void Device::Impl::ApplyResidency( MTL::ComputeCommandEncoder * iEncoder )
{
  if ( !iEncoder )
    return;
  RebuildResidencyListIfNeeded();
  if ( !_ResidentResources.empty() )
  {
    iEncoder->useResources(
      _ResidentResources.data(),
      static_cast<NS::UInteger>(_ResidentResources.size()),
      MTL::ResourceUsageRead | MTL::ResourceUsageWrite | MTL::ResourceUsageSample);
  }
}

bool Device::Impl::ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const
{
  if ( !_Initialized || !_TimestampSampleBuffer || ( iQueryCount == 0u ) )
    return false;
  if ( ( iFirstQuery + iQueryCount ) > kMaxTimestampQueries )
    return false;

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  NS::Data * data = _TimestampSampleBuffer->resolveCounterRange(NS::Range::Make(iFirstQuery, iQueryCount));
  bool ok = false;
  if ( data && ( data->length() >= ( iQueryCount * sizeof(uint64_t) ) ) )
  {
    oTimestamps.resize(iQueryCount);
    std::memcpy(oTimestamps.data(), data->mutableBytes(), iQueryCount * sizeof(uint64_t));
    ok = true;
  }
  pool->release();
  return ok;
}

// ----------------------------------------------------------------------------
// Device Lifecycle
// ----------------------------------------------------------------------------

Device::Device()
  : _Impl(std::make_unique<Impl>())
{
}

Device::~Device()
{
  Shutdown();
}

Device::Device( Device && iOther ) noexcept = default;
Device & Device::operator=( Device && iOther ) noexcept = default;

bool Device::IsGpuAvailable()
{
  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::Device * dev = MTL::CreateSystemDefaultDevice();
  const bool available = ( dev != nullptr );
  if ( dev )
    dev->release();
  pool->release();
  return available;
}

bool Device::IsVulkanAvailable()
{
  return false;
}

bool Device::Initialize( const DeviceCreateInfo & iInfo, std::string * oError )
{
  (void)iInfo;
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();

  if ( _Impl->_Initialized )
    return true;

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();

  _Impl->_Device = MTL::CreateSystemDefaultDevice();
  if ( !_Impl->_Device )
  {
    pool->release();
    if ( oError )
      *oError = "Device::Initialize failed: MTL::CreateSystemDefaultDevice returned null.";
    return false;
  }

  _Impl->_CommandQueue = _Impl->_Device->newCommandQueue();
  if ( !_Impl->_CommandQueue )
  {
    pool->release();
    Shutdown();
    if ( oError )
      *oError = "Device::Initialize failed: newCommandQueue failed.";
    return false;
  }

  _Impl->_PassFence = _Impl->_Device->newFence();

  // Populate DeviceFeatures
  _Impl->_Features._BackendApi               = GpuBackendApi::Metal;
  _Impl->_Features._DeviceName               = _Impl->_Device->name() ? _Impl->_Device->name()->utf8String() : "Apple Metal GPU";
  _Impl->_Features._ApiVersionMajor          = 3u;
  _Impl->_Features._ApiVersionMinor          = 2u;
  _Impl->_Features._ApiVersionPatch          = 0u;
  _Impl->_Features._HasDynamicRendering      = true;
  _Impl->_Features._HasSynchronization2      = true;
  _Impl->_Features._HasTimelineSemaphore     = true;
  _Impl->_Features._HasBufferDeviceAddress   = true;
  _Impl->_Features._HasDescriptorIndexing    = true;
  _Impl->_Features._HasAccelerationStructure = _Impl->_Device->supportsRaytracing();
  _Impl->_Features._HasHardwareRayQuery      = _Impl->_Device->supportsRaytracing();
  _Impl->_Features._HasDlssSr                = false;
  _Impl->_Features._HasDlssRr                = false;
  _Impl->_Features._MaxBindlessTextures      = Impl::kMaxBindlessTextures;
  _Impl->_Features._MaxBindlessSamplers      = Impl::kMaxBindlessSamplers;
  _Impl->_Features._TimestampPeriodNs        = 1.0f;

  // Allocate Tier-2 Bindless Argument Buffer (StorageModeShared)
  _Impl->_BindlessArgBuffer = _Impl->_Device->newBuffer(
    sizeof(MetalBindlessTableGpu),
    MTL::ResourceStorageModeShared);
  if ( !_Impl->_BindlessArgBuffer )
  {
    pool->release();
    Shutdown();
    if ( oError )
      *oError = "Device::Initialize failed: bindless argument buffer allocation failed.";
    return false;
  }
  _Impl->_BindlessTable = static_cast<MetalBindlessTableGpu *>(_Impl->_BindlessArgBuffer->contents());
  std::memset(_Impl->_BindlessTable, 0, sizeof(MetalBindlessTableGpu));

  // Optional GPU Timestamp Counter Sample Buffer
  if ( NS::Array * counterSets = _Impl->_Device->counterSets() )
  {
    for ( NS::UInteger i = 0; i < counterSets->count(); ++i )
    {
      auto * cs = static_cast<MTL::CounterSet *>(counterSets->object(i));
      if ( cs && cs->name() && cs->name()->isEqualToString(MTL::CommonCounterSetTimestamp) )
      {
        MTL::CounterSampleBufferDescriptor * csDesc = MTL::CounterSampleBufferDescriptor::alloc()->init();
        csDesc->setCounterSet(cs);
        csDesc->setStorageMode(MTL::StorageModeShared);
        csDesc->setSampleCount(Impl::kMaxTimestampQueries);
        NS::Error * csErr = nullptr;
        _Impl->_TimestampSampleBuffer = _Impl->_Device->newCounterSampleBuffer(csDesc, &csErr);
        csDesc->release();
        break;
      }
    }
  }

  _Impl->_ResidencyDirty = true;
  _Impl->_Initialized    = true;
  pool->release();
  return true;
}

void Device::Shutdown()
{
  if ( !_Impl )
    return;

  if ( _Impl->_Device )
  {
    WaitIdle();

    for ( GpuPipelineRecord & p : _Impl->_Pipelines.Data() )
    {
      if ( p._ComputePipeline )   p._ComputePipeline->release();
      if ( p._RenderPipeline )    p._RenderPipeline->release();
      if ( p._DepthStencilState ) p._DepthStencilState->release();
    }
    _Impl->_Pipelines.Clear();
    _Impl->_PipelineAlloc.Clear();

    for ( GpuSamplerRecord & s : _Impl->_Samplers.Data() )
    {
      if ( s._Sampler ) s._Sampler->release();
    }
    _Impl->_Samplers.Clear();
    _Impl->_SamplerAlloc.Clear();

    for ( GpuTextureRecord & t : _Impl->_Textures.Data() )
    {
      if ( t._Texture ) t._Texture->release();
    }
    _Impl->_Textures.Clear();
    _Impl->_TextureAlloc.Clear();

    for ( GpuBufferRecord & b : _Impl->_Buffers.Data() )
    {
      if ( b._Buffer ) b._Buffer->release();
    }
    _Impl->_Buffers.Clear();
    _Impl->_BufferAlloc.Clear();

    if ( _Impl->_TimestampSampleBuffer )
    {
      _Impl->_TimestampSampleBuffer->release();
      _Impl->_TimestampSampleBuffer = nullptr;
    }

    if ( _Impl->_BindlessArgBuffer )
    {
      _Impl->_BindlessArgBuffer->release();
      _Impl->_BindlessArgBuffer = nullptr;
      _Impl->_BindlessTable     = nullptr;
    }

    if ( _Impl->_PassFence )
    {
      _Impl->_PassFence->release();
      _Impl->_PassFence = nullptr;
    }

    if ( _Impl->_CommandQueue )
    {
      _Impl->_CommandQueue->release();
      _Impl->_CommandQueue = nullptr;
    }

    _Impl->_Device->release();
    _Impl->_Device = nullptr;
  }

  _Impl->_ResidentResources.clear();
  _Impl->_ExternalAccelResources.clear();
  _Impl->_BoundTlas = nullptr;
  _Impl->_FreeBindlessTextureSlots.clear();
  _Impl->_NextBindlessTextureSlot = 0u;
  _Impl->_FreeBindlessSamplerSlots.clear();
  _Impl->_NextBindlessSamplerSlot = 0u;
  _Impl->_ResidencyDirty = true;
  _Impl->_Initialized    = false;
}

bool Device::IsInitialized() const
{
  return _Impl && _Impl->_Initialized;
}

void Device::WaitIdle() const
{
  if ( !IsInitialized() || !_Impl->_CommandQueue )
    return;

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  if ( MTL::CommandBuffer * cmdBuf = _Impl->_CommandQueue->commandBuffer() )
  {
    cmdBuf->commit();
    cmdBuf->waitUntilCompleted();
  }
  pool->release();
}

const DeviceFeatures & Device::GetFeatures() const
{
  return _Impl->_Features;
}

VulkanNativeHandles Device::GetNativeHandles() const
{
  return VulkanNativeHandles{};
}

GpuNativeHandles Device::GetGpuNativeHandles() const
{
  GpuNativeHandles h;
  if ( IsInitialized() )
  {
    h._BackendApi   = GpuBackendApi::Metal;
    h._Device       = _Impl->_Device;
    h._CommandQueue = _Impl->_CommandQueue;
  }
  return h;
}

bool Device::ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const
{
  return IsInitialized() && _Impl->ReadTimestampQueryResults(iFirstQuery, iQueryCount, oTimestamps);
}

// ----------------------------------------------------------------------------
// Buffers
// ----------------------------------------------------------------------------

BufferHandle Device::CreateBuffer( const BufferDesc & iDesc, const void * iInitialData )
{
  if ( !IsInitialized() || ( iDesc._Size == 0u ) )
    return BufferHandle::Invalid();

  const MTL::ResourceOptions opts = ( iDesc._MemoryUsage == MemoryUsage::GpuOnly )
    ? MTL::ResourceStorageModePrivate
    : MTL::ResourceStorageModeShared;

  MTL::Buffer * buf = _Impl->_Device->newBuffer(static_cast<NS::UInteger>(iDesc._Size), opts);
  if ( !buf )
    return BufferHandle::Invalid();

  if ( !iDesc._DebugName.empty() )
  {
    NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
    buf->setLabel(NS::String::string(iDesc._DebugName.c_str(), NS::UTF8StringEncoding));
    pool->release();
  }

  GpuBufferRecord rec;
  rec._Buffer        = buf;
  rec._Size          = iDesc._Size;
  rec._DeviceAddress = buf->gpuAddress();
  rec._Usage         = iDesc._Usage;
  rec._MemoryUsage   = iDesc._MemoryUsage;
  rec._MappedPtr     = ( iDesc._MemoryUsage != MemoryUsage::GpuOnly ) ? buf->contents() : nullptr;

  BufferHandle handle = _Impl->_BufferAlloc.Allocate();
  _Impl->_Buffers.Emplace(handle, rec);
  _Impl->_ResidencyDirty = true;

  if ( iInitialData )
    UploadBuffer(handle, iInitialData, static_cast<size_t>(iDesc._Size), 0u);

  return handle;
}

void Device::DestroyBuffer( BufferHandle iHandle )
{
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return;

  if ( GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle) )
  {
    if ( rec->_Buffer )
    {
      rec->_Buffer->release();
      rec->_Buffer = nullptr;
    }
  }
  _Impl->_Buffers.Remove(iHandle);
  _Impl->_BufferAlloc.Release(iHandle);
  _Impl->_ResidencyDirty = true;
}

uint64_t Device::GetBufferDeviceAddress( BufferHandle iHandle ) const
{
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return 0u;
  const GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  return rec ? rec->_DeviceAddress : 0u;
}

uint64_t Device::GetBufferSize( BufferHandle iHandle ) const
{
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return 0u;
  const GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  return rec ? rec->_Size : 0u;
}

void * Device::MapBuffer( BufferHandle iHandle )
{
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return nullptr;
  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || ( rec->_MemoryUsage == MemoryUsage::GpuOnly ) || !rec->_Buffer )
    return nullptr;
  rec->_MappedPtr = rec->_Buffer->contents();
  return rec->_MappedPtr;
}

void Device::UnmapBuffer( BufferHandle iHandle )
{
  (void)iHandle;
  // StorageModeShared on Apple Silicon is persistently coherent; no unmap needed.
}

bool Device::UploadBuffer( BufferHandle iHandle, const void * iData, size_t iSize, size_t iOffset )
{
  if ( !IsInitialized() || !iData || ( iSize == 0u ) || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return false;

  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || !rec->_Buffer || ( ( iOffset + iSize ) > rec->_Size ) )
    return false;

  if ( rec->_MemoryUsage != MemoryUsage::GpuOnly )
  {
    std::memcpy(static_cast<uint8_t *>(rec->_Buffer->contents()) + iOffset, iData, iSize);
    return true;
  }

  // Private GPU buffer: stage through a temporary StorageModeShared buffer
  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::Buffer * staging = _Impl->_Device->newBuffer(iData, static_cast<NS::UInteger>(iSize), MTL::ResourceStorageModeShared);
  if ( !staging )
  {
    pool->release();
    return false;
  }

  MTL::CommandBuffer * cmdBuf = _Impl->_CommandQueue->commandBuffer();
  MTL::BlitCommandEncoder * blit = cmdBuf ? cmdBuf->blitCommandEncoder() : nullptr;
  bool ok = false;
  if ( blit )
  {
    blit->copyFromBuffer(staging, 0u, rec->_Buffer, static_cast<NS::UInteger>(iOffset), static_cast<NS::UInteger>(iSize));
    blit->endEncoding();
    cmdBuf->commit();
    cmdBuf->waitUntilCompleted();
    ok = ( cmdBuf->status() == MTL::CommandBufferStatusCompleted );
  }
  staging->release();
  pool->release();
  return ok;
}

bool Device::ReadbackBuffer( BufferHandle iHandle, void * oData, size_t iSize, size_t iOffset )
{
  if ( !IsInitialized() || !oData || ( iSize == 0u ) || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return false;

  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || !rec->_Buffer || ( ( iOffset + iSize ) > rec->_Size ) )
    return false;

  if ( rec->_MemoryUsage != MemoryUsage::GpuOnly )
  {
    std::memcpy(oData, static_cast<const uint8_t *>(rec->_Buffer->contents()) + iOffset, iSize);
    return true;
  }

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::Buffer * staging = _Impl->_Device->newBuffer(static_cast<NS::UInteger>(iSize), MTL::ResourceStorageModeShared);
  if ( !staging )
  {
    pool->release();
    return false;
  }

  MTL::CommandBuffer * cmdBuf = _Impl->_CommandQueue->commandBuffer();
  MTL::BlitCommandEncoder * blit = cmdBuf ? cmdBuf->blitCommandEncoder() : nullptr;
  bool ok = false;
  if ( blit )
  {
    blit->copyFromBuffer(rec->_Buffer, static_cast<NS::UInteger>(iOffset), staging, 0u, static_cast<NS::UInteger>(iSize));
    blit->endEncoding();
    cmdBuf->commit();
    cmdBuf->waitUntilCompleted();
    if ( cmdBuf->status() == MTL::CommandBufferStatusCompleted )
    {
      std::memcpy(oData, staging->contents(), iSize);
      ok = true;
    }
  }
  staging->release();
  pool->release();
  return ok;
}

// ----------------------------------------------------------------------------
// Textures
// ----------------------------------------------------------------------------

TextureHandle Device::CreateTexture( const TextureDesc & iDesc, const void * iInitialData, size_t iDataSize )
{
  if ( !IsInitialized() || ( iDesc._Width == 0u ) || ( iDesc._Height == 0u ) )
    return TextureHandle::Invalid();

  const MTL::PixelFormat pixFmt = ToMtlPixelFormat(iDesc._Format);
  if ( pixFmt == MTL::PixelFormatInvalid )
    return TextureHandle::Invalid();

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();

  TextureDesc desc = iDesc;
  desc._Depth       = std::max(1u, desc._Depth);
  desc._MipLevels   = std::max(1u, desc._MipLevels);
  desc._ArrayLayers = std::max(1u, desc._ArrayLayers);

  bool generateMipChain = ( desc._MipLevels > 1u );
  if ( iInitialData && ( iDataSize > 0u ) )
  {
    const bool float32Supported = ( desc._Format != Format::RGBA32Float ) || _Impl->_Device->supports32BitFloatFiltering();
    const bool mipFormatOk = ( desc._Format == Format::RGBA8Unorm )
      || ( desc._Format == Format::BGRA8Unorm )
      || ( desc._Format == Format::RGBA16Float )
      || ( ( desc._Format == Format::RGBA32Float ) && float32Supported );

    if ( ( desc._MipLevels <= 1u )
      && ( desc._Depth <= 1u )
      && ( desc._ArrayLayers <= 1u )
      && HasFlag(desc._Usage, TextureUsage::Sampled)
      && mipFormatOk )
    {
      uint32_t maxDim = std::max(desc._Width, desc._Height);
      uint32_t mips = 1u;
      while ( maxDim > 1u )
      {
        maxDim >>= 1u;
        ++mips;
      }
      desc._MipLevels  = mips;
      generateMipChain = ( mips > 1u );
    }
  }

  MTL::TextureUsage mtlUsage = ToMtlTextureUsage(desc._Usage);
  if ( generateMipChain )
    mtlUsage |= MTL::TextureUsageRenderTarget;

  MTL::TextureDescriptor * td = MTL::TextureDescriptor::alloc()->init();
  td->setTextureType(( desc._Depth > 1u ) ? MTL::TextureType3D : MTL::TextureType2D);
  td->setPixelFormat(pixFmt);
  td->setWidth(desc._Width);
  td->setHeight(desc._Height);
  td->setDepth(desc._Depth);
  td->setMipmapLevelCount(desc._MipLevels);
  td->setArrayLength(desc._ArrayLayers);
  td->setStorageMode(MTL::StorageModePrivate);
  td->setUsage(mtlUsage);

  MTL::Texture * tex = _Impl->_Device->newTexture(td);
  td->release();
  if ( !tex )
  {
    pool->release();
    return TextureHandle::Invalid();
  }

  if ( !desc._DebugName.empty() )
    tex->setLabel(NS::String::string(desc._DebugName.c_str(), NS::UTF8StringEncoding));

  GpuTextureRecord rec;
  rec._Texture       = tex;
  rec._Desc          = desc;
  rec._BindlessIndex = kInvalidBindlessIndex;
  rec._OwnsTexture   = true;

  // Register sampled textures into Tier-2 bindless argument buffer
  if ( HasFlag(desc._Usage, TextureUsage::Sampled) && _Impl->_BindlessTable )
  {
    uint32_t slot = kInvalidBindlessIndex;
    if ( !_Impl->_FreeBindlessTextureSlots.empty() )
    {
      slot = _Impl->_FreeBindlessTextureSlots.back();
      _Impl->_FreeBindlessTextureSlots.pop_back();
    }
    else if ( _Impl->_NextBindlessTextureSlot < _Impl->_Features._MaxBindlessTextures )
    {
      slot = _Impl->_NextBindlessTextureSlot++;
    }

    if ( slot != kInvalidBindlessIndex )
    {
      rec._BindlessIndex = slot;
      _Impl->_BindlessTable->_Textures[slot] = tex->gpuResourceID()._impl;
    }
  }

  TextureHandle handle = _Impl->_TextureAlloc.Allocate();
  _Impl->_Textures.Emplace(handle, rec);
  _Impl->_ResidencyDirty = true;

  if ( iInitialData && ( iDataSize > 0u ) )
  {
    MTL::Buffer * staging = _Impl->_Device->newBuffer(iInitialData, static_cast<NS::UInteger>(iDataSize), MTL::ResourceStorageModeShared);
    if ( staging )
    {
      const uint32_t bpp = GetFormatBytesPerPixel(desc._Format);
      const NS::UInteger bytesPerRow   = static_cast<NS::UInteger>(desc._Width) * bpp;
      const NS::UInteger bytesPerImage = bytesPerRow * static_cast<NS::UInteger>(desc._Height);

      MTL::CommandBuffer * cmdBuf = _Impl->_CommandQueue->commandBuffer();
      MTL::BlitCommandEncoder * blit = cmdBuf ? cmdBuf->blitCommandEncoder() : nullptr;
      if ( blit )
      {
        blit->copyFromBuffer(
          staging,
          0u,
          bytesPerRow,
          bytesPerImage,
          MTL::Size::Make(desc._Width, desc._Height, desc._Depth),
          tex,
          0u,
          0u,
          MTL::Origin::Make(0u, 0u, 0u));
        if ( desc._MipLevels > 1u )
          blit->generateMipmaps(tex);
        blit->endEncoding();
        cmdBuf->commit();
        cmdBuf->waitUntilCompleted();
      }
      staging->release();
    }
  }

  pool->release();
  return handle;
}

void Device::DestroyTexture( TextureHandle iHandle )
{
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return;

  if ( GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle) )
  {
    if ( rec->_BindlessIndex != kInvalidBindlessIndex )
    {
      if ( _Impl->_BindlessTable )
        _Impl->_BindlessTable->_Textures[rec->_BindlessIndex] = 0ull;
      _Impl->_FreeBindlessTextureSlots.push_back(rec->_BindlessIndex);
    }
    if ( rec->_Texture )
    {
      rec->_Texture->release();
      rec->_Texture = nullptr;
    }
  }

  _Impl->_Textures.Remove(iHandle);
  _Impl->_TextureAlloc.Release(iHandle);
  _Impl->_ResidencyDirty = true;
}

uint32_t Device::GetBindlessTextureIndex( TextureHandle iHandle ) const
{
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return kInvalidBindlessIndex;
  const GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle);
  return rec ? rec->_BindlessIndex : kInvalidBindlessIndex;
}

TextureDesc Device::GetTextureDesc( TextureHandle iHandle ) const
{
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return TextureDesc{};
  const GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle);
  return rec ? rec->_Desc : TextureDesc{};
}

// ----------------------------------------------------------------------------
// Samplers
// ----------------------------------------------------------------------------

SamplerHandle Device::CreateSampler( const SamplerDesc & iDesc )
{
  if ( !IsInitialized() )
    return SamplerHandle::Invalid();

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();

  MTL::SamplerDescriptor * sd = MTL::SamplerDescriptor::alloc()->init();
  sd->setMinFilter(ToMtlMinMagFilter(iDesc._MinFilter));
  sd->setMagFilter(ToMtlMinMagFilter(iDesc._MagFilter));
  sd->setMipFilter(ToMtlMipFilter(iDesc._MipFilter));
  sd->setSAddressMode(ToMtlAddressMode(iDesc._AddressU));
  sd->setTAddressMode(ToMtlAddressMode(iDesc._AddressV));
  sd->setRAddressMode(ToMtlAddressMode(iDesc._AddressW));
  sd->setMaxAnisotropy(static_cast<NS::UInteger>(std::clamp(iDesc._MaxAnisotropy, 1.0f, 16.0f)));
  sd->setLodMinClamp(0.0f);
  sd->setLodMaxClamp(FLT_MAX);
  sd->setSupportArgumentBuffers(true);

  MTL::SamplerState * samp = _Impl->_Device->newSamplerState(sd);
  sd->release();
  pool->release();

  if ( !samp )
    return SamplerHandle::Invalid();

  GpuSamplerRecord rec;
  rec._Sampler       = samp;
  rec._BindlessIndex = kInvalidBindlessIndex;

  if ( _Impl->_BindlessTable )
  {
    uint32_t slot = kInvalidBindlessIndex;
    if ( !_Impl->_FreeBindlessSamplerSlots.empty() )
    {
      slot = _Impl->_FreeBindlessSamplerSlots.back();
      _Impl->_FreeBindlessSamplerSlots.pop_back();
    }
    else if ( _Impl->_NextBindlessSamplerSlot < _Impl->_Features._MaxBindlessSamplers )
    {
      slot = _Impl->_NextBindlessSamplerSlot++;
    }

    if ( slot != kInvalidBindlessIndex )
    {
      rec._BindlessIndex = slot;
      _Impl->_BindlessTable->_Samplers[slot] = samp->gpuResourceID()._impl;
    }
  }

  SamplerHandle handle = _Impl->_SamplerAlloc.Allocate();
  _Impl->_Samplers.Emplace(handle, rec);
  return handle;
}

void Device::DestroySampler( SamplerHandle iHandle )
{
  if ( !IsInitialized() || !_Impl->_SamplerAlloc.IsAlive(iHandle) )
    return;

  if ( GpuSamplerRecord * rec = _Impl->_Samplers.TryGet(iHandle) )
  {
    if ( rec->_BindlessIndex != kInvalidBindlessIndex )
    {
      if ( _Impl->_BindlessTable )
        _Impl->_BindlessTable->_Samplers[rec->_BindlessIndex] = 0ull;
      _Impl->_FreeBindlessSamplerSlots.push_back(rec->_BindlessIndex);
    }
    if ( rec->_Sampler )
    {
      rec->_Sampler->release();
      rec->_Sampler = nullptr;
    }
  }

  _Impl->_Samplers.Remove(iHandle);
  _Impl->_SamplerAlloc.Release(iHandle);
}

uint32_t Device::GetBindlessSamplerIndex( SamplerHandle iHandle ) const
{
  if ( !IsInitialized() || !_Impl->_SamplerAlloc.IsAlive(iHandle) )
    return kInvalidBindlessIndex;
  const GpuSamplerRecord * rec = _Impl->_Samplers.TryGet(iHandle);
  return rec ? rec->_BindlessIndex : kInvalidBindlessIndex;
}

// ----------------------------------------------------------------------------
// Pipelines
// ----------------------------------------------------------------------------

PipelineHandle Device::CreateComputePipeline( const ComputePipelineDesc & iDesc, std::string * oError )
{
  if ( !IsInitialized() || iDesc._Shader._MetalSource.empty() )
  {
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: device not initialized or empty Metal source.";
    return PipelineHandle::Invalid();
  }

  MTL::Library * lib = CompileMetalLibrary(_Impl->_Device, iDesc._Shader._MetalSource, oError);
  if ( !lib )
    return PipelineHandle::Invalid();

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  const std::string & entryName = iDesc._Shader._EntryPoint.empty() ? std::string("CSMain") : iDesc._Shader._EntryPoint;
  MTL::Function * fn = lib->newFunction(NS::String::string(entryName.c_str(), NS::UTF8StringEncoding));
  lib->release();

  if ( !fn )
  {
    pool->release();
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: entry point '" + entryName + "' not found in Metal library.";
    return PipelineHandle::Invalid();
  }

  NS::Error * err = nullptr;
  MTL::ComputePipelineState * pso = _Impl->_Device->newComputePipelineState(fn, &err);
  fn->release();

  if ( !pso )
  {
    if ( oError )
    {
      if ( err && err->localizedDescription() )
        *oError = std::string("Device::CreateComputePipeline failed: ") + err->localizedDescription()->utf8String();
      else
        *oError = "Device::CreateComputePipeline failed: newComputePipelineState returned null.";
    }
    pool->release();
    return PipelineHandle::Invalid();
  }

  GpuPipelineRecord rec;
  rec._ComputePipeline         = pso;
  rec._IsCompute               = true;
  rec._UseBindlessSet          = iDesc._UseBindlessSet;
  rec._PushConstantSize        = iDesc._PushConstantSize;
  rec._ThreadgroupSize[0]      = std::max(1u, iDesc._Shader._ThreadgroupSize[0]);
  rec._ThreadgroupSize[1]      = std::max(1u, iDesc._Shader._ThreadgroupSize[1]);
  rec._ThreadgroupSize[2]      = std::max(1u, iDesc._Shader._ThreadgroupSize[2]);
  rec._BindlessBufferIndex     = iDesc._Shader._BindlessBufferIndex;
  rec._PushConstantBufferIndex = iDesc._Shader._PushConstantBufferIndex;

  pool->release();
  PipelineHandle handle = _Impl->_PipelineAlloc.Allocate();
  _Impl->_Pipelines.Emplace(handle, rec);
  return handle;
}

PipelineHandle Device::CreateGraphicsPipeline( const GraphicsPipelineDesc & iDesc, std::string * oError )
{
  if ( !IsInitialized() || iDesc._VertexShader._MetalSource.empty() || iDesc._FragmentShader._MetalSource.empty() )
  {
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: invalid device or empty Metal shader source.";
    return PipelineHandle::Invalid();
  }

  MTL::Library * vsLib = CompileMetalLibrary(_Impl->_Device, iDesc._VertexShader._MetalSource, oError);
  if ( !vsLib )
    return PipelineHandle::Invalid();

  MTL::Library * fsLib = CompileMetalLibrary(_Impl->_Device, iDesc._FragmentShader._MetalSource, oError);
  if ( !fsLib )
  {
    vsLib->release();
    return PipelineHandle::Invalid();
  }

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();

  const std::string & vsEntry = iDesc._VertexShader._EntryPoint.empty() ? std::string("VSMain") : iDesc._VertexShader._EntryPoint;
  const std::string & fsEntry = iDesc._FragmentShader._EntryPoint.empty() ? std::string("FSMain") : iDesc._FragmentShader._EntryPoint;

  MTL::Function * vsFn = vsLib->newFunction(NS::String::string(vsEntry.c_str(), NS::UTF8StringEncoding));
  MTL::Function * fsFn = fsLib->newFunction(NS::String::string(fsEntry.c_str(), NS::UTF8StringEncoding));
  vsLib->release();
  fsLib->release();

  if ( !vsFn || !fsFn )
  {
    if ( vsFn ) vsFn->release();
    if ( fsFn ) fsFn->release();
    pool->release();
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: vertex or fragment entry point not found.";
    return PipelineHandle::Invalid();
  }

  MTL::RenderPipelineDescriptor * rpd = MTL::RenderPipelineDescriptor::alloc()->init();
  rpd->setVertexFunction(vsFn);
  rpd->setFragmentFunction(fsFn);
  if ( !iDesc._DebugName.empty() )
    rpd->setLabel(NS::String::string(iDesc._DebugName.c_str(), NS::UTF8StringEncoding));

  for ( size_t i = 0; i < iDesc._ColorFormats.size(); ++i )
  {
    MTL::RenderPipelineColorAttachmentDescriptor * att = rpd->colorAttachments()->object(static_cast<NS::UInteger>(i));
    att->setPixelFormat(ToMtlPixelFormat(iDesc._ColorFormats[i]));
    MTL::ColorWriteMask mtlMask = MTL::ColorWriteMaskNone;
    if ( ( iDesc._ColorWriteMask & 0x01u ) != 0u ) mtlMask |= MTL::ColorWriteMaskRed;
    if ( ( iDesc._ColorWriteMask & 0x02u ) != 0u ) mtlMask |= MTL::ColorWriteMaskGreen;
    if ( ( iDesc._ColorWriteMask & 0x04u ) != 0u ) mtlMask |= MTL::ColorWriteMaskBlue;
    if ( ( iDesc._ColorWriteMask & 0x08u ) != 0u ) mtlMask |= MTL::ColorWriteMaskAlpha;
    att->setWriteMask(mtlMask);
    if ( iDesc._BlendMode == BlendMode::AlphaBlend )
    {
      att->setBlendingEnabled(true);
      att->setSourceRGBBlendFactor(MTL::BlendFactorSourceAlpha);
      att->setDestinationRGBBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
      att->setRgbBlendOperation(MTL::BlendOperationAdd);
      att->setSourceAlphaBlendFactor(MTL::BlendFactorOne);
      att->setDestinationAlphaBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
      att->setAlphaBlendOperation(MTL::BlendOperationAdd);
    }
    else if ( iDesc._BlendMode == BlendMode::Additive )
    {
      att->setBlendingEnabled(true);
      att->setSourceRGBBlendFactor(MTL::BlendFactorOne);
      att->setDestinationRGBBlendFactor(MTL::BlendFactorOne);
      att->setRgbBlendOperation(MTL::BlendOperationAdd);
      att->setSourceAlphaBlendFactor(MTL::BlendFactorOne);
      att->setDestinationAlphaBlendFactor(MTL::BlendFactorOne);
      att->setAlphaBlendOperation(MTL::BlendOperationAdd);
    }
    else if ( iDesc._BlendMode == BlendMode::PremultipliedAlpha )
    {
      att->setBlendingEnabled(true);
      att->setSourceRGBBlendFactor(MTL::BlendFactorOne);
      att->setDestinationRGBBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
      att->setRgbBlendOperation(MTL::BlendOperationAdd);
      att->setSourceAlphaBlendFactor(MTL::BlendFactorOne);
      att->setDestinationAlphaBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
      att->setAlphaBlendOperation(MTL::BlendOperationAdd);
    }
  }

  if ( iDesc._DepthFormat != Format::Undefined )
  {
    const MTL::PixelFormat depthFmt = ToMtlPixelFormat(iDesc._DepthFormat);
    rpd->setDepthAttachmentPixelFormat(depthFmt);
    if ( iDesc._DepthFormat == Format::D24UnormS8Uint )
      rpd->setStencilAttachmentPixelFormat(depthFmt);
  }

  NS::Error * err = nullptr;
  MTL::RenderPipelineState * pso = _Impl->_Device->newRenderPipelineState(rpd, &err);
  rpd->release();
  vsFn->release();
  fsFn->release();

  if ( !pso )
  {
    if ( oError )
    {
      if ( err && err->localizedDescription() )
        *oError = std::string("Device::CreateGraphicsPipeline failed: ") + err->localizedDescription()->utf8String();
      else
        *oError = "Device::CreateGraphicsPipeline failed: newRenderPipelineState returned null.";
    }
    pool->release();
    return PipelineHandle::Invalid();
  }

  MTL::DepthStencilDescriptor * dsd = MTL::DepthStencilDescriptor::alloc()->init();
  dsd->setDepthCompareFunction(iDesc._DepthTestEnable ? ToMtlCompareOp(iDesc._DepthCompareOp) : MTL::CompareFunctionAlways);
  dsd->setDepthWriteEnabled(iDesc._DepthWriteEnable);
  MTL::DepthStencilState * dss = _Impl->_Device->newDepthStencilState(dsd);
  dsd->release();

  GpuPipelineRecord rec;
  rec._RenderPipeline            = pso;
  rec._DepthStencilState         = dss;
  rec._CullMode                  = ToMtlCullMode(iDesc._CullMode);
  rec._IsCompute                 = false;
  rec._UseBindlessSet            = iDesc._UseBindlessSet;
  rec._PushConstantSize          = iDesc._PushConstantSize;
  rec._VsBindlessBufferIndex     = iDesc._VertexShader._BindlessBufferIndex;
  rec._VsPushConstantBufferIndex = iDesc._VertexShader._PushConstantBufferIndex;
  rec._FsBindlessBufferIndex     = iDesc._FragmentShader._BindlessBufferIndex;
  rec._FsPushConstantBufferIndex = iDesc._FragmentShader._PushConstantBufferIndex;

  pool->release();
  PipelineHandle handle = _Impl->_PipelineAlloc.Allocate();
  _Impl->_Pipelines.Emplace(handle, rec);
  return handle;
}

void Device::DestroyPipeline( PipelineHandle iHandle )
{
  if ( !IsInitialized() || !_Impl->_PipelineAlloc.IsAlive(iHandle) )
    return;

  if ( GpuPipelineRecord * rec = _Impl->_Pipelines.TryGet(iHandle) )
  {
    if ( rec->_ComputePipeline )   rec->_ComputePipeline->release();
    if ( rec->_RenderPipeline )    rec->_RenderPipeline->release();
    if ( rec->_DepthStencilState ) rec->_DepthStencilState->release();
  }

  _Impl->_Pipelines.Remove(iHandle);
  _Impl->_PipelineAlloc.Release(iHandle);
}

// ----------------------------------------------------------------------------
// Immediate Command Execution
// ----------------------------------------------------------------------------

bool Device::ExecuteImmediate( const std::function<void(CommandList &)> & iRecordFn )
{
  if ( !IsInitialized() || !iRecordFn || !_Impl->_CommandQueue )
    return false;

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::CommandBuffer * cmdBuf = _Impl->_CommandQueue->commandBuffer();
  if ( !cmdBuf )
  {
    pool->release();
    return false;
  }

  MetalCommandContext ctx;
  ctx._CmdBuf = cmdBuf;

  CommandList cmd(this, &ctx);
  iRecordFn(cmd);
  ctx.EndActiveEncoder();

  cmdBuf->commit();
  cmdBuf->waitUntilCompleted();
  const bool ok = ( cmdBuf->status() == MTL::CommandBufferStatusCompleted );
  pool->release();
  return ok;
}

#endif // RTRT_HAS_METAL

} // namespace Gpu
} // namespace RTRT
