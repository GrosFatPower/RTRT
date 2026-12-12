#ifndef _RTRT_Framework_BoidWorldBinding_
#define _RTRT_Framework_BoidWorldBinding_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "Boids.h"

#include <vector>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// BoidWorldBinding
// Handle-based EntityWorld binding for BoidSimulation (replaces raw-index
// BoidSceneBinding with real entity creation/destruction and hierarchy).
// ----------------------------------------------------------------------------
class BoidWorldBinding
{
public:
  int Attach( World::EntityWorld & ioWorld, Assets::Registry & ioAssets, const BoidSettings & iSettings );
  int Detach( World::EntityWorld & ioWorld );
  int SyncMaterial( Assets::Registry & ioAssets, const BoidSettings & iSettings );
  int SyncTransforms( World::EntityWorld & ioWorld, const BoidSimulation & iSimulation, const BoidSettings & iSettings );

  bool Attached() const noexcept { return _RootEntity.IsValid() && !_BoidEntities.empty(); }
  bool ContainsEntity( Core::EntityHandle iEntity ) const noexcept;
  Core::EntityHandle GetRootEntity() const noexcept { return _RootEntity; }
  const std::vector<Core::EntityHandle> & GetEntities() const noexcept { return _BoidEntities; }

  void Reset();

private:
  int EnsureAssets( Assets::Registry & ioAssets, const BoidSettings & iSettings );
  int ResizeEntities( World::EntityWorld & ioWorld, const BoidSettings & iSettings );
  static Vec4 ComputeOrientationQuat( const Vec3 & iVelocity );

  Core::MeshHandle                _MeshHandle;
  Core::MaterialHandle            _MaterialHandle;
  Core::EntityHandle              _RootEntity;
  std::vector<Core::EntityHandle> _BoidEntities;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_BoidWorldBinding_ */
