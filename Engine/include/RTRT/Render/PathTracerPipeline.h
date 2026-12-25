#ifndef _RTRT_Render_PathTracerPipeline_
#define _RTRT_Render_PathTracerPipeline_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DlssUpscaler.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/OceanSimulation.h"
#include "RTRT/Render/OidnDenoiser.h"
#include "RTRT/Render/SkyAtmosphere.h"

#include "MathUtil.h"

#include <cstdint>
#include <functional>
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
  RayTraceBackend _Backend              = RayTraceBackend::Auto;
  uint32_t        _MaxBounces           = 4u;
  uint32_t        _SamplesPerFrame      = 1u;
  bool            _EnableOidn           = false;
  bool            _ShowLights           = false;
  bool            _TemporalReprojection = false;
  uint32_t        _TemporalMaxHistory   = 8u;
  bool            _InstancesMoved       = false;
  bool            _DlssActive           = false;
  Vec2            _DlssJitterPixels     = Vec2(0.0f);
  float           _CameraNear           = 0.05f;
  float           _CameraFar            = 500.0f;
};

struct PathTracerDenoiseParams
{
  bool     _Enable       = false;
  uint32_t _Method       = 2u;    // 0: Bilateral, 1: Wavelet A-Trous, 2: Edge-Aware A-Trous, 3: OIDN (uses Edge-Aware live)
  float    _SigmaSpatial = 2.0f;
  float    _SigmaRange   = 0.1f;
  uint32_t _WaveletScale = 1u;
  float    _Threshold    = 0.05f;
  float    _ColorPhi     = 0.9f;
  float    _NormalPhi    = 0.3f;
  float    _PositionPhi  = 0.6f;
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

  using InitProgressCallback = std::function<void( float, const char * )>;

  bool Initialize(
    Gpu::Device &                iDevice,
    Gpu::SlangCompiler *         iCompiler      = nullptr,
    std::string *                oError         = nullptr,
    Gpu::Format                  iPresentFormat = Gpu::Format::RGBA8Unorm,
    const InitProgressCallback & iProgress      = {} );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void ResetAccumulation() { _FrameIndex = 0u; _HasValidHistory = false; _HasDenoisedFilm = false; }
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
    uint32_t                     iHeight,
    OceanSimulation *            iOcean = nullptr,
    SkyAtmosphere *              iSky   = nullptr );

  // Records real-time GPU spatial denoising passes (Bilateral / Wavelet / Edge-Aware A-Trous)
  void RecordDenoise(
    Gpu::RenderGraph &              ioGraph,
    const PathTracerDenoiseParams & iParams );

  // Clears denoised presentation flag so RecordPresent reads raw accumulated film
  void ClearDenoisedFilm() { _HasDenoisedFilm = false; }

  // Records fullscreen GPU presentation of accumulated (or OIDN-denoised) HDR film to a render target / swapchain
  void RecordPresent(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iDstTarget,
    uint32_t           iDstWidth,
    uint32_t           iDstHeight,
    float              iExposure    = 1.0f,
    bool               iToneMapping = true );

  // Packs PathTracer AOV buffers into VkImages, evaluates NVIDIA DLSS-RR / DLSS-SR, and returns upscaled HDR texture
  Gpu::TextureHandle RecordDlssPass(
    Gpu::RenderGraph &           ioGraph,
    DlssUpscaler &               ioDlss,
    const PathTracerCameraData & iCamera,
    DlssMode                     iMode,
    bool                         iUseRayReconstruction,
    bool                         iReset,
    uint32_t                     iFrameIndex,
    const Vec2 &                 iJitterOffsetPixels,
    uint32_t                     iDisplayWidth,
    uint32_t                     iDisplayHeight,
    const Mat4x4 &               iViewMatrix,
    const Mat4x4 &               iProjMatrix,
    const Mat4x4 &               iPrevViewProj,
    float                        iNear,
    float                        iFar );

  // Presents a linear HDR VkImage texture (e.g. DLSS output) through Exposure + ACES ToneMapping to iDstTarget
  void RecordPresentTexture(
    Gpu::RenderGraph & ioGraph,
    Gpu::TextureHandle iSrcHdrTexture,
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
    std::vector<uint8_t> *       oSrgbRgba8 = nullptr,
    OceanSimulation *            iOcean     = nullptr,
    SkyAtmosphere *              iSky       = nullptr );

  Gpu::BufferHandle GetAccumRadianceBuffer() const { return _AccumRadianceBuf[_HistoryWriteIdx]; }
  Gpu::BufferHandle GetAlbedoAovBuffer()     const { return _AlbedoAovBuf; }
  Gpu::BufferHandle GetNormalAovBuffer()     const { return _NormalAovBuf[_HistoryWriteIdx]; }

private:

  bool EnsureFilmBuffers( uint32_t iWidth, uint32_t iHeight );
  bool EnsureDlssGuideBuffers( uint32_t iWidth, uint32_t iHeight );

  Gpu::Device *       _Device          = nullptr;
  bool                _Initialized     = false;

  static constexpr uint32_t kParamRingSize = 3u;

  Gpu::PipelineHandle _ComputePipeline;
  Gpu::PipelineHandle _HwPipeline;
  Gpu::PipelineHandle _DenoisePipeline;
  Gpu::PipelineHandle _PresentPipeline;
  Gpu::PipelineHandle _PackDlssPipeline;
  Gpu::PipelineHandle _PresentTexturePipeline;
  Gpu::SamplerHandle  _PointSampler;

  Gpu::BufferHandle   _ParamsBuffers[kParamRingSize];
  Gpu::BufferHandle   _BvhAddrBuffers[kParamRingSize];
  uint32_t            _ParamRingIndex  = 0u;
  Gpu::BufferHandle   _AccumRadianceBuf[2];
  Gpu::BufferHandle   _DenoisedRadianceBuf;
  Gpu::BufferHandle   _DenoisePingBuf;
  Gpu::BufferHandle   _AlbedoAovBuf;
  Gpu::BufferHandle   _NormalAovBuf[2];
  Gpu::BufferHandle   _WorldPosAovBuf[2];
  Gpu::BufferHandle   _DlssGuideBuf[2];
  uint32_t            _DlssGuideWidth  = 0u;
  uint32_t            _DlssGuideHeight = 0u;

  uint32_t             _FilmWidth       = 0u;
  uint32_t             _FilmHeight      = 0u;
  uint32_t             _FrameIndex      = 0u;
  uint32_t             _RngFrameIndex   = 0u;
  uint32_t             _HistoryWriteIdx = 0u;
  bool                 _HasValidHistory = false;
  bool                 _HasDenoisedFilm = false;
  PathTracerCameraData _PrevCamera;

  OidnDenoiser        _Oidn;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_PathTracerPipeline_
