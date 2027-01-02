#ifndef _RTRT_Render_ParticleSystem_
#define _RTRT_Render_ParticleSystem_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/GpuTypes.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace RTRT::Render
{

struct DeferredCameraData;

// ----------------------------------------------------------------------------
// Particle Enums & .vfx.json Preset Descriptor
// ----------------------------------------------------------------------------
enum class ParticleRenderMode : uint8_t
{
  Billboard = 0,
  VelocityStretched,
  Mesh3D
};

enum class ParticleBlendMode : uint8_t
{
  PremultipliedAlpha = 0,
  Additive
};

struct ParticlePresetDesc
{
  std::string         _Name                  = "DefaultSparks";
  ParticleRenderMode  _RenderMode            = ParticleRenderMode::Billboard;
  ParticleBlendMode   _BlendMode             = ParticleBlendMode::Additive;

  float               _EmitRate              = 30.0f;
  uint32_t            _BurstCount            = 16u;
  Vec2                _LifetimeRange         = Vec2(0.40f, 1.00f);
  Vec2                _SpeedRange            = Vec2(2.00f, 6.00f);
  float               _SpreadConeDegrees     = 35.0f;
  Vec3                _Gravity               = Vec3(0.0f, -9.81f, 0.0f);
  float               _LinearDrag            = 0.50f;

  Vec2                _StartSizeRange        = Vec2(0.10f, 0.22f);
  float               _EndSizeScale          = 0.25f;
  float               _VelocityStretchFactor = 0.08f;

  Vec4                _StartColorHdr         = Vec4(3.0f, 1.5f, 0.4f, 1.0f);
  Vec4                _EndColorHdr           = Vec4(0.8f, 0.1f, 0.02f, 0.0f);
  float               _SoftDepthFadeDistance = 0.35f;
  Vec2                _SpinSpeedRange        = Vec2(-4.0f, 4.0f);

  bool                _FloorBounceEnabled    = false;
  float               _FloorBounceY          = 0.0f;
  float               _BounceRestitution     = 0.45f;
  float               _BounceFriction        = 0.75f;

  float               _MeshRoughness         = 0.60f;
  uint32_t            _AtlasCols             = 1u;
  uint32_t            _AtlasRows             = 1u;
  int32_t             _AtlasTileIndex        = -1; // -1 = animate across tiles over lifetime
  std::string         _TextureAssetKey;
  Core::TextureHandle _TextureHandle;
  std::string         _MeshAssetKey;
  Core::MeshHandle    _MeshHandle;
  bool                _ScalableBurst         = false;

  static std::string SaveToJsonString( const ParticlePresetDesc & iPreset );
  static bool LoadFromJsonString(
    const std::string &  iJson,
    ParticlePresetDesc & oPreset,
    std::string *        oError = nullptr );

  static bool SaveToFile(
    const ParticlePresetDesc & iPreset,
    const std::string &        iFilePath,
    std::string *              oError = nullptr );
  static bool LoadFromFile(
    const std::string &  iFilePath,
    ParticlePresetDesc & oPreset,
    std::string *        oError = nullptr );
};

// ----------------------------------------------------------------------------
// GPU Particle Buffers (match Shaders/Slang/Deferred/Particles.slang)
// ----------------------------------------------------------------------------
struct alignas(16) GpuBillboardParticle
{
  float    _PosAndSize[4] = { 0.0f, 0.0f, 0.0f, 0.1f }; // worldPos.xyz, halfSize
  float    _AxisRight[4]  = { 1.0f, 0.0f, 0.0f, 0.0f }; // worldRight.xyz, softInvFade
  float    _AxisUp[4]     = { 0.0f, 1.0f, 0.0f, 0.0f }; // worldUp.xyz, pad
  float    _ColorHdr[4]   = { 1.0f, 1.0f, 1.0f, 1.0f }; // linear HDR rgb, opacity
  uint32_t _TexIdx        = 0xFFFFFFFFu;
  uint32_t _Flags         = 0u; // bit 0: Additive
  uint32_t _AtlasPacked   = 0u; // cols[0..7] | rows[8..15] | tile[16..31]
  uint32_t _Pad1          = 0u;
};
static_assert(sizeof(GpuBillboardParticle) == 80u, "GpuBillboardParticle must be 80 bytes");

struct alignas(16) GpuMeshParticle
{
  Mat4x4   _WorldMatrix      = Mat4x4(1.0f);
  float    _ColorAndRough[4] = { 1.0f, 1.0f, 1.0f, 0.6f };
  uint32_t _VertexOffset     = 0u;
  uint32_t _TexIdx           = 0xFFFFFFFFu;
  uint32_t _Pad0             = 0u;
  uint32_t _Pad1             = 0u;
};
static_assert(sizeof(GpuMeshParticle) == 96u, "GpuMeshParticle must be 96 bytes");

// ----------------------------------------------------------------------------
// ParticleSystem
// Deterministic SoA CPU particle simulator + GPU render passes for both
// soft-depth HDR billboards/streaks and depth-tested 3D mesh particles.
// ----------------------------------------------------------------------------
class ParticleSystem
{
public:

  static constexpr uint32_t kDefaultMaxParticles = 16384u;

  ParticleSystem() = default;
  ~ParticleSystem();

  ParticleSystem( const ParticleSystem & ) = delete;
  ParticleSystem & operator=( const ParticleSystem & ) = delete;

  bool Initialize(
    Gpu::Device &        iDevice,
    Gpu::SlangCompiler * iCompiler     = nullptr,
    uint32_t             iMaxParticles = kDefaultMaxParticles,
    std::string *        oError        = nullptr );
  void Shutdown();
  bool IsInitialized() const noexcept { return _Initialized; }

  void Reserve( uint32_t iMaxParticles );
  uint32_t GetMaxParticles() const noexcept { return _MaxParticles; }
  uint32_t ActiveParticleCount() const noexcept { return _AliveCount; }
  uint32_t LastRenderedBillboardCount() const noexcept { return _LastBillboardCount; }
  uint32_t LastRenderedMeshParticleCount() const noexcept { return _LastMeshCount; }

  void SetRandomSeed( uint32_t iSeed ) noexcept { _RngState = ( iSeed != 0u ) ? iSeed : 0x9E3779B9u; }

  // Preset dictionary
  void RegisterPreset( const ParticlePresetDesc & iPreset );
  const ParticlePresetDesc * FindPreset( const std::string & iName ) const;

  // Imperative burst / continuous spawning
  uint32_t SpawnBurst(
    const ParticlePresetDesc & iPreset,
    const Vec3 &               iOrigin,
    const Vec3 &               iDirection     = Vec3(0.0f, 1.0f, 0.0f),
    uint32_t                   iOverrideCount = 0u,
    const Assets::Registry *   iRegistry      = nullptr );

  uint32_t SpawnBurstByName(
    const std::string &      iPresetName,
    const Vec3 &             iOrigin,
    const Vec3 &             iDirection     = Vec3(0.0f, 1.0f, 0.0f),
    uint32_t                 iOverrideCount = 0u,
    const Assets::Registry * iRegistry      = nullptr );

  // Evaluates active World::ParticleEmitterComponent instances
  void EmitFromWorld(
    World::EntityWorld &     ioWorld,
    const Assets::Registry * iRegistry,
    float                    iDeltaTime );

  // Advances SoA simulation by iDeltaTime (zero heap allocations)
  void Step( float iDeltaTime );
  void ClearParticles();

  // Records "Deferred_Particles_Meshes" (depth-tested 3D debris/gibs/casings)
  // followed by "Deferred_Particles_Billboards" (soft-depth HDR premul + additive quads)
  // into linear rtHdr prior to tone-mapping.
  void RecordPasses(
    Gpu::RenderGraph &         ioGraph,
    const GpuScene &           iScene,
    const DeferredCameraData & iCamera,
    uint32_t                   iWidth,
    uint32_t                   iHeight,
    Gpu::TextureHandle         iHdrColorTex,
    Gpu::TextureHandle         iDepthTex,
    uint32_t                   iPointSamplerIdx );

private:

  float NextRandom01() noexcept;
  float NextRandomRange( float iMin, float iMax ) noexcept;

  struct MeshDrawBatch
  {
    uint32_t _MeshIndex          = 0u;
    uint32_t _IndexOffset        = 0u;
    uint32_t _IndexCount         = 0u;
    uint32_t _FirstParticleIndex = 0u;
    uint32_t _InstanceCount      = 0u;
  };

  static constexpr uint32_t kBufferRingSize = 4u;

  Gpu::Device * _Device             = nullptr;
  bool          _Initialized        = false;
  uint32_t      _MaxParticles       = kDefaultMaxParticles;
  uint32_t      _AliveCount         = 0u;
  uint32_t      _RngState           = 0x12345678u;
  uint32_t      _LastBillboardCount = 0u;
  uint32_t      _LastMeshCount      = 0u;

  std::unordered_map<std::string, ParticlePresetDesc> _Presets;

  // Contiguous SoA CPU simulation arrays (pre-allocated to _MaxParticles)
  std::vector<float>    _PosX, _PosY, _PosZ;
  std::vector<float>    _VelX, _VelY, _VelZ;
  std::vector<float>    _GravX, _GravY, _GravZ;
  std::vector<float>    _Drag;
  std::vector<float>    _Age;
  std::vector<float>    _InvLifetime;
  std::vector<float>    _StartSize;
  std::vector<float>    _EndSize;
  std::vector<float>    _Angle;
  std::vector<float>    _SpinSpeed;
  std::vector<float>    _AxisX, _AxisY, _AxisZ; // 3D tumble axis for mesh particles
  std::vector<float>    _StretchFactor;
  std::vector<float>    _SoftFadeDist;
  std::vector<float>    _FloorY;
  std::vector<float>    _Restitution;
  std::vector<float>    _Friction;
  std::vector<float>    _StartR, _StartG, _StartB, _StartA;
  std::vector<float>    _EndR, _EndG, _EndB, _EndA;
  std::vector<float>    _Roughness;
  std::vector<uint8_t>  _RenderMode;
  std::vector<uint8_t>  _BlendMode;
  std::vector<uint8_t>  _BurstPhase; // Stable across particle compaction. 0xff keeps full density.
  std::vector<uint8_t>  _FloorBounce;
  std::vector<uint32_t> _AtlasPacked; // cols[0..7] | rows[8..15] | (tile+1)[16..31] (0 = auto animate)
  std::vector<uint64_t> _TexHandleU64;
  std::vector<uint64_t> _MeshHandleU64;

  // Frame staging Scratch (reused across frames without realloc)
  std::vector<GpuBillboardParticle> _StagingPremulBillboards;
  std::vector<GpuBillboardParticle> _StagingAdditiveBillboards;
  std::vector<GpuBillboardParticle> _StagingAllBillboards;
  std::vector<GpuMeshParticle>      _StagingMeshParticles;
  std::vector<MeshDrawBatch>        _StagingMeshBatches;

  // GPU pipelines & ring-buffered BDA SSBOs
  Gpu::PipelineHandle _BillboardPremulPipe;
  Gpu::PipelineHandle _BillboardAdditivePipe;
  Gpu::PipelineHandle _MeshParticlePipe;

  Gpu::BufferHandle   _ParamsBuffers[kBufferRingSize];
  Gpu::BufferHandle   _BillboardBuffers[kBufferRingSize];
  uint64_t            _BillboardCapBytes[kBufferRingSize] = {};
  Gpu::BufferHandle   _MeshBuffers[kBufferRingSize];
  uint64_t            _MeshCapBytes[kBufferRingSize] = {};
  uint32_t            _RingIndex = 0u;
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_ParticleSystem_ */
