#define VMA_IMPLEMENTATION
#include "Gpu/Vulkan/VulkanInternal.h"
#include "Gpu/Vulkan/StreamlineContext.h"
#include "RTRT/Gpu/CommandList.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <set>

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN

// ----------------------------------------------------------------------------
// Internal Helpers
// ----------------------------------------------------------------------------

namespace
{

bool HasExtension( const std::vector<VkExtensionProperties> & iExts, const char * iName )
{
  for ( const VkExtensionProperties & ext : iExts )
  {
    if ( std::strcmp(ext.extensionName, iName) == 0 )
      return true;
  }
  return false;
}

bool HasLayer( const std::vector<VkLayerProperties> & iLayers, const char * iName )
{
  for ( const VkLayerProperties & layer : iLayers )
  {
    if ( std::strcmp(layer.layerName, iName) == 0 )
      return true;
  }
  return false;
}

VkBufferUsageFlags ToVkBufferUsage( BufferUsage iUsage )
{
  VkBufferUsageFlags flags = 0;
  if ( HasFlag(iUsage, BufferUsage::Vertex) )              flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  if ( HasFlag(iUsage, BufferUsage::Index) )               flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  if ( HasFlag(iUsage, BufferUsage::Uniform) )             flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  if ( HasFlag(iUsage, BufferUsage::Storage) )             flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  if ( HasFlag(iUsage, BufferUsage::Indirect) )            flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  if ( HasFlag(iUsage, BufferUsage::TransferSrc) )         flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  if ( HasFlag(iUsage, BufferUsage::TransferDst) )         flags |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if ( HasFlag(iUsage, BufferUsage::ShaderDeviceAddress) ) flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  if ( HasFlag(iUsage, BufferUsage::AccelStructInput) )    flags |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
  if ( HasFlag(iUsage, BufferUsage::AccelStructStorage) )  flags |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;
  if ( HasFlag(iUsage, BufferUsage::ShaderBindingTable) )  flags |= VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR;
  return flags;
}

VkImageUsageFlags ToVkImageUsage( TextureUsage iUsage )
{
  VkImageUsageFlags flags = 0;
  if ( HasFlag(iUsage, TextureUsage::Sampled) )                flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
  if ( HasFlag(iUsage, TextureUsage::Storage) )                flags |= VK_IMAGE_USAGE_STORAGE_BIT;
  if ( HasFlag(iUsage, TextureUsage::ColorAttachment) )        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if ( HasFlag(iUsage, TextureUsage::DepthStencilAttachment) ) flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if ( HasFlag(iUsage, TextureUsage::TransferSrc) )            flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if ( HasFlag(iUsage, TextureUsage::TransferDst) )            flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  return flags;
}

VkFilter ToVkFilter( FilterMode iMode )
{
  return ( iMode == FilterMode::Nearest ) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerMipmapMode ToVkMipmapMode( FilterMode iMode )
{
  return ( iMode == FilterMode::Nearest ) ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
}

VkSamplerAddressMode ToVkAddressMode( AddressMode iMode )
{
  switch ( iMode )
  {
    case AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case AddressMode::ClampToEdge:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case AddressMode::Repeat:
    default:                          return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  }
}

VkCullModeFlags ToVkCullMode( CullMode iMode )
{
  switch ( iMode )
  {
    case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
    case CullMode::Back:  return VK_CULL_MODE_BACK_BIT;
    case CullMode::None:
    default:              return VK_CULL_MODE_NONE;
  }
}

VkCompareOp ToVkCompareOp( CompareOp iOp )
{
  switch ( iOp )
  {
    case CompareOp::Never:          return VK_COMPARE_OP_NEVER;
    case CompareOp::Less:           return VK_COMPARE_OP_LESS;
    case CompareOp::Equal:          return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessOrEqual:    return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater:        return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual:       return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterOrEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always:
    default:                        return VK_COMPARE_OP_ALWAYS;
  }
}

} // namespace

// ----------------------------------------------------------------------------
// Device::Impl Helpers
// ----------------------------------------------------------------------------

TextureHandle Device::Impl::RegisterExternalTexture( VkImage iImage, VkImageView iView, const TextureDesc & iDesc )
{
  TextureHandle handle = _TextureAlloc.Allocate();
  GpuTextureRecord rec;
  rec._Image = iImage;
  rec._ImageView = iView;
  rec._Allocation = VK_NULL_HANDLE;
  rec._Desc = iDesc;
  rec._BindlessIndex = Device::kInvalidBindlessIndex;
  rec._OwnsImage = false;
  _Textures.Emplace(handle, rec);
  return handle;
}

void Device::Impl::UnregisterExternalTexture( TextureHandle iHandle )
{
  if ( !_TextureAlloc.IsAlive(iHandle) )
    return;
  _Textures.Remove(iHandle);
  _TextureAlloc.Release(iHandle);
}

void Device::Impl::UpdateBindlessTlas( VkAccelerationStructureKHR iTlas )
{
  if ( !_Initialized || !_Features._HasAccelerationStructure || ( _BindlessDescriptorSet == VK_NULL_HANDLE ) || ( iTlas == VK_NULL_HANDLE ) )
    return;

  VkWriteDescriptorSetAccelerationStructureKHR asInfo = {};
  asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
  asInfo.accelerationStructureCount = 1;
  asInfo.pAccelerationStructures = &iTlas;

  VkWriteDescriptorSet write = {};
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.pNext = &asInfo;
  write.dstSet = _BindlessDescriptorSet;
  write.dstBinding = 2;
  write.dstArrayElement = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;

  vkUpdateDescriptorSets(_Device, 1, &write, 0, nullptr);
}

bool Device::Impl::ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const
{
  if ( !_Initialized || ( _TimestampQueryPool == VK_NULL_HANDLE ) || ( iQueryCount == 0 ) )
    return false;
  if ( ( iFirstQuery + iQueryCount ) > kMaxTimestampQueries )
    return false;

  oTimestamps.assign(iQueryCount, 0u);
  const VkResult res = vkGetQueryPoolResults(
    _Device,
    _TimestampQueryPool,
    iFirstQuery,
    iQueryCount,
    sizeof(uint64_t) * iQueryCount,
    oTimestamps.data(),
    sizeof(uint64_t),
    VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
  return ( res == VK_SUCCESS );
}

#else

struct Device::Impl
{
  DeviceFeatures _Features;
  bool           _Initialized = false;
};

#endif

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
  return IsVulkanAvailable();
}

bool Device::IsVulkanAvailable()
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return ( volkInitialize() == VK_SUCCESS );
#else
  return false;
#endif
}

bool Device::Initialize( const DeviceCreateInfo & iInfo, std::string * oError )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();

  if ( _Impl->_Initialized )
    return true;

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( volkInitialize() != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: Vulkan loader (volkInitialize) not available on this system.";
    return false;
  }

  uint32_t instanceExtCount = 0;
  vkEnumerateInstanceExtensionProperties(nullptr, &instanceExtCount, nullptr);
  std::vector<VkExtensionProperties> availableInstanceExts(instanceExtCount);
  if ( instanceExtCount > 0 )
    vkEnumerateInstanceExtensionProperties(nullptr, &instanceExtCount, availableInstanceExts.data());

  uint32_t layerCount = 0;
  vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
  std::vector<VkLayerProperties> availableLayers(layerCount);
  if ( layerCount > 0 )
    vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

  std::vector<const char *> enabledInstanceExts = iInfo._InstanceExtensions;
  VkInstanceCreateFlags instanceFlags = 0;

  std::vector<std::string> slInstExts;
  std::vector<std::string> slDevExts;
  std::vector<std::string> slFeat12;
  std::vector<std::string> slFeat13;
  if ( iInfo._EnableDlss )
  {
    _Impl->_Streamline = std::make_unique<StreamlineContext>();
    std::string slErr;
    if ( _Impl->_Streamline->InitializePreInstance(slInstExts, slDevExts, slFeat12, slFeat13, &slErr) )
    {
      for ( const std::string & ext : slInstExts )
      {
        if ( HasExtension(availableInstanceExts, ext.c_str()) )
        {
          bool already = false;
          for ( const char * e : enabledInstanceExts )
            if ( std::strcmp(e, ext.c_str()) == 0 ) { already = true; break; }
          if ( !already )
            enabledInstanceExts.push_back(ext.c_str());
        }
      }
    }
    else
    {
      _Impl->_Streamline.reset();
    }
  }

#if defined(__APPLE__)
  if ( HasExtension(availableInstanceExts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) )
  {
    enabledInstanceExts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    instanceFlags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  }
#endif

  std::vector<const char *> enabledLayers;
  if ( iInfo._EnableValidation && HasLayer(availableLayers, "VK_LAYER_KHRONOS_validation") )
    enabledLayers.push_back("VK_LAYER_KHRONOS_validation");

  VkApplicationInfo appInfo = {};
  appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  appInfo.pApplicationName = iInfo._AppName.empty() ? "RTRT" : iInfo._AppName.c_str();
  appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
  appInfo.pEngineName = "RTRT";
  appInfo.engineVersion = VK_MAKE_VERSION(2, 0, 0);
  appInfo.apiVersion = VK_API_VERSION_1_3;

  VkInstanceCreateInfo instCI = {};
  instCI.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  instCI.flags = instanceFlags;
  instCI.pApplicationInfo = &appInfo;
  instCI.enabledExtensionCount = static_cast<uint32_t>(enabledInstanceExts.size());
  instCI.ppEnabledExtensionNames = enabledInstanceExts.empty() ? nullptr : enabledInstanceExts.data();
  instCI.enabledLayerCount = static_cast<uint32_t>(enabledLayers.size());
  instCI.ppEnabledLayerNames = enabledLayers.empty() ? nullptr : enabledLayers.data();

  if ( vkCreateInstance(&instCI, nullptr, &_Impl->_Instance) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vkCreateInstance failed.";
    return false;
  }

  volkLoadInstance(_Impl->_Instance);

  // Enumerate and select best physical device
  uint32_t gpuCount = 0;
  vkEnumeratePhysicalDevices(_Impl->_Instance, &gpuCount, nullptr);
  if ( gpuCount == 0 )
  {
    if ( oError )
      *oError = "Device::Initialize failed: no Vulkan-capable physical device found.";
    Shutdown();
    return false;
  }

  std::vector<VkPhysicalDevice> gpus(gpuCount);
  vkEnumeratePhysicalDevices(_Impl->_Instance, &gpuCount, gpus.data());

  int bestScore = -1;
  VkPhysicalDevice bestGpu = VK_NULL_HANDLE;
  uint32_t bestQueueFamily = 0;

  for ( VkPhysicalDevice gpu : gpus )
  {
    VkPhysicalDeviceProperties props = {};
    vkGetPhysicalDeviceProperties(gpu, &props);
    if ( props.apiVersion < VK_API_VERSION_1_3 )
      continue;

    uint32_t qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfProps(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfCount, qfProps.data());

    uint32_t chosenQf = UINT32_MAX;
    for ( uint32_t q = 0; q < qfCount; ++q )
    {
      if ( ( qfProps[q].queueFlags & ( VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT ) )
        == ( VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT ) )
      {
        chosenQf = q;
        break;
      }
    }
    if ( chosenQf == UINT32_MAX )
      continue;

    int score = 10;
    if ( iInfo._PreferDiscreteGpu && ( props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ) )
      score += 1000;
    else if ( props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU )
      score += 100;

    if ( score > bestScore )
    {
      bestScore = score;
      bestGpu = gpu;
      bestQueueFamily = chosenQf;
    }
  }

  if ( bestGpu == VK_NULL_HANDLE )
  {
    if ( oError )
      *oError = "Device::Initialize failed: no Vulkan 1.3 GPU with Graphics+Compute queue found.";
    Shutdown();
    return false;
  }

  _Impl->_PhysicalDevice = bestGpu;
  _Impl->_GraphicsQueueFamily = bestQueueFamily;

  VkPhysicalDeviceVulkan12Properties gpuProps12 = {};
  gpuProps12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;

  VkPhysicalDeviceVulkan11Properties gpuProps11 = {};
  gpuProps11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
  gpuProps11.pNext = &gpuProps12;

  VkPhysicalDeviceProperties2 gpuProps2 = {};
  gpuProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  gpuProps2.pNext = &gpuProps11;
  vkGetPhysicalDeviceProperties2(_Impl->_PhysicalDevice, &gpuProps2);

  const VkPhysicalDeviceProperties & gpuProps = gpuProps2.properties;
  _Impl->_Features._BackendApi = GpuBackendApi::Vulkan;
  _Impl->_Features._DeviceName = gpuProps.deviceName;
  _Impl->_Features._ApiVersionMajor = VK_API_VERSION_MAJOR(gpuProps.apiVersion);
  _Impl->_Features._ApiVersionMinor = VK_API_VERSION_MINOR(gpuProps.apiVersion);
  _Impl->_Features._ApiVersionPatch = VK_API_VERSION_PATCH(gpuProps.apiVersion);
  _Impl->_Features._TimestampPeriodNs = gpuProps.limits.timestampPeriod;

  // Query device extensions
  uint32_t devExtCount = 0;
  vkEnumerateDeviceExtensionProperties(_Impl->_PhysicalDevice, nullptr, &devExtCount, nullptr);
  std::vector<VkExtensionProperties> availableDevExts(devExtCount);
  if ( devExtCount > 0 )
    vkEnumerateDeviceExtensionProperties(_Impl->_PhysicalDevice, nullptr, &devExtCount, availableDevExts.data());

  std::vector<const char *> enabledDevExts;
  if ( !iInfo._Headless && HasExtension(availableDevExts, VK_KHR_SWAPCHAIN_EXTENSION_NAME) )
    enabledDevExts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

  if ( HasExtension(availableDevExts, "VK_KHR_portability_subset") )
    enabledDevExts.push_back("VK_KHR_portability_subset");

  const bool supportsAccelStruct = HasExtension(availableDevExts, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
  const bool supportsRayQuery    = HasExtension(availableDevExts, VK_KHR_RAY_QUERY_EXTENSION_NAME);
  const bool supportsDeferredOps = HasExtension(availableDevExts, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
  const bool enableHwRt = supportsAccelStruct && supportsRayQuery && supportsDeferredOps;

  if ( enableHwRt )
  {
    enabledDevExts.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
    enabledDevExts.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
    enabledDevExts.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
  }

  if ( _Impl->_Streamline && _Impl->_Streamline->IsInitialized() )
  {
    for ( const std::string & ext : slDevExts )
    {
      if ( HasExtension(availableDevExts, ext.c_str()) )
      {
        bool already = false;
        for ( const char * e : enabledDevExts )
          if ( std::strcmp(e, ext.c_str()) == 0 ) { already = true; break; }
        if ( !already )
          enabledDevExts.push_back(ext.c_str());
      }
    }
  }

  // Query Vulkan 1.2 / 1.3 / RT feature support
  VkPhysicalDeviceRayQueryFeaturesKHR supportedRayQuery = {};
  supportedRayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;

  VkPhysicalDeviceAccelerationStructureFeaturesKHR supportedAccelStruct = {};
  supportedAccelStruct.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
  supportedAccelStruct.pNext = enableHwRt ? &supportedRayQuery : nullptr;

  VkPhysicalDeviceVulkan13Features supported13 = {};
  supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  supported13.pNext = enableHwRt ? static_cast<void *>(&supportedAccelStruct) : nullptr;

  VkPhysicalDeviceVulkan12Features supported12 = {};
  supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  supported12.pNext = &supported13;

  VkPhysicalDeviceFeatures2 supportedFeatures2 = {};
  supportedFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  supportedFeatures2.pNext = &supported12;

  vkGetPhysicalDeviceFeatures2(_Impl->_PhysicalDevice, &supportedFeatures2);

  // Build enabled feature chain
  VkPhysicalDeviceRayQueryFeaturesKHR enableRayQueryFeat = {};
  enableRayQueryFeat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
  enableRayQueryFeat.rayQuery = ( enableHwRt && supportedRayQuery.rayQuery ) ? VK_TRUE : VK_FALSE;

  VkPhysicalDeviceAccelerationStructureFeaturesKHR enableAccelStructFeat = {};
  enableAccelStructFeat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
  enableAccelStructFeat.accelerationStructure = ( enableHwRt && supportedAccelStruct.accelerationStructure ) ? VK_TRUE : VK_FALSE;
  enableAccelStructFeat.pNext = &enableRayQueryFeat;

  VkPhysicalDeviceVulkan13Features enable13 = {};
  enable13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  enable13.dynamicRendering = supported13.dynamicRendering;
  enable13.synchronization2 = supported13.synchronization2;
  enable13.pNext = enableHwRt ? static_cast<void *>(&enableAccelStructFeat) : nullptr;

  VkPhysicalDeviceVulkan12Features enable12 = {};
  enable12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  enable12.timelineSemaphore = supported12.timelineSemaphore;
  enable12.bufferDeviceAddress = supported12.bufferDeviceAddress;
  enable12.descriptorIndexing = supported12.descriptorIndexing;
  enable12.shaderSampledImageArrayNonUniformIndexing = supported12.shaderSampledImageArrayNonUniformIndexing;
  enable12.descriptorBindingPartiallyBound = supported12.descriptorBindingPartiallyBound;
  enable12.descriptorBindingSampledImageUpdateAfterBind = supported12.descriptorBindingSampledImageUpdateAfterBind;
  enable12.descriptorBindingStorageImageUpdateAfterBind = supported12.descriptorBindingStorageImageUpdateAfterBind;
  enable12.descriptorBindingStorageBufferUpdateAfterBind = supported12.descriptorBindingStorageBufferUpdateAfterBind;
  enable12.runtimeDescriptorArray = supported12.runtimeDescriptorArray;
  enable12.scalarBlockLayout = supported12.scalarBlockLayout;
  enable12.pNext = &enable13;

  VkPhysicalDeviceFeatures2 enableFeatures2 = {};
  enableFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  enableFeatures2.features.samplerAnisotropy = supportedFeatures2.features.samplerAnisotropy;
  enableFeatures2.features.shaderInt64 = supportedFeatures2.features.shaderInt64;
  enableFeatures2.pNext = &enable12;

  if ( _Impl->_Streamline && _Impl->_Streamline->IsInitialized() )
    _Impl->_Streamline->MergeRequiredVulkanFeatures(enable12, supported12, enable13, supported13);

  float queuePriority = 1.0f;
  VkDeviceQueueCreateInfo queueCI = {};
  queueCI.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queueCI.queueFamilyIndex = _Impl->_GraphicsQueueFamily;
  queueCI.queueCount = 1;
  queueCI.pQueuePriorities = &queuePriority;

  VkDeviceCreateInfo devCI = {};
  devCI.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  devCI.pNext = &enableFeatures2;
  devCI.queueCreateInfoCount = 1;
  devCI.pQueueCreateInfos = &queueCI;
  devCI.enabledExtensionCount = static_cast<uint32_t>(enabledDevExts.size());
  devCI.ppEnabledExtensionNames = enabledDevExts.empty() ? nullptr : enabledDevExts.data();

  if ( vkCreateDevice(_Impl->_PhysicalDevice, &devCI, nullptr, &_Impl->_Device) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vkCreateDevice failed.";
    Shutdown();
    return false;
  }

  volkLoadDevice(_Impl->_Device);
  vkGetDeviceQueue(_Impl->_Device, _Impl->_GraphicsQueueFamily, 0, &_Impl->_GraphicsQueue);

  if ( _Impl->_Streamline && _Impl->_Streamline->IsInitialized() )
  {
    bool hasSr = false;
    bool hasRr = false;
    std::string slErr;
    if ( _Impl->_Streamline->BindVulkanDevice(
           _Impl->_Instance,
           _Impl->_PhysicalDevice,
           _Impl->_Device,
           _Impl->_GraphicsQueueFamily,
           0u,
           hasSr,
           hasRr,
           &slErr) )
    {
      _Impl->_Features._HasDlssSr = hasSr;
      _Impl->_Features._HasDlssRr = hasRr;
    }
  }

  _Impl->_Features._HasDynamicRendering      = ( enable13.dynamicRendering == VK_TRUE );
  _Impl->_Features._HasSynchronization2      = ( enable13.synchronization2 == VK_TRUE );
  _Impl->_Features._HasTimelineSemaphore     = ( enable12.timelineSemaphore == VK_TRUE );
  _Impl->_Features._HasBufferDeviceAddress   = ( enable12.bufferDeviceAddress == VK_TRUE );
  _Impl->_Features._HasDescriptorIndexing    = ( enable12.descriptorIndexing == VK_TRUE );
  _Impl->_Features._HasAccelerationStructure = ( enableAccelStructFeat.accelerationStructure == VK_TRUE );
  _Impl->_Features._HasHardwareRayQuery      = ( enableRayQueryFeat.rayQuery == VK_TRUE );

  // Initialize VMA
  VmaVulkanFunctions vmaFuncs = {};
  vmaFuncs.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  vmaFuncs.vkGetDeviceProcAddr   = vkGetDeviceProcAddr;

  VmaAllocatorCreateInfo allocCI = {};
  allocCI.physicalDevice = _Impl->_PhysicalDevice;
  allocCI.device = _Impl->_Device;
  allocCI.instance = _Impl->_Instance;
  allocCI.vulkanApiVersion = VK_API_VERSION_1_3;
  allocCI.pVulkanFunctions = &vmaFuncs;
  if ( _Impl->_Features._HasBufferDeviceAddress )
    allocCI.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

  if ( vmaCreateAllocator(&allocCI, &_Impl->_Allocator) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vmaCreateAllocator failed.";
    Shutdown();
    return false;
  }

  // Immediate command pool + buffer + fence
  VkCommandPoolCreateInfo poolCI = {};
  poolCI.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  poolCI.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  poolCI.queueFamilyIndex = _Impl->_GraphicsQueueFamily;
  if ( vkCreateCommandPool(_Impl->_Device, &poolCI, nullptr, &_Impl->_ImmediateCmdPool) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vkCreateCommandPool failed.";
    Shutdown();
    return false;
  }

  VkCommandBufferAllocateInfo cmdAllocInfo = {};
  cmdAllocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cmdAllocInfo.commandPool = _Impl->_ImmediateCmdPool;
  cmdAllocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cmdAllocInfo.commandBufferCount = 1;
  if ( vkAllocateCommandBuffers(_Impl->_Device, &cmdAllocInfo, &_Impl->_ImmediateCmdBuffer) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vkAllocateCommandBuffers failed.";
    Shutdown();
    return false;
  }

  VkFenceCreateInfo fenceCI = {};
  fenceCI.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if ( vkCreateFence(_Impl->_Device, &fenceCI, nullptr, &_Impl->_ImmediateFence) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: vkCreateFence failed.";
    Shutdown();
    return false;
  }

  // Global Bindless Descriptor Set (Set 0: Binding 0 = Sampled Textures, Binding 1 = Samplers, Binding 2 = TLAS if HW RT)
  const uint32_t bindingCount = _Impl->_Features._HasAccelerationStructure ? 3u : 2u;
  const uint32_t tlasDescriptors = _Impl->_Features._HasAccelerationStructure ? 1u : 0u;

  uint32_t maxBindlessTextures = Impl::kMaxBindlessTextures;
  if ( gpuProps12.maxDescriptorSetUpdateAfterBindSampledImages > 0u )
    maxBindlessTextures = std::min(maxBindlessTextures, gpuProps12.maxDescriptorSetUpdateAfterBindSampledImages);
  if ( gpuProps12.maxPerStageDescriptorUpdateAfterBindSampledImages > 0u )
    maxBindlessTextures = std::min(maxBindlessTextures, gpuProps12.maxPerStageDescriptorUpdateAfterBindSampledImages);

  uint32_t maxBindlessSamplers = Impl::kMaxBindlessSamplers;
  if ( gpuProps12.maxDescriptorSetUpdateAfterBindSamplers > 0u )
    maxBindlessSamplers = std::min(maxBindlessSamplers, gpuProps12.maxDescriptorSetUpdateAfterBindSamplers);
  if ( gpuProps12.maxPerStageDescriptorUpdateAfterBindSamplers > 0u )
    maxBindlessSamplers = std::min(maxBindlessSamplers, gpuProps12.maxPerStageDescriptorUpdateAfterBindSamplers);

  if ( ( gpuProps11.maxPerSetDescriptors > 0u )
    && ( gpuProps11.maxPerSetDescriptors < ( maxBindlessTextures + maxBindlessSamplers + tlasDescriptors ) ) )
  {
    const uint32_t samplerCap = std::max(1u, gpuProps11.maxPerSetDescriptors / 8u);
    maxBindlessSamplers = std::min(maxBindlessSamplers, samplerCap);
    const uint32_t reserved = maxBindlessSamplers + tlasDescriptors;
    maxBindlessTextures = ( gpuProps11.maxPerSetDescriptors > reserved )
      ? ( gpuProps11.maxPerSetDescriptors - reserved )
      : 1u;
  }

  VkDescriptorSetLayoutBinding bindings[3] = {};
  bindings[0].binding = 0;
  bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  bindings[0].descriptorCount = maxBindlessTextures;
  bindings[0].stageFlags = VK_SHADER_STAGE_ALL;

  bindings[1].binding = 1;
  bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
  bindings[1].descriptorCount = maxBindlessSamplers;
  bindings[1].stageFlags = VK_SHADER_STAGE_ALL;

  bindings[2].binding = 2;
  bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  bindings[2].descriptorCount = 1;
  bindings[2].stageFlags = VK_SHADER_STAGE_ALL;

  VkDescriptorBindingFlags bindingFlags[3] = {
    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT
  };

  VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsCI = {};
  bindingFlagsCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
  bindingFlagsCI.bindingCount = bindingCount;
  bindingFlagsCI.pBindingFlags = bindingFlags;

  VkDescriptorSetLayoutCreateInfo setLayoutCI = {};
  setLayoutCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  setLayoutCI.pNext = &bindingFlagsCI;
  setLayoutCI.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
  setLayoutCI.bindingCount = bindingCount;
  setLayoutCI.pBindings = bindings;

  VkDescriptorSetLayoutSupport layoutSupport = {};
  layoutSupport.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT;
  vkGetDescriptorSetLayoutSupport(_Impl->_Device, &setLayoutCI, &layoutSupport);
  while ( ( layoutSupport.supported == VK_FALSE ) && ( ( maxBindlessTextures > 16u ) || ( maxBindlessSamplers > 8u ) ) )
  {
    if ( maxBindlessTextures > 16u )
    {
      maxBindlessTextures = std::max(16u, maxBindlessTextures / 2u);
      bindings[0].descriptorCount = maxBindlessTextures;
    }
    else
    {
      maxBindlessSamplers = std::max(8u, maxBindlessSamplers / 2u);
      bindings[1].descriptorCount = maxBindlessSamplers;
    }
    vkGetDescriptorSetLayoutSupport(_Impl->_Device, &setLayoutCI, &layoutSupport);
  }

  _Impl->_Features._MaxBindlessTextures = maxBindlessTextures;
  _Impl->_Features._MaxBindlessSamplers = maxBindlessSamplers;

  if ( vkCreateDescriptorSetLayout(_Impl->_Device, &setLayoutCI, nullptr, &_Impl->_BindlessSetLayout) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: bindless descriptor set layout creation failed.";
    Shutdown();
    return false;
  }

  VkDescriptorPoolSize poolSizes[3] = {};
  poolSizes[0].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  poolSizes[0].descriptorCount = maxBindlessTextures;
  poolSizes[1].type = VK_DESCRIPTOR_TYPE_SAMPLER;
  poolSizes[1].descriptorCount = maxBindlessSamplers;
  poolSizes[2].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  poolSizes[2].descriptorCount = 1;

  VkDescriptorPoolCreateInfo descPoolCI = {};
  descPoolCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  descPoolCI.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
  descPoolCI.maxSets = 1;
  descPoolCI.poolSizeCount = bindingCount;
  descPoolCI.pPoolSizes = poolSizes;

  if ( vkCreateDescriptorPool(_Impl->_Device, &descPoolCI, nullptr, &_Impl->_BindlessDescriptorPool) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: bindless descriptor pool creation failed.";
    Shutdown();
    return false;
  }

  VkDescriptorSetAllocateInfo setAllocInfo = {};
  setAllocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  setAllocInfo.descriptorPool = _Impl->_BindlessDescriptorPool;
  setAllocInfo.descriptorSetCount = 1;
  setAllocInfo.pSetLayouts = &_Impl->_BindlessSetLayout;

  if ( vkAllocateDescriptorSets(_Impl->_Device, &setAllocInfo, &_Impl->_BindlessDescriptorSet) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::Initialize failed: bindless descriptor set allocation failed.";
    Shutdown();
    return false;
  }

  // Timestamp query pool
  VkQueryPoolCreateInfo qpCI = {};
  qpCI.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
  qpCI.queryType = VK_QUERY_TYPE_TIMESTAMP;
  qpCI.queryCount = Impl::kMaxTimestampQueries;
  vkCreateQueryPool(_Impl->_Device, &qpCI, nullptr, &_Impl->_TimestampQueryPool);

  _Impl->_Initialized = true;
  return true;
#else
  (void)iInfo;
  if ( oError )
    *oError = "Device::Initialize failed: RTRT was built without Vulkan support.";
  return false;
#endif
}

void Device::Shutdown()
{
  if ( !_Impl )
    return;

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( _Impl->_Device != VK_NULL_HANDLE )
  {
    vkDeviceWaitIdle(_Impl->_Device);

    if ( _Impl->_Streamline )
    {
      _Impl->_Streamline->Shutdown();
      _Impl->_Streamline.reset();
    }

    for ( GpuPipelineRecord & p : _Impl->_Pipelines.Data() )
    {
      if ( p._Pipeline != VK_NULL_HANDLE )
        vkDestroyPipeline(_Impl->_Device, p._Pipeline, nullptr);
      if ( p._Layout != VK_NULL_HANDLE )
        vkDestroyPipelineLayout(_Impl->_Device, p._Layout, nullptr);
    }
    _Impl->_Pipelines.Clear();
    _Impl->_PipelineAlloc.Clear();

    for ( GpuSamplerRecord & s : _Impl->_Samplers.Data() )
    {
      if ( s._Sampler != VK_NULL_HANDLE )
        vkDestroySampler(_Impl->_Device, s._Sampler, nullptr);
    }
    _Impl->_Samplers.Clear();
    _Impl->_SamplerAlloc.Clear();

    for ( GpuTextureRecord & t : _Impl->_Textures.Data() )
    {
      if ( t._OwnsImage )
      {
        if ( t._ImageView != VK_NULL_HANDLE )
          vkDestroyImageView(_Impl->_Device, t._ImageView, nullptr);
        if ( t._Image != VK_NULL_HANDLE )
          vmaDestroyImage(_Impl->_Allocator, t._Image, t._Allocation);
      }
    }
    _Impl->_Textures.Clear();
    _Impl->_TextureAlloc.Clear();

    for ( GpuBufferRecord & b : _Impl->_Buffers.Data() )
    {
      if ( b._MappedPtr && ( b._Allocation != VK_NULL_HANDLE ) )
        vmaUnmapMemory(_Impl->_Allocator, b._Allocation);
      if ( b._Buffer != VK_NULL_HANDLE )
        vmaDestroyBuffer(_Impl->_Allocator, b._Buffer, b._Allocation);
    }
    _Impl->_Buffers.Clear();
    _Impl->_BufferAlloc.Clear();

    if ( _Impl->_TimestampQueryPool != VK_NULL_HANDLE )
    {
      vkDestroyQueryPool(_Impl->_Device, _Impl->_TimestampQueryPool, nullptr);
      _Impl->_TimestampQueryPool = VK_NULL_HANDLE;
    }

    if ( _Impl->_BindlessDescriptorPool != VK_NULL_HANDLE )
    {
      vkDestroyDescriptorPool(_Impl->_Device, _Impl->_BindlessDescriptorPool, nullptr);
      _Impl->_BindlessDescriptorPool = VK_NULL_HANDLE;
      _Impl->_BindlessDescriptorSet = VK_NULL_HANDLE;
    }

    if ( _Impl->_BindlessSetLayout != VK_NULL_HANDLE )
    {
      vkDestroyDescriptorSetLayout(_Impl->_Device, _Impl->_BindlessSetLayout, nullptr);
      _Impl->_BindlessSetLayout = VK_NULL_HANDLE;
    }

    if ( _Impl->_ImmediateFence != VK_NULL_HANDLE )
    {
      vkDestroyFence(_Impl->_Device, _Impl->_ImmediateFence, nullptr);
      _Impl->_ImmediateFence = VK_NULL_HANDLE;
    }

    if ( _Impl->_ImmediateCmdPool != VK_NULL_HANDLE )
    {
      vkDestroyCommandPool(_Impl->_Device, _Impl->_ImmediateCmdPool, nullptr);
      _Impl->_ImmediateCmdPool = VK_NULL_HANDLE;
      _Impl->_ImmediateCmdBuffer = VK_NULL_HANDLE;
    }

    if ( _Impl->_Allocator != VK_NULL_HANDLE )
    {
      vmaDestroyAllocator(_Impl->_Allocator);
      _Impl->_Allocator = VK_NULL_HANDLE;
    }

    vkDestroyDevice(_Impl->_Device, nullptr);
    _Impl->_Device = VK_NULL_HANDLE;
  }

  if ( _Impl->_Instance != VK_NULL_HANDLE )
  {
    vkDestroyInstance(_Impl->_Instance, nullptr);
    _Impl->_Instance = VK_NULL_HANDLE;
  }

  _Impl->_PhysicalDevice = VK_NULL_HANDLE;
  _Impl->_GraphicsQueue = VK_NULL_HANDLE;
  _Impl->_FreeBindlessTextureSlots.clear();
  _Impl->_NextBindlessTextureSlot = 0;
  _Impl->_FreeBindlessSamplerSlots.clear();
  _Impl->_NextBindlessSamplerSlot = 0;
#endif

  _Impl->_Initialized = false;
}

bool Device::IsInitialized() const
{
  return _Impl && _Impl->_Initialized;
}

void Device::WaitIdle() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsInitialized() )
    vkDeviceWaitIdle(_Impl->_Device);
#endif
}

const DeviceFeatures & Device::GetFeatures() const
{
  return _Impl->_Features;
}

VulkanNativeHandles Device::GetNativeHandles() const
{
  VulkanNativeHandles h;
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsInitialized() )
  {
    h._Instance            = _Impl->_Instance;
    h._PhysicalDevice      = _Impl->_PhysicalDevice;
    h._Device              = _Impl->_Device;
    h._GraphicsQueue       = _Impl->_GraphicsQueue;
    h._GraphicsQueueFamily = _Impl->_GraphicsQueueFamily;
  }
#endif
  return h;
}

GpuNativeHandles Device::GetGpuNativeHandles() const
{
  GpuNativeHandles h;
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( IsInitialized() )
  {
    h._BackendApi          = GpuBackendApi::Vulkan;
    h._Instance            = _Impl->_Instance;
    h._PhysicalDevice      = _Impl->_PhysicalDevice;
    h._Device              = _Impl->_Device;
    h._CommandQueue        = _Impl->_GraphicsQueue;
    h._GraphicsQueueFamily = _Impl->_GraphicsQueueFamily;
  }
#endif
  return h;
}

bool Device::ReadTimestampQueryResults( uint32_t iFirstQuery, uint32_t iQueryCount, std::vector<uint64_t> & oTimestamps ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return IsInitialized() && _Impl->ReadTimestampQueryResults(iFirstQuery, iQueryCount, oTimestamps);
#else
  (void)iFirstQuery; (void)iQueryCount; (void)oTimestamps;
  return false;
#endif
}

// ----------------------------------------------------------------------------
// Buffers
// ----------------------------------------------------------------------------

BufferHandle Device::CreateBuffer( const BufferDesc & iDesc, const void * iInitialData )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || ( iDesc._Size == 0 ) )
    return BufferHandle::Invalid();

  BufferUsage usage = iDesc._Usage;
  if ( iInitialData && ( iDesc._MemoryUsage == MemoryUsage::GpuOnly ) )
    usage = usage | BufferUsage::TransferDst;

  VkBufferCreateInfo bufCI = {};
  bufCI.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bufCI.size = iDesc._Size;
  bufCI.usage = ToVkBufferUsage(usage);
  bufCI.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

  VmaAllocationCreateInfo allocCI = {};
  if ( iDesc._MemoryUsage == MemoryUsage::GpuOnly )
  {
    allocCI.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  }
  else if ( iDesc._MemoryUsage == MemoryUsage::CpuToGpu )
  {
    allocCI.usage = VMA_MEMORY_USAGE_AUTO;
    allocCI.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  }
  else
  {
    allocCI.usage = VMA_MEMORY_USAGE_AUTO;
    allocCI.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  }

  GpuBufferRecord rec;
  rec._Size = iDesc._Size;
  rec._Usage = usage;
  rec._MemoryUsage = iDesc._MemoryUsage;

  VmaAllocationInfo allocInfo = {};
  if ( vmaCreateBuffer(_Impl->_Allocator, &bufCI, &allocCI, &rec._Buffer, &rec._Allocation, &allocInfo) != VK_SUCCESS )
    return BufferHandle::Invalid();

  if ( HasFlag(usage, BufferUsage::ShaderDeviceAddress) && _Impl->_Features._HasBufferDeviceAddress )
  {
    VkBufferDeviceAddressInfo bdaInfo = {};
    bdaInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    bdaInfo.buffer = rec._Buffer;
    rec._DeviceAddress = vkGetBufferDeviceAddress(_Impl->_Device, &bdaInfo);
  }

  BufferHandle handle = _Impl->_BufferAlloc.Allocate();
  _Impl->_Buffers.Emplace(handle, rec);

  if ( iInitialData )
    UploadBuffer(handle, iInitialData, static_cast<size_t>(iDesc._Size), 0);

  return handle;
#else
  (void)iDesc;
  (void)iInitialData;
  return BufferHandle::Invalid();
#endif
}

void Device::DestroyBuffer( BufferHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return;

  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( rec )
  {
    if ( rec->_MappedPtr )
      vmaUnmapMemory(_Impl->_Allocator, rec->_Allocation);
    if ( rec->_Buffer != VK_NULL_HANDLE )
      vmaDestroyBuffer(_Impl->_Allocator, rec->_Buffer, rec->_Allocation);
    _Impl->_Buffers.Remove(iHandle);
  }
  _Impl->_BufferAlloc.Release(iHandle);
#else
  (void)iHandle;
#endif
}

uint64_t Device::GetBufferDeviceAddress( BufferHandle iHandle ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return 0;
  const GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  return rec ? rec->_DeviceAddress : 0;
#else
  (void)iHandle;
  return 0;
#endif
}

uint64_t Device::GetBufferSize( BufferHandle iHandle ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return 0;
  const GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  return rec ? rec->_Size : 0;
#else
  (void)iHandle;
  return 0;
#endif
}

void * Device::MapBuffer( BufferHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return nullptr;
  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || ( rec->_MemoryUsage == MemoryUsage::GpuOnly ) )
    return nullptr;
  if ( !rec->_MappedPtr )
  {
    if ( vmaMapMemory(_Impl->_Allocator, rec->_Allocation, &rec->_MappedPtr) != VK_SUCCESS )
      return nullptr;
  }
  return rec->_MappedPtr;
#else
  (void)iHandle;
  return nullptr;
#endif
}

void Device::UnmapBuffer( BufferHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return;
  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( rec && rec->_MappedPtr )
  {
    vmaUnmapMemory(_Impl->_Allocator, rec->_Allocation);
    rec->_MappedPtr = nullptr;
  }
#else
  (void)iHandle;
#endif
}

bool Device::UploadBuffer( BufferHandle iHandle, const void * iData, size_t iSize, size_t iOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !iData || ( iSize == 0 ) || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return false;

  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || ( iOffset + iSize > rec->_Size ) )
    return false;

  if ( rec->_MemoryUsage != MemoryUsage::GpuOnly )
  {
    void * mapped = MapBuffer(iHandle);
    if ( !mapped )
      return false;
    std::memcpy(static_cast<uint8_t *>(mapped) + iOffset, iData, iSize);
    vmaFlushAllocation(_Impl->_Allocator, rec->_Allocation, iOffset, iSize);
    return true;
  }

  BufferDesc stagingDesc;
  stagingDesc._Size = iSize;
  stagingDesc._Usage = BufferUsage::TransferSrc;
  stagingDesc._MemoryUsage = MemoryUsage::CpuToGpu;
  BufferHandle staging = CreateBuffer(stagingDesc, iData);
  if ( !staging.IsValid() )
    return false;

  const bool ok = ExecuteImmediate([&]( CommandList & ioCmd ) {
    ioCmd.CopyBuffer(staging, iHandle, iSize, 0, iOffset);
  });

  DestroyBuffer(staging);
  return ok;
#else
  (void)iHandle;
  (void)iData;
  (void)iSize;
  (void)iOffset;
  return false;
#endif
}

bool Device::ReadbackBuffer( BufferHandle iHandle, void * oData, size_t iSize, size_t iOffset )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !oData || ( iSize == 0 ) || !_Impl->_BufferAlloc.IsAlive(iHandle) )
    return false;

  GpuBufferRecord * rec = _Impl->_Buffers.TryGet(iHandle);
  if ( !rec || ( iOffset + iSize > rec->_Size ) )
    return false;

  if ( rec->_MemoryUsage != MemoryUsage::GpuOnly )
  {
    void * mapped = MapBuffer(iHandle);
    if ( !mapped )
      return false;
    vmaInvalidateAllocation(_Impl->_Allocator, rec->_Allocation, iOffset, iSize);
    std::memcpy(oData, static_cast<const uint8_t *>(mapped) + iOffset, iSize);
    return true;
  }

  BufferDesc stagingDesc;
  stagingDesc._Size = iSize;
  stagingDesc._Usage = BufferUsage::TransferDst;
  stagingDesc._MemoryUsage = MemoryUsage::GpuToCpu;
  BufferHandle staging = CreateBuffer(stagingDesc);
  if ( !staging.IsValid() )
    return false;

  const bool ok = ExecuteImmediate([&]( CommandList & ioCmd ) {
    ioCmd.CopyBuffer(iHandle, staging, iSize, iOffset, 0);
  });

  if ( ok )
  {
    void * mapped = MapBuffer(staging);
    if ( mapped )
    {
      GpuBufferRecord * stagingRec = _Impl->_Buffers.TryGet(staging);
      if ( stagingRec )
        vmaInvalidateAllocation(_Impl->_Allocator, stagingRec->_Allocation, 0, iSize);
      std::memcpy(oData, mapped, iSize);
    }
  }

  DestroyBuffer(staging);
  return ok;
#else
  (void)iHandle;
  (void)oData;
  (void)iSize;
  (void)iOffset;
  return false;
#endif
}

// ----------------------------------------------------------------------------
// Textures
// ----------------------------------------------------------------------------

TextureHandle Device::CreateTexture( const TextureDesc & iDesc, const void * iInitialData, size_t iDataSize )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || ( iDesc._Width == 0 ) || ( iDesc._Height == 0 ) )
    return TextureHandle::Invalid();

  TextureDesc desc = iDesc;
  const VkFormat vkFmt = ToVkFormat(desc._Format);
  bool generateMipChain = false;

  if ( iInitialData && ( iDataSize > 0 ) )
  {
    desc._Usage = desc._Usage | TextureUsage::TransferDst;
    if ( ( desc._MipLevels <= 1u )
      && ( desc._Depth <= 1u )
      && ( desc._ArrayLayers <= 1u )
      && HasFlag(desc._Usage, TextureUsage::Sampled)
      && ( ( desc._Format == Format::RGBA8Unorm ) || ( desc._Format == Format::BGRA8Unorm )
        || ( desc._Format == Format::RGBA16Float ) || ( desc._Format == Format::RGBA32Float ) )
      && ( ( desc._Width > 1u ) || ( desc._Height > 1u ) ) )
    {
      VkFormatProperties fmtProps = {};
      vkGetPhysicalDeviceFormatProperties(_Impl->_PhysicalDevice, vkFmt, &fmtProps);
      const VkFormatFeatureFlags reqFeatures =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT
        | VK_FORMAT_FEATURE_BLIT_SRC_BIT
        | VK_FORMAT_FEATURE_BLIT_DST_BIT;
      if ( ( fmtProps.optimalTilingFeatures & reqFeatures ) == reqFeatures )
      {
        uint32_t mips = 1u;
        uint32_t maxDim = std::max(desc._Width, desc._Height);
        while ( maxDim > 1u )
        {
          maxDim >>= 1u;
          ++mips;
        }
        desc._MipLevels  = mips;
        desc._Usage      = desc._Usage | TextureUsage::TransferSrc;
        generateMipChain = ( mips > 1u );
      }
    }
  }

  VkImageCreateInfo imgCI = {};
  imgCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  imgCI.imageType = ( desc._Depth > 1 ) ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  imgCI.format = vkFmt;
  imgCI.extent = { desc._Width, desc._Height, desc._Depth };
  imgCI.mipLevels = std::max(1u, desc._MipLevels);
  imgCI.arrayLayers = std::max(1u, desc._ArrayLayers);
  imgCI.samples = VK_SAMPLE_COUNT_1_BIT;
  imgCI.tiling = VK_IMAGE_TILING_OPTIMAL;
  imgCI.usage = ToVkImageUsage(desc._Usage);
  imgCI.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  imgCI.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

  VmaAllocationCreateInfo allocCI = {};
  allocCI.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

  GpuTextureRecord rec;
  rec._Desc = desc;
  rec._OwnsImage = true;

  if ( vmaCreateImage(_Impl->_Allocator, &imgCI, &allocCI, &rec._Image, &rec._Allocation, nullptr) != VK_SUCCESS )
    return TextureHandle::Invalid();

  VkImageViewCreateInfo viewCI = {};
  viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  viewCI.image = rec._Image;
  viewCI.viewType = ( desc._Depth > 1 ) ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
  viewCI.format = imgCI.format;
  viewCI.subresourceRange.aspectMask = GetImageAspectMask(desc._Format);
  viewCI.subresourceRange.baseMipLevel = 0;
  viewCI.subresourceRange.levelCount = imgCI.mipLevels;
  viewCI.subresourceRange.baseArrayLayer = 0;
  viewCI.subresourceRange.layerCount = imgCI.arrayLayers;

  if ( vkCreateImageView(_Impl->_Device, &viewCI, nullptr, &rec._ImageView) != VK_SUCCESS )
  {
    vmaDestroyImage(_Impl->_Allocator, rec._Image, rec._Allocation);
    return TextureHandle::Invalid();
  }

  // Register sampled textures into global bindless table (Set 0, Binding 0)
  if ( HasFlag(desc._Usage, TextureUsage::Sampled) )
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
      VkDescriptorImageInfo imgInfo = {};
      imgInfo.imageView = rec._ImageView;
      imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

      VkWriteDescriptorSet write = {};
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = _Impl->_BindlessDescriptorSet;
      write.dstBinding = 0;
      write.dstArrayElement = slot;
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      write.pImageInfo = &imgInfo;
      vkUpdateDescriptorSets(_Impl->_Device, 1, &write, 0, nullptr);
    }
  }

  TextureHandle handle = _Impl->_TextureAlloc.Allocate();
  _Impl->_Textures.Emplace(handle, rec);

  if ( iInitialData && ( iDataSize > 0 ) )
  {
    BufferDesc stagingDesc;
    stagingDesc._Size = iDataSize;
    stagingDesc._Usage = BufferUsage::TransferSrc;
    stagingDesc._MemoryUsage = MemoryUsage::CpuToGpu;
    BufferHandle staging = CreateBuffer(stagingDesc, iInitialData);
    if ( staging.IsValid() )
    {
      ExecuteImmediate([&]( CommandList & ioCmd ) {
        VkCommandBuffer vkCmd = static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle());
        if ( !generateMipChain )
        {
          ioCmd.Barrier(handle, ResourceState::Undefined, ResourceState::TransferDst);
          ioCmd.CopyBufferToTexture(staging, handle, 0);
          ioCmd.Barrier(handle, ResourceState::TransferDst, ResourceState::ShaderRead);
        }
        else
        {
          auto mipBarrier = [&]( uint32_t iBaseMip, uint32_t iCount, VkImageLayout iOld, VkImageLayout iNew,
                                 VkPipelineStageFlags2 iSrcStage, VkAccessFlags2 iSrcAccess,
                                 VkPipelineStageFlags2 iDstStage, VkAccessFlags2 iDstAccess ) {
            VkImageMemoryBarrier2 b = {};
            b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            b.srcStageMask        = iSrcStage;
            b.srcAccessMask       = iSrcAccess;
            b.dstStageMask        = iDstStage;
            b.dstAccessMask       = iDstAccess;
            b.oldLayout           = iOld;
            b.newLayout           = iNew;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image               = rec._Image;
            b.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
            b.subresourceRange.baseMipLevel   = iBaseMip;
            b.subresourceRange.levelCount     = iCount;
            b.subresourceRange.baseArrayLayer = 0u;
            b.subresourceRange.layerCount     = 1u;

            VkDependencyInfo dep = {};
            dep.sType                   = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dep.imageMemoryBarrierCount = 1u;
            dep.pImageMemoryBarriers    = &b;
            vkCmdPipelineBarrier2(vkCmd, &dep);
          };

          mipBarrier(0u, imgCI.mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

          const GpuBufferRecord * stgRec = _Impl->_Buffers.TryGet(staging);
          VkBufferImageCopy region = {};
          region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
          region.imageSubresource.mipLevel   = 0u;
          region.imageSubresource.layerCount = 1u;
          region.imageExtent                 = { desc._Width, desc._Height, 1u };
          vkCmdCopyBufferToImage(vkCmd, stgRec->_Buffer, rec._Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &region);

          int32_t mipW = static_cast<int32_t>(desc._Width);
          int32_t mipH = static_cast<int32_t>(desc._Height);
          for ( uint32_t mip = 1u; mip < imgCI.mipLevels; ++mip )
          {
            mipBarrier(mip - 1u, 1u, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

            const int32_t nextW = ( mipW > 1 ) ? ( mipW / 2 ) : 1;
            const int32_t nextH = ( mipH > 1 ) ? ( mipH / 2 ) : 1;

            VkImageBlit blit = {};
            blit.srcOffsets[0] = { 0, 0, 0 };
            blit.srcOffsets[1] = { mipW, mipH, 1 };
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel   = mip - 1u;
            blit.srcSubresource.layerCount = 1u;
            blit.dstOffsets[0] = { 0, 0, 0 };
            blit.dstOffsets[1] = { nextW, nextH, 1 };
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel   = mip;
            blit.dstSubresource.layerCount = 1u;

            vkCmdBlitImage(vkCmd, rec._Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           rec._Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &blit, VK_FILTER_LINEAR);

            mipBarrier(mip - 1u, 1u, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);

            mipW = nextW;
            mipH = nextH;
          }

          mipBarrier(imgCI.mipLevels - 1u, 1u, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        }
      });
      DestroyBuffer(staging);
    }
  }

  return handle;
#else
  (void)iDesc;
  (void)iInitialData;
  (void)iDataSize;
  return TextureHandle::Invalid();
#endif
}

void Device::DestroyTexture( TextureHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return;

  GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle);
  if ( rec )
  {
    if ( rec->_BindlessIndex != kInvalidBindlessIndex )
      _Impl->_FreeBindlessTextureSlots.push_back(rec->_BindlessIndex);
    if ( rec->_OwnsImage )
    {
      if ( rec->_ImageView != VK_NULL_HANDLE )
        vkDestroyImageView(_Impl->_Device, rec->_ImageView, nullptr);
      if ( rec->_Image != VK_NULL_HANDLE )
        vmaDestroyImage(_Impl->_Allocator, rec->_Image, rec->_Allocation);
    }
    _Impl->_Textures.Remove(iHandle);
  }
  _Impl->_TextureAlloc.Release(iHandle);
#else
  (void)iHandle;
#endif
}

uint32_t Device::GetBindlessTextureIndex( TextureHandle iHandle ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return kInvalidBindlessIndex;
  const GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle);
  return rec ? rec->_BindlessIndex : kInvalidBindlessIndex;
#else
  (void)iHandle;
  return kInvalidBindlessIndex;
#endif
}

TextureDesc Device::GetTextureDesc( TextureHandle iHandle ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_TextureAlloc.IsAlive(iHandle) )
    return {};
  const GpuTextureRecord * rec = _Impl->_Textures.TryGet(iHandle);
  return rec ? rec->_Desc : TextureDesc{};
#else
  (void)iHandle;
  return {};
#endif
}

// ----------------------------------------------------------------------------
// Samplers
// ----------------------------------------------------------------------------

SamplerHandle Device::CreateSampler( const SamplerDesc & iDesc )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() )
    return SamplerHandle::Invalid();

  VkSamplerCreateInfo sampCI = {};
  sampCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sampCI.magFilter = ToVkFilter(iDesc._MagFilter);
  sampCI.minFilter = ToVkFilter(iDesc._MinFilter);
  sampCI.mipmapMode = ToVkMipmapMode(iDesc._MipFilter);
  sampCI.addressModeU = ToVkAddressMode(iDesc._AddressU);
  sampCI.addressModeV = ToVkAddressMode(iDesc._AddressV);
  sampCI.addressModeW = ToVkAddressMode(iDesc._AddressW);
  sampCI.anisotropyEnable = ( iDesc._MaxAnisotropy > 1.0f ) ? VK_TRUE : VK_FALSE;
  sampCI.maxAnisotropy = std::max(1.0f, iDesc._MaxAnisotropy);
  sampCI.maxLod = VK_LOD_CLAMP_NONE;

  GpuSamplerRecord rec;
  if ( vkCreateSampler(_Impl->_Device, &sampCI, nullptr, &rec._Sampler) != VK_SUCCESS )
    return SamplerHandle::Invalid();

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
    VkDescriptorImageInfo sampInfo = {};
    sampInfo.sampler = rec._Sampler;

    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = _Impl->_BindlessDescriptorSet;
    write.dstBinding = 1;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    write.pImageInfo = &sampInfo;
    vkUpdateDescriptorSets(_Impl->_Device, 1, &write, 0, nullptr);
  }

  SamplerHandle handle = _Impl->_SamplerAlloc.Allocate();
  _Impl->_Samplers.Emplace(handle, rec);
  return handle;
#else
  (void)iDesc;
  return SamplerHandle::Invalid();
#endif
}

void Device::DestroySampler( SamplerHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_SamplerAlloc.IsAlive(iHandle) )
    return;

  GpuSamplerRecord * rec = _Impl->_Samplers.TryGet(iHandle);
  if ( rec )
  {
    if ( rec->_BindlessIndex != kInvalidBindlessIndex )
      _Impl->_FreeBindlessSamplerSlots.push_back(rec->_BindlessIndex);
    if ( rec->_Sampler != VK_NULL_HANDLE )
      vkDestroySampler(_Impl->_Device, rec->_Sampler, nullptr);
    _Impl->_Samplers.Remove(iHandle);
  }
  _Impl->_SamplerAlloc.Release(iHandle);
#else
  (void)iHandle;
#endif
}

uint32_t Device::GetBindlessSamplerIndex( SamplerHandle iHandle ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_SamplerAlloc.IsAlive(iHandle) )
    return kInvalidBindlessIndex;
  const GpuSamplerRecord * rec = _Impl->_Samplers.TryGet(iHandle);
  return rec ? rec->_BindlessIndex : kInvalidBindlessIndex;
#else
  (void)iHandle;
  return kInvalidBindlessIndex;
#endif
}

// ----------------------------------------------------------------------------
// Pipelines
// ----------------------------------------------------------------------------

PipelineHandle Device::CreateComputePipeline( const ComputePipelineDesc & iDesc, std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  const std::vector<uint32_t> & spirv = !iDesc._Shader._Spirv.empty() ? iDesc._Shader._Spirv : iDesc._Spirv;
  const std::string & entryPoint = !iDesc._Shader._Spirv.empty() ? iDesc._Shader._EntryPoint : iDesc._EntryPoint;

  if ( !IsInitialized() || spirv.empty() )
  {
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: device not initialized or empty SPIR-V.";
    return PipelineHandle::Invalid();
  }

  VkShaderModuleCreateInfo smCI = {};
  smCI.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  smCI.codeSize = spirv.size() * sizeof(uint32_t);
  smCI.pCode = spirv.data();

  VkShaderModule shaderModule = VK_NULL_HANDLE;
  if ( vkCreateShaderModule(_Impl->_Device, &smCI, nullptr, &shaderModule) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: vkCreateShaderModule failed.";
    return PipelineHandle::Invalid();
  }

  VkPushConstantRange pushRange = {};
  pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  pushRange.offset = 0;
  pushRange.size = iDesc._PushConstantSize;

  VkPipelineLayoutCreateInfo layoutCI = {};
  layoutCI.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  if ( iDesc._UseBindlessSet && ( _Impl->_BindlessSetLayout != VK_NULL_HANDLE ) )
  {
    layoutCI.setLayoutCount = 1;
    layoutCI.pSetLayouts = &_Impl->_BindlessSetLayout;
  }
  if ( iDesc._PushConstantSize > 0 )
  {
    layoutCI.pushConstantRangeCount = 1;
    layoutCI.pPushConstantRanges = &pushRange;
  }

  GpuPipelineRecord rec;
  rec._BindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
  rec._PushStageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  rec._PushConstantSize = iDesc._PushConstantSize;

  if ( vkCreatePipelineLayout(_Impl->_Device, &layoutCI, nullptr, &rec._Layout) != VK_SUCCESS )
  {
    vkDestroyShaderModule(_Impl->_Device, shaderModule, nullptr);
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: vkCreatePipelineLayout failed.";
    return PipelineHandle::Invalid();
  }

  VkComputePipelineCreateInfo pipeCI = {};
  pipeCI.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  pipeCI.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipeCI.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  pipeCI.stage.module = shaderModule;
  pipeCI.stage.pName = entryPoint.empty() ? "main" : entryPoint.c_str();
  pipeCI.layout = rec._Layout;

  const VkResult pipeRes = vkCreateComputePipelines(_Impl->_Device, VK_NULL_HANDLE, 1, &pipeCI, nullptr, &rec._Pipeline);
  vkDestroyShaderModule(_Impl->_Device, shaderModule, nullptr);

  if ( pipeRes != VK_SUCCESS )
  {
    vkDestroyPipelineLayout(_Impl->_Device, rec._Layout, nullptr);
    if ( oError )
      *oError = "Device::CreateComputePipeline failed: vkCreateComputePipelines failed.";
    return PipelineHandle::Invalid();
  }

  PipelineHandle handle = _Impl->_PipelineAlloc.Allocate();
  _Impl->_Pipelines.Emplace(handle, rec);
  return handle;
#else
  (void)iDesc;
  (void)oError;
  return PipelineHandle::Invalid();
#endif
}

PipelineHandle Device::CreateGraphicsPipeline( const GraphicsPipelineDesc & iDesc, std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  const std::vector<uint32_t> & vsSpirv = !iDesc._VertexShader._Spirv.empty() ? iDesc._VertexShader._Spirv : iDesc._VertexSpirv;
  const std::vector<uint32_t> & fsSpirv = !iDesc._FragmentShader._Spirv.empty() ? iDesc._FragmentShader._Spirv : iDesc._FragmentSpirv;
  const std::string & vsEntry = !iDesc._VertexShader._Spirv.empty() ? iDesc._VertexShader._EntryPoint : iDesc._VertexEntryPoint;
  const std::string & fsEntry = !iDesc._FragmentShader._Spirv.empty() ? iDesc._FragmentShader._EntryPoint : iDesc._FragmentEntryPoint;

  if ( !IsInitialized() || vsSpirv.empty() || fsSpirv.empty() )
  {
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: invalid device or shader SPIR-V.";
    return PipelineHandle::Invalid();
  }

  auto createModule = [&]( const std::vector<uint32_t> & iCode ) -> VkShaderModule {
    VkShaderModuleCreateInfo ci = {};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = iCode.size() * sizeof(uint32_t);
    ci.pCode = iCode.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    vkCreateShaderModule(_Impl->_Device, &ci, nullptr, &mod);
    return mod;
  };

  VkShaderModule vsMod = createModule(vsSpirv);
  VkShaderModule fsMod = createModule(fsSpirv);
  if ( ( vsMod == VK_NULL_HANDLE ) || ( fsMod == VK_NULL_HANDLE ) )
  {
    if ( vsMod != VK_NULL_HANDLE ) vkDestroyShaderModule(_Impl->_Device, vsMod, nullptr);
    if ( fsMod != VK_NULL_HANDLE ) vkDestroyShaderModule(_Impl->_Device, fsMod, nullptr);
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: vkCreateShaderModule failed.";
    return PipelineHandle::Invalid();
  }

  VkPushConstantRange pushRange = {};
  pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  pushRange.offset = 0;
  pushRange.size = iDesc._PushConstantSize;

  VkPipelineLayoutCreateInfo layoutCI = {};
  layoutCI.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  if ( iDesc._UseBindlessSet && ( _Impl->_BindlessSetLayout != VK_NULL_HANDLE ) )
  {
    layoutCI.setLayoutCount = 1;
    layoutCI.pSetLayouts = &_Impl->_BindlessSetLayout;
  }
  if ( iDesc._PushConstantSize > 0 )
  {
    layoutCI.pushConstantRangeCount = 1;
    layoutCI.pPushConstantRanges = &pushRange;
  }

  GpuPipelineRecord rec;
  rec._BindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  rec._PushStageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  rec._PushConstantSize = iDesc._PushConstantSize;

  if ( vkCreatePipelineLayout(_Impl->_Device, &layoutCI, nullptr, &rec._Layout) != VK_SUCCESS )
  {
    vkDestroyShaderModule(_Impl->_Device, vsMod, nullptr);
    vkDestroyShaderModule(_Impl->_Device, fsMod, nullptr);
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: vkCreatePipelineLayout failed.";
    return PipelineHandle::Invalid();
  }

  VkPipelineShaderStageCreateInfo stages[2] = {};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vsMod;
  stages[0].pName = vsEntry.empty() ? "VSMain" : vsEntry.c_str();

  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = fsMod;
  stages[1].pName = fsEntry.empty() ? "FSMain" : fsEntry.c_str();

  VkPipelineVertexInputStateCreateInfo vertexInput = {};
  vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

  VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
  inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo viewportState = {};
  viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewportState.viewportCount = 1;
  viewportState.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo raster = {};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = ToVkCullMode(iDesc._CullMode);
  raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  raster.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo msaa = {};
  msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineDepthStencilStateCreateInfo depthStencil = {};
  depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  depthStencil.depthTestEnable = iDesc._DepthTestEnable ? VK_TRUE : VK_FALSE;
  depthStencil.depthWriteEnable = iDesc._DepthWriteEnable ? VK_TRUE : VK_FALSE;
  depthStencil.depthCompareOp = ToVkCompareOp(iDesc._DepthCompareOp);

  std::vector<VkFormat> colorVkFormats;
  colorVkFormats.reserve(iDesc._ColorFormats.size());
  std::vector<VkPipelineColorBlendAttachmentState> blendAttachments;
  blendAttachments.reserve(iDesc._ColorFormats.size());

  for ( Format fmt : iDesc._ColorFormats )
  {
    colorVkFormats.push_back(ToVkFormat(fmt));
    VkPipelineColorBlendAttachmentState att = {};
    if ( ( iDesc._ColorWriteMask & 0x01u ) != 0u ) att.colorWriteMask |= VK_COLOR_COMPONENT_R_BIT;
    if ( ( iDesc._ColorWriteMask & 0x02u ) != 0u ) att.colorWriteMask |= VK_COLOR_COMPONENT_G_BIT;
    if ( ( iDesc._ColorWriteMask & 0x04u ) != 0u ) att.colorWriteMask |= VK_COLOR_COMPONENT_B_BIT;
    if ( ( iDesc._ColorWriteMask & 0x08u ) != 0u ) att.colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
    if ( iDesc._BlendMode == BlendMode::AlphaBlend )
    {
      att.blendEnable = VK_TRUE;
      att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      att.colorBlendOp = VK_BLEND_OP_ADD;
      att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    else if ( iDesc._BlendMode == BlendMode::Additive )
    {
      att.blendEnable = VK_TRUE;
      att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      att.colorBlendOp = VK_BLEND_OP_ADD;
      att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    else if ( iDesc._BlendMode == BlendMode::PremultipliedAlpha )
    {
      att.blendEnable = VK_TRUE;
      att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      att.colorBlendOp = VK_BLEND_OP_ADD;
      att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    blendAttachments.push_back(att);
  }

  VkPipelineColorBlendStateCreateInfo colorBlend = {};
  colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  colorBlend.attachmentCount = static_cast<uint32_t>(blendAttachments.size());
  colorBlend.pAttachments = blendAttachments.empty() ? nullptr : blendAttachments.data();

  VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
  VkPipelineDynamicStateCreateInfo dynStateCI = {};
  dynStateCI.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynStateCI.dynamicStateCount = 2;
  dynStateCI.pDynamicStates = dynStates;

  VkPipelineRenderingCreateInfo renderingCI = {};
  renderingCI.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  renderingCI.colorAttachmentCount = static_cast<uint32_t>(colorVkFormats.size());
  renderingCI.pColorAttachmentFormats = colorVkFormats.empty() ? nullptr : colorVkFormats.data();
  renderingCI.depthAttachmentFormat = ( iDesc._DepthFormat != Format::Undefined ) ? ToVkFormat(iDesc._DepthFormat) : VK_FORMAT_UNDEFINED;

  VkGraphicsPipelineCreateInfo pipeCI = {};
  pipeCI.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  pipeCI.pNext = &renderingCI;
  pipeCI.stageCount = 2;
  pipeCI.pStages = stages;
  pipeCI.pVertexInputState = &vertexInput;
  pipeCI.pInputAssemblyState = &inputAssembly;
  pipeCI.pViewportState = &viewportState;
  pipeCI.pRasterizationState = &raster;
  pipeCI.pMultisampleState = &msaa;
  pipeCI.pDepthStencilState = &depthStencil;
  pipeCI.pColorBlendState = &colorBlend;
  pipeCI.pDynamicState = &dynStateCI;
  pipeCI.layout = rec._Layout;

  const VkResult pipeRes = vkCreateGraphicsPipelines(_Impl->_Device, VK_NULL_HANDLE, 1, &pipeCI, nullptr, &rec._Pipeline);
  vkDestroyShaderModule(_Impl->_Device, vsMod, nullptr);
  vkDestroyShaderModule(_Impl->_Device, fsMod, nullptr);

  if ( pipeRes != VK_SUCCESS )
  {
    vkDestroyPipelineLayout(_Impl->_Device, rec._Layout, nullptr);
    if ( oError )
      *oError = "Device::CreateGraphicsPipeline failed: vkCreateGraphicsPipelines failed.";
    return PipelineHandle::Invalid();
  }

  PipelineHandle handle = _Impl->_PipelineAlloc.Allocate();
  _Impl->_Pipelines.Emplace(handle, rec);
  return handle;
#else
  (void)iDesc;
  (void)oError;
  return PipelineHandle::Invalid();
#endif
}

void Device::DestroyPipeline( PipelineHandle iHandle )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !_Impl->_PipelineAlloc.IsAlive(iHandle) )
    return;

  GpuPipelineRecord * rec = _Impl->_Pipelines.TryGet(iHandle);
  if ( rec )
  {
    if ( rec->_Pipeline != VK_NULL_HANDLE )
      vkDestroyPipeline(_Impl->_Device, rec->_Pipeline, nullptr);
    if ( rec->_Layout != VK_NULL_HANDLE )
      vkDestroyPipelineLayout(_Impl->_Device, rec->_Layout, nullptr);
    _Impl->_Pipelines.Remove(iHandle);
  }
  _Impl->_PipelineAlloc.Release(iHandle);
#else
  (void)iHandle;
#endif
}

// ----------------------------------------------------------------------------
// Immediate Command Submission
// ----------------------------------------------------------------------------

bool Device::ExecuteImmediate( const std::function<void(CommandList &)> & iRecordFn )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsInitialized() || !iRecordFn )
    return false;

  vkResetCommandBuffer(_Impl->_ImmediateCmdBuffer, 0);

  VkCommandBufferBeginInfo beginInfo = {};
  beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if ( vkBeginCommandBuffer(_Impl->_ImmediateCmdBuffer, &beginInfo) != VK_SUCCESS )
    return false;

  CommandList cmd(this, _Impl->_ImmediateCmdBuffer);
  iRecordFn(cmd);

  if ( vkEndCommandBuffer(_Impl->_ImmediateCmdBuffer) != VK_SUCCESS )
    return false;

  vkResetFences(_Impl->_Device, 1, &_Impl->_ImmediateFence);

  VkCommandBufferSubmitInfo cmdSubmit = {};
  cmdSubmit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  cmdSubmit.commandBuffer = _Impl->_ImmediateCmdBuffer;

  VkSubmitInfo2 submitInfo = {};
  submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submitInfo.commandBufferInfoCount = 1;
  submitInfo.pCommandBufferInfos = &cmdSubmit;

  if ( vkQueueSubmit2(_Impl->_GraphicsQueue, 1, &submitInfo, _Impl->_ImmediateFence) != VK_SUCCESS )
    return false;

  return ( vkWaitForFences(_Impl->_Device, 1, &_Impl->_ImmediateFence, VK_TRUE, UINT64_MAX) == VK_SUCCESS );
#else
  (void)iRecordFn;
  return false;
#endif
}

} // namespace Gpu
} // namespace RTRT
