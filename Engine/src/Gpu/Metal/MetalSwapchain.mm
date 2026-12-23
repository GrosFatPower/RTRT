#include "RTRT/Gpu/Swapchain.h"
#include "Gpu/Metal/MetalInternal.h"

namespace RTRT
{
namespace Gpu
{

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

// Step 4 minimal stub; full CAMetalLayer + drawable pacing implemented in Step 6.

struct Swapchain::Impl
{
  uint32_t _Width  = 0u;
  uint32_t _Height = 0u;
  Format   _Format = Format::BGRA8Unorm;
};

Swapchain::Swapchain() : _Impl(std::make_unique<Impl>()) {}
Swapchain::~Swapchain() { Shutdown(); }
Swapchain::Swapchain( Swapchain && ) noexcept = default;
Swapchain & Swapchain::operator=( Swapchain && ) noexcept = default;

bool Swapchain::Initialize( Device &, void *, uint32_t, uint32_t, bool, std::string * oError )
{
  if ( oError ) *oError = "Metal Swapchain not yet implemented (Step 6).";
  return false;
}
bool Swapchain::Resize( uint32_t, uint32_t, std::string * ) { return false; }
void Swapchain::Shutdown() {}
bool Swapchain::IsValid() const { return false; }
void Swapchain::WaitForCurrentFrame() {}
bool Swapchain::AcquireNextImage( uint32_t &, bool * ) { return false; }
bool Swapchain::SubmitAndPresent( uint32_t, const std::function<void(CommandList &)> &, bool * ) { return false; }
bool Swapchain::Present( uint32_t ) { return false; }
uint32_t Swapchain::GetWidth() const { return _Impl ? _Impl->_Width : 0u; }
uint32_t Swapchain::GetHeight() const { return _Impl ? _Impl->_Height : 0u; }
Format Swapchain::GetFormat() const { return _Impl ? _Impl->_Format : Format::Undefined; }
uint32_t Swapchain::GetNativeVkFormat() const { return 0u; }
uint32_t Swapchain::GetNativePixelFormat() const { return static_cast<uint32_t>(MTL::PixelFormatBGRA8Unorm); }
uint32_t Swapchain::GetImageCount() const { return 0u; }
TextureHandle Swapchain::GetImageTexture( uint32_t ) const { return TextureHandle::Invalid(); }

#endif // RTRT_HAS_METAL

} // namespace Gpu
} // namespace RTRT
