#ifndef _RTRT_Physics_PhysicsWorld_
#define _RTRT_Physics_PhysicsWorld_

#include <RTRT/Assets/AssetTypes.h>
#include <RTRT/Assets/Registry.h>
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
// Clean Engine physics interface backed by Jolt Physics v5.2.0 (PIMPL keeps all
// Jolt headers strictly private to Engine/src/Physics/PhysicsWorld.cpp).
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

  // Imperative Body Management
  BodyId AddBody( const BodyDesc & iDesc );
  BodyId AddStaticMesh( const Assets::Mesh & iMesh,
                        const Vec3 & iPosition = Vec3(0.0f),
                        const Vec4 & iRotation = Vec4(0.0f, 0.0f, 0.0f, 1.0f),
                        const Vec3 & iScale = Vec3(1.0f),
                        Core::EntityHandle iEntity = Core::EntityHandle::Invalid(),
                        CollisionLayer iLayer = CollisionLayer::StaticWorld,
                        bool iIsSensor = false );
  BodyId AddHeightField( const Vec3 & iOffset,
                         const Vec3 & iScale,
                         const std::vector<float> & iHeights,
                         uint32_t iSampleCount,
                         Core::EntityHandle iEntity = Core::EntityHandle::Invalid() );
  bool   RemoveBody( BodyId iBody );

  bool SetBodyTransform( BodyId iBody, const Vec3 & iPos, const Vec4 & iRot, bool iActivate = true );
  bool GetBodyTransform( BodyId iBody, Vec3 & oPos, Vec4 & oRot ) const;
  bool SetLinearVelocity( BodyId iBody, const Vec3 & iVelocity );
  Vec3 GetLinearVelocity( BodyId iBody ) const;

  // Declarative ECS Collider Synchronization
  void SyncCollidersFromWorld( World::EntityWorld & ioWorld, const Assets::Registry & iAssets );

  // Virtual Character Controller (JPH::CharacterVirtual)
  CharacterId CreateCharacter( const CharacterDesc & iDesc );
  bool        DestroyCharacter( CharacterId iCharacter );
  bool        MoveCharacter( CharacterId iCharacter,
                             const Vec3 & iLinearVelocity,
                             const Vec3 & iGravity,
                             float iDeltaTime,
                             CharacterState & oState );
  bool        SetCharacterPosition( CharacterId iCharacter, const Vec3 & iPosition );
  bool        SetCharacterHeight( CharacterId iCharacter, float iNewHeight );
  bool        GetCharacterState( CharacterId iCharacter, CharacterState & oState ) const;

  // Simulation Step & Dynamic RigidBody -> EntityWorld Transform Sync
  void Step( float iDeltaTime, int iCollisionSteps = 1 );
  void SyncToEntityWorld( World::EntityWorld & ioWorld ) const;

  // Spatial, Raycast & Swept Queries
  bool Raycast( const Vec3 & iOrigin,
                const Vec3 & iDirection,
                float iMaxDistance,
                RaycastHit & oHit,
                CollisionLayerMask iLayerMask = kCollisionMaskAll,
                Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  uint32_t RaycastAll( const Vec3 & iOrigin,
                       const Vec3 & iDirection,
                       float iMaxDistance,
                       std::vector<RaycastHit> & oHits,
                       CollisionLayerMask iLayerMask = kCollisionMaskAll,
                       Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  bool SweepSphere( const Vec3 & iOrigin,
                    const Vec3 & iDirection,
                    float iMaxDistance,
                    float iRadius,
                    RaycastHit & oHit,
                    CollisionLayerMask iLayerMask = kCollisionMaskAll,
                    Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  bool SweepCapsule( const Vec3 & iOrigin,
                     const Vec3 & iDirection,
                     float iMaxDistance,
                     float iHalfHeight,
                     float iRadius,
                     const Vec4 & iRotation,
                     RaycastHit & oHit,
                     CollisionLayerMask iLayerMask = kCollisionMaskAll,
                     Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  uint32_t OverlapSphere( const Vec3 & iCenter,
                          float iRadius,
                          std::vector<Core::EntityHandle> & oEntities,
                          CollisionLayerMask iLayerMask = kCollisionMaskAll,
                          Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  uint32_t OverlapBox( const Vec3 & iCenter,
                       const Vec3 & iHalfExtents,
                       const Vec4 & iRotation,
                       std::vector<Core::EntityHandle> & oEntities,
                       CollisionLayerMask iLayerMask = kCollisionMaskAll,
                       Core::EntityHandle iIgnoreEntity = Core::EntityHandle::Invalid() ) const;

  // 3D Wireframe Debug Extraction
  void CollectDebugLines( std::vector<PhysicsDebugLine> & ioLines,
                          CollisionLayerMask iLayerMask = kCollisionMaskAll ) const;

  uint32_t BodyCount() const noexcept;
  uint32_t CharacterCount() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> _Impl;
};

} // namespace RTRT::Physics

#endif /* _RTRT_Physics_PhysicsWorld_ */
