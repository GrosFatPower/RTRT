#ifndef _Hal_Graphics_
#define _Hal_Graphics_

#include <cstdint>
#include <filesystem>
#include <string>

namespace RTRT { struct SkyAtmosphereSettings; }

namespace Hal
{

enum class Preset { Auto, Low, Medium, High, Ultra };
enum class AntiAliasing { Off, FXAA, DLAA, DlssQuality, Auto };
inline constexpr const char * kPresets[] = { "Auto", "Low", "Medium", "High", "Ultra" };
inline constexpr const char * kAaLabels[] = { "Off", "FXAA", "DLAA", "DLSS Quality", "Auto" };

struct Resolution
{
  uint32_t _Width = 0u;
  uint32_t _Height = 0u;
  bool operator==( const Resolution & ) const = default;
};

struct GraphicsSettings
{
  Preset       _Preset = Preset::Auto;
  AntiAliasing _AA = AntiAliasing::Auto;
  // Zero selects the device recommendation. Native is an explicit override.
  Resolution   _RenderSize;
  bool         _Native = false;
  bool         _ObjectBlur = false;
};

struct ObjectBlurSettings
{
  uint32_t _Pairs = 0u;
  float    _ShutterFraction = 0.0f;
  float    _MaxPixels1080 = 0.0f;
  float    _Range = 0.0f;
  float    _Hysteresis = 0.0f;
  bool     _Compact = false;
};

ObjectBlurSettings ResolveObjectBlur( Preset iPreset, bool iEnabled );

struct GraphicsOptions
{
  GraphicsSettings _Settings;
  Resolution _OutputSize;
  int        _GiSamples = -1;
  bool       _Shadows = true;
  bool       _Reflections = true;
  bool       _Denoise = true;
  bool       _Compute = false;
};

bool ParseResolution( const std::string & iText, Resolution & oSize );
bool ParseGraphicsOption( const std::string & iKey, const std::string & iValue, GraphicsOptions & ioOptions );
Preset ResolvePreset( Preset iPreset, bool iMetal, bool iAutoRt );
RTRT::SkyAtmosphereSettings ResolveSky( RTRT::SkyAtmosphereSettings iSky, Preset iPreset );
AntiAliasing ResolveAA( AntiAliasing iAA, Preset iPreset, bool iMetal, bool iDlss );
Resolution RenderSize( const GraphicsSettings & iSettings, Resolution iOutput, bool iMetal );
std::filesystem::path GraphicsPath();
GraphicsSettings LoadGraphics( const std::filesystem::path & iPath );
bool SaveGraphics( const std::filesystem::path & iPath, const GraphicsSettings & iSettings );

} // namespace Hal
#endif
