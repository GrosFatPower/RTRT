#include "PathUtils.h"
#include "TetrisGameApp.h"
#include "TetrisUnitTests.h"

#include <RTRT/Framework/App/AppHost.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <iostream>
#include <string>

namespace
{

class TetrisHostApplication final : public RTRT::Framework::IApplication
{
public:
  bool        _StartInGame    = false;
  std::string _ScreenshotPath;

  bool RunCustomLoop( RTRT::Framework::AppContext & ioContext, int & oExitCode ) override
  {
    Tetris::TetrisGameApp app(ioContext._Window, ioContext._Width, ioContext._Height);
    if ( _StartInGame )
      app.SetStartInGame(true);
    oExitCode = app.Run(_ScreenshotPath, _ScreenshotPath.empty() ? -1 : 10);
    return true;
  }
};

void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "TetrisGame";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --unit-tests       Run headless Tetris Guideline unit tests" << std::endl;
  std::cout << "  --start-in-game    Skip Title Screen and launch directly into gameplay" << std::endl;
  std::cout << "  --screenshot PATH  Render frames and save screenshot to PATH" << std::endl;
  std::cout << "  --help, -h         Show this help message" << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
#if defined(_WIN32)
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD fileType = ( hOut != INVALID_HANDLE_VALUE && hOut != nullptr ) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
  if ( ( fileType != FILE_TYPE_PIPE ) && ( fileType != FILE_TYPE_DISK ) )
  {
    if ( AttachConsole(ATTACH_PARENT_PROCESS) )
    {
      FILE * dummy = nullptr;
      freopen_s(&dummy, "CONOUT$", "w", stdout);
      freopen_s(&dummy, "CONOUT$", "w", stderr);
      std::ios::sync_with_stdio();
    }
  }
#endif

  RTRT::PathUtils::Initialize(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);

  std::string screenshotPath;
  bool startInGame = false;

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(( iArgc > 0 ) ? iArgv[0] : nullptr);
      return 0;
    }
    else if ( arg == "--unit-tests" )
    {
      return Tetris::TetrisUnitTests::RunAll();
    }
    else if ( arg == "--start-in-game" )
    {
      startInGame = true;
    }
    else if ( ( arg == "--screenshot" ) && ( ( i + 1 ) < iArgc ) )
    {
      screenshotPath = iArgv[++i];
    }
    else
    {
      PrintUsage(( iArgc > 0 ) ? iArgv[0] : nullptr);
      return 1;
    }
  }

  RTRT::Framework::AppHostConfig config;
  config._Title  = "RTRT - Tetris 3D";
  config._Width  = 1280;
  config._Height = 720;
  config._VSync  = true;

  TetrisHostApplication hostApp;
  hostApp._StartInGame    = startInGame;
  hostApp._ScreenshotPath = screenshotPath;

  RTRT::Framework::AppHost host(config);
  return host.Run(hostApp);
}
