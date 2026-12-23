#ifndef _RTRT_Render_SelectionOutlinePass_
#define _RTRT_Render_SelectionOutlinePass_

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
// SelectionOutlineSettings
// ----------------------------------------------------------------------------

struct SelectionOutlineSettings
{
  bool  _Enabled     = true;
  Vec3  _Color       = Vec3(1.0f, 0.55f, 0.08f);
  float _Alpha       = 1.0f;
  float _ThicknessPx = 2.5f;
};

// ----------------------------------------------------------------------------
// SelectionOutlinePass
// 2-Pass screen-space mask + silhouette edge overlay for selected GpuScene
// mesh instances (always visible through occluders, pipeline-agnostic).
// ----------------------------------------------------------------------------

class SelectionOutlinePass
{
public:

  SelectionOutlinePass() = default;
  ~SelectionOutlinePass();

  SelectionOutlinePass( const SelectionOutlinePass & ) = delete;
  SelectionOutlinePass & operator=( const SelectionOutlinePass & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler     = nullptr,
    Gpu::Format          iTargetFormat = Gpu::Format::RGBA8Unorm,
    std::string *        oError        = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  void RecordPass(
    Gpu::RenderGraph &              ioGraph,
    const GpuScene &                iScene,
    const Mat4x4 &                  iViewProj,
    const std::vector<uint32_t> &   iSelectedInstances,
    Gpu::TextureHandle              iDstTarget,
    uint32_t                        iWidth,
    uint32_t                        iHeight,
    const SelectionOutlineSettings & iSettings = SelectionOutlineSettings{} );

private:

  Gpu::Device *       _Device          = nullptr;
  Gpu::Format         _TargetFormat    = Gpu::Format::RGBA8Unorm;
  bool                _Initialized     = false;

  Gpu::PipelineHandle _MaskPipeline;
  Gpu::PipelineHandle _OutlinePipeline;
  Gpu::SamplerHandle  _PointSampler;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_SelectionOutlinePass_
