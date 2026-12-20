#ifndef _RTRT_Render_PathTracerPipeline_
#define _RTRT_Render_PathTracerPipeline_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/OidnDenoiser.h"

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// PathTracer Types
// ----------------------------------------------------------------------------

enum class RayTraceBackend : uint8_t
{
  Auto = 0,
  HardwareRayQuery,
  ComputeBvh
};

struct PathTracerCameraData
{
  Vec3  _CameraPos          = Vec3(0.0f, 0.0f, 3.0f);
  Vec3  _CameraForward      = Vec3(0.0f, 0.0f, -1.0f);
  Vec3  _CameraRight        = Vec3(1.0f, 0.0f, 0.0f);
  Vec3  _CameraUp           = Vec3(0.0f, 1.0f, 0.0f);
  float _FovYDegrees        = 60.0f;
  Vec3  _BackgroundColor    = Vec3(0.05f, 0.08f, 0.14f);
  float _Exposure           = 1.0f;
  bool  _ToneMapping        = true;
  bool  _EnableSkybox       = true;
  float _SkyRotationRadians = 0.0f;
  bool  _Orthographic       = false;
  float _OrthoHeight        = 10.0f;
};

struct PathTracerSettings
{
  RayTraceBackend _Backend         = RayTraceBackend::Auto;
  uint32_t        _MaxBounces      = 4u;
  uint32_t        _SamplesPerFrame = 1u;
  bool            _EnableOidn      = false;
  bool            _ShowLights      = false;
};

// ----------------------------------------------------------------------------
// PathTracerPipeline (Unified Compute Path Tracer + Dual RT + OIDN 2.5)
// ----------------------------------------------------------------------------

class PathTracerPipeline
{
public:

  PathTracerPipeline() = default;
  ~PathTracerPipeline();

  PathTracerPipeline( const PathTracerPipeline & ) = delete;
  PathTracerPipeline & operator=( const PathTracerPipeline & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler      = nullptr,
    std::string *        oError         = nullptr,
    Gpu::Format          iPresentFormat = Gpu::Format::RGBA8Unorm );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void ResetAccumulation() { _FrameIndex = 0u; _HasDenoisedFilm = false; }
  uint32_t GetAccumulatedFrames() const { return _FrameIndex; }
  bool HasDenoisedFilm() const { return _HasDenoisedFilm; }

  bool HasHardwareRayQueryPipeline() const { return _HwPipeline.IsValid(); }
  bool HasComputeBvhPipeline() const { return _ComputePipeline.IsValid(); }
  RayTraceBackend ResolveBackend( RayTraceBackend iRequested, const GpuAccelStruct & iAccel ) const;

  // Records one progressive sample frame into RenderGraph
  bool RecordFrame(
    Gpu::RenderGraph &           ioGraph,
    GpuScene &                   iScene,
    const GpuAccelStruct &       iAccel,
    const PathTracerCameraData & iCamera,
    const PathTracerSettings &   iSettings,
    uint32_t                     iWidth,
    uint32_t                     iHeight );

  // Records fullscreen GPU presentation of accumulated (or OIDN-denoised) HDR film to a render target / swapchain
  void RecordPresent(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iDstTarget,
    uint32_t           iDstWidth,
    uint32_t           iDstHeight,
    float              iExposure    = 1.0f,
    bool               iToneMapping = true );

  // Runs OIDN 2.5 on the current GPU film + AOVs and uploads the denoised result for RecordPresent
  bool RunOidnDenoiseOnGpuFilm( std::string * oError = nullptr );

  // Reads back the currently accumulated (or OIDN-denoised) GPU film and tone-maps to sRGB RGBA8
  bool ReadbackPresentedRgba8(
    float                  iExposure,
    bool                   iToneMapping,
    uint32_t &             oWidth,
    uint32_t &             oHeight,
    std::vector<uint8_t> & oSrgbRgba8 ) const;

  // Headless multi-frame render + optional OIDN 2.5 denoising
  bool RenderToCpuImage(
    GpuScene &                   iScene,
    const GpuAccelStruct &       iAccel,
    const PathTracerCameraData & iCamera,
    const PathTracerSettings &   iSettings,
    uint32_t                     iWidth,
    uint32_t                     iHeight,
    uint32_t                     iFrameCount,
    std::vector<float> &         oLinearRgba32f,
    std::vector<uint8_t> *       oSrgbRgba8 = nullptr );

  Gpu::BufferHandle GetAccumRadianceBuffer() const { return _AccumRadianceBuf; }
  Gpu::BufferHandle GetAlbedoAovBuffer()     const { return _AlbedoAovBuf; }
  Gpu::BufferHandle GetNormalAovBuffer()     const { return _NormalAovBuf; }

private:

  bool EnsureFilmBuffers( uint32_t iWidth, uint32_t iHeight );

  Gpu::Device *       _Device          = nullptr;
  bool                _Initialized     = false;

  static constexpr uint32_t kParamRingSize = 3u;

  Gpu::PipelineHandle _ComputePipeline;
  Gpu::PipelineHandle _HwPipeline;
  Gpu::PipelineHandle _PresentPipeline;

  Gpu::BufferHandle   _ParamsBuffers[kParamRingSize];
  Gpu::BufferHandle   _BvhAddrBuffers[kParamRingSize];
  uint32_t            _ParamRingIndex  = 0u;
  Gpu::BufferHandle   _AccumRadianceBuf;
  Gpu::BufferHandle   _DenoisedRadianceBuf;
  Gpu::BufferHandle   _AlbedoAovBuf;
  Gpu::BufferHandle   _NormalAovBuf;

  uint32_t            _FilmWidth       = 0u;
  uint32_t            _FilmHeight      = 0u;
  uint32_t            _FrameIndex      = 0u;
  bool                _HasDenoisedFilm = false;

  OidnDenoiser        _Oidn;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_PathTracerPipeline_
