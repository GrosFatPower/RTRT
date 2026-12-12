#ifndef _RTRT_Render_OidnDenoiser_
#define _RTRT_Render_OidnDenoiser_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// OidnDenoiser (Intel Open Image Denoise 2.5 wrapper, PIMPL-isolated)
// ----------------------------------------------------------------------------

class OidnDenoiser
{
public:

  OidnDenoiser();
  ~OidnDenoiser();

  OidnDenoiser( const OidnDenoiser & ) = delete;
  OidnDenoiser & operator=( const OidnDenoiser & ) = delete;

  static bool IsAvailable();

  bool Initialize( std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const;

  // Denoises RGBA32F HDR beauty buffer with optional RGBA32F albedo and normal AOVs.
  bool Denoise(
    uint32_t             iWidth,
    uint32_t             iHeight,
    const float *        iBeautyRgba32f,
    const float *        iAlbedoRgba32f,
    const float *        iNormalRgba32f,
    std::vector<float> & oDenoisedRgba32f,
    std::string *        oError = nullptr );

private:

  struct Impl;
  std::unique_ptr<Impl> _Impl;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_OidnDenoiser_
