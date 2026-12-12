#ifndef _RTRT_Assets_Loader_
#define _RTRT_Assets_Loader_

#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>

#include "RenderSettings.h"

#include <string>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// Loader
// Unified asset & scene loader targeting EntityWorld + Assets::Registry.
// Supports .world.json natively and bridges legacy .scene, .gltf/.glb, .obj.
// ----------------------------------------------------------------------------
class Loader
{
public:
  static bool LoadScene( const std::string & iFilename,
                         World::EntityWorld & oWorld,
                         Registry & ioAssets,
                         RenderSettings & oRenderSettings );
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_Loader_ */
