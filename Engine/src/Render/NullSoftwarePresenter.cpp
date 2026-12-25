#include <RTRT/Render/ISoftwarePresenter.h>

#include "stb_image_write.h"

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// NullSoftwarePresenter::RenderToFile
// ----------------------------------------------------------------------------
int NullSoftwarePresenter::RenderToFile( const std::filesystem::path & iFilePath,
                                         const RGBA8 * iPixels,
                                         int iRenderWidth,
                                         int iRenderHeight,
                                         const RenderSettings & iSettings )
{
  (void)iSettings;
  if ( !iPixels || ( iRenderWidth <= 0 ) || ( iRenderHeight <= 0 ) )
    return 1;

  stbi_flip_vertically_on_write(true);
  const int saved = stbi_write_png(iFilePath.string().c_str(), iRenderWidth, iRenderHeight, 4, iPixels, iRenderWidth * 4);
  return saved ? 0 : 1;
}

// ----------------------------------------------------------------------------
// CreateDefaultSoftwarePresenter
// ----------------------------------------------------------------------------
std::unique_ptr<ISoftwarePresenter> CreateDefaultSoftwarePresenter()
{
  return std::make_unique<NullSoftwarePresenter>();
}

} // namespace RTRT::Render
