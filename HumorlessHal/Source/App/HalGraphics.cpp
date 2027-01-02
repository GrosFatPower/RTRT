#include "App/HalGraphics.h"
#include "SkyAtmosphereSettings.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <fstream>

namespace Hal
{

bool ParseResolution( const std::string & iText, Resolution & oSize )
{
  const char * begin = iText.data();
  const char * end = begin + iText.size();
  Resolution size;
  auto width = std::from_chars(begin, end, size._Width);
  if ( width.ec != std::errc{} || width.ptr == end || *width.ptr != 'x' )
    return false;
  auto height = std::from_chars(width.ptr + 1, end, size._Height);
  if ( height.ec != std::errc{} || height.ptr != end || size._Width < 16 || size._Height < 16
    || size._Width > 8192 || size._Height > 8192 )
    return false;
  oSize = size;
  return true;
}

bool ParseGraphicsOption( const std::string & iKey, const std::string & iValue, GraphicsOptions & ioOptions )
{
  auto & settings = ioOptions._Settings;
  if ( iKey == "--output-size" )
    return ParseResolution(iValue, ioOptions._OutputSize);
  if ( iKey == "--render-size" )
  {
    Resolution size;
    if ( iValue != "auto" && iValue != "native" && !ParseResolution(iValue, size) )
      return false;
    settings._Native = iValue == "native";
    settings._RenderSize = size;
    return true;
  }
  if ( iKey == "--preset" )
  {
    constexpr const char * names[] = { "auto", "low", "medium", "high", "ultra" };
    for ( int i = 0; i < 5; ++i )
      if ( iValue == names[i] )
      {
        settings._Preset = static_cast<Preset>(i);
        ioOptions._GiSamples = -1;
        return true;
      }
  }
  if ( iKey == "--motion-blur" )
  {
    if ( iValue != "on" && iValue != "off" )
      return false;
    settings._ObjectBlur = iValue == "on";
    return true;
  }
  if ( iKey == "--aa" )
  {
    constexpr const char * names[] = { "off", "fxaa", "dlaa", "dlss", "auto" };
    for ( int i = 0; i < 5; ++i )
      if ( iValue == names[i] )
      {
        settings._AA = static_cast<AntiAliasing>(i);
        return true;
      }
  }
  if ( iKey == "--gi-samples" && iValue.size() == 1 && iValue[0] >= '0' && iValue[0] <= '8' )
  {
    ioOptions._GiSamples = iValue[0] - '0';
    settings._Preset = ioOptions._GiSamples == 0 ? Preset::Medium :
                       ioOptions._GiSamples == 1 ? Preset::High : Preset::Ultra;
    return true;
  }
  return false;
}

// ----------------------------------------------------------------------------
ObjectBlurSettings ResolveObjectBlur( Preset iPreset, bool iEnabled )
{
  if ( !iEnabled )
    return {};
  switch ( iPreset )
  {
    case Preset::Ultra:  return { 6u, 1.0f / 3.0f, 16.0f };
    case Preset::High:   return { 4u, 1.0f / 3.0f, 12.0f };
    case Preset::Medium: return { 2u, 0.25f, 8.0f, 12.0f, 2.0f, true };
    default:             return {};
  }
}

Preset ResolvePreset( Preset iPreset, bool iMetal, bool iAutoRt )
{
  if ( iPreset != Preset::Auto )
    return iPreset;
  if ( !iAutoRt )
    return Preset::Low;
  return iMetal ? Preset::Medium : Preset::Ultra;
}

// Limit a copy so switching presets restores the map's authored sky.
RTRT::SkyAtmosphereSettings ResolveSky( RTRT::SkyAtmosphereSettings iSky, Preset iPreset )
{
  if ( iPreset == Preset::Low )
  {
    iSky._CloudsEnabled = false;
    iSky._MilkyWayIntensity = 0.0f;
  }
  if ( iPreset == Preset::Low || iPreset == Preset::Medium )
    iSky._CloudShadowStrength = 0.0f;
  if ( iPreset == Preset::Low || iPreset == Preset::Medium || iPreset == Preset::High )
    iSky._SunShaftsEnabled = false;
  return iSky;
}

AntiAliasing ResolveAA( AntiAliasing iAA, Preset iPreset, bool iMetal, bool iDlss )
{
  if ( !iDlss && ( iAA == AntiAliasing::DLAA || iAA == AntiAliasing::DlssQuality ) )
    iAA = AntiAliasing::Auto;
  if ( iAA != AntiAliasing::Auto )
    return iAA;
  if ( iMetal && iPreset <= Preset::Medium )
    return AntiAliasing::Off;
  return iDlss ? AntiAliasing::DLAA : AntiAliasing::FXAA;
}

Resolution RenderSize( const GraphicsSettings & iSettings, Resolution iOutput, bool iMetal )
{
  if ( iSettings._RenderSize._Width )
    return iSettings._RenderSize;
  if ( !iMetal || iSettings._Native || iSettings._Preset >= Preset::High )
    return iOutput;
  const double scale = std::min({ 1.0, 1920.0 / iOutput._Width, 1080.0 / iOutput._Height });
  return { std::max(1u, uint32_t(iOutput._Width * scale + 0.5)),
           std::max(1u, uint32_t(iOutput._Height * scale + 0.5)) };
}

// ----------------------------------------------------------------------------
std::filesystem::path GraphicsPath()
{
#ifdef _WIN32
  const char * root = std::getenv("LOCALAPPDATA");
  const char * folder = "HumorlessHal";
#else
  const char * root = std::getenv("HOME");
  const char * folder = "Library/Application Support/HumorlessHal";
#endif
  if ( !root || !*root )
    return {};
  return std::filesystem::path(root) / folder / "graphics.json";
}

GraphicsSettings LoadGraphics( const std::filesystem::path & iPath )
{
  std::ifstream in(iPath);
  if ( !in )
    return {};
  const auto json = nlohmann::json::parse(in, nullptr, false);
  if ( !json.is_object() )
    return {};
  GraphicsSettings settings;
  for ( int i = 0; i < 5; ++i )
  {
    if ( json.contains("preset") && json["preset"] == kPresets[i] )
      settings._Preset = static_cast<Preset>(i);
    if ( json.contains("aa") && json["aa"] == kAaLabels[i] )
      settings._AA = static_cast<AntiAliasing>(i);
  }
  if ( json.contains("objectBlur") && json["objectBlur"].is_boolean() )
    settings._ObjectBlur = json["objectBlur"].get<bool>();
  if ( json.contains("render") && json["render"].is_string() )
  {
    const std::string size = json["render"];
    settings._Native = size == "native";
    ParseResolution(size, settings._RenderSize);
  }
  return settings;
}

bool SaveGraphics( const std::filesystem::path & iPath, const GraphicsSettings & iSettings )
{
  std::error_code ec;
  std::filesystem::create_directories(iPath.parent_path(), ec);
  if ( ec )
    return false;
  std::ofstream out(iPath);
  const Resolution size = iSettings._RenderSize;
  const std::string render = size._Width ? std::to_string(size._Width) + "x" + std::to_string(size._Height)
                                        : ( iSettings._Native ? "native" : "auto" );
  out << nlohmann::json{ { "preset", kPresets[int(iSettings._Preset)] },
                         { "objectBlur", iSettings._ObjectBlur },
                         { "aa", kAaLabels[int(iSettings._AA)] }, { "render", render } }.dump(2) << '\n';
  out.close();
  return out.good();
}

} // namespace Hal
