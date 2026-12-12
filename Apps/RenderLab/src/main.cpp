#include "Test5.h"
#include "PathUtils.h"

#include <RTRT/Framework/App/AppHost.h>

#include <iostream>
#include <string>

namespace
{

class RenderLabApplication final : public RTRT::Framework::IApplication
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
  std::cout << "Usage: " << exeName << " [--help|-h]" << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
  RTRT::PathUtils::Initialize(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);

  if ( ( iArgc == 2 ) && iArgv && iArgv[1] )
  {
    const std::string arg = iArgv[1];
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(iArgv[0]);
      return 0;
    }
  }

  RTRT::Framework::AppHostConfig config;
  config._Title  = "RTRT - RenderLab";
  config._Width  = 1280;
  config._Height = 720;
  config._VSync  = true;

  RTRT::Framework::AppHost host(config);
  RenderLabApplication app;
  return host.Run(app);
}
