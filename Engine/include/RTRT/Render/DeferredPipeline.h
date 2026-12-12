#ifndef _RTRT_Render_DeferredPipeline_
#define _RTRT_Render_DeferredPipeline_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/GpuScene.h"

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// DeferredCameraData
// ----------------------------------------------------------------------------

struct DeferredCameraData
{
  Mat4x4   _ViewProj        = Mat4x4(1.0f);
  Mat4x4   _InvViewProj     = Mat4x4(1.0f);
  Mat4x4   _PrevViewProj    = Mat4x4(1.0f);
  Vec3     _CameraPos       = Vec3(0.0f, 0.0f, 3.0f);
  float    _Near            = 0.1f;
  Vec3     _BackgroundColor = Vec3(0.05f, 0.08f, 0.14f);
  float    _Far             = 200.0f;
  float    _Exposure        = 1.0f;
  bool     _ToneMapping     = true;
};

// ----------------------------------------------------------------------------
// DeferredPipeline (Vulkan 1.3 Dynamic Rendering MRT + Bindless PBR + PostProcess)
// ----------------------------------------------------------------------------

class DeferredPipeline
{
public:

  DeferredPipeline() = default;
  ~DeferredPipeline();

  DeferredPipeline( const DeferredPipeline & ) = delete;
  DeferredPipeline & operator=( const DeferredPipeline & ) = delete;

  bool Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler = nullptr, std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void RecordFrame(
    Gpu::RenderGraph &         ioGraph,
    GpuScene &                 iScene,
    const DeferredCameraData & iCamera,
    uint32_t                   iWidth,
    uint32_t                   iHeight,
    Gpu::TextureHandle         iFinalOutput );

  // Headless convenience path for RenderRegression and unit tests
  bool RenderToCpuImage(
    GpuScene &                 iScene,
    const DeferredCameraData & iCamera,
    uint32_t                   iWidth,
    uint32_t                   iHeight,
    std::vector<uint8_t> &     oRgba8 );

  const std::vector<Gpu::PassTiming> & GetLastPassTimings() const { return _LastTimings; }

private:

  Gpu::Device *                _Device      = nullptr;
  bool                         _Initialized = false;

  Gpu::PipelineHandle          _GBufferPipeline;
  Gpu::PipelineHandle          _LightingPipeline;
  Gpu::PipelineHandle          _PostProcessPipeline;
  Gpu::BufferHandle            _CameraBuffer;
  Gpu::SamplerHandle           _PointSampler;

  std::vector<Gpu::PassTiming> _LastTimings;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_DeferredPipeline_
