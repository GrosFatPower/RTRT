#include "Player/HalViewWeaponRig.h"

#include <RTRT/Assets/GreyboxPrimitives.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Hal
{

namespace
{

Vec4 BasisToQuat( const Vec3 & iRight, const Vec3 & iUp, const Vec3 & iFwd )
{
  glm::mat3 m(1.0f);
  m[0] = glm::normalize(iRight);
  m[1] = glm::normalize(iUp);
  m[2] = -glm::normalize(iFwd);
  const glm::quat q = glm::normalize(glm::quat_cast(m));
  return Vec4(q.x, q.y, q.z, q.w);
}

} // namespace

// ----------------------------------------------------------------------------
// SpawnPart / EnsureCreated / Clear
// ----------------------------------------------------------------------------
RTRT::Core::EntityHandle HalViewWeaponRig::SpawnPart( RTRT::World::EntityWorld & ioWorld,
                                                      RTRT::Assets::Registry & ioAssets,
                                                      const std::string & iName,
                                                      const Vec3 & iSize,
                                                      const Vec3 & iColor )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  if ( auto * tag = ioWorld.GetTag(ent) )
    tag->_Flags |= RTRT::World::EntityFlag_Transient;

  RTRT::World::RenderableComponent rend;
  rend._Mesh           = RTRT::Assets::GreyboxPrimitives::GetOrCreateBox(ioAssets, iSize);
  rend._Material       = RTRT::Assets::GreyboxPrimitives::GetOrCreateMetricGridMaterial(ioAssets, iColor, 0.25f, 1.0f);
  rend._Visible        = false;
  rend._CastShadow     = false;
  rend._ReceivesDecals = false;
  ioWorld.AddRenderable(ent, rend);
  return ent;
}

void HalViewWeaponRig::EnsureCreated( RTRT::World::EntityWorld & ioWorld,
                                      RTRT::Assets::Registry & ioAssets )
{
  if ( _Created )
  {
    bool allAlive = _DualPistolLeft.IsValid() && ioWorld.IsAlive(_DualPistolLeft);
    for ( auto h : _WeaponEntities )
      allAlive = allAlive && h.IsValid() && ioWorld.IsAlive(h);
    if ( allAlive )
      return;
  }

  _WeaponEntities[static_cast<size_t>(HalWeaponId::Pistol)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Pistol", Vec3(0.06f, 0.11f, 0.30f), Vec3(0.28f, 0.30f, 0.34f));
  _DualPistolLeft =
    SpawnPart(ioWorld, ioAssets, "ViewWep_PistolL", Vec3(0.06f, 0.11f, 0.30f), Vec3(0.28f, 0.30f, 0.34f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::Shotgun)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Shotgun", Vec3(0.11f, 0.09f, 0.56f), Vec3(0.55f, 0.28f, 0.14f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::Minigun)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Minigun", Vec3(0.16f, 0.16f, 0.68f), Vec3(0.62f, 0.58f, 0.22f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::RocketLauncher)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Rocket", Vec3(0.17f, 0.17f, 0.72f), Vec3(0.76f, 0.26f, 0.14f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::GrenadeLauncher)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Grenade", Vec3(0.15f, 0.14f, 0.52f), Vec3(0.46f, 0.52f, 0.18f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::LaserRepeater)] =
    SpawnPart(ioWorld, ioAssets, "ViewWep_Laser", Vec3(0.12f, 0.12f, 0.64f), Vec3(0.14f, 0.72f, 0.88f));

  _Created = true;
}

void HalViewWeaponRig::Clear( RTRT::World::EntityWorld & ioWorld )
{
  for ( auto & h : _WeaponEntities )
  {
    if ( h.IsValid() && ioWorld.IsAlive(h) )
      ioWorld.DestroyEntity(h);
    h = RTRT::Core::EntityHandle::Invalid();
  }
  if ( _DualPistolLeft.IsValid() && ioWorld.IsAlive(_DualPistolLeft) )
    ioWorld.DestroyEntity(_DualPistolLeft);
  _DualPistolLeft = RTRT::Core::EntityHandle::Invalid();
  _Created = false;
}

// ----------------------------------------------------------------------------
// Update
// ----------------------------------------------------------------------------
void HalViewWeaponRig::Update( float iDeltaTime,
                               bool iVisible,
                               const HalWeaponInventoryComponent & iInv,
                               const Vec3 & iEyePos,
                               const Vec3 & iLookFwd,
                               const Vec3 & iLookRight,
                               const Vec3 & iLookUp,
                               float iHorizSpeed,
                               bool iGrounded,
                               RTRT::World::EntityWorld & ioWorld )
{
  if ( !_Created )
    return;

  if ( iGrounded && ( iHorizSpeed > 0.5f ) )
    _BobPhase += iDeltaTime * std::clamp(iHorizSpeed * 1.15f, 3.0f, 12.0f);

  const float bobScale = iGrounded ? std::clamp(iHorizSpeed / 10.5f, 0.0f, 1.0f) : 0.0f;
  const float bobX = std::cos(_BobPhase) * 0.012f * bobScale;
  const float bobY = std::abs(std::sin(_BobPhase)) * 0.014f * bobScale;
  const float swapDip = std::clamp(iInv._SwapTimer / 0.18f, 0.0f, 1.0f) * 0.22f;
  const float recoilZ = iInv._RecoilKick * 0.09f;

  const Vec4 baseRot = BasisToQuat(iLookRight, iLookUp, iLookFwd);
  const size_t activeIdx = static_cast<size_t>(iInv._ActiveWeapon);

  for ( size_t i = 0u; i < _WeaponEntities.size(); ++i )
  {
    const RTRT::Core::EntityHandle ent = _WeaponEntities[i];
    if ( !ent.IsValid() || !ioWorld.IsAlive(ent) )
      continue;

    const bool show = iVisible && ( i == activeIdx );
    if ( auto * rend = ioWorld.GetRenderable(ent) )
    {
      if ( rend->_Visible != show )
      {
        rend->_Visible = show;
        ioWorld.MarkRenderableDirty(ent);
      }
    }

    if ( show )
    {
      if ( auto * tr = ioWorld.GetTransform(ent) )
      {
        tr->_LocalPos = iEyePos
          + iLookFwd   * ( 0.52f - recoilZ )
          + iLookRight * ( 0.24f + bobX )
          - iLookUp    * ( 0.22f + bobY + swapDip );
        if ( i == static_cast<size_t>(HalWeaponId::Minigun) )
        {
          const glm::quat qBase(baseRot.w, baseRot.x, baseRot.y, baseRot.z);
          const glm::quat qSpin = glm::angleAxis(iInv._BarrelSpinAngle, Vec3(0.0f, 0.0f, 1.0f));
          const glm::quat q = glm::normalize(qBase * qSpin);
          tr->_LocalRot = Vec4(q.x, q.y, q.z, q.w);
        }
        else
        {
          tr->_LocalRot = baseRot;
        }
        ioWorld.MarkTransformDirty(ent);
      }
    }
  }

  // Left-hand pistol when Dual Pistols are active
  if ( _DualPistolLeft.IsValid() && ioWorld.IsAlive(_DualPistolLeft) )
  {
    const bool showLeft = iVisible && iInv._DualPistols && ( iInv._ActiveWeapon == HalWeaponId::Pistol );
    if ( auto * rend = ioWorld.GetRenderable(_DualPistolLeft) )
    {
      if ( rend->_Visible != showLeft )
      {
        rend->_Visible = showLeft;
        ioWorld.MarkRenderableDirty(_DualPistolLeft);
      }
    }
    if ( showLeft )
    {
      if ( auto * tr = ioWorld.GetTransform(_DualPistolLeft) )
      {
        tr->_LocalPos = iEyePos
          + iLookFwd   * ( 0.52f - recoilZ * 0.6f )
          - iLookRight * ( 0.24f - bobX )
          - iLookUp    * ( 0.22f + bobY + swapDip );
        tr->_LocalRot = baseRot;
        ioWorld.MarkTransformDirty(_DualPistolLeft);
      }
    }
  }
}

} // namespace Hal
