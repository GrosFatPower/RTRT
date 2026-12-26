#ifndef _RTRT_AI_FlowField2D_
#define _RTRT_AI_FlowField2D_

#include <RTRT/Physics/PhysicsWorld.h>
#include <RTRT/Render/DebugDrawPass.h>

#include "MathUtil.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace RTRT::AI
{

// ----------------------------------------------------------------------------
// FlowBakeSettings
// ----------------------------------------------------------------------------
struct FlowBakeSettings
{
  float                       _CellSize        = 1.0f;
  float                       _AgentRadius     = 0.38f;
  float                       _AgentHeight     = 1.80f;
  float                       _MaxSlopeDeg     = 46.0f;
  float                       _MaxStepUp       = 0.50f;
  float                       _MaxSafeDrop     = 14.0f;
  bool                        _AllowLedgeDrops = true;
  Physics::CollisionLayerMask _ObstacleMask    = Physics::LayerBit(Physics::CollisionLayer::StaticWorld);
};

// ----------------------------------------------------------------------------
// FlowField2D
// 2.5D walkable arena topology grid baked from PhysicsWorld and solved via
// fast zero-allocation backward Dijkstra for O(1) 300-agent horde navigation.
// ----------------------------------------------------------------------------
class FlowField2D
{
public:
  static constexpr float kUnreachableCost = 1.0e20f;

  FlowField2D() = default;
  ~FlowField2D() = default;

  void Clear();
  bool IsValid() const noexcept { return ( _Width > 0u ) && ( _Height > 0u ) && ( _Walkable.size() == static_cast<size_t>(_Width) * _Height ); }

  // Bakes walkable floor heights, archway headroom, pillar wall-clearance penalties,
  // bi-directional stair/ramp edges, and one-way ledge drop-offs from PhysicsWorld.
  bool BakeFromPhysics( const Physics::PhysicsWorld & iPhysics,
                        const AABB<Vec3> & iWorldBounds,
                        const FlowBakeSettings & iSettings = {} );

  // Solves geodesic integration field & smooth 8-way flow vectors toward iGoals[0..iGoalCount-1].
  bool Solve( const Vec3 * iGoals, uint32_t iGoalCount );
  bool SolveToTarget( const Vec3 & iGoal ) { return Solve(&iGoal, 1u); }

  // Samples normalized XZ flow direction at iWorldPos (with bilinear smoothing on open ground).
  Vec3 SampleFlow( const Vec3 & iWorldPos,
                   float * oFloorY = nullptr,
                   bool * oIsWalkable = nullptr ) const;

  bool  WorldToCell( const Vec3 & iWorldPos, int32_t & oCx, int32_t & oCz ) const noexcept;
  Vec3  CellCenterWorld( uint32_t iCx, uint32_t iCz ) const noexcept;
  bool  IsCellWalkable( uint32_t iCx, uint32_t iCz ) const noexcept;
  float GetCellFloorY( uint32_t iCx, uint32_t iCz ) const noexcept;
  float GetCellCost( uint32_t iCx, uint32_t iCz ) const noexcept;
  Vec2  GetCellFlow( uint32_t iCx, uint32_t iCz ) const noexcept;

  uint32_t   GetWidth() const noexcept { return _Width; }
  uint32_t   GetHeight() const noexcept { return _Height; }
  float      GetCellSize() const noexcept { return _CellSize; }
  const Vec2 & GetOriginXZ() const noexcept { return _OriginXZ; }
  uint32_t   CountWalkableCells() const noexcept;

  // Binary persistence (.rtrt_flow)
  void SaveToBytes( std::vector<uint8_t> & oBytes ) const;
  bool LoadFromBytes( const uint8_t * iData, size_t iSize );
  bool SaveToFile( const std::string & iFilePath ) const;
  bool LoadFromFile( const std::string & iFilePath );

  void EmitDebugPrimitives( Render::DebugDrawPass & ioDebugDraw,
                            uint32_t iArrowStride = 1u ) const;

private:
  struct HeapNode
  {
    float    _Cost    = 0.0f;
    uint32_t _CellIdx = 0u;
  };

  void HeapPush( HeapNode iNode );
  HeapNode HeapPop();

  uint32_t CellIndex( uint32_t iCx, uint32_t iCz ) const noexcept { return iCz * _Width + iCx; }
  bool     FindNearestWalkableCell( const Vec3 & iWorldPos, int32_t iSearchRadiusCells, uint32_t & oCellIdx ) const;

  Vec2                  _OriginXZ    = Vec2(0.0f);
  float                 _CellSize    = 1.0f;
  float                 _InvCellSize = 1.0f;
  uint32_t              _Width       = 0u;
  uint32_t              _Height      = 0u;

  std::vector<uint8_t>  _Walkable;
  std::vector<float>    _FloorY;
  std::vector<uint8_t>  _WallCost;
  std::vector<uint8_t>  _NeighborMask;    // Outgoing valid 8-neighbor bits (agent moves Cell -> Neighbor)
  std::vector<uint8_t>  _IncomingMask;    // Incoming valid 8-neighbor bits (agent moves Neighbor -> Cell, used by backward Dijkstra)

  std::vector<float>    _IntegrationCost;
  std::vector<Vec2>     _FlowDir;
  std::vector<HeapNode> _MinHeap;
};

} // namespace RTRT::AI

#endif /* _RTRT_AI_FlowField2D_ */
