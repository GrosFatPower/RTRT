#include <RTRT/AI/SpatialHashGrid.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace RTRT::AI
{

// ----------------------------------------------------------------------------
// CTOR & Configuration
// ----------------------------------------------------------------------------
SpatialHashGrid::SpatialHashGrid( float iCellSize )
{
  SetCellSize(iCellSize);
}

void SpatialHashGrid::SetCellSize( float iCellSize ) noexcept
{
  _CellSize    = std::max(0.25f, iCellSize);
  _InvCellSize = 1.0f / _CellSize;
}

void SpatialHashGrid::Reserve( uint32_t iMaxAgents )
{
  _Agents.reserve(iMaxAgents);
  _AgentBuckets.reserve(iMaxAgents);
  _AgentPackedCells.reserve(iMaxAgents);
  _SortedIndices.reserve(iMaxAgents);
  _SortedPackedCells.reserve(iMaxAgents);
}

void SpatialHashGrid::Clear() noexcept
{
  _Agents.clear();
  _AgentBuckets.clear();
  _AgentPackedCells.clear();
  _SortedIndices.clear();
  _SortedPackedCells.clear();
  _BucketCounts.fill(0u);
  _BucketStarts.fill(0u);
  _MaxAgentRadius = 0.0f;
}

int32_t SpatialHashGrid::WorldToCell( float iCoord ) const noexcept
{
  return static_cast<int32_t>(std::floor(iCoord * _InvCellSize));
}

uint32_t SpatialHashGrid::HashCell( int32_t iCx, int32_t iCz ) const noexcept
{
  const uint32_t ux = static_cast<uint32_t>(iCx);
  const uint32_t uz = static_cast<uint32_t>(iCz);
  return ( ( ux * 73856093u ) ^ ( uz * 19349663u ) ) & kBucketMask;
}

int64_t SpatialHashGrid::PackCell( int32_t iCx, int32_t iCz ) const noexcept
{
  return ( static_cast<int64_t>(iCx) << 32 ) | static_cast<uint32_t>(iCz);
}

// ----------------------------------------------------------------------------
// O(N) Counting-Sort Rebuild (Zero Heap Allocations Once Reserved)
// ----------------------------------------------------------------------------
void SpatialHashGrid::Rebuild( const SpatialAgent * iAgents, uint32_t iCount )
{
  _BucketCounts.fill(0u);
  _MaxAgentRadius = 0.0f;

  if ( !iAgents || ( iCount == 0u ) )
  {
    _Agents.clear();
    _AgentBuckets.clear();
    _AgentPackedCells.clear();
    _SortedIndices.clear();
    _SortedPackedCells.clear();
    _BucketStarts.fill(0u);
    return;
  }

  _Agents.assign(iAgents, iAgents + iCount);
  _AgentBuckets.resize(iCount);
  _AgentPackedCells.resize(iCount);
  _SortedIndices.resize(iCount);
  _SortedPackedCells.resize(iCount);

  // Pass 1: Hash cell coordinates and count bucket occupancies
  for ( uint32_t i = 0u; i < iCount; ++i )
  {
    const SpatialAgent & a = _Agents[i];
    _MaxAgentRadius = std::max(_MaxAgentRadius, a._Radius);

    const int32_t  cx     = WorldToCell(a._Position.x);
    const int32_t  cz     = WorldToCell(a._Position.z);
    const uint32_t bucket = HashCell(cx, cz);

    _AgentBuckets[i]     = bucket;
    _AgentPackedCells[i] = PackCell(cx, cz);
    ++_BucketCounts[bucket];
  }

  // Pass 2: Prefix sum over bucket counts
  uint32_t running = 0u;
  for ( uint32_t b = 0u; b < kBucketCount; ++b )
  {
    _BucketStarts[b]      = running;
    _BucketWriteCursor[b] = running;
    running += _BucketCounts[b];
  }
  _BucketStarts[kBucketCount] = running;

  // Pass 3: Scatter agent indices into contiguous bucket slices
  for ( uint32_t i = 0u; i < iCount; ++i )
  {
    const uint32_t b   = _AgentBuckets[i];
    const uint32_t dst = _BucketWriteCursor[b]++;
    _SortedIndices[dst]     = i;
    _SortedPackedCells[dst] = _AgentPackedCells[i];
  }
}

// ----------------------------------------------------------------------------
// QueryDisk
// ----------------------------------------------------------------------------
uint32_t SpatialHashGrid::QueryDisk( const Vec3 & iCenter,
                                     float iRadius,
                                     std::vector<uint32_t> & oAgentIndices,
                                     uint32_t iGroupMask,
                                     float iMaxVerticalDelta ) const
{
  oAgentIndices.clear();
  if ( _Agents.empty() || ( iRadius < 0.0f ) || ( iGroupMask == 0u ) )
    return 0u;

  const float searchExtent = iRadius + _MaxAgentRadius;
  const int32_t minCx = WorldToCell(iCenter.x - searchExtent);
  const int32_t maxCx = WorldToCell(iCenter.x + searchExtent);
  const int32_t minCz = WorldToCell(iCenter.z - searchExtent);
  const int32_t maxCz = WorldToCell(iCenter.z + searchExtent);

  for ( int32_t cz = minCz; cz <= maxCz; ++cz )
  {
    for ( int32_t cx = minCx; cx <= maxCx; ++cx )
    {
      const uint32_t bucket     = HashCell(cx, cz);
      const int64_t  targetCell = PackCell(cx, cz);
      const uint32_t begin      = _BucketStarts[bucket];
      const uint32_t end        = _BucketStarts[bucket + 1u];

      for ( uint32_t slot = begin; slot < end; ++slot )
      {
        if ( _SortedPackedCells[slot] != targetCell )
          continue;

        const uint32_t agentIdx = _SortedIndices[slot];
        const SpatialAgent & a  = _Agents[agentIdx];
        if ( ( a._GroupMask & iGroupMask ) == 0u )
          continue;
        if ( std::fabs(a._Position.y - iCenter.y) > iMaxVerticalDelta )
          continue;

        const float dx       = a._Position.x - iCenter.x;
        const float dz       = a._Position.z - iCenter.z;
        const float combined = iRadius + std::max(0.0f, a._Radius);
        if ( ( dx * dx + dz * dz ) <= ( combined * combined ) )
          oAgentIndices.push_back(agentIdx);
      }
    }
  }

  return static_cast<uint32_t>(oAgentIndices.size());
}

// ----------------------------------------------------------------------------
// ComputeSeparation
// ----------------------------------------------------------------------------
Vec3 SpatialHashGrid::ComputeSeparation( uint32_t iAgentIdx,
                                         float iPaddingScale,
                                         uint32_t iMaxNeighbors,
                                         uint32_t iGroupMask,
                                         float iMaxVerticalDelta ) const
{
  if ( ( iAgentIdx >= _Agents.size() ) || ( iMaxNeighbors == 0u ) || ( iGroupMask == 0u ) )
    return Vec3(0.0f);

  const SpatialAgent & self = _Agents[iAgentIdx];
  const float padScale      = std::max(0.1f, iPaddingScale);
  const float searchExtent  = ( self._Radius + _MaxAgentRadius ) * padScale;

  const int32_t minCx = WorldToCell(self._Position.x - searchExtent);
  const int32_t maxCx = WorldToCell(self._Position.x + searchExtent);
  const int32_t minCz = WorldToCell(self._Position.z - searchExtent);
  const int32_t maxCz = WorldToCell(self._Position.z + searchExtent);

  Vec3 pushAccum(0.0f);
  uint32_t considered = 0u;

  for ( int32_t cz = minCz; ( cz <= maxCz ) && ( considered < iMaxNeighbors ); ++cz )
  {
    for ( int32_t cx = minCx; ( cx <= maxCx ) && ( considered < iMaxNeighbors ); ++cx )
    {
      const uint32_t bucket     = HashCell(cx, cz);
      const int64_t  targetCell = PackCell(cx, cz);
      const uint32_t begin      = _BucketStarts[bucket];
      const uint32_t end        = _BucketStarts[bucket + 1u];

      for ( uint32_t slot = begin; ( slot < end ) && ( considered < iMaxNeighbors ); ++slot )
      {
        if ( _SortedPackedCells[slot] != targetCell )
          continue;

        const uint32_t otherIdx = _SortedIndices[slot];
        if ( otherIdx == iAgentIdx )
          continue;

        const SpatialAgent & other = _Agents[otherIdx];
        if ( ( other._GroupMask & iGroupMask ) == 0u )
          continue;
        if ( std::fabs(other._Position.y - self._Position.y) > iMaxVerticalDelta )
          continue;

        const float minSep = std::max(0.02f, ( self._Radius + other._Radius ) * padScale);
        const float dx     = self._Position.x - other._Position.x;
        const float dz     = self._Position.z - other._Position.z;
        const float distSq = dx * dx + dz * dz;
        if ( distSq >= ( minSep * minSep ) )
          continue;

        ++considered;
        const float dist = std::sqrt(distSq);
        Vec3 dir(0.0f);
        if ( dist > 1e-4f )
        {
          dir = Vec3(dx / dist, 0.0f, dz / dist);
        }
        else
        {
          // Deterministic golden-angle symmetry breaker when two agents spawn at identical XZ
          const float angle = static_cast<float>(iAgentIdx * 2654435761u ^ otherIdx) * 2.39996323f;
          dir = Vec3(std::cos(angle), 0.0f, std::sin(angle));
        }

        const float weight = ( minSep - dist ) / minSep;
        pushAccum += dir * weight;
      }
    }
  }

  return pushAccum;
}

// ----------------------------------------------------------------------------
// EmitDebugPrimitives
// ----------------------------------------------------------------------------
void SpatialHashGrid::EmitDebugPrimitives( Render::DebugDrawPass & ioDebugDraw,
                                           const Vec4 & iColor ) const
{
  for ( const SpatialAgent & a : _Agents )
    ioDebugDraw.AddWireSphere(a._Position + Vec3(0.0f, 0.1f, 0.0f), a._Radius, iColor, 12u, 1.4f, 0.25f);
}

} // namespace RTRT::AI
