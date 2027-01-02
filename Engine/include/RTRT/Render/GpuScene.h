#ifndef _RTRT_Render_GpuScene_
#define _RTRT_Render_GpuScene_

#include "RTRT/Assets/Registry.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"
#include "RTRT/Render/FramePacket.h"
#include "RTRT/Render/GpuSceneTypes.h"
#include "RTRT/World/EntityWorld.h"
#include "WaterSettings.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace RTRT
{
class Scene;
}

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GpuScene
// Unified Vulkan 1.3 GPU scene representation shared across DeferredPipeline,
// PathTracerPipeline, and Photo Mode without reloading geometry or textures.
// ----------------------------------------------------------------------------

class GpuScene
{
public:

  GpuScene() = default;
  ~GpuScene();

  GpuScene( const GpuScene & ) = delete;
  GpuScene & operator=( const GpuScene & ) = delete;

  bool Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler = nullptr, std::string * oError = nullptr );
  void ClearScene();
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  // Incremental delta upload from Render::Extractor output + Assets::Registry
  bool SyncFromFramePacket(
    const FramePacket &        iPacket,
    const Assets::Registry &   iRegistry,
    const World::EntityWorld * iWorld = nullptr );

  // Direct incremental upload from legacy RTRT::Scene + DirtyState bitmask
  // (used by FpsGame, TetrisGame, and RenderRegression during Phase 4 -> 5 transition)
  bool SyncFromLegacyScene(
    RTRT::Scene & iScene,
    unsigned long iDirtyStates,
    bool &        oOutNeedFullAccelBuild,
    bool &        oOutNeedTlasUpdate );

  void SyncWaterSurfaces( const RTRT::Scene & iScene );

  // Injects (or clears when nullptr) an atmosphere-driven DistantLight at GPU light index 0
  // without mutating Scene::_Lights.
  void SetInjectedSunLight( const RTRT::Light * iSunLight );

  // Enqueues GPU compute skinning for active skinned instances this frame
  void RecordSkinningPasses( Gpu::RenderGraph & ioGraph );

  // Immediately dispatches pending GPU compute skinning jobs and clears the queue
  // (used prior to building exact posed ray-tracing BLASes).
  bool ExecutePendingSkinningImmediate();

  const GpuSceneAddresses & GetAddresses() const { return _Addresses; }

  Gpu::BufferHandle  GetVertexBuffer()      const { return _VertexBuffer; }
  Gpu::BufferHandle  GetIndexBuffer()       const { return _IndexBuffer; }
  Gpu::BufferHandle  GetSkinVertexBuffer()  const { return _SkinVertexBuffer; }
  Gpu::BufferHandle  GetMeshHeaderBuffer()  const { return _MeshHeaderRing.Active(); }
  Gpu::BufferHandle  GetMaterialBuffer()    const { return _MaterialRing.Active(); }
  Gpu::BufferHandle  GetInstanceBuffer()    const { return _InstanceRing.Active(); }
  Gpu::BufferHandle  GetLightBuffer()       const { return _LightRing.Active(); }
  Gpu::SamplerHandle GetDefaultSampler()    const { return _DefaultSampler; }

  uint32_t GetMeshCount()          const { return static_cast<uint32_t>(_CpuMeshHeaders.size()); }
  uint32_t GetMaterialCount()      const { return static_cast<uint32_t>(_CpuMaterials.size()); }
  uint32_t GetInstanceCount()      const { return static_cast<uint32_t>(_CpuInstances.size()); }
  const std::vector<GpuLightData> & GetCpuLights() const { return _CpuLights; }
  uint32_t GetLightCount()         const { return static_cast<uint32_t>(_CpuLights.size()); }
  uint32_t GetTextureCount()       const { return static_cast<uint32_t>(_TextureMap.size()); }
  uint32_t GetActiveSkinJobCount() const { return static_cast<uint32_t>(_PendingSkinJobs.size()); }

  const std::vector<GpuInstanceData> &   GetCpuInstances()   const { return _CpuInstances; }
  const std::vector<GpuMaterialData> &   GetCpuMaterials()   const { return _CpuMaterials; }
  const std::vector<GpuVertex>       &   GetCpuVertices()    const { return _CpuVertices; }
  const std::vector<uint32_t>        &   GetCpuIndices()     const { return _CpuIndices; }
  const std::vector<GpuMeshHeader>   &   GetCpuMeshHeaders() const { return _CpuMeshHeaders; }
  const std::vector<RTRT::WaterSurface> & GetWaterSurfaces() const { return _WaterSurfaces; }

  uint32_t GetBindlessTextureIndex( Core::TextureHandle iHandle ) const;
  bool HasCompactVelocity( uint32_t iSlot ) const
  {
    return iSlot < _PoseHistory.size() && _PoseHistory[iSlot]._Compact;
  }
  uint32_t GetVelocityOffset( uint32_t iSlot ) const
  {
    return iSlot < _PoseHistory.size() ? _PoseHistory[iSlot]._VelocityOffset : 0u;
  }
  uint32_t GetMeshIndex( Core::MeshHandle iHandle ) const;
  uint32_t GetMaterialIndex( Core::MaterialHandle iHandle ) const;
  uint32_t GetInstanceIndex( Core::EntityHandle iEntity ) const;
  uint32_t GetInstanceVertexOffset( Core::EntityHandle iEntity ) const;
  uint32_t GetInstanceSkinnedVertexCapacity( Core::EntityHandle iEntity ) const;

private:

  struct PoseHistory
  {
    float _Seconds = 0.0f;
    uint32_t _VelocityOffset = 0u;
    bool _Compact = false;
  };
  std::vector<PoseHistory> _PoseHistory;

  struct SkinJob
  {
    uint32_t _SrcVertexOffset     = 0u;
    uint32_t _SkinVertexOffset    = 0u;
    uint32_t _DstVertexOffset     = 0u;
    uint32_t _VertexCount         = 0u;
    uint32_t _BoneMatrixOffset    = 0u;
    bool     _Compact = false;
    float    _InversePoseSeconds  = 0.0f;
    uint32_t _BoneCount           = 0u;
  };

  void UploadTextureAsset( Core::TextureHandle iHandle, const Assets::Texture & iTex );
  void UploadEnvMapAsset( Core::EnvMapHandle iHandle, const Assets::EnvMap & iEnvMap );
  void AppendMeshAsset( Core::MeshHandle iHandle, const Assets::Mesh & iMesh );
  void UploadOrUpdateMaterial( Core::MaterialHandle iHandle, const Assets::Material & iMat );

  static constexpr uint32_t kBufferRingSize = 4u;

  struct RingBuffer
  {
    Gpu::BufferHandle _Buffers[kBufferRingSize];
    uint64_t          _Capacities[kBufferRingSize] = {};
    uint32_t          _ActiveSlot = 0u;

    Gpu::BufferHandle Active() const { return _Buffers[_ActiveSlot]; }
  };

  bool EnsureBufferCapacity(
    Gpu::BufferHandle & ioBuffer,
    uint64_t &          ioCapacityBytes,
    uint64_t            iRequiredBytes,
    Gpu::BufferUsage    iUsage,
    Gpu::MemoryUsage    iMemUsage );

  bool EnsureVertexBufferCapacityPreservingGpu( uint64_t iRequiredBytes );

  bool UploadRingBuffer(
    RingBuffer &     ioRing,
    const void *     iData,
    uint64_t         iBytes,
    Gpu::BufferUsage iUsage );

  void DestroyRingBuffer( RingBuffer & ioRing );

  void FlushGpuBuffers();
  void RefreshAddresses();

  Gpu::Device *        _Device      = nullptr;
  bool                 _Initialized = false;

  // Mega-buffers & ring-buffered per-frame CpuToGpu SSBOs
  Gpu::BufferHandle    _VertexBuffer;
  uint64_t             _VertexCapacityBytes = 0u;
  Gpu::BufferHandle    _IndexBuffer;
  uint64_t             _IndexCapacityBytes = 0u;
  Gpu::BufferHandle    _SkinVertexBuffer;
  uint64_t             _SkinVertexCapacityBytes = 0u;
  RingBuffer           _MeshHeaderRing;
  RingBuffer           _MaterialRing;
  RingBuffer           _InstanceRing;
  RingBuffer           _LightRing;
  RingBuffer           _BoneMatrixRing;

  Gpu::SamplerHandle   _DefaultSampler;
  Gpu::PipelineHandle  _SkinningPipeline;

  // Bindless textures & EnvMap
  std::unordered_map<uint64_t, Gpu::TextureHandle> _TextureMap;
  Gpu::TextureHandle   _EnvMapTexture;
  Gpu::TextureHandle   _EnvMapCdfTexture;
  Core::EnvMapHandle   _CurrentEnvMap;

  void RebuildEffectiveLights();

  // CPU mirrors for incremental packing & upload
  std::vector<GpuVertex>       _CpuVertices;
  std::vector<uint32_t>        _CpuIndices;
  std::vector<GpuSkinVertex>   _CpuSkinVertices;
  std::vector<GpuMeshHeader>   _CpuMeshHeaders;
  std::vector<GpuMaterialData> _CpuMaterials;
  std::vector<GpuInstanceData> _CpuInstances;
  std::vector<GpuLightData>      _BaseCpuLights;
  std::vector<GpuLightData>      _CpuLights;
  bool                           _HasInjectedSunLight = false;
  GpuLightData                   _InjectedSunLight;
  std::vector<Mat4x4>            _CpuBoneMatrices;
  std::vector<SkinJob>           _PendingSkinJobs;
  std::vector<RTRT::WaterSurface> _WaterSurfaces;

  // Handle -> slot mappings
  std::unordered_map<uint64_t, uint32_t> _MeshToIndex;
  std::unordered_map<uint64_t, uint32_t> _MaterialToIndex;
  std::unordered_map<uint64_t, uint32_t> _EntityToInstanceSlot;
  std::unordered_map<uint64_t, uint32_t> _EntityToSkinnedVertexOffset;
  std::unordered_map<uint64_t, uint32_t> _EntityToSkinnedVertexCapacity;

  struct FreeSkinnedSlice
  {
    uint32_t _Offset   = 0u;
    uint32_t _Capacity = 0u;
  };
  struct VertexUploadSpan
  {
    uint32_t _Offset = 0u;
    uint32_t _Count  = 0u;
  };
  std::vector<FreeSkinnedSlice> _FreeSkinnedSlices;
  std::vector<VertexUploadSpan> _DirtyVertexSpans;
  uint64_t                      _RequiredVertexBufferBytes = 0u;

  // Legacy Scene incremental sync state
  std::vector<uint8_t>  _LegacyMeshSingleIndexed;
  std::vector<uint32_t> _LegacyMeshIndexCounts;
  std::vector<uint32_t> _LegacyMeshVertexCounts;
  std::vector<uint64_t> _LegacyMeshContentHashes;
  size_t                _LegacyTextureCount = 0u;
  bool                  _LegacyEnvSynced    = false;

  bool _VerticesDirty   = false;
  bool _IndicesDirty    = false;
  bool _SkinVertsDirty  = false;
  bool _MeshHeadersDirty = false;
  bool _MaterialsDirty  = false;
  bool _InstancesDirty  = false;
  bool _LightsDirty     = false;

  GpuSceneAddresses _Addresses;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_GpuScene_
