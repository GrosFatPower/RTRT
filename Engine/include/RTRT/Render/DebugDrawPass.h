#ifndef _RTRT_Render_DebugDrawPass_
#define _RTRT_Render_DebugDrawPass_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Physics/PhysicsComponents.h"

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// DebugWorldLabel
// Projected by ImGui overlay in Editor/Dev tools when desired.
// ----------------------------------------------------------------------------
struct DebugWorldLabel
{
  Vec3        _WorldPos = Vec3(0.0f);
  std::string _Text;
  Vec4        _Color    = Vec4(1.0f);
};

// ----------------------------------------------------------------------------
// DebugDrawSettings
// ----------------------------------------------------------------------------
struct DebugDrawSettings
{
  bool  _Enabled            = true;
  float _DefaultXrayAlpha   = 0.20f; // Opacity multiplier when occluded behind GBufferDepth
  float _DefaultThicknessPx = 1.75f;
};

// ----------------------------------------------------------------------------
// DebugDrawPass
// Cross-backend (Vulkan 1.3 & Metal) immediate-mode 3D debug line & primitive
// renderer expanding segments into thick anti-aliased screen-space quads.
// Compiles to zero-cost no-ops when RTRT_SHIPPING == 1.
// ----------------------------------------------------------------------------
class DebugDrawPass
{
public:
  struct alignas(16) GpuDebugSegment
  {
    float _StartPos[3]    = { 0.0f, 0.0f, 0.0f };
    float _ThicknessPx    = 1.75f;
    float _EndPos[3]      = { 0.0f, 0.0f, 0.0f };
    float _XrayAlphaScale = 0.20f;
    float _Color[4]       = { 1.0f, 1.0f, 1.0f, 1.0f };
  };
  static_assert(sizeof(GpuDebugSegment) == 48u, "GpuDebugSegment must match DebugDraw.slang");

  DebugDrawPass() = default;
  ~DebugDrawPass();

  DebugDrawPass( const DebugDrawPass & ) = delete;
  DebugDrawPass & operator=( const DebugDrawPass & ) = delete;

  bool Initialize( Gpu::Device &        iDevice,
                   Gpu::SlangCompiler * iCompiler     = nullptr,
                   Gpu::Format          iTargetFormat = Gpu::Format::RGBA8Unorm,
                   std::string *        oError        = nullptr );
  void Shutdown();
  bool IsInitialized() const noexcept { return _Initialized; }

  // Clear accumulated primitives (called automatically at end of RecordPass or manually per frame)
  void Clear();

  // Immediate-mode 3D Primitive Collectors
  void AddLine( const Vec3 & iStart,
                const Vec3 & iEnd,
                const Vec4 & iColor,
                float iThicknessPx = -1.0f,
                float iXrayAlphaScale = -1.0f );

  void AddArrow( const Vec3 & iStart,
                 const Vec3 & iEnd,
                 const Vec4 & iColor,
                 float iHeadSize = 0.20f,
                 float iThicknessPx = -1.0f,
                 float iXrayAlphaScale = -1.0f );

  void AddWireBox( const Vec3 & iCenter,
                   const Vec3 & iHalfExtents,
                   const Vec4 & iColor,
                   float iThicknessPx = -1.0f,
                   float iXrayAlphaScale = -1.0f );

  void AddWireObb( const Vec3 & iCenter,
                   const Vec3 & iHalfExtents,
                   const Vec4 & iQuatRot,
                   const Vec4 & iColor,
                   float iThicknessPx = -1.0f,
                   float iXrayAlphaScale = -1.0f );

  void AddWireSphere( const Vec3 & iCenter,
                      float iRadius,
                      const Vec4 & iColor,
                      uint32_t iSegments = 16u,
                      float iThicknessPx = -1.0f,
                      float iXrayAlphaScale = -1.0f );

  void AddWireCapsule( const Vec3 & iCenter,
                       float iHalfCylHeight,
                       float iRadius,
                       const Vec4 & iQuatRot,
                       const Vec4 & iColor,
                       uint32_t iSegments = 16u,
                       float iThicknessPx = -1.0f,
                       float iXrayAlphaScale = -1.0f );

  void AddXZGrid( const Vec3 & iOrigin,
                  float iHalfExtentMeters,
                  float iCellSizeMeters,
                  const Vec4 & iColor = Vec4(0.45f, 0.48f, 0.54f, 0.45f) );

  void AddPhysicsLines( const std::vector<Physics::PhysicsDebugLine> & iLines,
                        float iThicknessPx = 1.6f,
                        float iXrayAlphaScale = 0.22f );

  void AddWorldLabel( const Vec3 & iWorldPos,
                      const std::string & iText,
                      const Vec4 & iColor = Vec4(1.0f) );

  uint32_t SegmentCount() const noexcept { return static_cast<uint32_t>(_CpuSegments.size()); }
  const std::vector<DebugWorldLabel> & Labels() const noexcept { return _Labels; }

  DebugDrawSettings       & Settings() noexcept { return _Settings; }
  const DebugDrawSettings & Settings() const noexcept { return _Settings; }

  // Records thick-line overlay onto iDstTarget (optionally sampling iDepthTexture for occlusion/X-ray)
  void RecordPass( Gpu::RenderGraph & iGraph,
                   const Mat4x4 &     iViewProj,
                   Gpu::TextureHandle iDstTarget,
                   uint32_t           iWidth,
                   uint32_t           iHeight,
                   Gpu::TextureHandle iDepthTexture = Gpu::TextureHandle::Invalid(),
                   bool               iAutoClear    = true );

private:
  static constexpr uint32_t kBufferRingSize = 4u;

  bool EnsureRingBufferCapacity( uint32_t iSlot, uint64_t iRequiredBytes );

  Gpu::Device *                  _Device       = nullptr;
  Gpu::Format                    _TargetFormat = Gpu::Format::RGBA8Unorm;
  bool                           _Initialized  = false;

  Gpu::PipelineHandle            _Pipeline;
  Gpu::SamplerHandle             _PointSampler;
  Gpu::BufferHandle              _SegmentRing[kBufferRingSize];
  uint64_t                       _SegmentCapacities[kBufferRingSize] = {};
  uint32_t                       _RingIndex    = 0u;

  DebugDrawSettings              _Settings;
  std::vector<GpuDebugSegment>   _CpuSegments;
  std::vector<DebugWorldLabel>   _Labels;
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_DebugDrawPass_ */
