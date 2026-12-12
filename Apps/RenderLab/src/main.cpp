#include "Test5.h"
#include "VulkanRenderLabApp.h"
#include "PathUtils.h"

#include <RTRT/Framework/App/AppHost.h>

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{

class LegacyOpenGLRenderLabApp final : public RTRT::Framework::IApplication
{
public:
  bool RunCustomLoop( RTRT::Framework::AppContext & ioContext, int & oExitCode ) override
  {
    RTRT::Test5 workbench(ioContext._Window, ioContext._Width, ioContext._Height);
    oExitCode = workbench.Run();
    return true;
  }
};

void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "RenderLab";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --vulkan             Run RenderLab on the Vulkan 1.3 + Slang + Dual-RT backend" << std::endl;
  std::cout << "  --opengl             Run RenderLab on the legacy OpenGL 4.1 backend (default)" << std::endl;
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

  bool useVulkan          = false;
  uint32_t smokeFrames    = 0u;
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
      useVulkan = true;
    }
    else if ( arg == "--opengl" )
    {
      useVulkan = false;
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
  config._Title       = useVulkan ? "RTRT - RenderLab (Vulkan 1.3)" : "RTRT - RenderLab (OpenGL 4.1)";
  config._Width       = 1280;
  config._Height      = 720;
  config._VSync       = ( smokeFrames == 0u );
  config._Visible     = ( smokeFrames == 0u );
  config._GraphicsApi = useVulkan ? RTRT::Framework::GraphicsApi::Vulkan13 : RTRT::Framework::GraphicsApi::OpenGL41;

  RTRT::Framework::AppHost host(config);

  if ( useVulkan )
  {
    RTRT::VulkanRenderLabApp vkApp;
    vkApp.SetInitialScenePath(initialScene);
    vkApp.SetSmokeFrameLimit(smokeFrames);
    return host.Run(vkApp);
  }

  LegacyOpenGLRenderLabApp glApp;
  return host.Run(glApp);
}
