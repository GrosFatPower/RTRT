#ifndef _RTRT_Physics_PhysicsWorld_
#define _RTRT_Physics_PhysicsWorld_

#include <RTRT/Core/Handle.h>
#include <RTRT/Physics/PhysicsComponents.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace RTRT::Physics
{

// ----------------------------------------------------------------------------
// PhysicsWorld
// Clean Engine physics interface backed by Jolt Physics (PIMPL keeps all Jolt
// headers strictly private to Engine/src/Physics/PhysicsWorld.cpp).
// ----------------------------------------------------------------------------
class PhysicsWorld
{
public:
  PhysicsWorld();
  ~PhysicsWorld();

  PhysicsWorld( const PhysicsWorld & ) = delete;
  PhysicsWorld & operator=( const PhysicsWorld & ) = delete;

  bool Initialize( const Vec3 & iGravity = Vec3(0.0f, -9.81f, 0.0f) );
  void Shutdown();
  bool IsInitialized() const noexcept;

  void SetGravity( const Vec3 & iGravity );
  Vec3 GetGravity() const;

  BodyId AddBody( const BodyDesc & iDesc );
  BodyId AddHeightField( const Vec3 & iOffset,
                         const Vec3 & iScale,
                         const std::vector<float> & iHeights,
                         uint32_t iSampleCount,
                         Core::EntityHandle iEntity = Core::EntityHandle::Invalid() );
  bool   RemoveBody( BodyId iBody );

  bool SetBodyTransform( BodyId iBody, const Vec3 & iPos, const Vec4 & iRot );
  bool GetBodyTransform( BodyId iBody, Vec3 & oPos, Vec4 & oRot ) const;
  bool SetLinearVelocity( BodyId iBody, const Vec3 & iVelocity );
  Vec3 GetLinearVelocity( BodyId iBody ) const;

  void Step( float iDeltaTime, int iCollisionSteps = 1 );
  void SyncToEntityWorld( World::EntityWorld & ioWorld ) const;

  bool Raycast( const Vec3 & iOrigin,
                const Vec3 & iDirection,
                float iMaxDistance,
                RaycastHit & oHit ) const;

  uint32_t BodyCount() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> _Impl;
};

} // namespace RTRT::Physics

#endif /* _RTRT_Physics_PhysicsWorld_ */
