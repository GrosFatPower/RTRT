#include "RendererFactory.h"

#include "SoftwareRasterizer.h"

namespace RTRT
{

// ----------------------------------------------------------------------------
// CreateRenderer
// ----------------------------------------------------------------------------
std::unique_ptr<Renderer> CreateRenderer( RendererBackend iBackend, Scene & iScene, RenderSettings & iSettings )
{
  if ( RendererBackend::SoftwareRasterizer == iBackend )
    return std::unique_ptr<Renderer>(new SoftwareRasterizer(iScene, iSettings));

  return nullptr;
}

}
