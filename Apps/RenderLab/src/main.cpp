#include "VulkanRenderLabApp.h"
#include "PathUtils.h"

#include <RTRT/Framework/App/AppHost.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>

namespace
{

void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "RenderLab";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --scene <PATH>       Load initial scene/asset file (.scene, .world.json, .gltf, .obj)" << std::endl;
  std::cout << "  --smoke-frames <N>   Exit automatically after presenting N Vulkan frames (headless/CI)" << std::endl;
  std::cout << "  --help, -h           Show this help message" << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
  RTRT::PathUtils::Initialize(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);

  uint32_t smokeFrames = 0u;
  std::string initialScene;

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);
      return 0;
    }
    else if ( arg == "--vulkan" )
    {
      // Kept as a no-op alias for backward compatibility (Vulkan 1.3 is the only backend).
    }
    else if ( ( arg == "--scene" ) && ( ( i + 1 ) < iArgc ) )
    {
      initialScene = iArgv[++i];
    }
    else if ( ( arg == "--smoke-frames" ) && ( ( i + 1 ) < iArgc ) )
    {
      smokeFrames = static_cast<uint32_t>(std::max(0, std::atoi(iArgv[++i])));
    }
    else
    {
      PrintUsage(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);
      return 1;
    }
  }

  RTRT::Framework::AppHostConfig config;
  config._Title       = "RTRT - RenderLab (Vulkan 1.3)";
  config._Width       = 1280;
  config._Height      = 720;
  config._VSync       = false;
  config._Visible     = ( smokeFrames == 0u );
  config._GraphicsApi = RTRT::Framework::GraphicsApi::Vulkan13;

  RTRT::Framework::AppHost host(config);
  RTRT::VulkanRenderLabApp vkApp;
  vkApp.SetInitialScenePath(initialScene);
  vkApp.SetSmokeFrameLimit(smokeFrames);
  return host.Run(vkApp);
}
