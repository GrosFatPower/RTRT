#ifndef _RTRT_Render_ISoftwarePresenter_
#define _RTRT_Render_ISoftwarePresenter_

#include "RGBA8.h"
#include "RenderSettings.h"

#include <filesystem>
#include <memory>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// ISoftwarePresenter
// Presentation boundary decoupling CPU SoftwareRasterizer from GPU APIs
// (OpenGL in Phase 2, Vulkan staging blit in Phase 3, or headless Null).
// ----------------------------------------------------------------------------
class ISoftwarePresenter
{
public:
  virtual ~ISoftwarePresenter() = default;

  virtual int  Initialize( int iRenderWidth, int iRenderHeight ) = 0;
  virtual void Shutdown() = 0;
  virtual int  Resize( int iRenderWidth, int iRenderHeight ) = 0;

  virtual int UploadColorBuffer( const RGBA8 * iPixels,
                                 int iWidth,
                                 int iHeight,
                                 bool iEnablePBO ) = 0;

  virtual int PresentToTexture( int iRenderWidth, int iRenderHeight ) = 0;
  virtual int PresentToScreen( const RenderSettings & iSettings ) = 0;
  virtual int RenderToFile( const std::filesystem::path & iFilePath,
                            const RGBA8 * iPixels,
                            int iRenderWidth,
                            int iRenderHeight,
                            const RenderSettings & iSettings ) = 0;

  virtual void UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec ) = 0;
};

// ----------------------------------------------------------------------------
// NullSoftwarePresenter
// Pure CPU headless presenter (zero OpenGL / Vulkan / GPU calls).
// ----------------------------------------------------------------------------
class NullSoftwarePresenter final : public ISoftwarePresenter
{
public:
  int  Initialize( int iRenderWidth, int iRenderHeight ) override { (void)iRenderWidth; (void)iRenderHeight; return 0; }
  void Shutdown() override {}
  int  Resize( int iRenderWidth, int iRenderHeight ) override { (void)iRenderWidth; (void)iRenderHeight; return 0; }

  int UploadColorBuffer( const RGBA8 * iPixels, int iWidth, int iHeight, bool iEnablePBO ) override
  {
    (void)iPixels; (void)iWidth; (void)iHeight; (void)iEnablePBO;
    return 0;
  }

  int PresentToTexture( int iRenderWidth, int iRenderHeight ) override { (void)iRenderWidth; (void)iRenderHeight; return 0; }
  int PresentToScreen( const RenderSettings & iSettings ) override { (void)iSettings; return 0; }
  int RenderToFile( const std::filesystem::path & iFilePath,
                    const RGBA8 * iPixels,
                    int iRenderWidth,
                    int iRenderHeight,
                    const RenderSettings & iSettings ) override;

  void UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec ) override
  {
    oCopyToRenderTargetSec = 0.0;
    oCompositeScreenSec    = 0.0;
  }
};

std::unique_ptr<ISoftwarePresenter> CreateDefaultSoftwarePresenter();

} // namespace RTRT::Render

#endif /* _RTRT_Render_ISoftwarePresenter_ */
