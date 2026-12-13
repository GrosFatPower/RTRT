#include "FpsGameApp.h"
#include "PathUtils.h"
#include "Localization.h"
#include "UserPreferences.h"
#include "MathUtil.h"
#include <RTRT/Framework/App/AppHost.h>

#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdlib>

// ----------------------------------------------------------------------------
// Global variables
// ----------------------------------------------------------------------------
static int g_ScreenWidth  = 1280;
static int g_ScreenHeight = 720;

// ----------------------------------------------------------------------------
// PrintUsage
// ----------------------------------------------------------------------------
static void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "FpsGame";

  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --vulkan             Run FpsGame on the Vulkan 1.3 + Slang + Dual-RT backend (default)" << std::endl;
  std::cout << "  --opengl             Run FpsGame on the legacy OpenGL 4.1 backend" << std::endl;
  std::cout << "  --start-in-game      Skip Title Screen and deploy directly into gameplay" << std::endl;
  std::cout << "  --smoke-frames <N>   Exit automatically after presenting N frames (headless/CI)" << std::endl;
  std::cout << "  --smoke-photo-mode   Verify zero-reload Vulkan Photo Mode + OIDN 2.5 during smoke run" << std::endl;
  std::cout << "  --unit-tests" << std::endl;
  std::cout << "  --benchmark-software-control" << std::endl;
  std::cout << "  --benchmark-software LABEL [scalar|simd] TILE_SIZE [OPTIMIZATION] [fixed|ground|sky]" << std::endl;
  std::cout << "Examples:" << std::endl;
  std::cout << "  " << exeName << std::endl;
  std::cout << "  " << exeName << " --benchmark-software-control" << std::endl;
  std::cout << "  " << exeName << " --benchmark-software v2-test simd 64 direct-color fixed" << std::endl;
}

// ----------------------------------------------------------------------------
// FpsHostApplication
// ----------------------------------------------------------------------------
class FpsHostApplication final : public RTRT::Framework::IApplication
{
public:
  bool         _UseVulkan      = true;
  bool         _StartInGame    = false;
  bool         _SmokePhotoMode = false;
  uint32_t     _SmokeFrames    = 0u;
  bool         _AutoBench      = false;
  std::string  _BenchLabel;
  bool         _BenchSIMD      = false;
  unsigned int _BenchTile      = 64u;
  std::string  _BenchOpt       = "none";
  std::string  _BenchPose      = "fixed";

  std::unique_ptr<FPS::FpsGameApp> _VkApp;

  bool RunCustomLoop( RTRT::Framework::AppContext & ioContext, int & oExitCode ) override
  {
    if ( _UseVulkan )
      return false;

    FPS::FpsGameApp app(ioContext._Window, ioContext._Width, ioContext._Height);
    if ( _StartInGame )
      app.SetStartInGame(true);
    if ( _AutoBench )
      app.EnableAutomaticSoftwareBenchmark(_BenchLabel, _BenchSIMD, _BenchTile, _BenchOpt, _BenchPose);
    oExitCode = app.Run();
    return true;
  }

  int OnInit( RTRT::Framework::AppContext & ioContext ) override
  {
    _VkApp = std::make_unique<FPS::FpsGameApp>(ioContext._Window, ioContext._Width, ioContext._Height);
    _VkApp->SetStartInGame(_StartInGame);
    _VkApp->SetSmokeFrameLimit(_SmokeFrames);
    _VkApp->SetSmokePhotoMode(_SmokePhotoMode);
    if ( _AutoBench )
      _VkApp->EnableAutomaticSoftwareBenchmark(_BenchLabel, _BenchSIMD, _BenchTile, _BenchOpt, _BenchPose);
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

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
  int failure = 0;
  bool automaticSoftwareBenchmark = false;
  std::string benchmarkLabel = "v2-control";
  bool benchmarkSIMD = false;
  unsigned int benchmarkTileSize = 64;
  std::string benchmarkOptimization = "none";
  std::string benchmarkPose = "fixed";

  RTRT::PathUtils::Initialize( ( iArgv ) ? ( iArgv[0] ) : nullptr );

  bool useVulkan = true;
  bool startInGame = false;
  bool smokePhotoMode = false;
  uint32_t smokeFrames = 0u;
  bool runUnitTests = false;

  std::vector<std::string> remainingArgs;
  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( arg == "--vulkan" )
    {
      useVulkan = true;
    }
    else if ( arg == "--opengl" )
    {
      useVulkan = false;
    }
    else if ( arg == "--start-in-game" )
    {
      startInGame = true;
    }
    else if ( arg == "--smoke-photo-mode" )
    {
      smokePhotoMode = true;
    }
    else if ( ( arg == "--smoke-frames" ) && ( ( i + 1 ) < iArgc ) )
    {
      smokeFrames = static_cast<uint32_t>(std::max(0, std::atoi(iArgv[++i])));
    }
    else if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage( ( iArgv ) ? ( iArgv[0] ) : nullptr );
      return 0;
    }
    else if ( arg == "--unit-tests" )
    {
      runUnitTests = true;
    }
    else
    {
      remainingArgs.push_back(arg);
    }
  }

  if ( runUnitTests )
  {
      std::cout << "==========================================" << std::endl;
      std::cout << "Running FPS Game Localization & Preferences Tests" << std::endl;
      std::cout << "==========================================" << std::endl;

      RTRT::LocalizationManager & locMgr = RTRT::LocalizationManager::Instance();
      locMgr.Initialize();

      if ( !locMgr.IsComplete(RTRT::Language::English) )
      {
        std::cerr << "FAIL: English localization table has missing keys!" << std::endl;
        return 1;
      }
      if ( !locMgr.IsComplete(RTRT::Language::French) )
      {
        std::cerr << "FAIL: French localization table has missing keys!" << std::endl;
        return 1;
      }

      RTRT::Loc::SetLanguage(RTRT::Language::English);
      const char * enTitle = RTRT::Loc::Tr(RTRT::LocId::Fps_Title);
      if ( !enTitle || std::string(enTitle) != "RTRT TACTICAL FPS" )
      {
        std::cerr << "FAIL: English Fps_Title mismatch: " << ( enTitle ? enTitle : "null" ) << std::endl;
        return 1;
      }

      RTRT::Loc::SetLanguage(RTRT::Language::French);
      const char * frTitle = RTRT::Loc::Tr(RTRT::LocId::Fps_Title);
      if ( !frTitle || std::string(frTitle) != "RTRT FPS TACTIQUE" )
      {
        std::cerr << "FAIL: French Fps_Title mismatch: " << ( frTitle ? frTitle : "null" ) << std::endl;
        return 1;
      }

      const char * frDeploy = RTRT::Loc::Tr(RTRT::LocId::Fps_Menu_Deploy);
      if ( !frDeploy || std::string(frDeploy) != "DÉPLOYER / CHOISIR CARTE" )
      {
        std::cerr << "FAIL: French Fps_Menu_Deploy mismatch: " << ( frDeploy ? frDeploy : "null" ) << std::endl;
        return 1;
      }

      {
        RTRT::UserPreferences prefs;
        prefs._Language = RTRT::Language::French;
        prefs._Audio._MasterVolume = 0.65f;
        prefs._VSync = true;
        prefs._CustomRenderResolution = { 1920, 1080 };

        const std::string testFile = RTRT::UserPreferences::GetDefaultFilePath("fps_test_prefs.json");
        if ( !prefs.SaveToFile(testFile) )
        {
          std::cerr << "FAIL: Failed to save test preferences to " << testFile << std::endl;
          return 1;
        }

        RTRT::UserPreferences loaded;
        if ( !loaded.LoadFromFile(testFile) )
        {
          std::cerr << "FAIL: Failed to load test preferences from " << testFile << std::endl;
          return 1;
        }

        std::remove(testFile.c_str());

        if ( loaded._Language != RTRT::Language::French ||
             std::abs(loaded._Audio._MasterVolume - 0.65f) > 0.001f ||
             !loaded._VSync ||
             loaded._CustomRenderResolution.x != 1920 ||
             loaded._CustomRenderResolution.y != 1080 )
        {
          std::cerr << "FAIL: Preferences roundtrip values mismatched!" << std::endl;
          return 1;
        }
      }

      RTRT::Loc::SetLanguage(RTRT::Language::English);

      std::cout << "[PASS] FPS Game Localization (100% EN & FR) and Preferences test passed." << std::endl;
      std::cout << "==========================================" << std::endl;
      return 0;
  }

  if ( remainingArgs.size() == 1u )
  {
    if ( remainingArgs[0] == "--benchmark-software-control" )
    {
      automaticSoftwareBenchmark = true;
    }
    else
    {
      PrintUsage( ( iArgv ) ? ( iArgv[0] ) : nullptr );
      return 1;
    }
  }
  else if ( ( remainingArgs.size() >= 4u ) && ( remainingArgs.size() <= 6u ) )
  {
    const std::string & option = remainingArgs[0];
    benchmarkLabel = remainingArgs[1];
    const std::string & simdMode = remainingArgs[2];
    const int tileSize = std::atoi(remainingArgs[3].c_str());
    if ( remainingArgs.size() >= 5u )
      benchmarkOptimization = remainingArgs[4];
    benchmarkPose = ( remainingArgs.size() == 6u ) ? remainingArgs[5] : "fixed";

    const bool validOptimization = ( benchmarkOptimization == "none" ) ||
                                   ( benchmarkOptimization == "incremental" ) ||
                                   ( benchmarkOptimization == "compact-hits" ) ||
                                   ( benchmarkOptimization == "direct-color" ) ||
                                   ( benchmarkOptimization == "frustum-culling" ) ||
                                   ( benchmarkOptimization == "pbo-upload" );
    const bool validPose = ( benchmarkPose == "fixed" ) || ( benchmarkPose == "ground" ) || ( benchmarkPose == "sky" );

    automaticSoftwareBenchmark = ( option == "--benchmark-software" ) && !benchmarkLabel.empty() &&
                                 ( ( simdMode == "scalar" ) || ( simdMode == "simd" ) ) &&
                                 ( tileSize >= 8 ) && validOptimization && validPose;
    benchmarkSIMD = ( simdMode == "simd" );
    benchmarkTileSize = static_cast<unsigned int>(std::max(8, tileSize));

    if ( !automaticSoftwareBenchmark )
    {
      PrintUsage( ( iArgv ) ? ( iArgv[0] ) : nullptr );
      return 1;
    }
  }
  else if ( !remainingArgs.empty() )
  {
    PrintUsage( ( iArgv ) ? ( iArgv[0] ) : nullptr );
    return 1;
  }

  RTRT::Framework::AppHostConfig config;
  config._Title       = useVulkan ? "RTRT - FPS Game (Vulkan 1.3)" : "RTRT - FPS Game (OpenGL 4.1)";
  config._Width       = g_ScreenWidth;
  config._Height      = g_ScreenHeight;
  config._VSync       = ( smokeFrames == 0u ) && !automaticSoftwareBenchmark;
  config._Visible     = ( smokeFrames == 0u );
  config._GraphicsApi = useVulkan ? RTRT::Framework::GraphicsApi::Vulkan13 : RTRT::Framework::GraphicsApi::OpenGL41;

  FpsHostApplication hostApp;
  hostApp._UseVulkan      = useVulkan;
  hostApp._StartInGame    = startInGame;
  hostApp._SmokePhotoMode = smokePhotoMode;
  hostApp._SmokeFrames    = smokeFrames;
  hostApp._AutoBench      = automaticSoftwareBenchmark;
  hostApp._BenchLabel     = benchmarkLabel;
  hostApp._BenchSIMD      = benchmarkSIMD;
  hostApp._BenchTile      = benchmarkTileSize;
  hostApp._BenchOpt       = benchmarkOptimization;
  hostApp._BenchPose      = benchmarkPose;

  RTRT::Framework::AppHost host(config);
  failure = host.Run(hostApp);
  return failure;
}
