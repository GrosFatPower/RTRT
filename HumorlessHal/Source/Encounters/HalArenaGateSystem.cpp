#include "Encounters/HalArenaGateSystem.h"
#include "Core/HalTypes.h"

#include <RTRT/Physics/PhysicsComponents.h>

#include <algorithm>

namespace Hal
{

void HalArenaGateSystem::SetAllGatesLocked( RTRT::World::EntityWorld & ioWorld, bool iLocked ) const
{
  auto * pool = ioWorld.TryGetPool<HalArenaGateComponent>();
  if ( !pool )
    return;

  for ( auto & gate : pool->Data() )
    gate._Locked = iLocked;
}

void HalArenaGateSystem::FixedTick( float iFixedDt,
                                    RTRT::World::EntityWorld & ioWorld,
                                    RTRT::Physics::PhysicsWorld & ioPhysics ) const
{
  auto * pool = ioWorld.TryGetPool<HalArenaGateComponent>();
  if ( !pool || pool->Empty() )
    return;

  const auto & handles = pool->Handles();
  auto & data          = pool->Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    const RTRT::Core::EntityHandle ent = handles[i];
    auto * tr = ioWorld.GetTransform(ent);
    if ( !tr )
      continue;

    HalArenaGateComponent & gate = data[i];
    if ( !gate._HasPositions )
    {
      gate._ClosedPos    = tr->_LocalPos;
      gate._OpenPos      = tr->_LocalPos + Vec3(0.0f, -6.5f, 0.0f);
      gate._HasPositions = true;
    }

    const float target = gate._Locked ? 1.0f : 0.0f;
    if ( std::abs(gate._SlideProgress - target) <= 1e-4f )
      continue;

    const float step = gate._SlideSpeed * iFixedDt;
    if ( gate._SlideProgress < target )
      gate._SlideProgress = std::min(target, gate._SlideProgress + step);
    else
      gate._SlideProgress = std::max(target, gate._SlideProgress - step);

    tr->_LocalPos = glm::mix(gate._OpenPos, gate._ClosedPos, gate._SlideProgress);
    ioWorld.MarkTransformDirty(ent);

    if ( auto * col = ioWorld.GetComponent<RTRT::Physics::ColliderComponent>(ent) )
    {
      if ( col->_RuntimeBody.IsValid() )
        ioPhysics.SetBodyTransform(col->_RuntimeBody, tr->_LocalPos, tr->_LocalRot, false);
    }
  }
}

} // namespace Hal
