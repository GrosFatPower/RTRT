#ifndef _RTRT_Render_DeferredPipeline_
#define _RTRT_Render_DeferredPipeline_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/DlssUpscaler.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/Render/NrdDenoiser.h"
#include "RTRT/Render/OceanSimulation.h"
#include "RTRT/Render/PathTracerPipeline.h"
#include "RTRT/Render/SkyAtmosphere.h"

#include "MathUtil.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace RTRT::Render
{

class DecalSystem;
class ParticleSystem;

// ----------------------------------------------------------------------------
// DeferredCameraData & DeferredHybridSettings
// ----------------------------------------------------------------------------

struct DeferredCameraData
{
  Mat4x4   _ViewProj           = Mat4x4(1.0f);
  Mat4x4   _InvViewProj        = Mat4x4(1.0f);
  Mat4x4   _PrevViewProj       = Mat4x4(1.0f);
  Mat4x4   _UnjitteredViewProj = Mat4x4(1.0f);
  Mat4x4   _ViewMatrix         = Mat4x4(1.0f);
  Mat4x4   _ProjMatrix         = Mat4x4(1.0f);
  Vec3     _CameraPos          = Vec3(0.0f, 0.0f, 3.0f);
  Vec3     _CameraRight        = Vec3(1.0f, 0.0f, 0.0f);
  Vec3     _CameraUp           = Vec3(0.0f, 1.0f, 0.0f);
  Vec3     _CameraForward      = Vec3(0.0f, 0.0f, -1.0f);
  float    _Near               = 0.1f;
  Vec3     _BackgroundColor    = Vec3(0.05f, 0.08f, 0.14f);
  float    _Far                = 200.0f;
  float    _FovYRadians        = 1.0472f;
  bool     _Orthographic       = false;
  Vec2     _JitterOffsetPixels = Vec2(0.0f);
  float    _Exposure           = 1.0f;
  bool     _ToneMapping        = true;
  bool     _EnableSkybox       = true;
  float    _SkyRotationRadians = 0.0f;
  bool     _ShowLights         = false;
  bool     _FXAA               = false;
  float    _MotionDeltaSeconds = 0.0f;
  uint32_t _BlurPairs          = 0u;
  float    _ShutterFraction    = 0.0f;
  float    _MaxBlurPixels1080  = 0.0f;
  bool     _FastFXAA           = false;
  bool     _ClipDecalBounds    = false;
  uint32_t _AdditiveBurstStride = 1u; // Draw every 1st, 2nd or 4th sprite of opted-in bursts.
};

struct DeferredHybridSettings
{
  bool            _EnableRtShadows       = false;
  bool            _EnableRtGiReflections = false;
  bool            _EnableDenoiser        = true;
  RayTraceBackend _RtBackend             = RayTraceBackend::Auto;
  uint32_t        _FrameIndex            = 0u;
  uint32_t        _GiSamplesPerPixel     = 2u;
  bool            _ResetGiHistory        = false;
  bool            _DisableReflections    = false;
  bool            _RasterSunShadows      = false;
  bool            _InvalidateSunCache    = false;
  bool            _NearFirstGBuffer      = false;
  bool            _HalfResRtShadows     = false;
};

// ----------------------------------------------------------------------------
// DeferredPipeline (Vulkan 1.3 Dynamic Rendering MRT + Optional Hybrid RT + NRD)
// ----------------------------------------------------------------------------

class DeferredPipeline
{
public:

  DeferredPipeline() = default;
  ~DeferredPipeline();

  DeferredPipeline( const DeferredPipeline & ) = delete;
  DeferredPipeline & operator=( const DeferredPipeline & ) = delete;

  using InitProgressCallback = std::function<void( float, const char * )>;

  bool Initialize(
    Gpu::Device &                iDevice,
    Gpu::SlangCompiler *         iCompiler     = nullptr,
    std::string *                oError        = nullptr,
    Gpu::Format                  iOutputFormat = Gpu::Format::RGBA8Unorm,
    const InitProgressCallback & iProgress     = {},
    bool                         iObjectBlur   = false );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void RecordFrame(
    Gpu::RenderGraph &             ioGraph,
    GpuScene &                     iScene,
    const DeferredCameraData &     iCamera,
    uint32_t                       iWidth,
    uint32_t                       iHeight,
    Gpu::TextureHandle             iFinalOutput,
    const GpuAccelStruct *         iAccel        = nullptr,
    const DeferredHybridSettings * iHybrid       = nullptr,
    uint32_t                       iOutputWidth  = 0u,
    uint32_t                       iOutputHeight = 0u,
    DlssUpscaler *                 iDlss         = nullptr,
    DlssMode                       iDlssMode     = DlssMode::Off,
    bool                           iDlssReset    = false,
    OceanSimulation *              iOcean        = nullptr,
    bool                           iUseDlssRr    = false,
    SkyAtmosphere *                iSky          = nullptr,
    DecalSystem *                  iDecals       = nullptr,
    ParticleSystem *               iParticles    = nullptr );

  // Headless convenience path for RenderRegression and unit tests (sRGB RGBA8)
  bool RenderToCpuImage(
    GpuScene &                     iScene,
    const DeferredCameraData &     iCamera,
    uint32_t                       iWidth,
    uint32_t                       iHeight,
    std::vector<uint8_t> &         oRgba8,
    const GpuAccelStruct *         iAccel     = nullptr,
    const DeferredHybridSettings * iHybrid    = nullptr,
    OceanSimulation *              iOcean     = nullptr,
    SkyAtmosphere *                iSky       = nullptr,
    DecalSystem *                  iDecals    = nullptr,
    ParticleSystem *               iParticles = nullptr );

  // Headless linear HDR float32 readback (requires pipeline initialized with Format::RGBA32Float)
  bool RenderToLinearCpuImage(
    GpuScene &                     iScene,
    const DeferredCameraData &     iCamera,
    uint32_t                       iWidth,
    uint32_t                       iHeight,
    std::vector<float> &           oLinearRgba32f,
    const GpuAccelStruct *         iAccel     = nullptr,
    const DeferredHybridSettings * iHybrid    = nullptr,
    OceanSimulation *              iOcean     = nullptr,
    SkyAtmosphere *                iSky       = nullptr,
    DecalSystem *                  iDecals    = nullptr,
    ParticleSystem *               iParticles = nullptr );

  void     SetFrustumCullingEnabled( bool iEnabled ) noexcept { _EnableFrustumCulling = iEnabled; }
  bool     IsFrustumCullingEnabled() const noexcept { return _EnableFrustumCulling; }
  uint32_t GetLastVisibleInstanceCount() const noexcept { return _LastVisibleInstanceCount; }
  uint32_t GetLastCulledInstanceCount() const noexcept { return _LastCulledInstanceCount; }

  bool HasHardwareRayPipelines() const { return _TransparentHwPipe.IsValid() && _RtShadowHwPipe.IsValid() && _RtGiReflHwPipe.IsValid(); }
  const std::vector<Gpu::PassTiming> & GetLastPassTimings() const { return _LastTimings; }
  Gpu::TextureHandle GetLastDepthTexture() const noexcept { return _LastDepthTexture; }
  uint32_t           GetLastRenderWidth() const noexcept { return _LastRenderWidth; }
  uint32_t           GetLastRenderHeight() const noexcept { return _LastRenderHeight; }

private:

  struct SunCaster
  {
    Mat4x4   _World;
    uint32_t _Instance;
    uint32_t _VertexOffset;
    uint32_t _IndexOffset;
    uint32_t _IndexCount;
    bool operator==( const SunCaster & ) const = default;
  };

  bool RecordSunShadows( Gpu::RenderGraph & ioGraph, GpuScene & iScene, const Vec3 & iCameraPos,
                         bool iInvalidate, Gpu::TextureHandle & oDynamicMap );

  Gpu::PipelineHandle    _SunPipeline;
  Gpu::TextureHandle     _StaticSunMap;
  Mat4x4                 _SunViewProj = Mat4x4(1.0f);
  std::vector<SunCaster> _StaticCasters;
  std::vector<uint8_t>   _CasterMotionFrames;

  bool EnsureHybridBuffers( uint32_t iWidth, uint32_t iHeight );

  Gpu::Device *                _Device       = nullptr;
  bool                         _Initialized  = false;
  Gpu::Format                  _OutputFormat = Gpu::Format::RGBA8Unorm;

  Gpu::PipelineHandle          _GBufferPipeline;
  Gpu::PipelineHandle          _BlurGBufferPipeline;
  Gpu::PipelineHandle          _LightingPipeline;
  Gpu::PipelineHandle          _TransparentComputePipe;
  Gpu::PipelineHandle          _TransparentHwPipe;
  Gpu::PipelineHandle          _OceanCopyPipeline;
  Gpu::PipelineHandle          _OceanWaterPipeline;
  Gpu::PipelineHandle          _PackDlssGuidesPipeline;
  Gpu::PipelineHandle          _SunShaftsMaskPipeline;
  Gpu::PipelineHandle          _SunShaftsCompositePipeline;
  Gpu::PipelineHandle          _PostProcessPipeline;

  // Dual-RT Hybrid Deferred compute pipelines
  Gpu::PipelineHandle          _RtShadowComputePipe;
  Gpu::PipelineHandle          _RtShadowHwPipe;
  Gpu::PipelineHandle          _RtGiReflComputePipe;
  Gpu::PipelineHandle          _RtGiReflHwPipe;

  static constexpr uint32_t    kParamRingSize = 4u;

  Gpu::BufferHandle            _CameraBuffers[kParamRingSize];
  Gpu::BufferHandle            _BvhAddrBuffers[kParamRingSize];
  Gpu::BufferHandle            _ShadowParamsBuffers[kParamRingSize];
  Gpu::BufferHandle            _GiReflParamsBuffers[kParamRingSize];
  Gpu::BufferHandle            _TransparentParamsBuffers[kParamRingSize];
  Gpu::BufferHandle            _OceanParamsBuffers[kParamRingSize];
  uint32_t                     _ParamRingIndex = 0u;

  Gpu::BufferHandle            _ShadowRawBuffer;
  Gpu::BufferHandle            _ShadowDenoisedBuffer;
  Gpu::BufferHandle            _DiffuseGiRawBuffer;
  Gpu::BufferHandle            _DiffuseGiDenoisedBuffer;
  Gpu::BufferHandle            _SpecularReflRawBuffer;
  Gpu::BufferHandle            _SpecularReflDenoisedBuffer;
  uint32_t                     _HybridWidth  = 0u;
  uint32_t                     _HybridHeight = 0u;

  Gpu::SamplerHandle           _PointSampler;
  NrdDenoiser                  _Denoiser;

  Gpu::TextureHandle           _LastDepthTexture;
  uint32_t                     _LastRenderWidth          = 0u;
  uint32_t                     _LastRenderHeight         = 0u;
  bool                         _EnableFrustumCulling     = true;
  uint32_t                     _LastVisibleInstanceCount = 0u;
  uint32_t                     _LastCulledInstanceCount  = 0u;
  std::vector<Gpu::PassTiming> _LastTimings;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_DeferredPipeline_
