#include "RTRT/Render/OidnDenoiser.h"

#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
#include <OpenImageDenoise/oidn.hpp>
#endif

#include <cstring>

namespace RTRT::Render
{

struct OidnDenoiser::Impl
{
#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
  oidn::DeviceRef _Device;
#endif
  bool _Initialized = false;
};

OidnDenoiser::OidnDenoiser()
  : _Impl(std::make_unique<Impl>())
{
}

OidnDenoiser::~OidnDenoiser()
{
  Shutdown();
}

bool OidnDenoiser::IsAvailable()
{
#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
  return true;
#else
  return false;
#endif
}

bool OidnDenoiser::Initialize( std::string * oError )
{
  if ( !_Impl )
    _Impl = std::make_unique<Impl>();
  if ( _Impl->_Initialized )
    return true;

#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
  _Impl->_Device = oidn::newDevice(oidn::DeviceType::Default);
  _Impl->_Device.commit();

  const char * errMsg = nullptr;
  if ( _Impl->_Device.getError(errMsg) != oidn::Error::None )
  {
    if ( oError && errMsg )
      *oError = std::string("OidnDenoiser::Initialize failed: ") + errMsg;
    _Impl->_Device = oidn::DeviceRef();
    return false;
  }

  _Impl->_Initialized = true;
  return true;
#else
  if ( oError )
    *oError = "OidnDenoiser::Initialize failed: RTRT built without OIDN.";
  return false;
#endif
}

void OidnDenoiser::Shutdown()
{
  if ( !_Impl )
    return;
#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
  _Impl->_Device = oidn::DeviceRef();
#endif
  _Impl->_Initialized = false;
}

bool OidnDenoiser::IsInitialized() const
{
  return _Impl && _Impl->_Initialized;
}

bool OidnDenoiser::Denoise(
  uint32_t             iWidth,
  uint32_t             iHeight,
  const float *        iBeautyRgba32f,
  const float *        iAlbedoRgba32f,
  const float *        iNormalRgba32f,
  std::vector<float> & oDenoisedRgba32f,
  std::string *        oError )
{
  if ( !IsInitialized() || !iBeautyRgba32f || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

#if defined(RTRT_HAS_OIDN) && RTRT_HAS_OIDN
  const size_t pixelCount = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight);
  const size_t byteStride = sizeof(float) * 4u;
  const size_t rowStride  = byteStride * static_cast<size_t>(iWidth);

  oDenoisedRgba32f.resize(pixelCount * 4u);
  std::memcpy(oDenoisedRgba32f.data(), iBeautyRgba32f, pixelCount * byteStride);

  oidn::BufferRef colorBuf  = _Impl->_Device.newBuffer(pixelCount * byteStride);
  oidn::BufferRef outputBuf = _Impl->_Device.newBuffer(pixelCount * byteStride);
  colorBuf.write(0, pixelCount * byteStride, iBeautyRgba32f);

  oidn::FilterRef filter = _Impl->_Device.newFilter("RT");
  filter.setImage("color",  colorBuf,  oidn::Format::Float3, iWidth, iHeight, 0, byteStride, rowStride);
  filter.setImage("output", outputBuf, oidn::Format::Float3, iWidth, iHeight, 0, byteStride, rowStride);

  oidn::BufferRef albedoBuf;
  oidn::BufferRef normalBuf;
  if ( iAlbedoRgba32f )
  {
    albedoBuf = _Impl->_Device.newBuffer(pixelCount * byteStride);
    albedoBuf.write(0, pixelCount * byteStride, iAlbedoRgba32f);
    filter.setImage("albedo", albedoBuf, oidn::Format::Float3, iWidth, iHeight, 0, byteStride, rowStride);
  }
  if ( iNormalRgba32f )
  {
    normalBuf = _Impl->_Device.newBuffer(pixelCount * byteStride);
    normalBuf.write(0, pixelCount * byteStride, iNormalRgba32f);
    filter.setImage("normal", normalBuf, oidn::Format::Float3, iWidth, iHeight, 0, byteStride, rowStride);
  }

  filter.set("hdr", true);
  if ( iAlbedoRgba32f || iNormalRgba32f )
    filter.set("cleanAux", true);
  filter.commit();
  filter.execute();

  const char * errMsg = nullptr;
  if ( _Impl->_Device.getError(errMsg) != oidn::Error::None )
  {
    if ( oError && errMsg )
      *oError = std::string("OidnDenoiser::Denoise failed: ") + errMsg;
    return false;
  }

  outputBuf.read(0, pixelCount * byteStride, oDenoisedRgba32f.data());
  for ( size_t i = 0; i < pixelCount; ++i )
    oDenoisedRgba32f[i * 4u + 3u] = 1.0f;

  return true;
#else
  (void)iAlbedoRgba32f; (void)iNormalRgba32f;
  if ( oError )
    *oError = "OidnDenoiser::Denoise failed: RTRT built without OIDN.";
  return false;
#endif
}

} // namespace RTRT::Render
