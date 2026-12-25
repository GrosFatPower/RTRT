#ifndef _RTRT_Tests_SkyAtmosphereTests_
#define _RTRT_Tests_SkyAtmosphereTests_

namespace RTRT
{
namespace Tests
{

bool TestSkySunDirectionTimeOfDay();
bool TestSkyCpuTransmittanceAndPresets();
bool TestSkyAtmosphereGpuLutValidation();
bool TestSkyAtmosphereDeferredVsPathTracerParity();
bool TestSkyAtmosphereSoftwareRasterizer();
bool TestFpsGameMapSkySerialization();

} // namespace Tests
} // namespace RTRT

#endif // _RTRT_Tests_SkyAtmosphereTests_
