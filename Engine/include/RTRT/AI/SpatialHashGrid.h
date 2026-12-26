#ifndef _RTRT_AI_SpatialHashGrid_
#define _RTRT_AI_SpatialHashGrid_

#include <RTRT/Core/Handle.h>
#include <RTRT/Render/DebugDrawPass.h>

#include "MathUtil.h"

#include <array>
#include <cstdint>
#include <vector>

namespace RTRT::AI
{

// ----------------------------------------------------------------------------
// SpatialAgent
// Lightweight crowd record inserted into SpatialHashGrid each simulation tick.
// ----------------------------------------------------------------------------
struct SpatialAgent
{
  Core::EntityHandle _Entity;
  Vec3               _Position  = Vec3(0.0f);
  float              _Radius    = 0.5f;
  uint32_t           _GroupMask = 1u;
};

// ----------------------------------------------------------------------------
// SpatialHashGrid
// Zero-allocation counting-sort 2.5D spatial hash for O(1) neighbor lookups
// and crowd separation across 100-500+ agents.
// ----------------------------------------------------------------------------
class SpatialHashGrid
{
public:
  static constexpr uint32_t kBucketCount = 4096u;
  static constexpr uint32_t kBucketMask  = kBucketCount - 1u;

  explicit SpatialHashGrid( float iCellSize = 3.0f );
  ~SpatialHashGrid() = default;

  void  SetCellSize( float iCellSize ) noexcept;
  float GetCellSize() const noexcept { return _CellSize; }

  // Pre-allocates internal agent/index buffers so subsequent Rebuild() calls perform zero heap allocations.
  void   Reserve( uint32_t iMaxAgents );
  size_t ReservedCapacity() const noexcept { return _SortedIndices.capacity(); }

  void Clear() noexcept;

  // O(N) counting-sort rebuild over iAgents[0..iCount-1].
  void Rebuild( const SpatialAgent * iAgents, uint32_t iCount );
  void Rebuild( const std::vector<SpatialAgent> & iAgents )
  {
    Rebuild(iAgents.empty() ? nullptr : iAgents.data(), static_cast<uint32_t>(iAgents.size()));
  }

  uint32_t                        AgentCount() const noexcept { return static_cast<uint32_t>(_Agents.size()); }
  const std::vector<SpatialAgent> & Agents() const noexcept { return _Agents; }

  // Collects indices into Agents() whose circle (XZ, _Radius) overlaps the disk (iCenter.xz, iRadius)
  // and lies within iMaxVerticalDelta of iCenter.y.
  uint32_t QueryDisk( const Vec3 & iCenter,
                      float iRadius,
                      std::vector<uint32_t> & oAgentIndices,
                      uint32_t iGroupMask = 0xFFFFFFFFu,
                      float iMaxVerticalDelta = 2.5f ) const;

  // Computes a smooth XZ crowd separation push vector for agent iAgentIdx against nearby neighbors.
  Vec3 ComputeSeparation( uint32_t iAgentIdx,
                          float iPaddingScale = 1.15f,
                          uint32_t iMaxNeighbors = 12u,
                          uint32_t iGroupMask = 0xFFFFFFFFu,
                          float iMaxVerticalDelta = 2.2f ) const;

  void EmitDebugPrimitives( Render::DebugDrawPass & ioDebugDraw,
                            const Vec4 & iColor = Vec4(1.0f, 0.75f, 0.15f, 0.65f) ) const;

private:
  int32_t  WorldToCell( float iCoord ) const noexcept;
  uint32_t HashCell( int32_t iCx, int32_t iCz ) const noexcept;
  int64_t  PackCell( int32_t iCx, int32_t iCz ) const noexcept;

  float                                   _CellSize       = 3.0f;
  float                                   _InvCellSize    = 1.0f / 3.0f;
  float                                   _MaxAgentRadius = 0.5f;

  std::vector<SpatialAgent>               _Agents;
  std::vector<uint32_t>                   _AgentBuckets;
  std::vector<int64_t>                    _AgentPackedCells;
  std::vector<uint32_t>                   _SortedIndices;
  std::vector<int64_t>                    _SortedPackedCells;

  std::array<uint32_t, kBucketCount>      _BucketCounts      = {};
  std::array<uint32_t, kBucketCount + 1u> _BucketStarts      = {};
  std::array<uint32_t, kBucketCount>      _BucketWriteCursor = {};
};

} // namespace RTRT::AI

#endif /* _RTRT_AI_SpatialHashGrid_ */
