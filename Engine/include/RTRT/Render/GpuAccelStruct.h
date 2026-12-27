#ifndef _RTRT_Render_GpuAccelStruct_
#define _RTRT_Render_GpuAccelStruct_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Render/GpuScene.h"

#include "MathUtil.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Compute BVH GPU Buffer Layouts (match Shaders/Slang/Core/ComputeBvhTracer.slang)
// ----------------------------------------------------------------------------

struct alignas(16) GpuBvhNode
{
  float    _Min[3]    = { 0.0f, 0.0f, 0.0f };
  uint32_t _LeftFirst = 0u; // if _Count > 0: first primitive idx; else left child node idx (right = left + 1)

  float    _Max[3]    = { 0.0f, 0.0f, 0.0f };
  uint32_t _Count     = 0u; // 0 = internal node, > 0 = leaf primitive count
};
static_assert(sizeof(GpuBvhNode) == 32u, "GpuBvhNode must be 32 bytes");

struct alignas(16) GpuBvhInstance
{
  Mat4x4   _InvWorldMatrix = Mat4x4(1.0f);

  uint32_t _BlasNodeOffset = 0u;
  uint32_t _BlasTriOffset  = 0u;
  uint32_t _VertexOffset   = 0u;
  uint32_t _IndexOffset    = 0u;

  uint32_t _InstanceIndex  = 0u;
  uint32_t _Mask           = 0xFFu;
  uint32_t _Pad0           = 0u;
  uint32_t _Pad1           = 0u;
};
static_assert(sizeof(GpuBvhInstance) == 96u, "GpuBvhInstance must be 96 bytes");

struct alignas(16) GpuComputeBvhAddresses
{
  uint64_t _TlasNodesAddr       = 0u;
  uint64_t _TlasInstIndicesAddr = 0u;
  uint64_t _BvhInstancesAddr    = 0u;
  uint64_t _BlasNodesAddr       = 0u;
  uint64_t _BlasTriIndicesAddr  = 0u;
  uint32_t _TlasNodeCount       = 0u;
  uint32_t _BvhInstanceCount    = 0u;
};
static_assert(sizeof(GpuComputeBvhAddresses) == 48u, "GpuComputeBvhAddresses must be 48 bytes");

// ----------------------------------------------------------------------------
// SkinnedAccelMode
// FastBindPoseProxy: real-time 60 FPS horde mode; reuses immutable bind-pose
//                    BLASes so per-frame UpdateTlas() never rebuilds 300 BLASes.
// ExactPosedBlas:    Photo Mode / exact RT mode; builds per-instance posed BLASes
//                    from GpuScene's GPU-skinned vertex slices.
// ----------------------------------------------------------------------------
enum class SkinnedAccelMode : uint8_t
{
  FastBindPoseProxy = 0,
  ExactPosedBlas
};

// ----------------------------------------------------------------------------
// GpuAccelStruct
// Maintains BOTH Vulkan Hardware RT (VK_KHR_acceleration_structure BLAS/TLAS)
// and a permanent Compute BVH SSBO hierarchy from the shared GpuScene.
// ----------------------------------------------------------------------------

class GpuAccelStruct
{
public:

  GpuAccelStruct();
  ~GpuAccelStruct();

  GpuAccelStruct( const GpuAccelStruct & ) = delete;
  GpuAccelStruct & operator=( const GpuAccelStruct & ) = delete;

  bool Initialize( Gpu::Device & iDevice, std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const { return _Initialized; }

  // Full rebuild of BLASes (per mesh) and TLAS (per visible instance).
  // When iDeferComputeBvhIfHwAvailable is true and HW RT is active, the CPU Compute BVH
  // build is deferred until EnsureComputeBvh() is called (e.g. if user switches to ComputeBvh).
  bool Build(
    const GpuScene & iScene,
    std::string *    oError                        = nullptr,
    bool             iDeferComputeBvhIfHwAvailable = false );

  // Fast per-frame TLAS update (reuses existing static BLASes)
  bool UpdateTlas( const GpuScene & iScene, std::string * oError = nullptr );

  // Builds exact per-instance BLASes for active GPU-skinned instances from GpuScene's
  // posed vertex buffer (used by freeze-frame Path-Traced Photo Mode & exact posed RT).
  bool BuildExactSkinnedBlas( const GpuScene & iScene, std::string * oError = nullptr );

  void             SetSkinnedAccelMode( SkinnedAccelMode iMode ) noexcept { _SkinnedAccelMode = iMode; }
  SkinnedAccelMode GetSkinnedAccelMode() const noexcept { return _SkinnedAccelMode; }
  bool             HasExactSkinnedBlas() const noexcept { return !_InstanceExactComputeBlas.empty() || _HasExactHwSkinnedBlas; }

  // Builds the Compute BVH on demand if it was deferred during Build()
  bool EnsureComputeBvh( const GpuScene & iScene ) const;

  // Compute BVH accessors (always available on any Vulkan 1.3 GPU)
  const GpuComputeBvhAddresses & GetComputeBvhAddresses() const { return _ComputeAddresses; }
  Gpu::BufferHandle GetTlasNodesBuffer()       const { return _TlasNodesBuffer; }
  Gpu::BufferHandle GetTlasInstIndicesBuffer() const { return _TlasInstIndicesBuffer; }
  Gpu::BufferHandle GetBvhInstancesBuffer()    const { return _BvhInstancesBuffer; }
  Gpu::BufferHandle GetBlasNodesBuffer()       const { return _BlasNodesBuffer; }
  Gpu::BufferHandle GetBlasTriIndicesBuffer()  const { return _BlasTriIndicesBuffer; }

  uint32_t GetComputeBlasNodeCount() const { return static_cast<uint32_t>(_CpuBlasNodes.size()); }
  uint32_t GetComputeTlasNodeCount() const { return static_cast<uint32_t>(_CpuTlasNodes.size()); }

  // Hardware RT accessors (valid when DeviceFeatures::_HasAccelerationStructure is true)
  bool     HasHwTlas() const;
  uint64_t GetHwTlasDeviceAddress() const;
  uint32_t GetHwBlasCount() const;

private:

  struct BlasRange
  {
    uint32_t _NodeOffset   = 0u;
    uint32_t _TriOffset    = 0u;
    uint32_t _VertexOffset = 0u;
    Vec3     _LocalMin     = Vec3(0.0f);
    Vec3     _LocalMax     = Vec3(0.0f);
    bool     _Valid        = false;
  };

  bool BuildComputeBlas( const GpuScene & iScene ) const;
  bool BuildExactComputeSkinnedBlas( const GpuScene & iScene ) const;
  bool BuildComputeTlas( const GpuScene & iScene ) const;
  bool BuildHwBlas( const GpuScene & iScene, std::string * oError );
  bool BuildHwTlas( const GpuScene & iScene, std::string * oError );

  bool UploadStorageBuffer(
    Gpu::BufferHandle & ioBuffer,
    const void *        iData,
    uint64_t            iSizeBytes ) const;

  void RefreshComputeAddresses() const;

  Gpu::Device *                 _Device           = nullptr;
  bool                          _Initialized      = false;
  SkinnedAccelMode              _SkinnedAccelMode = SkinnedAccelMode::FastBindPoseProxy;
  bool                          _HasExactHwSkinnedBlas = false;

  // Compute BVH CPU mirrors & GPU buffers (mutable to support on-demand EnsureComputeBvh)
  mutable bool                        _ComputeBlasDirty = false;
  mutable std::vector<BlasRange>      _MeshBlasRanges;
  mutable std::vector<BlasRange>      _InstanceExactComputeBlas;
  mutable std::vector<GpuBvhNode>     _CpuBlasNodes;
  mutable std::vector<uint32_t>       _CpuBlasTriIndices;
  mutable std::vector<GpuBvhNode>     _CpuTlasNodes;
  mutable std::vector<uint32_t>       _CpuTlasInstIndices;
  mutable std::vector<GpuBvhInstance> _CpuBvhInstances;

  mutable Gpu::BufferHandle           _BlasNodesBuffer;
  mutable Gpu::BufferHandle           _BlasTriIndicesBuffer;
  mutable Gpu::BufferHandle           _TlasNodesBuffer;
  mutable Gpu::BufferHandle           _TlasInstIndicesBuffer;
  mutable Gpu::BufferHandle           _BvhInstancesBuffer;
  mutable GpuComputeBvhAddresses      _ComputeAddresses;

  // Hardware RT PIMPL (isolates VkAccelerationStructureKHR)
  struct HwImpl;
  std::unique_ptr<HwImpl>       _Hw;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_GpuAccelStruct_
