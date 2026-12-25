#include "RTRT/Gpu/Swapchain.h"
#include "RTRT/Gpu/CommandList.h"
#include "Gpu/Metal/MetalInternal.h"

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <dispatch/dispatch.h>

#include <algorithm>

namespace RTRT
{
namespace Gpu
{

struct Swapchain::Impl
{
  static constexpr uint32_t kFramesInFlight = 2u;

  Device *              _Device                 = nullptr;
  GLFWwindow *          _Window                 = nullptr;
  CAMetalLayer *        _MetalLayer             = nil;
  id<CAMetalDrawable>   _CurrentDrawable        = nil;
  TextureHandle         _CurrentTextureHandle   = TextureHandle::Invalid();
  dispatch_semaphore_t  _InFlightSemaphore      = nullptr;
  bool                  _FrameSemaphoreAcquired = false;

  MTLPixelFormat        _MtlFormat              = MTLPixelFormatBGRA8Unorm;
  Format                _Format                 = Format::BGRA8Unorm;
  uint32_t              _Width                  = 0u;
  uint32_t              _Height                 = 0u;
  bool                  _Vsync                  = true;

  void ReleaseCurrentDrawable()
  {
    if ( _CurrentTextureHandle.IsValid() && _Device && _Device->IsInitialized() )
    {
      _Device->GetImpl()->UnregisterExternalTexture(_CurrentTextureHandle);
      _CurrentTextureHandle = TextureHandle::Invalid();
    }
    if ( _CurrentDrawable != nil )
    {
      [_CurrentDrawable release];
      _CurrentDrawable = nil;
    }
  }
};

// ----------------------------------------------------------------------------
// Swapchain Public Interface (Metal / CAMetalLayer)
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
  if ( !iDevice.IsInitialized() || !iGlfwWindow )
  {
    if ( oError )
      *oError = "Swapchain::Initialize failed: invalid Device or GLFWwindow.";
    return false;
  }

  Shutdown();
  _Impl->_Device = &iDevice;
  _Impl->_Window = static_cast<GLFWwindow *>(iGlfwWindow);
  _Impl->_Vsync  = iVsync;
  _Impl->_Width  = std::max(1u, iWidth);
  _Impl->_Height = std::max(1u, iHeight);

  @autoreleasepool
  {
    NSWindow * nsWindow = glfwGetCocoaWindow(_Impl->_Window);
    if ( !nsWindow || !nsWindow.contentView )
    {
      if ( oError )
        *oError = "Swapchain::Initialize failed: glfwGetCocoaWindow returned null.";
      Shutdown();
      return false;
    }

    Device::Impl * dev = iDevice.GetImpl();
    id<MTLDevice> mtlDevice = reinterpret_cast<id<MTLDevice>>(dev->_Device);

    CAMetalLayer * layer = [CAMetalLayer layer];
    layer.device               = mtlDevice;
    layer.pixelFormat          = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly      = YES;
    layer.maximumDrawableCount = 3;
    layer.displaySyncEnabled   = iVsync ? YES : NO;
    layer.contentsScale        = nsWindow.backingScaleFactor;
    layer.drawableSize         = CGSizeMake(_Impl->_Width, _Impl->_Height);

    // Assign layer BEFORE wantsLayer = YES so AppKit creates a layer-hosting view
    // and does not override CAMetalLayer properties (e.g. displaySyncEnabled / contentsScale).
    nsWindow.contentView.layer      = layer;
    nsWindow.contentView.wantsLayer = YES;

    _Impl->_MetalLayer        = [layer retain];
    _Impl->_MtlFormat         = MTLPixelFormatBGRA8Unorm;
    _Impl->_Format            = Format::BGRA8Unorm;
    _Impl->_InFlightSemaphore = dispatch_semaphore_create(Impl::kFramesInFlight);
    _Impl->_FrameSemaphoreAcquired = false;
  }

  return true;
}

bool Swapchain::Resize( uint32_t iWidth, uint32_t iHeight, std::string * oError )
{
  (void)oError;
  if ( !_Impl || !_Impl->_Device || ( _Impl->_MetalLayer == nil ) )
    return false;
  if ( ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  _Impl->_Device->WaitIdle();
  _Impl->ReleaseCurrentDrawable();
  if ( _Impl->_FrameSemaphoreAcquired && _Impl->_InFlightSemaphore )
  {
    dispatch_semaphore_signal(_Impl->_InFlightSemaphore);
    _Impl->_FrameSemaphoreAcquired = false;
  }

  _Impl->_Width  = iWidth;
  _Impl->_Height = iHeight;
  @autoreleasepool
  {
    NSWindow * nsWindow = glfwGetCocoaWindow(_Impl->_Window);
    if ( nsWindow )
      _Impl->_MetalLayer.contentsScale = nsWindow.backingScaleFactor;
    _Impl->_MetalLayer.displaySyncEnabled = _Impl->_Vsync ? YES : NO;
    _Impl->_MetalLayer.drawableSize = CGSizeMake(_Impl->_Width, _Impl->_Height);
  }
  return true;
}

void Swapchain::SetVSync( bool iVsync )
{
  if ( !_Impl )
    return;
  _Impl->_Vsync = iVsync;
  if ( _Impl->_MetalLayer != nil )
    _Impl->_MetalLayer.displaySyncEnabled = iVsync ? YES : NO;
}

bool Swapchain::IsVSyncEnabled() const
{
  return _Impl ? _Impl->_Vsync : false;
}

void Swapchain::Shutdown()
{
  if ( !_Impl )
    return;

  if ( _Impl->_Device && _Impl->_Device->IsInitialized() )
    _Impl->_Device->WaitIdle();

  _Impl->ReleaseCurrentDrawable();

  if ( _Impl->_FrameSemaphoreAcquired && _Impl->_InFlightSemaphore )
  {
    dispatch_semaphore_signal(_Impl->_InFlightSemaphore);
    _Impl->_FrameSemaphoreAcquired = false;
  }

  if ( _Impl->_InFlightSemaphore )
  {
    dispatch_release(_Impl->_InFlightSemaphore);
    _Impl->_InFlightSemaphore = nullptr;
  }

  if ( _Impl->_MetalLayer != nil )
  {
    [_Impl->_MetalLayer release];
    _Impl->_MetalLayer = nil;
  }

  _Impl->_Device = nullptr;
  _Impl->_Window = nullptr;
  _Impl->_Width  = 0u;
  _Impl->_Height = 0u;
}

bool Swapchain::IsValid() const
{
  return _Impl && ( _Impl->_MetalLayer != nil ) && ( _Impl->_Device != nullptr );
}

void Swapchain::WaitForCurrentFrame()
{
  // Frame-in-flight pacing is enforced via _InFlightSemaphore in AcquireNextImage.
}

bool Swapchain::AcquireNextImage( uint32_t & oImageIndex, bool * oOutNeedsResize )
{
  if ( oOutNeedsResize )
    *oOutNeedsResize = false;
  if ( !IsValid() )
    return false;

  if ( _Impl->_InFlightSemaphore && !_Impl->_FrameSemaphoreAcquired )
  {
    dispatch_semaphore_wait(_Impl->_InFlightSemaphore, DISPATCH_TIME_FOREVER);
    _Impl->_FrameSemaphoreAcquired = true;
  }

  @autoreleasepool
  {
    _Impl->ReleaseCurrentDrawable();

    id<CAMetalDrawable> drawable = [_Impl->_MetalLayer nextDrawable];
    if ( !drawable || !drawable.texture )
    {
      if ( _Impl->_FrameSemaphoreAcquired && _Impl->_InFlightSemaphore )
      {
        dispatch_semaphore_signal(_Impl->_InFlightSemaphore);
        _Impl->_FrameSemaphoreAcquired = false;
      }
      if ( oOutNeedsResize )
        *oOutNeedsResize = true;
      return false;
    }

    _Impl->_CurrentDrawable = [drawable retain];

    TextureDesc desc;
    desc._Width  = static_cast<uint32_t>(drawable.texture.width);
    desc._Height = static_cast<uint32_t>(drawable.texture.height);
    desc._Format = _Impl->_Format;
    desc._Usage  = TextureUsage::ColorAttachment;

    _Impl->_CurrentTextureHandle = _Impl->_Device->GetImpl()->RegisterExternalTexture(
      reinterpret_cast<MTL::Texture *>(drawable.texture),
      desc);

    oImageIndex = 0u;
  }

  return _Impl->_CurrentTextureHandle.IsValid();
}

bool Swapchain::SubmitAndPresent( uint32_t iImageIndex, const std::function<void(CommandList &)> & iRecordFn, bool * oOutNeedsResize )
{
  (void)iImageIndex;
  if ( oOutNeedsResize )
    *oOutNeedsResize = false;
  if ( !IsValid() || !iRecordFn || ( _Impl->_CurrentDrawable == nil ) )
    return false;

  Device::Impl * dev = _Impl->_Device->GetImpl();
  if ( !dev || !dev->_CommandQueue )
    return false;

  bool ok = false;
  @autoreleasepool
  {
    MTL::CommandBuffer * cmdBuf = dev->_CommandQueue->commandBuffer();
    if ( cmdBuf )
    {
      MetalCommandContext ctx;
      ctx._CmdBuf = cmdBuf;

      CommandList cmd(_Impl->_Device, &ctx);
      iRecordFn(cmd);
      ctx.EndActiveEncoder();

      id<MTLCommandBuffer> objcCmdBuf = reinterpret_cast<id<MTLCommandBuffer>>(cmdBuf);
      [objcCmdBuf presentDrawable:_Impl->_CurrentDrawable];

      if ( _Impl->_InFlightSemaphore && _Impl->_FrameSemaphoreAcquired )
      {
        dispatch_semaphore_t sem = _Impl->_InFlightSemaphore;
        dispatch_retain(sem);
        [objcCmdBuf addCompletedHandler:^(id<MTLCommandBuffer> /*buffer*/) {
          dispatch_semaphore_signal(sem);
          dispatch_release(sem);
        }];
        _Impl->_FrameSemaphoreAcquired = false;
      }

      cmdBuf->commit();
      ok = true;
    }

    _Impl->ReleaseCurrentDrawable();
  }

  if ( !ok && _Impl->_FrameSemaphoreAcquired && _Impl->_InFlightSemaphore )
  {
    dispatch_semaphore_signal(_Impl->_InFlightSemaphore);
    _Impl->_FrameSemaphoreAcquired = false;
  }

  return ok;
}

bool Swapchain::Present( uint32_t iImageIndex )
{
  (void)iImageIndex;
  return IsValid();
}

uint32_t Swapchain::GetWidth() const { return _Impl ? _Impl->_Width : 0u; }
uint32_t Swapchain::GetHeight() const { return _Impl ? _Impl->_Height : 0u; }
Format Swapchain::GetFormat() const { return _Impl ? _Impl->_Format : Format::Undefined; }
uint32_t Swapchain::GetNativeVkFormat() const { return 0u; }
uint32_t Swapchain::GetNativePixelFormat() const { return _Impl ? static_cast<uint32_t>(_Impl->_MtlFormat) : 0u; }
uint32_t Swapchain::GetImageCount() const { return Impl::kFramesInFlight; }

TextureHandle Swapchain::GetImageTexture( uint32_t iImageIndex ) const
{
  (void)iImageIndex;
  return _Impl ? _Impl->_CurrentTextureHandle : TextureHandle::Invalid();
}

} // namespace Gpu
} // namespace RTRT

#endif // RTRT_HAS_METAL
