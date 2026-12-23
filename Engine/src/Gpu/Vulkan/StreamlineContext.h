#ifndef _RTRT_Gpu_StreamlineContext_
#define _RTRT_Gpu_StreamlineContext_

#include <cstdint>
#include <string>
#include <vector>

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include <volk.h>
#endif

namespace RTRT::Gpu
{

// ----------------------------------------------------------------------------
// StreamlineContext (Internal-only dynamic loader & Vulkan lifecycle manager)
// Keeps NVIDIA Streamline headers strictly out of public headers.
// ----------------------------------------------------------------------------

class StreamlineContext
{
public:

  StreamlineContext() = default;
  ~StreamlineContext();

  StreamlineContext( const StreamlineContext & ) = delete;
  StreamlineContext & operator=( const StreamlineContext & ) = delete;

  bool InitializePreInstance(
    std::vector<std::string> & oRequiredInstExts,
    std::vector<std::string> & oRequiredDevExts,
    std::vector<std::string> & oRequiredFeatures12,
    std::vector<std::string> & oRequiredFeatures13,
    std::string *              oError = nullptr );

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  void MergeRequiredVulkanFeatures(
    VkPhysicalDeviceVulkan12Features &       ioEnable12,
    const VkPhysicalDeviceVulkan12Features & iSupported12,
    VkPhysicalDeviceVulkan13Features &       ioEnable13,
    const VkPhysicalDeviceVulkan13Features & iSupported13 ) const;

  bool BindVulkanDevice(
    VkInstance       iInstance,
    VkPhysicalDevice iPhysicalDevice,
    VkDevice         iDevice,
    uint32_t         iGraphicsQueueFamily,
    uint32_t         iGraphicsQueueIndex,
    bool &           oHasDlssSr,
    bool &           oHasDlssRr,
    std::string *    oError = nullptr );
#endif

  void Shutdown();

  bool IsInitialized() const { return _Initialized; }
  bool IsDeviceBound() const { return _DeviceBound; }
  bool HasDlssSr() const     { return _HasDlssSr; }
  bool HasDlssRr() const     { return _HasDlssRr; }

  // Dynamic function pointer lookup from sl.interposer.dll (internal use by DlssUpscaler)
  void * GetCoreSymbol( const char * iName ) const;

private:

  void *                   _Module      = nullptr;
  bool                     _Initialized = false;
  bool                     _DeviceBound = false;
  bool                     _HasDlssSr   = false;
  bool                     _HasDlssRr   = false;
  std::vector<std::string> _ReqFeat12;
  std::vector<std::string> _ReqFeat13;
};

} // namespace RTRT::Gpu

#endif // _RTRT_Gpu_StreamlineContext_
