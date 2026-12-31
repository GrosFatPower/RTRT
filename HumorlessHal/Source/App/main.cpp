#include "App/HumorlessHalApp.h"
#include "Core/HalWorld.h"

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
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "HumorlessHal";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
  std::cout << "  --map <gym|range|crucible|colonnade> Select built-in map (default: gym)" << std::endl;
  std::cout << "  --horde-bench <N>          Spawn N active enemies in Crucible and report p50/p95/p99 ms" << std::endl;
  std::cout << "  --gi-samples <0..8>        GI samples per pixel (default 2, 0 for shadows only without RT reflections)" << std::endl;
  std::cout << "  --world <PATH>             Load a specific .world.json map" << std::endl;
  std::cout << "  --rebuild-gym              Regenerate and save the active Greybox map JSON" << std::endl;
  std::cout << "  --smoke-frames <N>         Exit automatically after rendering N Vulkan frames" << std::endl;
  std::cout << "  --help, -h                 Show this help message" << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
  RTRT::PathUtils::Initialize(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);

  std::string mapPreset   = "gym";
  std::string worldPath;
  bool        rebuildGym  = false;
  uint32_t    smokeFrames = 0u;
  uint32_t    hordeBench  = 0u;
  uint32_t    giSamples   = 2u;

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);
      return 0;
    }
    else if ( ( arg == "--map" ) && ( ( i + 1 ) < iArgc ) )
    {
      mapPreset = iArgv[++i];
    }
    else if ( ( arg == "--horde-bench" ) && ( ( i + 1 ) < iArgc ) )
    {
      hordeBench = static_cast<uint32_t>(std::max(1, std::atoi(iArgv[++i])));
      mapPreset  = "crucible";
    }
    else if ( ( arg == "--gi-samples" ) && ( ( i + 1 ) < iArgc ) )
    {
      const std::string value = iArgv[++i];
      if ( value.size() != 1 || value[0] < '0' || value[0] > '8' )
      {
        PrintUsage(iArgv[0]);
        return 1;
      }
      giSamples = static_cast<uint32_t>(value[0] - '0');
    }
    else if ( ( arg == "--world" ) && ( ( i + 1 ) < iArgc ) )
    {
      worldPath = iArgv[++i];
    }
    else if ( arg == "--rebuild-gym" )
    {
      rebuildGym = true;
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

  if ( ( hordeBench > 0u ) && ( smokeFrames == 0u ) )
    smokeFrames = 180u;

  RTRT::Framework::AppHostConfig hostCfg;
  hostCfg._Title            = ( mapPreset == "crucible" )
    ? "Humorless Hal - Greybox Arena Crucible"
    : ( ( mapPreset == "range" )
      ? "Humorless Hal — Greybox Firing Range"
      : "Humorless Hal — Greybox Movement Gym" );
  hostCfg._Width            = 1280;
  if ( mapPreset == "colonnade" )
    hostCfg._Title = "Humorless Hal - The Sunlit Colonnade";
  hostCfg._Height           = 720;
  hostCfg._FixedStepSeconds = 1.0 / 60.0;
  hostCfg._VSync            = false;
  hostCfg._Visible          = ( smokeFrames == 0u );
  hostCfg._LoadingBackground = Hal::ResolveHalPath("Assets/UI/LevelCard_Colonnade.png");
  hostCfg._LoadingLogo       = Hal::ResolveHalPath("Assets/UI/HumorlessHal_Logo.png");
  hostCfg._GraphicsApi      = RTRT::Framework::GraphicsApi::Vulkan13;

  RTRT::Framework::AppHost host(hostCfg);
  Hal::HumorlessHalApp app;
  app.SetInitialMapPreset(mapPreset);
  app.SetInitialWorldPath(worldPath);
  app.SetRebuildGym(rebuildGym);
  app.SetSmokeFrameLimit(smokeFrames);
  app.SetHordeBenchCount(hordeBench);
  app.SetGiSamples(giSamples);
  return host.Run(app);
}
