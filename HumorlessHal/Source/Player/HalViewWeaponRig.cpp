#include "Player/HalViewWeaponRig.h"
#include "Core/HalWorld.h"

#include <RTRT/Assets/GreyboxPrimitives.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Hal
{

bool HalViewWeaponRig::Contains( RTRT::Core::EntityHandle iEntity ) const
{
  auto hasNode = [iEntity]( const RTRT::Assets::ModelInstance & iModel ) {
    const auto & nodes = iModel._NodeEntities;
    return std::find(nodes.begin(), nodes.end(), iEntity) != nodes.end();
  };
  if ( iEntity == _DualPistolLeft || hasNode(_DualLeftInstance) )
    return true;
  for ( size_t i = 0; i < _WeaponEntities.size(); ++i )
    if ( iEntity == _WeaponEntities[i] || hasNode(_WeaponInstances[i]) )
      return true;
  return false;
}

namespace
{

const Vec4 kRotY180(0.0f, 1.0f, 0.0f, 0.0f);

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
// SpawnAnchor / SpawnProxyPart / EnsureCreated / Clear
// ----------------------------------------------------------------------------
RTRT::Core::EntityHandle HalViewWeaponRig::SpawnAnchor( RTRT::World::EntityWorld & ioWorld,
                                                        const std::string & iName )
{
  const RTRT::Core::EntityHandle ent = ioWorld.CreateEntity(iName);
  if ( auto * tag = ioWorld.GetTag(ent) )
    tag->_Flags |= RTRT::World::EntityFlag_Transient;
  return ent;
}

RTRT::Core::EntityHandle HalViewWeaponRig::SpawnProxyPart( RTRT::World::EntityWorld & ioWorld,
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

  _WeaponVisible.fill(false);
  _ShotgunPumpPending.fill(false);
  _DualLeftVisible      = false;
  _DualAlternateLeft    = false;
  _LastActiveWeapon     = HalWeaponId::Count;
  _LastFireCooldown     = 0.0f;
  _MinigunBarrelsEntity = RTRT::Core::EntityHandle::Invalid();
  _LoadedRocket = RTRT::Core::EntityHandle::Invalid();

  auto setupGlbWeapon = [&]( HalWeaponId iId,
                             const char * iName,
                             const char * iRelPath,
                             const Vec3 & iLocalPos,
                             const Vec3 & iScale,
                             const Vec3 & iFallbackSize,
                             const Vec3 & iFallbackColor ) -> bool
  {
    const size_t idx = static_cast<size_t>(iId);
    auto & prefab = _WeaponPrefabs[idx];
    if ( !prefab.IsValid() )
      RTRT::Assets::Loader::LoadModelPrefab(ResolveHalPath(iRelPath), ioAssets, prefab);

    if ( !prefab.IsValid() )
    {
      _WeaponEntities[idx] = SpawnProxyPart(ioWorld, ioAssets, iName, iFallbackSize, iFallbackColor);
      return false;
    }

    const RTRT::Core::EntityHandle anchor = SpawnAnchor(ioWorld, iName);
    _WeaponEntities[idx] = anchor;

    RTRT::Assets::ModelInstantiateDesc desc;
    desc._Parent         = anchor;
    desc._RootName       = std::string(iName) + "_Model";
    desc._LocalPos       = iLocalPos;
    desc._LocalRot       = kRotY180;
    desc._LocalScale     = iScale;
    desc._EntityFlags    = RTRT::World::EntityFlag_Transient;
    desc._Visible        = false;
    desc._CastShadow     = false;
    desc._ReceivesDecals = false;
    _WeaponInstances[idx] = RTRT::Assets::Loader::InstantiateModelPrefab(prefab, ioWorld, ioAssets, desc);
    return true;
  };

  // Slot 0: Heavy Service Pistol (cm -> 0.01 scale; right-hand + left-hand Dual twin)
  const Vec3 pistolOffset(0.04f, -1.56f, -0.26f);
  if ( setupGlbWeapon(HalWeaponId::Pistol, "ViewWep_Pistol", "Assets/Weapons/Weapon_HeavyPistol.glb",
                      pistolOffset, Vec3(0.01f),
                      Vec3(0.06f, 0.11f, 0.30f), Vec3(0.28f, 0.30f, 0.34f)) )
  {
    const auto & pPrefab = _WeaponPrefabs[static_cast<size_t>(HalWeaponId::Pistol)];
    auto & clips = _WeaponClips[static_cast<size_t>(HalWeaponId::Pistol)];
    clips._Draw  = pPrefab.FindClip("Draw");
    clips._Shoot = pPrefab.FindClip("Shoot");
    clips._Idle  = clips._Shoot;

    if ( auto * anim = ioWorld.GetAnimator(_WeaponInstances[static_cast<size_t>(HalWeaponId::Pistol)]._AnimatorEntity) )
    {
      anim->_Clip    = clips._Shoot;
      anim->_Time    = 0.0f;
      anim->_Playing = false;
      anim->_Loop    = false;
      ioWorld.EvaluateAnimatorPose(_WeaponInstances[static_cast<size_t>(HalWeaponId::Pistol)]._AnimatorEntity, ioAssets, false);
    }

    // Reflect the entire animated rig, including its offset, in camera space.
    const RTRT::Core::EntityHandle leftAnchor = SpawnAnchor(ioWorld, "ViewWep_PistolL");
    _DualPistolLeft = leftAnchor;
    if ( auto * tr = ioWorld.GetTransform(leftAnchor) )
      tr->_LocalScale.x = -1.0f;

    RTRT::Assets::ModelInstantiateDesc lDesc;
    lDesc._Parent         = leftAnchor;
    lDesc._RootName       = "ViewWep_PistolL_Model";
    lDesc._LocalPos       = pistolOffset;
    lDesc._LocalRot       = kRotY180;
    lDesc._LocalScale     = Vec3(0.01f);
    lDesc._EntityFlags    = RTRT::World::EntityFlag_Transient;
    lDesc._Visible        = false;
    lDesc._CastShadow     = false;
    lDesc._ReceivesDecals = false;
    _DualLeftInstance = RTRT::Assets::Loader::InstantiateModelPrefab(pPrefab, ioWorld, ioAssets, lDesc);
    if ( auto * anim = ioWorld.GetAnimator(_DualLeftInstance._AnimatorEntity) )
    {
      anim->_Clip    = clips._Shoot;
      anim->_Time    = 0.0f;
      anim->_Playing = false;
      anim->_Loop    = false;
      ioWorld.EvaluateAnimatorPose(_DualLeftInstance._AnimatorEntity, ioAssets, false);
    }
  }
  else
  {
    _DualPistolLeft = SpawnProxyPart(ioWorld, ioAssets, "ViewWep_PistolL", Vec3(0.06f, 0.11f, 0.30f), Vec3(0.28f, 0.30f, 0.34f));
  }

  // Slot 1: Double-Barrel Coach Shotgun (cm -> 0.0085 scale)
  if ( setupGlbWeapon(HalWeaponId::Shotgun, "ViewWep_Shotgun", "Assets/Weapons/Weapon_CoachShotgun.glb",
                      Vec3(0.15f, -0.16f, -0.24f), Vec3(0.0085f),
                      Vec3(0.11f, 0.09f, 0.56f), Vec3(0.55f, 0.28f, 0.14f)) )
  {
    const auto & prefab = _WeaponPrefabs[static_cast<size_t>(HalWeaponId::Shotgun)];
    auto & clips = _WeaponClips[static_cast<size_t>(HalWeaponId::Shotgun)];
    clips._Idle  = prefab.FindClip("Idle");
    clips._Draw  = prefab.FindClip("Draw");
    clips._Shoot = prefab.FindClip("Shoot");
    clips._Pump  = prefab.FindClip("Pump");
    SetClip(_WeaponInstances[static_cast<size_t>(HalWeaponId::Shotgun)]._AnimatorEntity,
            clips._Idle, true, 1.0f, false, true, ioWorld, &ioAssets);
  }

  // Slot 2: M-600 Rotary Minigun (meters -> 0.85 scale)
  if ( setupGlbWeapon(HalWeaponId::Minigun, "ViewWep_Minigun", "Assets/Weapons/Weapon_RotaryMinigun.glb",
                      Vec3(0.20f, -0.24f, -0.34f), Vec3(0.85f),
                      Vec3(0.16f, 0.16f, 0.68f), Vec3(0.62f, 0.58f, 0.22f)) )
  {
    const size_t idx = static_cast<size_t>(HalWeaponId::Minigun);
    const auto & prefab = _WeaponPrefabs[idx];
    auto & clips = _WeaponClips[idx];
    clips._Idle  = prefab.FindClip("Idle");
    clips._Draw  = prefab.FindClip("Draw");
    clips._Shoot = prefab.FindClip("Shoot");
    _MinigunBarrelsEntity = _WeaponInstances[idx].FindNodeEntity(prefab, "barrels");
    if ( _MinigunBarrelsEntity.IsValid() )
    {
      if ( const auto * bTr = ioWorld.GetTransform(_MinigunBarrelsEntity) )
        _MinigunBarrelsBaseRot = bTr->_LocalRot;
    }
    SetClip(_WeaponInstances[idx]._AnimatorEntity,
            clips._Idle, true, 1.0f, false, true, ioWorld, &ioAssets);
  }

  // Slot 3: Goliath Rocket Launcher (meters -> 0.92 scale)
  if ( setupGlbWeapon(HalWeaponId::RocketLauncher, "ViewWep_Rocket", "Assets/Weapons/Weapon_RocketLauncher.glb",
                      Vec3(0.06f, -1.42f, -0.14f), Vec3(0.92f),
                      Vec3(0.17f, 0.17f, 0.72f), Vec3(0.76f, 0.26f, 0.14f)) )
  {
    const size_t idx = static_cast<size_t>(HalWeaponId::RocketLauncher);
    const auto & prefab = _WeaponPrefabs[idx];
    auto & clips = _WeaponClips[idx];
    clips._Idle  = prefab.FindClip("MC_RPG7_idle");
    clips._Walk  = prefab.FindClip("MC_RPG7_walk_fwd_loop");
    clips._Draw  = prefab.FindClip("MC_RPG7_show");
    clips._Shoot = prefab.FindClip("MC_RPG7_shoot");
    for ( auto ent : _WeaponInstances[idx]._NodeEntities )
    {
      const auto * rend = ioWorld.GetRenderable(ent);
      const auto * mat = rend ? ioAssets.GetMaterial(rend->_Material) : nullptr;
      if ( mat && mat->_Name == "rockets" )
      {
        _LoadedRocket = ent;
        break;
      }
    }
    SetClip(_WeaponInstances[idx]._AnimatorEntity,
            clips._Idle, true, 1.0f, false, true, ioWorld, &ioAssets);
  }

  // Slots 4 & 5: M7 Greybox Proxies (Grenade Launcher & Laser Repeater)
  _WeaponEntities[static_cast<size_t>(HalWeaponId::GrenadeLauncher)] =
    SpawnProxyPart(ioWorld, ioAssets, "ViewWep_Grenade", Vec3(0.15f, 0.14f, 0.52f), Vec3(0.46f, 0.52f, 0.18f));
  _WeaponEntities[static_cast<size_t>(HalWeaponId::LaserRepeater)] =
    SpawnProxyPart(ioWorld, ioAssets, "ViewWep_Laser", Vec3(0.12f, 0.12f, 0.64f), Vec3(0.14f, 0.72f, 0.88f));

  _Created = true;
}

void HalViewWeaponRig::Clear( RTRT::World::EntityWorld & ioWorld )
{
  for ( size_t i = 0u; i < _WeaponEntities.size(); ++i )
  {
    if ( _WeaponEntities[i].IsValid() && ioWorld.IsAlive(_WeaponEntities[i]) )
      ioWorld.DestroyEntity(_WeaponEntities[i]);
    _WeaponEntities[i]  = RTRT::Core::EntityHandle::Invalid();
    _WeaponInstances[i] = RTRT::Assets::ModelInstance{};
    _WeaponPrefabs[i]   = RTRT::Assets::ModelPrefab{};
    _WeaponClips[i]     = WeaponAnimClips{};
    _WeaponVisible[i]   = false;
    _ShotgunPumpPending[i] = false;
  }
  if ( _DualPistolLeft.IsValid() && ioWorld.IsAlive(_DualPistolLeft) )
    ioWorld.DestroyEntity(_DualPistolLeft);
  _DualPistolLeft       = RTRT::Core::EntityHandle::Invalid();
  _DualLeftInstance     = RTRT::Assets::ModelInstance{};
  _DualLeftVisible      = false;
  _MinigunBarrelsEntity = RTRT::Core::EntityHandle::Invalid();
  _LoadedRocket = RTRT::Core::EntityHandle::Invalid();
  _LastActiveWeapon     = HalWeaponId::Count;
  _LastFireCooldown     = 0.0f;
  _Created              = false;
}

// ----------------------------------------------------------------------------
// Animation Helpers
// ----------------------------------------------------------------------------
void HalViewWeaponRig::SetClip( RTRT::Core::EntityHandle iAnimEnt,
                                RTRT::Core::AnimClipHandle iClip,
                                bool iLoop,
                                float iSpeed,
                                bool iPlaying,
                                bool iRestart,
                                RTRT::World::EntityWorld & ioWorld,
                                const RTRT::Assets::Registry * iAssetsForImmediateEval )
{
  if ( !iAnimEnt.IsValid() || !iClip.IsValid() )
    return;
  auto * anim = ioWorld.GetAnimator(iAnimEnt);
  if ( !anim )
    return;

  if ( iRestart || ( anim->_Clip != iClip ) )
  {
    anim->_Clip          = iClip;
    anim->_PrevClip      = RTRT::Core::AnimClipHandle::Invalid();
    anim->_BlendDuration = 0.0f;
    anim->_BlendElapsed  = 0.0f;
    anim->_Time          = 0.0f;
    anim->_Finished      = false;
  }
  anim->_Loop    = iLoop;
  anim->_Speed   = iSpeed;
  anim->_Playing = iPlaying;

  if ( iAssetsForImmediateEval )
    ioWorld.EvaluateAnimatorPose(iAnimEnt, *iAssetsForImmediateEval, false);
}

void HalViewWeaponRig::TriggerDrawClip( HalWeaponId iId,
                                        bool iDualActive,
                                        RTRT::World::EntityWorld & ioWorld,
                                        const RTRT::Assets::Registry & iAssets )
{
  const size_t idx = static_cast<size_t>(iId);
  const auto & clips = _WeaponClips[idx];
  const auto animEnt = _WeaponInstances[idx]._AnimatorEntity;
  _ShotgunPumpPending[idx] = false;

  if ( animEnt.IsValid() && clips._Draw.IsValid() )
  {
    const float speed = ( iId == HalWeaponId::Pistol ) ? 2.6f : 2.8f;
    SetClip(animEnt, clips._Draw, false, speed, true, true, ioWorld, &iAssets);
  }
  if ( ( iId == HalWeaponId::Pistol ) && iDualActive && _DualLeftInstance._AnimatorEntity.IsValid() && clips._Draw.IsValid() )
  {
    SetClip(_DualLeftInstance._AnimatorEntity, clips._Draw, false, 2.6f, true, true, ioWorld, &iAssets);
  }
}

void HalViewWeaponRig::TriggerShootClip( HalWeaponId iId,
                                         bool iDualActive,
                                         RTRT::World::EntityWorld & ioWorld )
{
  const size_t idx = static_cast<size_t>(iId);
  const auto & clips = _WeaponClips[idx];
  if ( !clips._Shoot.IsValid() )
    return;

  if ( iId == HalWeaponId::Pistol )
  {
    if ( iDualActive && _DualAlternateLeft && _DualLeftInstance._AnimatorEntity.IsValid() )
    {
      SetClip(_DualLeftInstance._AnimatorEntity, clips._Shoot, false, 1.25f, true, true, ioWorld);
    }
    else
    {
      SetClip(_WeaponInstances[idx]._AnimatorEntity, clips._Shoot, false, 1.25f, true, true, ioWorld);
    }
    if ( iDualActive )
      _DualAlternateLeft = !_DualAlternateLeft;
  }
  else if ( iId == HalWeaponId::Shotgun )
  {
    SetClip(_WeaponInstances[idx]._AnimatorEntity, clips._Shoot, false, 1.05f, true, true, ioWorld);
    _ShotgunPumpPending[idx] = clips._Pump.IsValid();
  }
  else if ( iId == HalWeaponId::Minigun )
  {
    SetClip(_WeaponInstances[idx]._AnimatorEntity, clips._Shoot, true, 1.0f, true, false, ioWorld);
  }
  else if ( iId == HalWeaponId::RocketLauncher )
  {
    SetClip(_WeaponInstances[idx]._AnimatorEntity, clips._Shoot, false, 1.15f, true, true, ioWorld);
  }
}

// ----------------------------------------------------------------------------
// Update & PostAnimationTick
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
                               RTRT::World::EntityWorld & ioWorld,
                               const RTRT::Assets::Registry & iAssets )
{
  if ( !_Created )
    return;

  if ( iGrounded && ( iHorizSpeed > 0.5f ) )
    _BobPhase += iDeltaTime * std::clamp(iHorizSpeed * 1.15f, 3.0f, 12.0f);

  const float bobScale  = iGrounded ? std::clamp(iHorizSpeed / 10.5f, 0.0f, 1.0f) : 0.0f;
  const float bobX      = std::cos(_BobPhase) * 0.012f * bobScale;
  const float bobY      = std::abs(std::sin(_BobPhase)) * 0.014f * bobScale;
  const float swapDip   = std::clamp(iInv._SwapTimer / 0.18f, 0.0f, 1.0f) * 0.22f;
  const float recoilZ   = iInv._RecoilKick * 0.09f;

  const Vec4 baseRot    = BasisToQuat(iLookRight, iLookUp, iLookFwd);
  const size_t activeIdx = static_cast<size_t>(iInv._ActiveWeapon);
  const bool dualActive = iInv._DualPistols && ( iInv._ActiveWeapon == HalWeaponId::Pistol );

  // Detect equip & fire transitions
  const bool weaponChanged = ( iInv._ActiveWeapon != _LastActiveWeapon );
  const bool shotFired     = !weaponChanged && ( iInv._FireCooldown > _LastFireCooldown + 0.02f );
  if ( weaponChanged && iVisible )
    TriggerDrawClip(iInv._ActiveWeapon, dualActive, ioWorld, iAssets);
  else if ( shotFired && iVisible )
    TriggerShootClip(iInv._ActiveWeapon, dualActive, ioWorld);

  _LastActiveWeapon = iInv._ActiveWeapon;
  _LastFireCooldown = iInv._FireCooldown;

  for ( size_t i = 0u; i < _WeaponEntities.size(); ++i )
  {
    const RTRT::Core::EntityHandle ent = _WeaponEntities[i];
    if ( !ent.IsValid() || !ioWorld.IsAlive(ent) )
      continue;

    const bool show = iVisible && ( i == activeIdx );
    const bool hasPrefab = _WeaponPrefabs[i].IsValid();
    if ( show != _WeaponVisible[i] )
    {
      _WeaponVisible[i] = show;
      RTRT::Assets::Loader::SetSubtreeVisible(ioWorld, ent, show);
      if ( !show && hasPrefab )
      {
        if ( auto * anim = ioWorld.GetAnimator(_WeaponInstances[i]._AnimatorEntity) )
          anim->_Playing = false;
      }
    }

    if ( !show )
      continue;

    if ( auto * tr = ioWorld.GetTransform(ent) )
    {
      if ( hasPrefab )
      {
        const float recScale = ( i == static_cast<size_t>(HalWeaponId::RocketLauncher) ) ? 0.65f
          : ( ( i == static_cast<size_t>(HalWeaponId::Minigun) ) ? 0.35f : 0.70f );
        tr->_LocalPos = iEyePos
          - iLookFwd   * ( recoilZ * recScale )
          + iLookRight * bobX
          - iLookUp    * ( bobY + swapDip * 0.65f );
        tr->_LocalRot = baseRot;
      }
      else
      {
        tr->_LocalPos = iEyePos
          + iLookFwd   * ( 0.52f - recoilZ )
          + iLookRight * ( 0.24f + bobX )
          - iLookUp    * ( 0.22f + bobY + swapDip );
        tr->_LocalRot = baseRot;
      }
      ioWorld.MarkTransformDirty(ent);
    }

    // Advance per-weapon animation state machine for the active .glb weapon
    if ( hasPrefab )
    {
      const auto wid = static_cast<HalWeaponId>(i);
      const auto animEnt = _WeaponInstances[i]._AnimatorEntity;
      const auto & clips = _WeaponClips[i];
      auto * anim = ioWorld.GetAnimator(animEnt);
      if ( anim )
      {
        if ( wid == HalWeaponId::Pistol )
        {
          if ( anim->_Playing && anim->_Finished )
          {
            SetClip(animEnt, clips._Shoot, false, 1.0f, false, true, ioWorld, &iAssets);
          }
        }
        else if ( wid == HalWeaponId::Shotgun )
        {
          if ( anim->_Clip == clips._Shoot )
          {
            if ( anim->_Finished )
            {
              if ( _ShotgunPumpPending[i] && clips._Pump.IsValid() )
              {
                _ShotgunPumpPending[i] = false;
                SetClip(animEnt, clips._Pump, false, 1.35f, true, true, ioWorld);
              }
              else if ( clips._Idle.IsValid() )
              {
                anim->CrossfadeTo(clips._Idle, 0.10f, true, 1.0f);
                anim->_Playing = true;
              }
            }
          }
          else if ( ( anim->_Clip == clips._Pump ) || ( anim->_Clip == clips._Draw ) )
          {
            if ( anim->_Finished && clips._Idle.IsValid() )
            {
              anim->CrossfadeTo(clips._Idle, 0.10f, true, 1.0f);
              anim->_Playing = true;
            }
          }
          else if ( !anim->_Playing && clips._Idle.IsValid() )
          {
            SetClip(animEnt, clips._Idle, true, 1.0f, true, false, ioWorld);
          }
        }
        else if ( wid == HalWeaponId::Minigun )
        {
          const bool spinningFire = ( iInv._MinigunSpinup >= 0.95f ) && iInv._MinigunSpinning;
          if ( ( anim->_Clip == clips._Draw ) && !anim->_Finished )
          {
            anim->_Playing = true;
          }
          else if ( spinningFire && clips._Shoot.IsValid() )
          {
            if ( anim->_Clip != clips._Shoot )
              SetClip(animEnt, clips._Shoot, true, 1.0f, true, false, ioWorld);
            else
              anim->_Playing = true;
          }
          else if ( clips._Idle.IsValid() )
          {
            if ( anim->_Clip != clips._Idle )
              anim->CrossfadeTo(clips._Idle, 0.12f, true, 1.0f);
            anim->_Playing = true;
          }
        }
        else if ( wid == HalWeaponId::RocketLauncher )
        {
          const bool isOneShot = ( anim->_Clip == clips._Draw ) || ( anim->_Clip == clips._Shoot );
          if ( isOneShot && !anim->_Finished )
          {
            anim->_Playing = true;
          }
          else
          {
            const bool walking = iGrounded && ( iHorizSpeed > 1.5f ) && clips._Walk.IsValid();
            const RTRT::Core::AnimClipHandle want = walking ? clips._Walk : clips._Idle;
            if ( want.IsValid() )
            {
              if ( anim->_Clip != want )
                anim->CrossfadeTo(want, 0.12f, true, 1.0f);
              anim->_Playing = true;
            }
          }

          // The authored missile flies out and blends back. Only the gameplay
          // projectile should be visible until the next round is seated.
          if ( auto * round = ioWorld.GetRenderable(_LoadedRocket) )
          {
            const bool firing = anim->_Clip == clips._Shoot ||
                                ( anim->IsCrossfading() && anim->_PrevClip == clips._Shoot );
            const bool showRound = !firing;
            if ( round->_Visible != showRound )
            {
              round->_Visible = showRound;
              ioWorld.MarkRenderableDirty(_LoadedRocket);
            }
          }
        }
      }
    }
  }

  // Left-hand pistol when Dual Pistols are active
  if ( _DualPistolLeft.IsValid() && ioWorld.IsAlive(_DualPistolLeft) )
  {
    const bool showLeft = iVisible && dualActive;
    const bool hasPrefab = _WeaponPrefabs[static_cast<size_t>(HalWeaponId::Pistol)].IsValid();
    if ( showLeft != _DualLeftVisible )
    {
      _DualLeftVisible = showLeft;
      RTRT::Assets::Loader::SetSubtreeVisible(ioWorld, _DualPistolLeft, showLeft);
      if ( !showLeft && hasPrefab )
      {
        if ( auto * anim = ioWorld.GetAnimator(_DualLeftInstance._AnimatorEntity) )
          anim->_Playing = false;
      }
    }
    if ( showLeft )
    {
      if ( auto * tr = ioWorld.GetTransform(_DualPistolLeft) )
      {
        if ( hasPrefab )
        {
          tr->_LocalPos = iEyePos
            - iLookFwd   * ( recoilZ * 0.45f )
            + iLookRight * bobX
            - iLookUp    * ( bobY + swapDip * 0.65f );
        }
        else
        {
          tr->_LocalPos = iEyePos
            + iLookFwd   * ( 0.52f - recoilZ * 0.6f )
            - iLookRight * ( 0.24f - bobX )
            - iLookUp    * ( 0.22f + bobY + swapDip );
        }
        tr->_LocalRot = baseRot;
        ioWorld.MarkTransformDirty(_DualPistolLeft);
      }
      if ( hasPrefab )
      {
        if ( auto * anim = ioWorld.GetAnimator(_DualLeftInstance._AnimatorEntity) )
        {
          if ( anim->_Playing && anim->_Finished )
          {
            SetClip(_DualLeftInstance._AnimatorEntity,
                    _WeaponClips[static_cast<size_t>(HalWeaponId::Pistol)]._Shoot,
                    false, 1.0f, false, true, ioWorld, &iAssets);
          }
        }
      }
    }
  }
}

void HalViewWeaponRig::PostAnimationTick( const HalWeaponInventoryComponent & iInv,
                                          RTRT::World::EntityWorld & ioWorld )
{
  if ( !_Created || !_WeaponVisible[static_cast<size_t>(HalWeaponId::Minigun)] )
    return;
  if ( !_MinigunBarrelsEntity.IsValid() || !ioWorld.IsAlive(_MinigunBarrelsEntity) )
    return;

  if ( auto * tr = ioWorld.GetTransform(_MinigunBarrelsEntity) )
  {
    const glm::quat qBase(_MinigunBarrelsBaseRot.w, _MinigunBarrelsBaseRot.x, _MinigunBarrelsBaseRot.y, _MinigunBarrelsBaseRot.z);
    const glm::quat qSpin = glm::angleAxis(iInv._BarrelSpinAngle, Vec3(0.0f, 0.0f, 1.0f));
    const glm::quat q = glm::normalize(qBase * qSpin);
    tr->_LocalRot = Vec4(q.x, q.y, q.z, q.w);
    ioWorld.MarkTransformDirty(_MinigunBarrelsEntity);
  }
}

} // namespace Hal
