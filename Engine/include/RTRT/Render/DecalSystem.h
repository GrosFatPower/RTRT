#ifndef _RTRT_Render_DecalSystem_
#define _RTRT_Render_DecalSystem_

#include <RTRT/Core/Handle.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/GpuTypes.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Render/GpuScene.h>

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Render
{

struct DeferredCameraData;

// ----------------------------------------------------------------------------
// DecalDesc
// Oriented 3D OBB decal projected onto G-Buffer world surfaces prior to
// Deferred_Lighting so decals automatically inherit PBR lighting & RT shadows.
// ----------------------------------------------------------------------------
struct DecalDesc
{
  Vec3                _Center               = Vec3(0.0f);
  Vec3                _Normal               = Vec3(0.0f, 1.0f, 0.0f);
  float               _RollRadians          = 0.0f;
  Vec3                _HalfExtents          = Vec3(0.5f, 0.5f, 0.25f); // x,y: surface half-size, z: projection depth
  bool                _UseExplicitRotation  = false;
  Vec4                _ExplicitRotation     = Vec4(0.0f, 0.0f, 0.0f, 1.0f); // quat (x,y,z,w); local +Z = projection normal

  Vec3                _AlbedoColor          = Vec3(0.15f, 0.02f, 0.02f); // linear RGB tint
  float               _Opacity              = 0.85f;
  Core::TextureHandle _AlbedoTexture;                                    // optional bindless texture in GpuScene
  bool                _ProceduralRadialMask = true;                      // soft radial disc when _AlbedoTexture is invalid
  float               _MinNormalCos         = 0.25f;                     // reject grazing walls perpendicular to decal normal
  bool                _IgnoreReceiverMask   = false;                     // when false, skips surfaces with GBuffer Motion.w < 0.5

  float               _LifetimeSeconds      = 20.0f;                     // <= 0 means infinite lifetime (until overwritten in ring)
  float               _FadeOutSeconds       = 3.0f;
};

// ----------------------------------------------------------------------------
// GpuDecalData (matches Shaders/Slang/Deferred/Decals.slang)
// ----------------------------------------------------------------------------
struct alignas(16) GpuDecalData
{
  Mat4x4   _InvWorldMatrix   = Mat4x4(1.0f);
  float    _NdcRect[4]       = { -1.0f, -1.0f, 1.0f, 1.0f };
  float    _ColorTint[4]     = { 1.0f, 1.0f, 1.0f, 1.0f };
  float    _NormalAndCos[4]  = { 0.0f, 1.0f, 0.0f, 0.25f };
  uint32_t _AlbedoTexIdx     = 0xFFFFFFFFu;
  uint32_t _Flags            = 0u; // bit 0: IgnoreReceiverMask, bit 1: ProceduralRadialMask
  float    _FadePower        = 1.0f;
  uint32_t _Pad0             = 0u;
};
static_assert(sizeof(GpuDecalData) == 128u, "GpuDecalData must be 128 bytes");

// ----------------------------------------------------------------------------
// DecalSystem
// Fixed-capacity ring-buffered OBB G-Buffer decal manager and render pass.
// ----------------------------------------------------------------------------
class DecalSystem
{
public:

  static constexpr uint32_t kDefaultMaxDecals = 512u;

  DecalSystem() = default;
  ~DecalSystem();

  DecalSystem( const DecalSystem & ) = delete;
  DecalSystem & operator=( const DecalSystem & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler = nullptr,
    uint32_t             iMaxDecals = kDefaultMaxDecals,
    std::string *        oError = nullptr );
  void Shutdown();
  bool IsInitialized() const noexcept { return _Initialized; }

  void SetMaxDecals( uint32_t iMaxDecals );
  uint32_t GetMaxDecals() const noexcept { return _MaxDecals; }

  uint32_t SpawnDecal( const DecalDesc & iDesc );
  void Update( float iDeltaTime );
  void Clear();

  uint32_t ActiveDecalCount() const noexcept { return _ActiveCount; }
  uint32_t LastRenderedDecalCount() const noexcept { return _LastRenderedCount; }

  // Records "Deferred_Decals" immediately after "Deferred_GBuffer" and before
  // HybridRT / "Deferred_Lighting". Reads rtDepth, rtNormalRough, and rtMotion
  // as ShaderRead and alpha-blends into rtAlbedoMetal.rgb (preserving Metallic .a).
  void RecordPass(
    Gpu::RenderGraph &         ioGraph,
    const GpuScene &           iScene,
    const DeferredCameraData & iCamera,
    uint32_t                   iWidth,
    uint32_t                   iHeight,
    Gpu::TextureHandle         iAlbedoMetalTex,
    Gpu::TextureHandle         iNormalRoughTex,
    Gpu::TextureHandle         iMotionTex,
    Gpu::TextureHandle         iDepthTex,
    uint32_t                   iPointSamplerIdx );

private:

  struct DecalEntry
  {
    DecalDesc _Desc;
    Mat4x4    _WorldMatrix    = Mat4x4(1.0f);
    Mat4x4    _InvWorldMatrix = Mat4x4(1.0f);
    Vec3      _WorldNormal    = Vec3(0.0f, 1.0f, 0.0f);
    float     _AgeSeconds     = 0.0f;
    uint64_t  _SpawnOrder     = 0u;
    bool      _Alive          = false;
  };

  static constexpr uint32_t kBufferRingSize = 4u;

  Gpu::Device *            _Device            = nullptr;
  bool                     _Initialized       = false;
  uint32_t                 _MaxDecals         = kDefaultMaxDecals;
  uint32_t                 _RingWriteCursor   = 0u;
  uint32_t                 _ActiveCount       = 0u;
  uint32_t                 _LastRenderedCount = 0u;
  uint64_t                 _SpawnCounter      = 0u;

  std::vector<DecalEntry>  _Entries;
  std::vector<GpuDecalData> _StagingGpuDecals;

  Gpu::PipelineHandle      _Pipeline;
  Gpu::BufferHandle        _DecalBuffers[kBufferRingSize];
  uint64_t                 _BufferCapacities[kBufferRingSize] = {};
  uint32_t                 _RingIndex         = 0u;
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_DecalSystem_ */
