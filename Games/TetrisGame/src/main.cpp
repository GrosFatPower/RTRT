#include "PathUtils.h"
#include "TetrisGameApp.h"
#include "TetrisUnitTests.h"

#include <RTRT/Framework/App/AppHost.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

namespace
{

class TetrisHostApplication final : public RTRT::Framework::IApplication
{
public:
  bool        _UseVulkan      = true;
  bool        _StartInGame    = false;
  uint32_t    _SmokeFrames    = 0u;
  std::string _ScreenshotPath;

  std::unique_ptr<Tetris::TetrisGameApp> _VkApp;

  bool RunCustomLoop( RTRT::Framework::AppContext & ioContext, int & oExitCode ) override
  {
    if ( _UseVulkan )
      return false;

    Tetris::TetrisGameApp app(ioContext._Window, ioContext._Width, ioContext._Height);
    if ( _StartInGame )
      app.SetStartInGame(true);
    oExitCode = app.Run(_ScreenshotPath, _ScreenshotPath.empty() ? ( _SmokeFrames > 0u ? static_cast<int>(_SmokeFrames) : -1 ) : 10);
    return true;
  }

  int OnInit( RTRT::Framework::AppContext & ioContext ) override
  {
    _VkApp = std::make_unique<Tetris::TetrisGameApp>(ioContext._Window, ioContext._Width, ioContext._Height);
    if ( _StartInGame )
      _VkApp->SetStartInGame(true);
    _VkApp->SetCapturePath(_ScreenshotPath);
    _VkApp->SetSmokeFrameLimit(!_ScreenshotPath.empty() ? 12u : _SmokeFrames);
    return _VkApp->OnInitVulkan(ioContext);
  }

  void OnUpdate( RTRT::Framework::AppContext & ioContext, float iDeltaTime ) override
  {
    if ( _VkApp )
      _VkApp->OnUpdateVulkan(ioContext, iDeltaTime);
  }

  void OnRenderUI( RTRT::Framework::AppContext & ioContext ) override
  {
    if ( _VkApp )
      _VkApp->OnRenderUIVulkan(ioContext);
  }

  void OnRenderVulkan( RTRT::Framework::AppContext & ioContext, RTRT::Gpu::RenderGraph & ioGraph ) override
  {
    if ( _VkApp )
      _VkApp->OnRenderVulkan(ioContext, ioGraph);
  }

  void OnShutdown( RTRT::Framework::AppContext & ioContext ) override
  {
    if ( _VkApp )
    {
      _VkApp->OnShutdownVulkan(ioContext);
      _VkApp.reset();
    }
  }
};

void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "TetrisGame";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --vulkan             Run TetrisGame on the Vulkan 1.3 + Slang + Dual-RT backend (default)" << std::endl;
  std::cout << "  --opengl             Run TetrisGame on the legacy OpenGL 4.1 backend" << std::endl;
  std::cout << "  --unit-tests         Run headless Tetris Guideline unit tests" << std::endl;
  std::cout << "  --start-in-game      Skip Title Screen and launch directly into gameplay" << std::endl;
  std::cout << "  --smoke-frames <N>   Exit automatically after presenting N frames (headless/CI)" << std::endl;
  std::cout << "  --screenshot PATH    Render frames and save screenshot to PATH" << std::endl;
  std::cout << "  --help, -h           Show this help message" << std::endl;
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
  bool useVulkan   = true;
  bool startInGame = false;
  uint32_t smokeFrames = 0u;

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(( iArgc > 0 ) ? iArgv[0] : nullptr);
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
    else if ( arg == "--unit-tests" )
    {
      return Tetris::TetrisUnitTests::RunAll();
    }
    else if ( arg == "--start-in-game" )
    {
      startInGame = true;
    }
    else if ( ( arg == "--smoke-frames" ) && ( ( i + 1 ) < iArgc ) )
    {
      smokeFrames = static_cast<uint32_t>(std::max(0, std::atoi(iArgv[++i])));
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
  config._Title       = useVulkan ? "RTRT - Tetris 3D (Vulkan 1.3)" : "RTRT - Tetris 3D (OpenGL 4.1)";
  config._Width       = 1280;
  config._Height      = 720;
  config._VSync       = ( smokeFrames == 0u ) && screenshotPath.empty();
  config._Visible     = ( smokeFrames == 0u ) && screenshotPath.empty();
  config._GraphicsApi = useVulkan ? RTRT::Framework::GraphicsApi::Vulkan13 : RTRT::Framework::GraphicsApi::OpenGL41;

  TetrisHostApplication hostApp;
  hostApp._UseVulkan      = useVulkan;
  hostApp._StartInGame    = startInGame;
  hostApp._SmokeFrames    = smokeFrames;
  hostApp._ScreenshotPath = screenshotPath;

  RTRT::Framework::AppHost host(config);
  return host.Run(hostApp);
}
