#include "RTRT/Gpu/Swapchain.h"
#include "RTRT/Gpu/CommandList.h"
#include "Gpu/Vulkan/VulkanInternal.h"

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

#include <algorithm>
#include <vector>

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN

struct Swapchain::Impl
{
  static constexpr uint32_t kFramesInFlight = 2u;

  Device *                   _Device           = nullptr;
  GLFWwindow *               _Window           = nullptr;
  VkSurfaceKHR               _Surface          = VK_NULL_HANDLE;
  VkSwapchainKHR             _Swapchain        = VK_NULL_HANDLE;
  VkFormat                   _VkFormat         = VK_FORMAT_B8G8R8A8_UNORM;
  Format                     _Format           = Format::BGRA8Unorm;
  uint32_t                   _Width            = 0;
  uint32_t                   _Height           = 0;
  bool                       _Vsync            = true;
  std::vector<VkImage>       _Images;
  std::vector<VkImageView>   _ImageViews;
  std::vector<TextureHandle> _TextureHandles;
  std::vector<VkSemaphore>   _RenderFinishedPerImage;

  VkSemaphore                _ImageAvailable[kFramesInFlight]  = {};
  VkCommandPool              _FrameCmdPools[kFramesInFlight]   = {};
  VkCommandBuffer            _FrameCmdBuffers[kFramesInFlight] = {};
  VkFence                    _FrameFences[kFramesInFlight]     = {};
  uint32_t                   _FrameSlot                        = 0u;

  void DestroySwapchainObjects();
  bool CreateSwapchainObjects( uint32_t iWidth, uint32_t iHeight, std::string * oError );
};

void Swapchain::Impl::DestroySwapchainObjects()
{
  if ( !_Device || !_Device->IsInitialized() )
    return;

  Device::Impl * dev = _Device->GetImpl();

  for ( VkSemaphore sem : _RenderFinishedPerImage )
  {
    if ( sem != VK_NULL_HANDLE )
      vkDestroySemaphore(dev->_Device, sem, nullptr);
  }
  _RenderFinishedPerImage.clear();

  for ( TextureHandle h : _TextureHandles )
    dev->UnregisterExternalTexture(h);
  _TextureHandles.clear();

  for ( VkImageView v : _ImageViews )
  {
    if ( v != VK_NULL_HANDLE )
      vkDestroyImageView(dev->_Device, v, nullptr);
  }
  _ImageViews.clear();
  _Images.clear();

  if ( _Swapchain != VK_NULL_HANDLE )
  {
    vkDestroySwapchainKHR(dev->_Device, _Swapchain, nullptr);
    _Swapchain = VK_NULL_HANDLE;
  }
}

bool Swapchain::Impl::CreateSwapchainObjects( uint32_t iWidth, uint32_t iHeight, std::string * oError )
{
  Device::Impl * dev = _Device->GetImpl();

  VkSurfaceCapabilitiesKHR caps = {};
  if ( vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dev->_PhysicalDevice, _Surface, &caps) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Swapchain: vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed.";
    return false;
  }

  uint32_t fmtCount = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(dev->_PhysicalDevice, _Surface, &fmtCount, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(fmtCount);
  if ( fmtCount > 0 )
    vkGetPhysicalDeviceSurfaceFormatsKHR(dev->_PhysicalDevice, _Surface, &fmtCount, formats.data());

  VkSurfaceFormatKHR chosenFmt = { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
  if ( !formats.empty() )
  {
    chosenFmt = formats[0];
    for ( const VkSurfaceFormatKHR & f : formats )
    {
      if ( ( f.format == VK_FORMAT_B8G8R8A8_UNORM ) && ( f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ) )
      {
        chosenFmt = f;
        break;
      }
    }
  }

  uint32_t pmCount = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(dev->_PhysicalDevice, _Surface, &pmCount, nullptr);
  std::vector<VkPresentModeKHR> modes(pmCount);
  if ( pmCount > 0 )
    vkGetPhysicalDeviceSurfacePresentModesKHR(dev->_PhysicalDevice, _Surface, &pmCount, modes.data());

  VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
  if ( !_Vsync )
  {
    for ( VkPresentModeKHR m : modes )
    {
      if ( m == VK_PRESENT_MODE_MAILBOX_KHR )
      {
        presentMode = m;
        break;
      }
      if ( m == VK_PRESENT_MODE_IMMEDIATE_KHR )
        presentMode = m;
    }
  }

  VkExtent2D extent = { iWidth, iHeight };
  if ( caps.currentExtent.width != UINT32_MAX )
  {
    extent = caps.currentExtent;
  }
  else
  {
    extent.width  = std::clamp(iWidth, caps.minImageExtent.width, caps.maxImageExtent.width);
    extent.height = std::clamp(iHeight, caps.minImageExtent.height, caps.maxImageExtent.height);
  }

  if ( ( extent.width == 0 ) || ( extent.height == 0 ) )
    return false;

  uint32_t imageCount = std::max(2u, caps.minImageCount + 1u);
  if ( ( caps.maxImageCount > 0 ) && ( imageCount > caps.maxImageCount ) )
    imageCount = caps.maxImageCount;

  VkSwapchainCreateInfoKHR scCI = {};
  scCI.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  scCI.surface = _Surface;
  scCI.minImageCount = imageCount;
  scCI.imageFormat = chosenFmt.format;
  scCI.imageColorSpace = chosenFmt.colorSpace;
  scCI.imageExtent = extent;
  scCI.imageArrayLayers = 1;
  scCI.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  scCI.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  scCI.preTransform = caps.currentTransform;
  scCI.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  scCI.presentMode = presentMode;
  scCI.clipped = VK_TRUE;

  if ( vkCreateSwapchainKHR(dev->_Device, &scCI, nullptr, &_Swapchain) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Swapchain: vkCreateSwapchainKHR failed.";
    return false;
  }

  _VkFormat = chosenFmt.format;
  _Format = FromVkFormat(chosenFmt.format);
  _Width = extent.width;
  _Height = extent.height;

  uint32_t actualCount = 0;
  vkGetSwapchainImagesKHR(dev->_Device, _Swapchain, &actualCount, nullptr);
  _Images.resize(actualCount);
  vkGetSwapchainImagesKHR(dev->_Device, _Swapchain, &actualCount, _Images.data());

  _ImageViews.resize(actualCount, VK_NULL_HANDLE);
  _TextureHandles.resize(actualCount, TextureHandle::Invalid());

  TextureDesc texDesc;
  texDesc._Width = _Width;
  texDesc._Height = _Height;
  texDesc._Format = _Format;
  texDesc._Usage = TextureUsage::ColorAttachment | TextureUsage::TransferDst;

  for ( uint32_t i = 0; i < actualCount; ++i )
  {
    VkImageViewCreateInfo viewCI = {};
    viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCI.image = _Images[i];
    viewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCI.format = _VkFormat;
    viewCI.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewCI.subresourceRange.baseMipLevel = 0;
    viewCI.subresourceRange.levelCount = 1;
    viewCI.subresourceRange.baseArrayLayer = 0;
    viewCI.subresourceRange.layerCount = 1;

    if ( vkCreateImageView(dev->_Device, &viewCI, nullptr, &_ImageViews[i]) != VK_SUCCESS )
    {
      DestroySwapchainObjects();
      if ( oError )
        *oError = "Swapchain: vkCreateImageView failed.";
      return false;
    }

    _TextureHandles[i] = dev->RegisterExternalTexture(_Images[i], _ImageViews[i], texDesc);
  }

  _RenderFinishedPerImage.resize(actualCount, VK_NULL_HANDLE);
  VkSemaphoreCreateInfo semCI = {};
  semCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  for ( uint32_t i = 0; i < actualCount; ++i )
  {
    if ( vkCreateSemaphore(dev->_Device, &semCI, nullptr, &_RenderFinishedPerImage[i]) != VK_SUCCESS )
    {
      DestroySwapchainObjects();
      if ( oError ) *oError = "Swapchain: vkCreateSemaphore (_RenderFinishedPerImage) failed.";
      return false;
    }
  }

  return true;
}

#else

struct Swapchain::Impl
{
  uint32_t _Width  = 0;
  uint32_t _Height = 0;
  Format   _Format = Format::Undefined;
};

#endif

// ----------------------------------------------------------------------------
// Swapchain Public Interface
// ----------------------------------------------------------------------------

Swapchain::Swapchain()
  : _Impl(std::make_unique<Impl>())
{
}

Swapchain::~Swapchain()
{
  Shutdown();
}

Swapchain::Swapchain( Swapchain && iOther ) noexcept = default;
Swapchain & Swapchain::operator=( Swapchain && iOther ) noexcept = default;

bool Swapchain::Initialize(
  Device &      iDevice,
  void *        iGlfwWindow,
  uint32_t      iWidth,
  uint32_t      iHeight,
  bool          iVsync,
  std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !iDevice.IsInitialized() || !iGlfwWindow )
  {
    if ( oError )
      *oError = "Swapchain::Initialize failed: invalid Device or GLFWwindow.";
    return false;
  }

  Shutdown();
  _Impl->_Device = &iDevice;
  _Impl->_Window = static_cast<GLFWwindow *>(iGlfwWindow);
  _Impl->_Vsync = iVsync;

  Device::Impl * dev = iDevice.GetImpl();
  if ( glfwCreateWindowSurface(dev->_Instance, _Impl->_Window, nullptr, &_Impl->_Surface) != VK_SUCCESS )
  {
    if ( oError )
      *oError = "Swapchain::Initialize failed: glfwCreateWindowSurface failed.";
    Shutdown();
    return false;
  }

  VkSemaphoreCreateInfo semCI = {};
  semCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

  VkCommandPoolCreateInfo poolCI = {};
  poolCI.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  poolCI.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  poolCI.queueFamilyIndex = dev->_GraphicsQueueFamily;

  VkFenceCreateInfo fenceCI = {};
  fenceCI.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  fenceCI.flags = VK_FENCE_CREATE_SIGNALED_BIT;

  for ( uint32_t f = 0; f < Impl::kFramesInFlight; ++f )
  {
    vkCreateSemaphore(dev->_Device, &semCI, nullptr, &_Impl->_ImageAvailable[f]);
    if ( vkCreateCommandPool(dev->_Device, &poolCI, nullptr, &_Impl->_FrameCmdPools[f]) != VK_SUCCESS )
    {
      if ( oError ) *oError = "Swapchain::Initialize failed: vkCreateCommandPool failed.";
      Shutdown();
      return false;
    }

    VkCommandBufferAllocateInfo cmdAlloc = {};
    cmdAlloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAlloc.commandPool = _Impl->_FrameCmdPools[f];
    cmdAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1;
    vkAllocateCommandBuffers(dev->_Device, &cmdAlloc, &_Impl->_FrameCmdBuffers[f]);
    vkCreateFence(dev->_Device, &fenceCI, nullptr, &_Impl->_FrameFences[f]);
  }
  _Impl->_FrameSlot = 0u;

  if ( !_Impl->CreateSwapchainObjects(iWidth, iHeight, oError) )
  {
    Shutdown();
    return false;
  }

  return true;
#else
  (void)iDevice; (void)iGlfwWindow; (void)iWidth; (void)iHeight; (void)iVsync;
  if ( oError )
    *oError = "Swapchain::Initialize failed: RTRT built without Vulkan.";
  return false;
#endif
}

bool Swapchain::Resize( uint32_t iWidth, uint32_t iHeight, std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !_Impl || !_Impl->_Device || ( _Impl->_Surface == VK_NULL_HANDLE ) )
    return false;

  _Impl->_Device->WaitIdle();
  _Impl->DestroySwapchainObjects();
  return _Impl->CreateSwapchainObjects(iWidth, iHeight, oError);
#else
  (void)iWidth; (void)iHeight; (void)oError;
  return false;
#endif
}

void Swapchain::SetVSync( bool iVsync )
{
  if ( !_Impl || ( _Impl->_Vsync == iVsync ) )
    return;
  _Impl->_Vsync = iVsync;
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( _Impl->_Device && ( _Impl->_Surface != VK_NULL_HANDLE ) && ( _Impl->_Width > 0u ) && ( _Impl->_Height > 0u ) )
    Resize(_Impl->_Width, _Impl->_Height);
#endif
}

bool Swapchain::IsVSyncEnabled() const
{
  return _Impl ? _Impl->_Vsync : false;
}

void Swapchain::Shutdown()
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !_Impl || !_Impl->_Device )
    return;

  if ( _Impl->_Device->IsInitialized() )
  {
    _Impl->_Device->WaitIdle();
    _Impl->DestroySwapchainObjects();

    Device::Impl * dev = _Impl->_Device->GetImpl();
    for ( uint32_t f = 0; f < Impl::kFramesInFlight; ++f )
    {
      if ( _Impl->_FrameFences[f] != VK_NULL_HANDLE )
      {
        vkDestroyFence(dev->_Device, _Impl->_FrameFences[f], nullptr);
        _Impl->_FrameFences[f] = VK_NULL_HANDLE;
      }
      if ( _Impl->_FrameCmdPools[f] != VK_NULL_HANDLE )
      {
        vkDestroyCommandPool(dev->_Device, _Impl->_FrameCmdPools[f], nullptr);
        _Impl->_FrameCmdPools[f]   = VK_NULL_HANDLE;
        _Impl->_FrameCmdBuffers[f] = VK_NULL_HANDLE;
      }
      if ( _Impl->_ImageAvailable[f] != VK_NULL_HANDLE )
      {
        vkDestroySemaphore(dev->_Device, _Impl->_ImageAvailable[f], nullptr);
        _Impl->_ImageAvailable[f] = VK_NULL_HANDLE;
      }
    }
    if ( _Impl->_Surface != VK_NULL_HANDLE )
    {
      vkDestroySurfaceKHR(dev->_Instance, _Impl->_Surface, nullptr);
      _Impl->_Surface = VK_NULL_HANDLE;
    }
  }
  _Impl->_Device = nullptr;
  _Impl->_Window = nullptr;
#endif
}

bool Swapchain::IsValid() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Impl && ( _Impl->_Swapchain != VK_NULL_HANDLE );
#else
  return false;
#endif
}

void Swapchain::WaitForCurrentFrame()
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return;
  Device::Impl * dev = _Impl->_Device->GetImpl();
  VkFence fence = _Impl->_FrameFences[_Impl->_FrameSlot];
  if ( fence != VK_NULL_HANDLE )
    vkWaitForFences(dev->_Device, 1, &fence, VK_TRUE, 5000000000ULL);
#endif
}

bool Swapchain::AcquireNextImage( uint32_t & oImageIndex, bool * oOutNeedsResize )
{
  if ( oOutNeedsResize )
    *oOutNeedsResize = false;
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return false;
  Device::Impl * dev = _Impl->_Device->GetImpl();
  VkFence fence = _Impl->_FrameFences[_Impl->_FrameSlot];
  if ( fence != VK_NULL_HANDLE )
    vkWaitForFences(dev->_Device, 1, &fence, VK_TRUE, 5000000000ULL);

  const VkResult res = vkAcquireNextImageKHR(
    dev->_Device,
    _Impl->_Swapchain,
    1000000000ULL,
    _Impl->_ImageAvailable[_Impl->_FrameSlot],
    VK_NULL_HANDLE,
    &oImageIndex);

  if ( res == VK_ERROR_OUT_OF_DATE_KHR )
  {
    if ( oOutNeedsResize )
      *oOutNeedsResize = true;
    return false;
  }
  return ( res == VK_SUCCESS ) || ( res == VK_SUBOPTIMAL_KHR );
#else
  (void)oImageIndex;
  return false;
#endif
}

bool Swapchain::SubmitAndPresent( uint32_t iImageIndex, const std::function<void(CommandList &)> & iRecordFn, bool * oOutNeedsResize )
{
  if ( oOutNeedsResize )
    *oOutNeedsResize = false;
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  const uint32_t slot = _Impl ? _Impl->_FrameSlot : 0u;
  if ( !IsValid() || !iRecordFn || ( _Impl->_FrameCmdBuffers[slot] == VK_NULL_HANDLE ) || ( iImageIndex >= _Impl->_RenderFinishedPerImage.size() ) )
    return false;

  Device::Impl * dev = _Impl->_Device->GetImpl();
  VkFence fence      = _Impl->_FrameFences[slot];
  VkCommandBuffer cb = _Impl->_FrameCmdBuffers[slot];
  VkSemaphore waitSemHandle   = _Impl->_ImageAvailable[slot];
  VkSemaphore signalSemHandle = _Impl->_RenderFinishedPerImage[iImageIndex];

  vkResetFences(dev->_Device, 1, &fence);
  vkResetCommandPool(dev->_Device, _Impl->_FrameCmdPools[slot], 0);

  VkCommandBufferBeginInfo beginInfo = {};
  beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if ( vkBeginCommandBuffer(cb, &beginInfo) != VK_SUCCESS )
    return false;

  CommandList cmd(_Impl->_Device, cb);
  iRecordFn(cmd);

  if ( vkEndCommandBuffer(cb) != VK_SUCCESS )
    return false;

  VkSemaphoreSubmitInfo waitSem = {};
  waitSem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  waitSem.semaphore = waitSemHandle;
  waitSem.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;

  VkSemaphoreSubmitInfo signalSem = {};
  signalSem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signalSem.semaphore = signalSemHandle;
  signalSem.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

  VkCommandBufferSubmitInfo cmdSubmit = {};
  cmdSubmit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  cmdSubmit.commandBuffer = cb;

  VkSubmitInfo2 submitInfo = {};
  submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submitInfo.waitSemaphoreInfoCount = 1;
  submitInfo.pWaitSemaphoreInfos = &waitSem;
  submitInfo.commandBufferInfoCount = 1;
  submitInfo.pCommandBufferInfos = &cmdSubmit;
  submitInfo.signalSemaphoreInfoCount = 1;
  submitInfo.pSignalSemaphoreInfos = &signalSem;

  if ( vkQueueSubmit2(dev->_GraphicsQueue, 1, &submitInfo, fence) != VK_SUCCESS )
    return false;

  _Impl->_FrameSlot = ( slot + 1u ) % Impl::kFramesInFlight;

  VkPresentInfoKHR presentInfo = {};
  presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores = &signalSemHandle;
  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &_Impl->_Swapchain;
  presentInfo.pImageIndices = &iImageIndex;
  const VkResult res = vkQueuePresentKHR(dev->_GraphicsQueue, &presentInfo);
  if ( ( res == VK_ERROR_OUT_OF_DATE_KHR ) || ( res == VK_SUBOPTIMAL_KHR ) )
  {
    if ( oOutNeedsResize )
      *oOutNeedsResize = true;
  }
  return ( res == VK_SUCCESS ) || ( res == VK_SUBOPTIMAL_KHR );
#else
  (void)iImageIndex; (void)iRecordFn;
  return false;
#endif
}

bool Swapchain::Present( uint32_t iImageIndex )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !IsValid() )
    return false;
  Device::Impl * dev = _Impl->_Device->GetImpl();
  VkPresentInfoKHR presentInfo = {};
  presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &_Impl->_Swapchain;
  presentInfo.pImageIndices = &iImageIndex;
  const VkResult res = vkQueuePresentKHR(dev->_GraphicsQueue, &presentInfo);
  return ( res == VK_SUCCESS ) || ( res == VK_SUBOPTIMAL_KHR );
#else
  (void)iImageIndex;
  return false;
#endif
}

uint32_t Swapchain::GetWidth() const { return _Impl ? _Impl->_Width : 0u; }
uint32_t Swapchain::GetHeight() const { return _Impl ? _Impl->_Height : 0u; }
Format Swapchain::GetFormat() const { return _Impl ? _Impl->_Format : Format::Undefined; }

uint32_t Swapchain::GetNativeVkFormat() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Impl ? static_cast<uint32_t>(_Impl->_VkFormat) : 0u;
#else
  return 0u;
#endif
}

uint32_t Swapchain::GetNativePixelFormat() const
{
  return GetNativeVkFormat();
}

uint32_t Swapchain::GetImageCount() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Impl ? static_cast<uint32_t>(_Impl->_Images.size()) : 0u;
#else
  return 0u;
#endif
}

TextureHandle Swapchain::GetImageTexture( uint32_t iImageIndex ) const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !_Impl || ( iImageIndex >= _Impl->_TextureHandles.size() ) )
    return TextureHandle::Invalid();
  return _Impl->_TextureHandles[iImageIndex];
#else
  (void)iImageIndex;
  return TextureHandle::Invalid();
#endif
}

} // namespace Gpu
} // namespace RTRT
