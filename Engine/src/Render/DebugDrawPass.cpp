#include "RTRT/Render/DebugDrawPass.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Render
{

namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr size_t kMaxDebugSegmentsPerFrame = 131072u;

struct alignas(16) DebugDrawPushParams
{
  Mat4x4   _ViewProj     = Mat4x4(1.0f);
  uint64_t _SegmentsAddr = 0u;
  uint32_t _TargetWidth  = 1u;
  uint32_t _TargetHeight = 1u;
  uint32_t _DepthTexIdx  = 0xFFFFFFFFu;
  uint32_t _SamplerIdx   = 0u;
  uint32_t _Pad0         = 0u;
  uint32_t _Pad1         = 0u;
};
static_assert(sizeof(DebugDrawPushParams) == 96u, "DebugDrawPushParams layout check");

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------
DebugDrawPass::~DebugDrawPass()
{
  Shutdown();
}

bool DebugDrawPass::Initialize( Gpu::Device &        iDevice,
                                Gpu::SlangCompiler * iCompiler,
                                Gpu::Format          iTargetFormat,
                                std::string *        oError )
{
#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
  (void)iDevice;
  (void)iCompiler;
  (void)iTargetFormat;
  (void)oError;
  _Initialized = true;
  return true;
#else
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "DebugDrawPass::Initialize failed: Gpu::Device not initialized.";
    return false;
  }

  Shutdown();
  _Device       = &iDevice;
  _TargetFormat = iTargetFormat;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/PostProcess" };
  const auto vs = compiler->CompileFile("Shaders/Slang/PostProcess/DebugDraw.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
  const auto fs = compiler->CompileFile("Shaders/Slang/PostProcess/DebugDraw.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
  if ( !vs._Success || !fs._Success )
  {
    if ( oError )
      *oError = "DebugDrawPass: DebugDraw.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
    Shutdown();
    return false;
  }

  Gpu::GraphicsPipelineDesc pipeDesc;
  pipeDesc._VertexShader     = vs.ToShaderBlob();
  pipeDesc._FragmentShader   = fs.ToShaderBlob();
  pipeDesc._ColorFormats     = { _TargetFormat };
  pipeDesc._CullMode         = Gpu::CullMode::None;
  pipeDesc._DepthTestEnable  = false;
  pipeDesc._DepthWriteEnable = false;
  pipeDesc._BlendMode        = Gpu::BlendMode::AlphaBlend;
  pipeDesc._PushConstantSize = sizeof(DebugDrawPushParams);
  pipeDesc._UseBindlessSet   = true;
  pipeDesc._DebugName        = "DebugDraw3DPipeline";

  _Pipeline = _Device->CreateGraphicsPipeline(pipeDesc, oError);
  if ( !_Pipeline.IsValid() )
  {
    Shutdown();
    return false;
  }

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Nearest;
  sampDesc._MagFilter = Gpu::FilterMode::Nearest;
  sampDesc._MipFilter = Gpu::FilterMode::Nearest;
  sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
  sampDesc._DebugName = "DebugDrawDepthPointSampler";
  _PointSampler = _Device->CreateSampler(sampDesc);
  if ( !_PointSampler.IsValid() )
  {
    Shutdown();
    return false;
  }

  _Initialized = true;
  return true;
#endif
}

void DebugDrawPass::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _Pipeline.IsValid() )
      _Device->DestroyPipeline(_Pipeline);
    if ( _PointSampler.IsValid() )
      _Device->DestroySampler(_PointSampler);
    for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
    {
      if ( _SegmentRing[i].IsValid() )
        _Device->DestroyBuffer(_SegmentRing[i]);
      _SegmentRing[i]       = Gpu::BufferHandle::Invalid();
      _SegmentCapacities[i] = 0u;
    }
  }

  _Pipeline     = Gpu::PipelineHandle::Invalid();
  _PointSampler = Gpu::SamplerHandle::Invalid();
  _Device       = nullptr;
  _Initialized  = false;
  Clear();
}

void DebugDrawPass::Clear()
{
  _CpuSegments.clear();
  _Labels.clear();
}

// ----------------------------------------------------------------------------
// Primitive Collectors
// ----------------------------------------------------------------------------
void DebugDrawPass::AddLine( const Vec3 & iStart,
                             const Vec3 & iEnd,
                             const Vec4 & iColor,
                             float iThicknessPx,
                             float iXrayAlphaScale )
{
#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
  (void)iStart; (void)iEnd; (void)iColor; (void)iThicknessPx; (void)iXrayAlphaScale;
#else
  if ( !_Settings._Enabled || ( _CpuSegments.size() >= kMaxDebugSegmentsPerFrame ) )
    return;

  GpuDebugSegment seg;
  seg._StartPos[0]    = iStart.x;
  seg._StartPos[1]    = iStart.y;
  seg._StartPos[2]    = iStart.z;
  seg._ThicknessPx    = ( iThicknessPx > 0.0f ) ? iThicknessPx : _Settings._DefaultThicknessPx;
  seg._EndPos[0]      = iEnd.x;
  seg._EndPos[1]      = iEnd.y;
  seg._EndPos[2]      = iEnd.z;
  seg._XrayAlphaScale = ( iXrayAlphaScale >= 0.0f ) ? iXrayAlphaScale : _Settings._DefaultXrayAlpha;
  seg._Color[0]       = iColor.x;
  seg._Color[1]       = iColor.y;
  seg._Color[2]       = iColor.z;
  seg._Color[3]       = iColor.w;
  _CpuSegments.push_back(seg);
#endif
}

void DebugDrawPass::AddArrow( const Vec3 & iStart,
                              const Vec3 & iEnd,
                              const Vec4 & iColor,
                              float iHeadSize,
                              float iThicknessPx,
                              float iXrayAlphaScale )
{
  AddLine(iStart, iEnd, iColor, iThicknessPx, iXrayAlphaScale);

  const Vec3 delta = iEnd - iStart;
  const float len  = glm::length(delta);
  if ( len <= 1e-4f )
    return;

  const Vec3 dir  = delta / len;
  const Vec3 up   = ( std::fabs(dir.y) > 0.95f ) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 side = glm::normalize(glm::cross(up, dir));
  const Vec3 perp = glm::normalize(glm::cross(dir, side));
  const float hs  = std::min(iHeadSize, 0.45f * len);

  const Vec3 base = iEnd - dir * hs;
  AddLine(iEnd, base + side * ( 0.45f * hs ), iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(iEnd, base - side * ( 0.45f * hs ), iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(iEnd, base + perp * ( 0.45f * hs ), iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(iEnd, base - perp * ( 0.45f * hs ), iColor, iThicknessPx, iXrayAlphaScale);
}

void DebugDrawPass::AddWireBox( const Vec3 & iCenter,
                                const Vec3 & iHalfExtents,
                                const Vec4 & iColor,
                                float iThicknessPx,
                                float iXrayAlphaScale )
{
  AddWireObb(iCenter, iHalfExtents, Vec4(0.0f, 0.0f, 0.0f, 1.0f), iColor, iThicknessPx, iXrayAlphaScale);
}

void DebugDrawPass::AddWireObb( const Vec3 & iCenter,
                                const Vec3 & iHalfExtents,
                                const Vec4 & iQuatRot,
                                const Vec4 & iColor,
                                float iThicknessPx,
                                float iXrayAlphaScale )
{
  const glm::quat q = glm::normalize(glm::quat(iQuatRot.w, iQuatRot.x, iQuatRot.y, iQuatRot.z));
  Vec3 corners[8];
  for ( int i = 0; i < 8; ++i )
  {
    const Vec3 local(
      ( i & 1 ) ? iHalfExtents.x : -iHalfExtents.x,
      ( i & 2 ) ? iHalfExtents.y : -iHalfExtents.y,
      ( i & 4 ) ? iHalfExtents.z : -iHalfExtents.z);
    corners[i] = iCenter + ( q * local );
  }

  constexpr int edges[12][2] = {
    {0,1},{2,3},{4,5},{6,7},
    {0,2},{1,3},{4,6},{5,7},
    {0,4},{1,5},{2,6},{3,7}
  };
  for ( const auto & e : edges )
    AddLine(corners[e[0]], corners[e[1]], iColor, iThicknessPx, iXrayAlphaScale);
}

void DebugDrawPass::AddWireSphere( const Vec3 & iCenter,
                                   float iRadius,
                                   const Vec4 & iColor,
                                   uint32_t iSegments,
                                   float iThicknessPx,
                                   float iXrayAlphaScale )
{
  const uint32_t segs = std::clamp(iSegments, 6u, 64u);
  auto drawRing = [&]( const Vec3 & iU, const Vec3 & iV )
  {
    for ( uint32_t i = 0u; i < segs; ++i )
    {
      const float a0 = ( 2.0f * kPi * static_cast<float>(i) ) / static_cast<float>(segs);
      const float a1 = ( 2.0f * kPi * static_cast<float>(i + 1u) ) / static_cast<float>(segs);
      const Vec3 p0  = iCenter + iRadius * ( std::cos(a0) * iU + std::sin(a0) * iV );
      const Vec3 p1  = iCenter + iRadius * ( std::cos(a1) * iU + std::sin(a1) * iV );
      AddLine(p0, p1, iColor, iThicknessPx, iXrayAlphaScale);
    }
  };

  drawRing(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
  drawRing(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
  drawRing(Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
}

void DebugDrawPass::AddWireCapsule( const Vec3 & iCenter,
                                    float iHalfCylHeight,
                                    float iRadius,
                                    const Vec4 & iQuatRot,
                                    const Vec4 & iColor,
                                    uint32_t iSegments,
                                    float iThicknessPx,
                                    float iXrayAlphaScale )
{
  const glm::quat q = glm::normalize(glm::quat(iQuatRot.w, iQuatRot.x, iQuatRot.y, iQuatRot.z));
  const Vec3 ax     = q * Vec3(1.0f, 0.0f, 0.0f);
  const Vec3 ay     = q * Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 az     = q * Vec3(0.0f, 0.0f, 1.0f);
  const Vec3 top    = iCenter + ay * iHalfCylHeight;
  const Vec3 bot    = iCenter - ay * iHalfCylHeight;

  const uint32_t segs = std::clamp(iSegments, 8u, 64u);
  for ( uint32_t i = 0u; i < segs; ++i )
  {
    const float a0 = ( 2.0f * kPi * static_cast<float>(i) ) / static_cast<float>(segs);
    const float a1 = ( 2.0f * kPi * static_cast<float>(i + 1u) ) / static_cast<float>(segs);
    const Vec3 d0  = iRadius * ( std::cos(a0) * ax + std::sin(a0) * az );
    const Vec3 d1  = iRadius * ( std::cos(a1) * ax + std::sin(a1) * az );
    AddLine(top + d0, top + d1, iColor, iThicknessPx, iXrayAlphaScale);
    AddLine(bot + d0, bot + d1, iColor, iThicknessPx, iXrayAlphaScale);
  }

  const uint32_t halfSegs = std::max(4u, segs / 2u);
  for ( uint32_t i = 0u; i < halfSegs; ++i )
  {
    const float a0 = ( kPi * static_cast<float>(i) ) / static_cast<float>(halfSegs);
    const float a1 = ( kPi * static_cast<float>(i + 1u) ) / static_cast<float>(halfSegs);
    AddLine(top + iRadius * ( std::cos(a0) * ax + std::sin(a0) * ay ),
            top + iRadius * ( std::cos(a1) * ax + std::sin(a1) * ay ), iColor, iThicknessPx, iXrayAlphaScale);
    AddLine(top + iRadius * ( std::cos(a0) * az + std::sin(a0) * ay ),
            top + iRadius * ( std::cos(a1) * az + std::sin(a1) * ay ), iColor, iThicknessPx, iXrayAlphaScale);
    AddLine(bot + iRadius * ( std::cos(a0) * ax - std::sin(a0) * ay ),
            bot + iRadius * ( std::cos(a1) * ax - std::sin(a1) * ay ), iColor, iThicknessPx, iXrayAlphaScale);
    AddLine(bot + iRadius * ( std::cos(a0) * az - std::sin(a0) * ay ),
            bot + iRadius * ( std::cos(a1) * az - std::sin(a1) * ay ), iColor, iThicknessPx, iXrayAlphaScale);
  }

  AddLine(bot + ax * iRadius, top + ax * iRadius, iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(bot - ax * iRadius, top - ax * iRadius, iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(bot + az * iRadius, top + az * iRadius, iColor, iThicknessPx, iXrayAlphaScale);
  AddLine(bot - az * iRadius, top - az * iRadius, iColor, iThicknessPx, iXrayAlphaScale);
}

void DebugDrawPass::AddXZGrid( const Vec3 & iOrigin,
                               float iHalfExtentMeters,
                               float iCellSizeMeters,
                               const Vec4 & iColor )
{
  const float step = std::max(0.25f, iCellSizeMeters);
  const int count  = std::clamp(static_cast<int>(std::round(iHalfExtentMeters / step)), 1, 200);
  const float ext  = static_cast<float>(count) * step;

  for ( int i = -count; i <= count; ++i )
  {
    const float offset = static_cast<float>(i) * step;
    const Vec4 lineCol = ( i == 0 ) ? Vec4(iColor.x * 1.4f, iColor.y * 1.4f, iColor.z * 1.4f, std::min(1.0f, iColor.w * 1.5f)) : iColor;
    AddLine(iOrigin + Vec3(offset, 0.0f, -ext), iOrigin + Vec3(offset, 0.0f, ext), lineCol, 1.25f, 0.0f);
    AddLine(iOrigin + Vec3(-ext, 0.0f, offset), iOrigin + Vec3(ext, 0.0f, offset), lineCol, 1.25f, 0.0f);
  }
}

void DebugDrawPass::AddPhysicsLines( const std::vector<Physics::PhysicsDebugLine> & iLines,
                                     float iThicknessPx,
                                     float iXrayAlphaScale )
{
  for ( const Physics::PhysicsDebugLine & l : iLines )
    AddLine(l._Start, l._End, l._Color, iThicknessPx, iXrayAlphaScale);
}

void DebugDrawPass::AddWorldLabel( const Vec3 & iWorldPos,
                                   const std::string & iText,
                                   const Vec4 & iColor )
{
#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
  (void)iWorldPos; (void)iText; (void)iColor;
#else
  if ( _Settings._Enabled && !iText.empty() )
    _Labels.push_back(DebugWorldLabel{ iWorldPos, iText, iColor });
#endif
}

// ----------------------------------------------------------------------------
// Ring Buffer Upload & RenderGraph Recording
// ----------------------------------------------------------------------------
bool DebugDrawPass::EnsureRingBufferCapacity( uint32_t iSlot, uint64_t iRequiredBytes )
{
  if ( !_Device || ( iSlot >= kBufferRingSize ) )
    return false;
  if ( _SegmentRing[iSlot].IsValid() && ( _SegmentCapacities[iSlot] >= iRequiredBytes ) )
    return true;

  if ( _SegmentRing[iSlot].IsValid() )
    _Device->DestroyBuffer(_SegmentRing[iSlot]);

  const uint64_t allocBytes = std::max<uint64_t>(iRequiredBytes * 2u, 64u * sizeof(GpuDebugSegment));
  Gpu::BufferDesc desc;
  desc._Size        = allocBytes;
  desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
  desc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
  desc._DebugName   = "DebugDrawSegmentRing";

  _SegmentRing[iSlot] = _Device->CreateBuffer(desc);
  _SegmentCapacities[iSlot] = _SegmentRing[iSlot].IsValid() ? allocBytes : 0u;
  return _SegmentRing[iSlot].IsValid();
}

void DebugDrawPass::RecordPass( Gpu::RenderGraph & ioGraph,
                                const Mat4x4 &     iViewProj,
                                Gpu::TextureHandle iDstTarget,
                                uint32_t           iWidth,
                                uint32_t           iHeight,
                                Gpu::TextureHandle iDepthTexture,
                                bool               iAutoClear )
{
#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
  (void)ioGraph; (void)iViewProj; (void)iDstTarget; (void)iWidth; (void)iHeight; (void)iDepthTexture;
  if ( iAutoClear )
    Clear();
  return;
#else
  if ( !_Initialized || !_Device || !_Settings._Enabled || _CpuSegments.empty() ||
       !iDstTarget.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
  {
    if ( iAutoClear )
      Clear();
    return;
  }

  const uint32_t slot       = ( _RingIndex++ ) % kBufferRingSize;
  const uint32_t segCount   = static_cast<uint32_t>(_CpuSegments.size());
  const uint64_t totalBytes = static_cast<uint64_t>(segCount) * sizeof(GpuDebugSegment);

  if ( !EnsureRingBufferCapacity(slot, totalBytes) )
  {
    if ( iAutoClear )
      Clear();
    return;
  }

  const Gpu::BufferHandle segBuf = _SegmentRing[slot];
  _Device->UploadBuffer(segBuf, _CpuSegments.data(), totalBytes);

  DebugDrawPushParams push;
  push._SegmentsAddr = _Device->GetBufferDeviceAddress(segBuf);
  push._ViewProj     = iViewProj;
  push._TargetWidth  = iWidth;
  push._TargetHeight = iHeight;
  push._DepthTexIdx  = iDepthTexture.IsValid() ? _Device->GetBindlessTextureIndex(iDepthTexture) : 0xFFFFFFFFu;
  push._SamplerIdx   = _Device->GetBindlessSamplerIndex(_PointSampler);

  std::vector<Gpu::PassResourceAccess> accesses;
  if ( iDepthTexture.IsValid() )
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iDepthTexture, Gpu::ResourceState::ShaderRead));
  accesses.push_back(Gpu::PassResourceAccess::WriteTexture(iDstTarget, Gpu::ResourceState::ColorAttachment));

  const Gpu::PipelineHandle pipe = _Pipeline;
  const uint32_t vertexCount     = segCount * 6u;

  ioGraph.AddGraphicsPass(
    "DebugDraw_3D",
    std::move(accesses),
    [pipe, push, iDstTarget, iWidth, iHeight, vertexCount]( Gpu::CommandList & ioCmd )
    {
      Gpu::RenderPassColorAttachment att;
      att._Texture = iDstTarget;
      att._LoadOp  = Gpu::LoadOp::Load;
      att._StoreOp = Gpu::StoreOp::Store;

      ioCmd.BeginRendering(iWidth, iHeight, { att });
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
      ioCmd.SetScissor(0, 0, iWidth, iHeight);
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Draw(vertexCount, 1u, 0u, 0u);
      ioCmd.EndRendering();
    });

  if ( iAutoClear )
    Clear();
#endif
}

} // namespace RTRT::Render
