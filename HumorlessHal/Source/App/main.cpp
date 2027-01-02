#include "App/HumorlessHalApp.h"
#include "Core/HalWorld.h"

#include "PathUtils.h"

#include <RTRT/Framework/App/AppHost.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

namespace
{

void PrintUsage( const char * iExeName )
{
  const char * exeName = ( iExeName && iExeName[0] ) ? iExeName : "HumorlessHal";
  std::cout << "Usage: " << exeName << " [OPTIONS]" << std::endl;
  std::cout << "Options:" << std::endl;
#ifndef HAL_COLONNADE_PLAYTEST
  std::cout << "  --map <gym|range|crucible|colonnade> Select built-in map (default: gym)" << std::endl;
  std::cout << "  --horde-bench <N>          Spawn N active enemies in Crucible and report p50/p95/p99 ms" << std::endl;
  std::cout << "  --stress-seconds N         Sustain --horde-bench with scripted combat for N seconds" << std::endl;
#endif
  std::cout << "  --preset auto|low|medium|high|ultra\n"
               "  --output-size WxH          Request a framebuffer size in physical pixels\n"
               "  --render-size auto|native|WxH   Internal size (explicit DLAA/DLSS selects its own size)\n"
               "  --motion-blur on|off (Medium and above)\n"
               "  --aa auto|off|fxaa|dlaa|dlss\n"
               "  --gi-samples <0..8>        Override preset (0 shadows only, 1 High, 2+ Ultra)\n"
               "  --no-shadows --no-reflections --no-denoiser --compute-bvh   Diagnostic overrides\n";
#ifndef HAL_COLONNADE_PLAYTEST
  std::cout << "  --world <PATH>             Load a specific .world.json map" << std::endl;
  std::cout << "  --rebuild-gym              Regenerate and save the active Greybox map JSON" << std::endl;
#endif
  std::cout << "  --smoke-frames <N>         Exit automatically after rendering N frames" << std::endl;
  std::cout << "  --help, -h                 Show this help message" << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
int main( int iArgc, char ** iArgv )
{
#ifdef HAL_COLONNADE_PLAYTEST
  std::filesystem::current_path(std::filesystem::absolute(iArgv[0]).parent_path());
  std::string mapPreset = "colonnade";
#else
  std::string mapPreset = "gym";
#endif
  RTRT::PathUtils::Initialize(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);

  std::string worldPath;
  bool        rebuildGym  = false;
  uint32_t    smokeFrames = 0u;
  uint32_t    hordeBench  = 0u;
  uint32_t    stressSeconds = 0u;
  Hal::GraphicsOptions graphics;
  graphics._Settings = Hal::LoadGraphics(Hal::GraphicsPath());

  for ( int i = 1; i < iArgc; ++i )
  {
    const std::string arg = ( iArgv && iArgv[i] ) ? iArgv[i] : "";
    if ( ( arg == "--help" ) || ( arg == "-h" ) )
    {
      PrintUsage(( iArgc > 0 && iArgv ) ? iArgv[0] : nullptr);
      return 0;
    }
#ifndef HAL_COLONNADE_PLAYTEST
    else if ( ( arg == "--map" ) && ( ( i + 1 ) < iArgc ) )
    {
      mapPreset = iArgv[++i];
    }
    else if ( ( arg == "--horde-bench" || arg == "--stress-seconds" ) && ( i + 1 < iArgc ) )
    {
      const std::string value = iArgv[++i];
      const char * end = value.data() + value.size();
      uint32_t & count = arg == "--horde-bench" ? hordeBench : stressSeconds;
      const auto result = std::from_chars(value.data(), end, count);
      if ( result.ec != std::errc{} || result.ptr != end || count == 0u )
      {
        std::cerr << arg << " requires a positive integer." << std::endl;
        return 1;
      }
      if ( arg == "--horde-bench" )
        mapPreset = "crucible";
    }
#endif
    else if ( arg == "--no-shadows" )
      graphics._Shadows = false;
    else if ( arg == "--no-reflections" )
      graphics._Reflections = false;
    else if ( arg == "--no-denoiser" )
      graphics._Denoise = false;
    else if ( arg == "--compute-bvh" )
      graphics._Compute = true;
    else if ( ( i + 1 < iArgc ) && Hal::ParseGraphicsOption(arg, iArgv[i + 1], graphics) )
      ++i;
#ifndef HAL_COLONNADE_PLAYTEST
    else if ( ( arg == "--world" ) && ( ( i + 1 ) < iArgc ) )
    {
      worldPath = iArgv[++i];
    }
    else if ( arg == "--rebuild-gym" )
    {
      rebuildGym = true;
    }
#endif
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

  if ( stressSeconds )
  {
    if ( !hordeBench || smokeFrames || mapPreset != "crucible" || !worldPath.empty() )
    {
      std::cerr << "--stress-seconds requires --horde-bench without --smoke-frames or a custom map." << std::endl;
      return 1;
    }
    smokeFrames = UINT32_MAX;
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
  app.SetGraphics(graphics);
  app.SetStressSeconds(stressSeconds);
  const int result = host.Run(app);
  return result == 0 && stressSeconds && !app.StressComplete() ? 2 : result;
}
