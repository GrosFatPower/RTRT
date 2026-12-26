#include <RTRT/AI/FlowField2D.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <queue>

namespace RTRT::AI
{

namespace
{

constexpr int32_t kDirX[8] = { -1,  0,  1, -1,  1, -1,  0,  1 };
constexpr int32_t kDirZ[8] = { -1, -1, -1,  0,  0,  1,  1,  1 };
constexpr float   kDirCost[8] = {
  1.41421356f, 1.0f, 1.41421356f,
  1.0f,              1.0f,
  1.41421356f, 1.0f, 1.41421356f
};
constexpr uint32_t kOppositeDir[8] = { 7u, 6u, 5u, 4u, 3u, 2u, 1u, 0u };

constexpr uint32_t kFlowMagic   = 0x31574C46u; // 'FLW1'
constexpr uint32_t kFlowVersion = 1u;

struct FlowFileHeader
{
  uint32_t _Magic    = kFlowMagic;
  uint32_t _Version  = kFlowVersion;
  float    _OriginX  = 0.0f;
  float    _OriginZ  = 0.0f;
  float    _CellSize = 1.0f;
  uint32_t _Width    = 0u;
  uint32_t _Height   = 0u;
};

} // namespace

// ----------------------------------------------------------------------------
// Clear & Basic Accessors
// ----------------------------------------------------------------------------
void FlowField2D::Clear()
{
  _OriginXZ    = Vec2(0.0f);
  _CellSize    = 1.0f;
  _InvCellSize = 1.0f;
  _Width       = 0u;
  _Height      = 0u;
  _Walkable.clear();
  _FloorY.clear();
  _WallCost.clear();
  _NeighborMask.clear();
  _IncomingMask.clear();
  _IntegrationCost.clear();
  _FlowDir.clear();
  _MinHeap.clear();
}

bool FlowField2D::WorldToCell( const Vec3 & iWorldPos, int32_t & oCx, int32_t & oCz ) const noexcept
{
  if ( !IsValid() )
    return false;
  oCx = static_cast<int32_t>(std::floor(( iWorldPos.x - _OriginXZ.x ) * _InvCellSize));
  oCz = static_cast<int32_t>(std::floor(( iWorldPos.z - _OriginXZ.y ) * _InvCellSize));
  return ( oCx >= 0 ) && ( oCz >= 0 ) &&
         ( static_cast<uint32_t>(oCx) < _Width ) &&
         ( static_cast<uint32_t>(oCz) < _Height );
}

Vec3 FlowField2D::CellCenterWorld( uint32_t iCx, uint32_t iCz ) const noexcept
{
  const float wx = _OriginXZ.x + ( static_cast<float>(iCx) + 0.5f ) * _CellSize;
  const float wz = _OriginXZ.y + ( static_cast<float>(iCz) + 0.5f ) * _CellSize;
  const float wy = IsCellWalkable(iCx, iCz) ? _FloorY[CellIndex(iCx, iCz)] : 0.0f;
  return Vec3(wx, wy, wz);
}

bool FlowField2D::IsCellWalkable( uint32_t iCx, uint32_t iCz ) const noexcept
{
  if ( !IsValid() || ( iCx >= _Width ) || ( iCz >= _Height ) )
    return false;
  return _Walkable[CellIndex(iCx, iCz)] != 0u;
}

float FlowField2D::GetCellFloorY( uint32_t iCx, uint32_t iCz ) const noexcept
{
  if ( !IsValid() || ( iCx >= _Width ) || ( iCz >= _Height ) )
    return 0.0f;
  return _FloorY[CellIndex(iCx, iCz)];
}

float FlowField2D::GetCellCost( uint32_t iCx, uint32_t iCz ) const noexcept
{
  if ( !IsValid() || ( iCx >= _Width ) || ( iCz >= _Height ) )
    return kUnreachableCost;
  return _IntegrationCost[CellIndex(iCx, iCz)];
}

Vec2 FlowField2D::GetCellFlow( uint32_t iCx, uint32_t iCz ) const noexcept
{
  if ( !IsValid() || ( iCx >= _Width ) || ( iCz >= _Height ) )
    return Vec2(0.0f);
  return _FlowDir[CellIndex(iCx, iCz)];
}

uint32_t FlowField2D::CountWalkableCells() const noexcept
{
  uint32_t count = 0u;
  for ( uint8_t w : _Walkable )
    count += ( w != 0u ) ? 1u : 0u;
  return count;
}

// ----------------------------------------------------------------------------
// BakeFromPhysics
// ----------------------------------------------------------------------------
bool FlowField2D::BakeFromPhysics( const Physics::PhysicsWorld & iPhysics,
                                   const AABB<Vec3> & iWorldBounds,
                                   const FlowBakeSettings & iSettings )
{
  Clear();
  if ( !iPhysics.IsInitialized() )
    return false;

  const Vec3 bMin = iWorldBounds._Low;
  const Vec3 bMax = iWorldBounds._High;
  if ( ( bMax.x <= bMin.x ) || ( bMax.z <= bMin.z ) || ( bMax.y <= bMin.y ) )
    return false;

  _CellSize    = std::max(0.25f, iSettings._CellSize);
  _InvCellSize = 1.0f / _CellSize;
  _OriginXZ    = Vec2(bMin.x, bMin.z);
  _Width       = std::max(1u, static_cast<uint32_t>(std::ceil(( bMax.x - bMin.x ) * _InvCellSize)));
  _Height      = std::max(1u, static_cast<uint32_t>(std::ceil(( bMax.z - bMin.z ) * _InvCellSize)));

  const size_t cellCount = static_cast<size_t>(_Width) * _Height;
  _Walkable.assign(cellCount, 0u);
  _FloorY.assign(cellCount, bMin.y);
  _WallCost.assign(cellCount, 0u);
  _NeighborMask.assign(cellCount, 0u);
  _IncomingMask.assign(cellCount, 0u);
  _IntegrationCost.assign(cellCount, kUnreachableCost);
  _FlowDir.assign(cellCount, Vec2(0.0f));
  _MinHeap.reserve(cellCount);

  const float cosMaxSlope   = std::cos(glm::radians(std::clamp(iSettings._MaxSlopeDeg, 5.0f, 80.0f)));
  const float rayStartY     = bMax.y + 4.0f;
  const float raySpanY      = ( bMax.y - bMin.y ) + 8.0f;
  const float agentR        = std::clamp(iSettings._AgentRadius, 0.05f, 0.48f * _CellSize);
  const float agentH        = std::max(2.0f * agentR + 0.2f, iSettings._AgentHeight);

  std::vector<Physics::RaycastHit> columnHits;
  std::vector<Core::EntityHandle>  clearanceHits;

  // Step 1: Sample walkable floor surfaces (using RaycastAll so arches/overhangs don't shadow floors below!)
  for ( uint32_t cz = 0u; cz < _Height; ++cz )
  {
    const float wz = _OriginXZ.y + ( static_cast<float>(cz) + 0.5f ) * _CellSize;
    for ( uint32_t cx = 0u; cx < _Width; ++cx )
    {
      const float wx   = _OriginXZ.x + ( static_cast<float>(cx) + 0.5f ) * _CellSize;
      const size_t idx = CellIndex(cx, cz);

      iPhysics.RaycastAll(Vec3(wx, rayStartY, wz), Vec3(0.0f, -1.0f, 0.0f), raySpanY, columnHits, iSettings._ObstacleMask);
      if ( columnHits.empty() )
        continue;

      // Evaluate candidate upward-facing surfaces from lowest Y to highest Y
      // (preferring main floor beneath arches when headroom is clear, or upper terrace when solid underneath).
      int chosenHit = -1;
      for ( int hIdx = static_cast<int>(columnHits.size()) - 1; hIdx >= 0; --hIdx )
      {
        const Physics::RaycastHit & cand = columnHits[hIdx];
        if ( cand._Normal.y < cosMaxSlope )
          continue;
        if ( ( cand._Position.y < bMin.y - 0.5f ) || ( cand._Position.y > bMax.y + 0.5f ) )
          continue;

        // Verify vertical headroom above cand._Position.y via upward raycast
        Physics::RaycastHit ceilingHit;
        if ( iPhysics.Raycast(cand._Position + Vec3(0.0f, 0.08f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f),
                              agentH - 0.08f,
                              ceilingHit,
                              iSettings._ObstacleMask) )
        {
          continue;
        }

        // Verify 3D capsule/sphere clearance from above max step height up to head height
        // (SweepSphere detects initial penetration at fraction=0 even on bodies without EntityHandles,
        // while starting above _MaxStepUp avoids false hits on adjacent stair risers).
        const float clearStartOffset = std::min(
          agentH - agentR - 0.05f,
          std::max(agentR + 0.12f, iSettings._MaxStepUp + agentR + 0.02f));
        const float clearEndOffset   = std::max(clearStartOffset + 0.05f, agentH - agentR - 0.02f);
        const Vec3  sweepStart       = Vec3(wx, cand._Position.y + clearStartOffset, wz);
        Physics::RaycastHit clearanceHit;
        if ( iPhysics.SweepSphere(sweepStart,
                                  Vec3(0.0f, 1.0f, 0.0f),
                                  clearEndOffset - clearStartOffset,
                                  agentR,
                                  clearanceHit,
                                  iSettings._ObstacleMask) )
        {
          continue;
        }

        chosenHit = hIdx;
        // Prefer highest valid terrace (e.g., top of solid platform/stairs) unless there is open air underneath;
        // wait: if there is an archway, the top of the arch ALSO has open sky above it! For an arena, both the
        // floor through the arch AND an accessible roof could exist; picking the LOWEST valid floor with clear
        // headroom ensures archways and doorways are ALWAYS passable on the ground floor!
        break;
      }

      if ( chosenHit >= 0 )
      {
        _Walkable[idx] = 1u;
        _FloorY[idx]   = columnHits[chosenHit]._Position.y;
      }
    }
  }

  // Step 2: Wall-proximity penalty BFS (smoothly steers crowds away from sharp corners/pillars)
  std::vector<uint8_t> distToWall(cellCount, 255u);
  std::queue<uint32_t> bfsQueue;
  for ( uint32_t i = 0u; i < static_cast<uint32_t>(cellCount); ++i )
  {
    if ( _Walkable[i] == 0u )
    {
      distToWall[i] = 0u;
      bfsQueue.push(i);
    }
  }

  while ( !bfsQueue.empty() )
  {
    const uint32_t cur = bfsQueue.front();
    bfsQueue.pop();
    const uint8_t curD = distToWall[cur];
    if ( curD >= 2u )
      continue;

    const int32_t cx = static_cast<int32_t>(cur % _Width);
    const int32_t cz = static_cast<int32_t>(cur / _Width);
    for ( int dir = 0; dir < 8; ++dir )
    {
      const int32_t nx = cx + kDirX[dir];
      const int32_t nz = cz + kDirZ[dir];
      if ( ( nx < 0 ) || ( nz < 0 ) || ( nx >= static_cast<int32_t>(_Width) ) || ( nz >= static_cast<int32_t>(_Height) ) )
        continue;
      const uint32_t nIdx = CellIndex(static_cast<uint32_t>(nx), static_cast<uint32_t>(nz));
      if ( distToWall[nIdx] > curD + 1u )
      {
        distToWall[nIdx] = curD + 1u;
        bfsQueue.push(nIdx);
      }
    }
  }

  for ( size_t i = 0u; i < cellCount; ++i )
  {
    if ( distToWall[i] == 1u )
      _WallCost[i] = 6u;  // +0.60 cell penalty right against wall
    else if ( distToWall[i] == 2u )
      _WallCost[i] = 2u;  // +0.20 cell penalty 1 cell off wall
  }

  // Step 3: 8-Neighbor connectivity (bi-directional stairs/ramps + one-way drop-offs + thin-wall LOS check)
  for ( uint32_t cz = 0u; cz < _Height; ++cz )
  {
    for ( uint32_t cx = 0u; cx < _Width; ++cx )
    {
      const uint32_t aIdx = CellIndex(cx, cz);
      if ( _Walkable[aIdx] == 0u )
        continue;

      const float yA   = _FloorY[aIdx];
      const Vec3  posA = CellCenterWorld(cx, cz);

      auto canStep = [&]( int32_t iNx, int32_t iNz ) -> bool
      {
        if ( ( iNx < 0 ) || ( iNz < 0 ) || ( iNx >= static_cast<int32_t>(_Width) ) || ( iNz >= static_cast<int32_t>(_Height) ) )
          return false;
        const uint32_t bIdx = CellIndex(static_cast<uint32_t>(iNx), static_cast<uint32_t>(iNz));
        if ( _Walkable[bIdx] == 0u )
          return false;

        const float dh = _FloorY[bIdx] - yA;
        if ( dh > iSettings._MaxStepUp )
          return false;
        if ( dh < -iSettings._MaxStepUp )
        {
          if ( !iSettings._AllowLedgeDrops || ( dh < -iSettings._MaxSafeDrop ) )
            return false;
        }

        // Waist-level raycast above the higher floor prevents leaking through thin walls between cells
        const Vec3  posB     = CellCenterWorld(static_cast<uint32_t>(iNx), static_cast<uint32_t>(iNz));
        const float testY    = std::max(yA, _FloorY[bIdx]) + std::max(0.55f, iSettings._MaxStepUp + 0.15f);
        const Vec3  rayOrig  = Vec3(posA.x, testY, posA.z);
        const Vec3  rayDelta = Vec3(posB.x - posA.x, 0.0f, posB.z - posA.z);
        const float dist     = glm::length(rayDelta);
        Physics::RaycastHit wallHit;
        if ( ( dist > 1e-4f ) && iPhysics.Raycast(rayOrig, rayDelta / dist, dist, wallHit, iSettings._ObstacleMask) )
          return false;

        return true;
      };

      uint8_t outMask = 0u;
      for ( uint32_t dir = 0u; dir < 8u; ++dir )
      {
        const int32_t dx = kDirX[dir];
        const int32_t dz = kDirZ[dir];
        const int32_t nx = static_cast<int32_t>(cx) + dx;
        const int32_t nz = static_cast<int32_t>(cz) + dz;

        if ( !canStep(nx, nz) )
          continue;

        // Prevent diagonal corner-cutting past solid pillars
        if ( ( dx != 0 ) && ( dz != 0 ) )
        {
          if ( !canStep(static_cast<int32_t>(cx) + dx, static_cast<int32_t>(cz)) ||
               !canStep(static_cast<int32_t>(cx), static_cast<int32_t>(cz) + dz) )
          {
            continue;
          }
        }

        outMask |= static_cast<uint8_t>(1u << dir);
      }

      _NeighborMask[aIdx] = outMask;
    }
  }

  // Build reverse incoming edge mask for O(1) backward Dijkstra expansion (handles one-way ledge drops!)
  for ( uint32_t cz = 0u; cz < _Height; ++cz )
  {
    for ( uint32_t cx = 0u; cx < _Width; ++cx )
    {
      const uint32_t aIdx   = CellIndex(cx, cz);
      const uint8_t outMask = _NeighborMask[aIdx];
      if ( outMask == 0u )
        continue;

      for ( uint32_t dir = 0u; dir < 8u; ++dir )
      {
        if ( ( outMask & ( 1u << dir ) ) == 0u )
          continue;
        const uint32_t nx   = static_cast<uint32_t>(static_cast<int32_t>(cx) + kDirX[dir]);
        const uint32_t nz   = static_cast<uint32_t>(static_cast<int32_t>(cz) + kDirZ[dir]);
        const uint32_t bIdx = CellIndex(nx, nz);
        // Agent can move A -> B along dir, meaning from B's perspective A is at kOppositeDir[dir]
        _IncomingMask[bIdx] |= static_cast<uint8_t>(1u << kOppositeDir[dir]);
      }
    }
  }

  return ( CountWalkableCells() > 0u );
}

// ----------------------------------------------------------------------------
// Binary Min-Heap Helpers (Zero Heap Allocation)
// ----------------------------------------------------------------------------
void FlowField2D::HeapPush( HeapNode iNode )
{
  size_t idx = _MinHeap.size();
  _MinHeap.push_back(iNode);
  while ( idx > 0u )
  {
    const size_t parent = ( idx - 1u ) >> 1u;
    if ( _MinHeap[parent]._Cost <= _MinHeap[idx]._Cost )
      break;
    std::swap(_MinHeap[parent], _MinHeap[idx]);
    idx = parent;
  }
}

FlowField2D::HeapNode FlowField2D::HeapPop()
{
  const HeapNode top = _MinHeap.front();
  _MinHeap.front()   = _MinHeap.back();
  _MinHeap.pop_back();

  const size_t n = _MinHeap.size();
  size_t idx = 0u;
  while ( true )
  {
    const size_t left  = ( idx << 1u ) + 1u;
    const size_t right = left + 1u;
    size_t smallest    = idx;
    if ( ( left < n ) && ( _MinHeap[left]._Cost < _MinHeap[smallest]._Cost ) )
      smallest = left;
    if ( ( right < n ) && ( _MinHeap[right]._Cost < _MinHeap[smallest]._Cost ) )
      smallest = right;
    if ( smallest == idx )
      break;
    std::swap(_MinHeap[idx], _MinHeap[smallest]);
    idx = smallest;
  }
  return top;
}

bool FlowField2D::FindNearestWalkableCell( const Vec3 & iWorldPos, int32_t iSearchRadiusCells, uint32_t & oCellIdx ) const
{
  if ( !IsValid() )
    return false;

  const int32_t baseCx = std::clamp(
    static_cast<int32_t>(std::floor(( iWorldPos.x - _OriginXZ.x ) * _InvCellSize)),
    0, static_cast<int32_t>(_Width) - 1);
  const int32_t baseCz = std::clamp(
    static_cast<int32_t>(std::floor(( iWorldPos.z - _OriginXZ.y ) * _InvCellSize)),
    0, static_cast<int32_t>(_Height) - 1);

  const uint32_t centerIdx = CellIndex(static_cast<uint32_t>(baseCx), static_cast<uint32_t>(baseCz));
  if ( _Walkable[centerIdx] != 0u )
  {
    oCellIdx = centerIdx;
    return true;
  }

  float bestDistSq = std::numeric_limits<float>::max();
  bool found       = false;
  for ( int32_t r = 1; ( r <= iSearchRadiusCells ) && !found; ++r )
  {
    for ( int32_t dz = -r; dz <= r; ++dz )
    {
      for ( int32_t dx = -r; dx <= r; ++dx )
      {
        const int32_t cx = baseCx + dx;
        const int32_t cz = baseCz + dz;
        if ( ( cx < 0 ) || ( cz < 0 ) || ( cx >= static_cast<int32_t>(_Width) ) || ( cz >= static_cast<int32_t>(_Height) ) )
          continue;
        const uint32_t idx = CellIndex(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz));
        if ( _Walkable[idx] == 0u )
          continue;
        const Vec3 cPos = CellCenterWorld(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz));
        const float d2  = ( cPos.x - iWorldPos.x ) * ( cPos.x - iWorldPos.x ) +
                          ( cPos.z - iWorldPos.z ) * ( cPos.z - iWorldPos.z );
        if ( d2 < bestDistSq )
        {
          bestDistSq = d2;
          oCellIdx   = idx;
          found      = true;
        }
      }
    }
  }
  return found;
}

// ----------------------------------------------------------------------------
// Solve (Backward Multi-Goal Dijkstra + Smooth 8-Way Gradient Flow)
// ----------------------------------------------------------------------------
bool FlowField2D::Solve( const Vec3 * iGoals, uint32_t iGoalCount )
{
  if ( !IsValid() || !iGoals || ( iGoalCount == 0u ) )
    return false;

  std::fill(_IntegrationCost.begin(), _IntegrationCost.end(), kUnreachableCost);
  std::fill(_FlowDir.begin(), _FlowDir.end(), Vec2(0.0f));
  _MinHeap.clear();

  uint32_t seededGoals = 0u;
  for ( uint32_t g = 0u; g < iGoalCount; ++g )
  {
    uint32_t goalCell = 0u;
    if ( FindNearestWalkableCell(iGoals[g], 6, goalCell) )
    {
      if ( _IntegrationCost[goalCell] > 0.0f )
      {
        _IntegrationCost[goalCell] = 0.0f;
        HeapPush(HeapNode{ 0.0f, goalCell });
        ++seededGoals;
      }
    }
  }

  if ( seededGoals == 0u )
    return false;

  // Backward Dijkstra expansion along _IncomingMask
  while ( !_MinHeap.empty() )
  {
    const HeapNode cur = HeapPop();
    if ( cur._Cost > _IntegrationCost[cur._CellIdx] )
      continue;

    const uint8_t inMask = _IncomingMask[cur._CellIdx];
    if ( inMask == 0u )
      continue;

    const int32_t cx = static_cast<int32_t>(cur._CellIdx % _Width);
    const int32_t cz = static_cast<int32_t>(cur._CellIdx / _Width);

    for ( uint32_t dir = 0u; dir < 8u; ++dir )
    {
      if ( ( inMask & ( 1u << dir ) ) == 0u )
        continue;

      const uint32_t predX   = static_cast<uint32_t>(cx + kDirX[dir]);
      const uint32_t predZ   = static_cast<uint32_t>(cz + kDirZ[dir]);
      const uint32_t predIdx = CellIndex(predX, predZ);

      // Slight drop-off penalty (+0.35) so agents prefer nearby stairs when roughly equidistant,
      // while happily leaping off a ledge when stairs are far away!
      const float dh          = _FloorY[cur._CellIdx] - _FloorY[predIdx];
      const float dropPenalty = ( dh < -0.60f ) ? 0.35f : 0.0f;
      const float wallPenalty = 0.10f * static_cast<float>(_WallCost[predIdx]);
      const float candCost    = cur._Cost + kDirCost[dir] + wallPenalty + dropPenalty;

      if ( candCost + 1e-5f < _IntegrationCost[predIdx] )
      {
        _IntegrationCost[predIdx] = candCost;
        HeapPush(HeapNode{ candCost, predIdx });
      }
    }
  }

  // Extract smooth gradient / steepest valid descent flow direction per cell
  for ( uint32_t cz = 0u; cz < _Height; ++cz )
  {
    for ( uint32_t cx = 0u; cx < _Width; ++cx )
    {
      const uint32_t idx  = CellIndex(cx, cz);
      const float selfC   = _IntegrationCost[idx];
      const uint8_t outM  = _NeighborMask[idx];
      if ( ( selfC >= kUnreachableCost * 0.5f ) || ( selfC <= 1e-5f ) || ( outM == 0u ) )
        continue;

      // Blend positive cost improvements across valid outgoing edges for smooth non-45-degree steering
      Vec2 gradSum(0.0f);
      Vec2 bestSingle(0.0f);
      float bestDrop = 0.0f;

      for ( uint32_t dir = 0u; dir < 8u; ++dir )
      {
        if ( ( outM & ( 1u << dir ) ) == 0u )
          continue;

        const uint32_t nx   = static_cast<uint32_t>(static_cast<int32_t>(cx) + kDirX[dir]);
        const uint32_t nz   = static_cast<uint32_t>(static_cast<int32_t>(cz) + kDirZ[dir]);
        const float    nC   = _IntegrationCost[CellIndex(nx, nz)];
        if ( nC >= selfC )
          continue;

        const float invStep = 1.0f / kDirCost[dir];
        const Vec2  unitDir = Vec2(static_cast<float>(kDirX[dir]) * invStep, static_cast<float>(kDirZ[dir]) * invStep);
        const float rate    = ( selfC - nC ) * invStep;

        gradSum += unitDir * rate;
        if ( ( selfC - nC ) > bestDrop )
        {
          bestDrop   = selfC - nC;
          bestSingle = unitDir;
        }
      }

      // Ensure blended vector doesn't point straight into a blocked cardinal wall adjacent to an obstacle
      const float gradLen = glm::length(gradSum);
      if ( ( outM == 0xFFu ) && ( gradLen > 1e-4f ) )
        _FlowDir[idx] = gradSum / gradLen;
      else if ( bestDrop > 0.0f )
        _FlowDir[idx] = bestSingle;
    }
  }

  return true;
}

// ----------------------------------------------------------------------------
// SampleFlow
// ----------------------------------------------------------------------------
Vec3 FlowField2D::SampleFlow( const Vec3 & iWorldPos,
                              float * oFloorY,
                              bool * oIsWalkable ) const
{
  if ( !IsValid() )
  {
    if ( oFloorY )     *oFloorY = iWorldPos.y;
    if ( oIsWalkable ) *oIsWalkable = false;
    return Vec3(0.0f);
  }

  const float gx = ( iWorldPos.x - _OriginXZ.x ) * _InvCellSize - 0.5f;
  const float gz = ( iWorldPos.z - _OriginXZ.y ) * _InvCellSize - 0.5f;

  const int32_t x0 = static_cast<int32_t>(std::floor(gx));
  const int32_t z0 = static_cast<int32_t>(std::floor(gz));
  const int32_t x1 = x0 + 1;
  const int32_t z1 = z0 + 1;

  // Fast bilinear blend when all 4 surrounding cells are in-bounds, walkable, and on the same elevation tier
  if ( ( x0 >= 0 ) && ( z0 >= 0 ) &&
       ( x1 < static_cast<int32_t>(_Width) ) && ( z1 < static_cast<int32_t>(_Height) ) )
  {
    const uint32_t i00 = CellIndex(static_cast<uint32_t>(x0), static_cast<uint32_t>(z0));
    const uint32_t i10 = CellIndex(static_cast<uint32_t>(x1), static_cast<uint32_t>(z0));
    const uint32_t i01 = CellIndex(static_cast<uint32_t>(x0), static_cast<uint32_t>(z1));
    const uint32_t i11 = CellIndex(static_cast<uint32_t>(x1), static_cast<uint32_t>(z1));

    if ( _Walkable[i00] && _Walkable[i10] && _Walkable[i01] && _Walkable[i11] )
    {
      const float minY = std::min({ _FloorY[i00], _FloorY[i10], _FloorY[i01], _FloorY[i11] });
      const float maxY = std::max({ _FloorY[i00], _FloorY[i10], _FloorY[i01], _FloorY[i11] });
      if ( ( maxY - minY ) <= 0.75f )
      {
        const float tx = gx - static_cast<float>(x0);
        const float tz = gz - static_cast<float>(z0);

        const Vec2 f0 = glm::mix(_FlowDir[i00], _FlowDir[i10], tx);
        const Vec2 f1 = glm::mix(_FlowDir[i01], _FlowDir[i11], tx);
        const Vec2 f  = glm::mix(f0, f1, tz);

        if ( oFloorY )
        {
          const float y0 = glm::mix(_FloorY[i00], _FloorY[i10], tx);
          const float y1 = glm::mix(_FloorY[i01], _FloorY[i11], tx);
          *oFloorY = glm::mix(y0, y1, tz);
        }
        if ( oIsWalkable )
          *oIsWalkable = true;

        const float len = glm::length(f);
        return ( len > 1e-4f ) ? Vec3(f.x / len, 0.0f, f.y / len) : Vec3(0.0f);
      }
    }
  }

  // Fallback near obstacles/ledges: nearest walkable cell
  int32_t cx = 0, cz = 0;
  const bool inGrid = WorldToCell(iWorldPos, cx, cz);
  const bool exactWalkable = inGrid && IsCellWalkable(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz));
  if ( oIsWalkable )
    *oIsWalkable = exactWalkable;

  uint32_t cellIdx = 0u;
  if ( exactWalkable )
  {
    cellIdx = CellIndex(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz));
  }
  else if ( !FindNearestWalkableCell(iWorldPos, 3, cellIdx) )
  {
    if ( oFloorY ) *oFloorY = iWorldPos.y;
    return Vec3(0.0f);
  }

  if ( oFloorY )
    *oFloorY = _FloorY[cellIdx];

  const Vec2 f    = _FlowDir[cellIdx];
  const float len = glm::length(f);
  return ( len > 1e-4f ) ? Vec3(f.x / len, 0.0f, f.y / len) : Vec3(0.0f);
}

// ----------------------------------------------------------------------------
// Binary Persistence (.rtrt_flow)
// ----------------------------------------------------------------------------
void FlowField2D::SaveToBytes( std::vector<uint8_t> & oBytes ) const
{
  oBytes.clear();
  if ( !IsValid() )
    return;

  FlowFileHeader hdr;
  hdr._OriginX  = _OriginXZ.x;
  hdr._OriginZ  = _OriginXZ.y;
  hdr._CellSize = _CellSize;
  hdr._Width    = _Width;
  hdr._Height   = _Height;

  const size_t n = static_cast<size_t>(_Width) * _Height;
  const size_t totalBytes = sizeof(FlowFileHeader) + n * ( sizeof(uint8_t) * 4u + sizeof(float) );
  oBytes.resize(totalBytes);

  uint8_t * ptr = oBytes.data();
  std::memcpy(ptr, &hdr, sizeof(hdr));               ptr += sizeof(hdr);
  std::memcpy(ptr, _Walkable.data(), n);             ptr += n;
  std::memcpy(ptr, _WallCost.data(), n);             ptr += n;
  std::memcpy(ptr, _NeighborMask.data(), n);         ptr += n;
  std::memcpy(ptr, _IncomingMask.data(), n);         ptr += n;
  std::memcpy(ptr, _FloorY.data(), n * sizeof(float));
}

bool FlowField2D::LoadFromBytes( const uint8_t * iData, size_t iSize )
{
  Clear();
  if ( !iData || ( iSize < sizeof(FlowFileHeader) ) )
    return false;

  FlowFileHeader hdr;
  std::memcpy(&hdr, iData, sizeof(hdr));
  if ( ( hdr._Magic != kFlowMagic ) || ( hdr._Version != kFlowVersion ) ||
       ( hdr._Width == 0u ) || ( hdr._Height == 0u ) || ( hdr._CellSize <= 0.01f ) )
  {
    return false;
  }

  const size_t n = static_cast<size_t>(hdr._Width) * hdr._Height;
  const size_t expectedBytes = sizeof(FlowFileHeader) + n * ( sizeof(uint8_t) * 4u + sizeof(float) );
  if ( iSize != expectedBytes )
    return false;

  _OriginXZ    = Vec2(hdr._OriginX, hdr._OriginZ);
  _CellSize    = hdr._CellSize;
  _InvCellSize = 1.0f / _CellSize;
  _Width       = hdr._Width;
  _Height      = hdr._Height;

  _Walkable.resize(n);
  _WallCost.resize(n);
  _NeighborMask.resize(n);
  _IncomingMask.resize(n);
  _FloorY.resize(n);
  _IntegrationCost.assign(n, kUnreachableCost);
  _FlowDir.assign(n, Vec2(0.0f));
  _MinHeap.reserve(n);

  const uint8_t * ptr = iData + sizeof(hdr);
  std::memcpy(_Walkable.data(), ptr, n);             ptr += n;
  std::memcpy(_WallCost.data(), ptr, n);             ptr += n;
  std::memcpy(_NeighborMask.data(), ptr, n);         ptr += n;
  std::memcpy(_IncomingMask.data(), ptr, n);         ptr += n;
  std::memcpy(_FloorY.data(), ptr, n * sizeof(float));
  return true;
}

bool FlowField2D::SaveToFile( const std::string & iFilePath ) const
{
  std::vector<uint8_t> bytes;
  SaveToBytes(bytes);
  if ( bytes.empty() )
    return false;
  std::ofstream out(iFilePath, std::ios::binary);
  if ( !out.is_open() )
    return false;
  out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return out.good();
}

bool FlowField2D::LoadFromFile( const std::string & iFilePath )
{
  std::ifstream in(iFilePath, std::ios::binary | std::ios::ate);
  if ( !in.is_open() )
    return false;
  const std::streamsize sz = in.tellg();
  if ( sz <= 0 )
    return false;
  in.seekg(0, std::ios::beg);
  std::vector<uint8_t> bytes(static_cast<size_t>(sz));
  if ( !in.read(reinterpret_cast<char *>(bytes.data()), sz) )
    return false;
  return LoadFromBytes(bytes.data(), bytes.size());
}

// ----------------------------------------------------------------------------
// EmitDebugPrimitives
// ----------------------------------------------------------------------------
void FlowField2D::EmitDebugPrimitives( Render::DebugDrawPass & ioDebugDraw,
                                       uint32_t iArrowStride ) const
{
  if ( !IsValid() )
    return;

  const uint32_t stride = std::max(1u, iArrowStride);
  const float arrowLen  = 0.42f * _CellSize * static_cast<float>(stride);

  for ( uint32_t cz = 0u; cz < _Height; cz += stride )
  {
    for ( uint32_t cx = 0u; cx < _Width; cx += stride )
    {
      const uint32_t idx = CellIndex(cx, cz);
      if ( _Walkable[idx] == 0u )
        continue;

      const Vec3 base = CellCenterWorld(cx, cz) + Vec3(0.0f, 0.06f, 0.0f);
      const Vec2 flow = _FlowDir[idx];
      if ( glm::length(flow) > 1e-3f )
      {
        const Vec3 tip = base + Vec3(flow.x, 0.0f, flow.y) * arrowLen;
        const Vec4 col = ( _WallCost[idx] > 0u )
          ? Vec4(1.0f, 0.65f, 0.20f, 0.85f)
          : Vec4(0.20f, 0.90f, 1.00f, 0.85f);
        ioDebugDraw.AddArrow(base, tip, col, 0.28f * arrowLen, 1.5f, 0.15f);
      }
    }
  }
}

} // namespace RTRT::AI
