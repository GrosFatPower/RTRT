#include "Gpu/Vulkan/StreamlineContext.h"

#include <algorithm>
#include <iostream>

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sl.h>
#include <sl_helpers_vk.h>
#endif

namespace RTRT::Gpu
{

namespace
{

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)

void AppendUnique( std::vector<std::string> & ioList, const char * iValue )
{
  if ( !iValue || !iValue[0] )
    return;
  if ( std::find(ioList.begin(), ioList.end(), iValue) == ioList.end() )
    ioList.emplace_back(iValue);
}

std::wstring GetExecutableDirectoryW()
{
  wchar_t buf[MAX_PATH] = {};
  const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if ( ( len == 0u ) || ( len >= MAX_PATH ) )
    return L"";
  std::wstring path(buf, len);
  const size_t slash = path.find_last_of(L"\\/");
  if ( slash != std::wstring::npos )
    path.resize(slash);
  return path;
}

void StreamlineLogCallback( sl::LogType iType, const char * iMsg )
{
  if ( iType == sl::LogType::eError )
    std::cerr << "[Streamline][ERROR] " << ( iMsg ? iMsg : "" );
}

#endif

} // namespace

StreamlineContext::~StreamlineContext()
{
  Shutdown();
}

bool StreamlineContext::InitializePreInstance(
  std::vector<std::string> & oRequiredInstExts,
  std::vector<std::string> & oRequiredDevExts,
  std::vector<std::string> & oRequiredFeatures12,
  std::vector<std::string> & oRequiredFeatures13,
  std::string *              oError )
{
  oRequiredInstExts.clear();
  oRequiredDevExts.clear();
  oRequiredFeatures12.clear();
  oRequiredFeatures13.clear();
  _ReqFeat12.clear();
  _ReqFeat13.clear();

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( _Initialized )
    return true;

  const std::wstring exeDir = GetExecutableDirectoryW();
  std::wstring dllPath = exeDir.empty() ? L"sl.interposer.dll" : ( exeDir + L"\\sl.interposer.dll" );

  HMODULE mod = LoadLibraryW(dllPath.c_str());
  if ( !mod )
    mod = LoadLibraryW(L"sl.interposer.dll");
  if ( !mod )
  {
    if ( oError )
      *oError = "StreamlineContext: sl.interposer.dll not found.";
    return false;
  }

  _Module = static_cast<void *>(mod);

  auto fnInit = reinterpret_cast<PFun_slInit *>(GetProcAddress(mod, "slInit"));
  auto fnGetReq = reinterpret_cast<PFun_slGetFeatureRequirements *>(GetProcAddress(mod, "slGetFeatureRequirements"));
  if ( !fnInit || !fnGetReq )
  {
    if ( oError )
      *oError = "StreamlineContext: missing slInit / slGetFeatureRequirements exports.";
    Shutdown();
    return false;
  }

  const sl::Feature featuresToLoad[] = { sl::kFeatureDLSS, sl::kFeatureDLSS_RR };
  const wchar_t * pluginPaths[]      = { exeDir.c_str() };

  sl::Preferences pref{};
  pref.showConsole        = false;
  pref.logLevel           = sl::LogLevel::eOff;
  pref.logMessageCallback = StreamlineLogCallback;
  pref.flags              = sl::PreferenceFlags::eDisableCLStateTracking
                          | sl::PreferenceFlags::eUseManualHooking
                          | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
  pref.featuresToLoad     = featuresToLoad;
  pref.numFeaturesToLoad  = static_cast<uint32_t>(sizeof(featuresToLoad) / sizeof(featuresToLoad[0]));
  pref.applicationId      = 0u;
  pref.projectId          = "a0f57b54-1daf-4934-90ae-c4035c19df04";
  pref.engine             = sl::EngineType::eCustom;
  pref.engineVersion      = "2.0.0";
  pref.renderAPI          = sl::RenderAPI::eVulkan;
  if ( !exeDir.empty() )
  {
    pref.pathsToPlugins    = pluginPaths;
    pref.numPathsToPlugins = 1u;
  }

  const sl::Result initRes = fnInit(pref, sl::kSDKVersion);
  if ( initRes != sl::Result::eOk )
  {
    if ( oError )
      *oError = "StreamlineContext: slInit failed (code " + std::to_string(static_cast<int>(initRes)) + ").";
    FreeLibrary(mod);
    _Module = nullptr;
    return false;
  }

  _Initialized = true;

  for ( sl::Feature feat : featuresToLoad )
  {
    sl::FeatureRequirements req{};
    if ( fnGetReq(feat, req) == sl::Result::eOk )
    {
      for ( uint32_t i = 0u; i < req.vkNumInstanceExtensions; ++i )
        AppendUnique(oRequiredInstExts, req.vkInstanceExtensions[i]);
      for ( uint32_t i = 0u; i < req.vkNumDeviceExtensions; ++i )
        AppendUnique(oRequiredDevExts, req.vkDeviceExtensions[i]);
      for ( uint32_t i = 0u; i < req.vkNumFeatures12; ++i )
        AppendUnique(oRequiredFeatures12, req.vkFeatures12[i]);
      for ( uint32_t i = 0u; i < req.vkNumFeatures13; ++i )
        AppendUnique(oRequiredFeatures13, req.vkFeatures13[i]);
    }
  }

  _ReqFeat12 = oRequiredFeatures12;
  _ReqFeat13 = oRequiredFeatures13;
  return true;
#else
  (void)oError;
  return false;
#endif
}

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN

void StreamlineContext::MergeRequiredVulkanFeatures(
  VkPhysicalDeviceVulkan12Features &       ioEnable12,
  const VkPhysicalDeviceVulkan12Features & iSupported12,
  VkPhysicalDeviceVulkan13Features &       ioEnable13,
  const VkPhysicalDeviceVulkan13Features & iSupported13 ) const
{
#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( !_Initialized )
    return;

  if ( !_ReqFeat12.empty() )
  {
    std::vector<const char *> ptrs;
    ptrs.reserve(_ReqFeat12.size());
    for ( const std::string & s : _ReqFeat12 )
      ptrs.push_back(s.c_str());

    VkPhysicalDeviceVulkan12Features req12 = sl::getVkPhysicalDeviceVulkan12Features(
      static_cast<uint32_t>(ptrs.size()), ptrs.data());
    sl::getMergedSupportedVkPhysicalDeviceVulkanFeatures(
      reinterpret_cast<VkBaseOutStructure *>(&ioEnable12),
      reinterpret_cast<const VkBaseOutStructure *>(&req12),
      reinterpret_cast<const VkBaseOutStructure *>(&iSupported12));
  }

  if ( !_ReqFeat13.empty() )
  {
    std::vector<const char *> ptrs;
    ptrs.reserve(_ReqFeat13.size());
    for ( const std::string & s : _ReqFeat13 )
      ptrs.push_back(s.c_str());

    VkPhysicalDeviceVulkan13Features req13 = sl::getVkPhysicalDeviceVulkan13Features(
      static_cast<uint32_t>(ptrs.size()), ptrs.data());
    sl::getMergedSupportedVkPhysicalDeviceVulkanFeatures(
      reinterpret_cast<VkBaseOutStructure *>(&ioEnable13),
      reinterpret_cast<const VkBaseOutStructure *>(&req13),
      reinterpret_cast<const VkBaseOutStructure *>(&iSupported13));
  }
#else
  (void)ioEnable12;
  (void)iSupported12;
  (void)ioEnable13;
  (void)iSupported13;
#endif
}

bool StreamlineContext::BindVulkanDevice(
  VkInstance       iInstance,
  VkPhysicalDevice iPhysicalDevice,
  VkDevice         iDevice,
  uint32_t         iGraphicsQueueFamily,
  uint32_t         iGraphicsQueueIndex,
  bool &           oHasDlssSr,
  bool &           oHasDlssRr,
  std::string *    oError )
{
  oHasDlssSr = false;
  oHasDlssRr = false;

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( !_Initialized || !_Module )
    return false;

  HMODULE mod = static_cast<HMODULE>(_Module);
  auto fnSetVkInfo = reinterpret_cast<PFun_slSetVulkanInfo *>(GetProcAddress(mod, "slSetVulkanInfo"));
  auto fnIsSupp    = reinterpret_cast<PFun_slIsFeatureSupported *>(GetProcAddress(mod, "slIsFeatureSupported"));
  if ( !fnSetVkInfo || !fnIsSupp )
  {
    if ( oError )
      *oError = "StreamlineContext: missing slSetVulkanInfo / slIsFeatureSupported exports.";
    return false;
  }

  sl::VulkanInfo vkInfo{};
  vkInfo.device              = iDevice;
  vkInfo.instance            = iInstance;
  vkInfo.physicalDevice      = iPhysicalDevice;
  vkInfo.graphicsQueueFamily = iGraphicsQueueFamily;
  vkInfo.graphicsQueueIndex  = iGraphicsQueueIndex;
  vkInfo.computeQueueFamily  = iGraphicsQueueFamily;
  vkInfo.computeQueueIndex   = iGraphicsQueueIndex;

  const sl::Result vkRes = fnSetVkInfo(vkInfo);
  if ( vkRes != sl::Result::eOk )
  {
    if ( oError )
      *oError = "StreamlineContext: slSetVulkanInfo failed (code " + std::to_string(static_cast<int>(vkRes)) + ").";
    return false;
  }

  _DeviceBound = true;

  VkPhysicalDeviceIDProperties idProps{};
  idProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
  VkPhysicalDeviceProperties2 props2{};
  props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  props2.pNext = &idProps;
  vkGetPhysicalDeviceProperties2(iPhysicalDevice, &props2);

  sl::AdapterInfo adapter{};
  adapter.vkPhysicalDevice = static_cast<void *>(iPhysicalDevice);
  if ( idProps.deviceLUIDValid )
  {
    adapter.deviceLUID            = idProps.deviceLUID;
    adapter.deviceLUIDSizeInBytes = VK_LUID_SIZE;
  }

  const sl::Result srRes = fnIsSupp(sl::kFeatureDLSS, adapter);
  const sl::Result rrRes = fnIsSupp(sl::kFeatureDLSS_RR, adapter);
  _HasDlssSr = ( srRes == sl::Result::eOk );
  _HasDlssRr = ( rrRes == sl::Result::eOk );

  oHasDlssSr = _HasDlssSr;
  oHasDlssRr = _HasDlssRr;

  std::cout << "NVIDIA Streamline Vulkan bound: DLSS-SR=" << ( _HasDlssSr ? "YES" : "NO" )
            << " (rc=" << static_cast<int>(srRes) << "), DLSS-RR=" << ( _HasDlssRr ? "YES" : "NO" )
            << " (rc=" << static_cast<int>(rrRes) << ")" << std::endl;
  return true;
#else
  (void)iInstance;
  (void)iPhysicalDevice;
  (void)iDevice;
  (void)iGraphicsQueueFamily;
  (void)iGraphicsQueueIndex;
  (void)oError;
  return false;
#endif
}

#endif

void StreamlineContext::Shutdown()
{
#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( _Module )
  {
    HMODULE mod = static_cast<HMODULE>(_Module);
    if ( _Initialized )
    {
      auto fnShutdown = reinterpret_cast<PFun_slShutdown *>(GetProcAddress(mod, "slShutdown"));
      if ( fnShutdown )
        fnShutdown();
    }
    FreeLibrary(mod);
    _Module = nullptr;
  }
#endif
  _Initialized = false;
  _DeviceBound = false;
  _HasDlssSr   = false;
  _HasDlssRr   = false;
  _ReqFeat12.clear();
  _ReqFeat13.clear();
}

void * StreamlineContext::GetCoreSymbol( const char * iName ) const
{
#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( !_Module || !iName )
    return nullptr;
  return reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(_Module), iName));
#else
  (void)iName;
  return nullptr;
#endif
}

} // namespace RTRT::Gpu
