#ifndef _RTRT_Gpu_Swapchain_
#define _RTRT_Gpu_Swapchain_

#include "RTRT/Gpu/GpuTypes.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace RTRT
{
namespace Gpu
{

class Device;
class CommandList;

// ----------------------------------------------------------------------------
// Swapchain (GLFW Surface + VkSwapchainKHR, PIMPL-isolated)
// ----------------------------------------------------------------------------

class Swapchain
{
public:

  Swapchain();
  ~Swapchain();

  Swapchain( const Swapchain & ) = delete;
  Swapchain & operator=( const Swapchain & ) = delete;

  Swapchain( Swapchain && iOther ) noexcept;
  Swapchain & operator=( Swapchain && iOther ) noexcept;

  bool Initialize(
    Device &      iDevice,
    void *        iGlfwWindow,
    uint32_t      iWidth,
    uint32_t      iHeight,
    bool          iVsync = true,
    std::string * oError = nullptr );

  bool Resize( uint32_t iWidth, uint32_t iHeight, std::string * oError = nullptr );
  void SetVSync( bool iVsync );
  bool IsVSyncEnabled() const;
  void Shutdown();
  bool IsValid() const;

  void WaitForCurrentFrame();
  bool AcquireNextImage( uint32_t & oImageIndex, bool * oOutNeedsResize = nullptr );
  bool SubmitAndPresent( uint32_t iImageIndex, const std::function<void(CommandList &)> & iRecordFn, bool * oOutNeedsResize = nullptr );
  bool Present( uint32_t iImageIndex );

  uint32_t      GetWidth() const;
  uint32_t      GetHeight() const;
  Format        GetFormat() const;
  uint32_t      GetNativeVkFormat() const;
  uint32_t      GetNativePixelFormat() const;
  uint32_t      GetImageCount() const;
  TextureHandle GetImageTexture( uint32_t iImageIndex ) const;

  struct Impl;
  Impl *       GetImpl() { return _Impl.get(); }
  const Impl * GetImpl() const { return _Impl.get(); }

private:

  std::unique_ptr<Impl> _Impl;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_Swapchain_
