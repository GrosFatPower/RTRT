#include "FpsGame.h"

#include "Camera.h"
#include "FpsGameMap.h"
#include "Light.h"
#include "Loader.h"
#include "Material.h"
#include "Mesh.h"
#include "MeshInstance.h"
#include "PathUtils.h"
#include "ProceduralMesh.h"
#include "RenderSettings.h"
#include "Scene.h"
#include "Texture.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>

namespace FPS
{
using namespace RTRT;

// ----------------------------------------------------------------------------
// Local helpers
// ----------------------------------------------------------------------------
static FpsSceneObject MakeBox( const std::string & iName,
                               const Vec3 & iCenter,
                               const Vec3 & iHalfExtents,
                               FpsMaterialSlot iMaterial,
                               bool iCollidable = true )
{
  FpsSceneObject object;
  object._Name = iName;
  object._Center = iCenter;
  object._HalfExtents = iHalfExtents;
  object._Material = iMaterial;
  switch ( iMaterial )
  {
    case FpsMaterialSlot::Floor:  object._MaterialName = "floor";  break;
    case FpsMaterialSlot::Wall:   object._MaterialName = "wall";   break;
    case FpsMaterialSlot::Pillar: object._MaterialName = "pillar"; break;
    case FpsMaterialSlot::Crate:  object._MaterialName = "crate";  break;
    case FpsMaterialSlot::Accent: object._MaterialName = "accent"; break;
    default:                      object._MaterialName = "wall";   break;
  }
  object._Collidable = iCollidable;
  object._Visible = true;
  return object;
}

static std::filesystem::path GetPropFilePath( const std::string & iPath )
{
  const std::filesystem::path filepath(iPath);
  if ( filepath.is_absolute() )
    return filepath.lexically_normal();
  return std::filesystem::path(PathUtils::GetAssetPath(iPath)).lexically_normal();
}

static std::string MakePropResourceName( const FpsMapProp & iProp, int iPropIndex, const std::string & iName )
{
  std::string name = "__FpsProp_" + std::to_string(iPropIndex) + "_" + iProp._Name;
  for ( char & c : name )
  {
    if ( std::isspace(static_cast<unsigned char>(c)) )
      c = '_';
  }

  if ( !iName.empty() )
    name += "_" + iName;
  return name;
}

static int RemapMaterialTextureID( float & ioTextureID, const std::vector<int> & iTextureIDs )
{
  if ( ioTextureID < 0.f )
    return 0;

  const int srcID = static_cast<int>(ioTextureID + 0.5f);
  if ( srcID >= static_cast<int>(iTextureIDs.size()) )
    return 1;

  ioTextureID = static_cast<float>(iTextureIDs[srcID]);
  return 0;
}

static Mat4x4 BuildEulerTransform( const Vec3 & iPosition, const Vec3 & iRotation, const Vec3 & iScale )
{
  const Vec3 rotRad(MathUtil::ToRadians(iRotation.x),
                    MathUtil::ToRadians(iRotation.y),
                    MathUtil::ToRadians(iRotation.z));

  Mat4x4 transform = glm::translate(iPosition);
  transform = transform * glm::rotate(rotRad.x, Vec3(1.f, 0.f, 0.f));
  transform = transform * glm::rotate(rotRad.y, Vec3(0.f, 1.f, 0.f));
  transform = transform * glm::rotate(rotRad.z, Vec3(0.f, 0.f, 1.f));
  transform = transform * glm::scale(iScale);
  return transform;
}

static glm::quat QuatFromVec4( const Vec4 & iQuat )
{
  glm::quat quat(iQuat.w, iQuat.x, iQuat.y, iQuat.z);
  const float len = glm::length(quat);
  if ( len <= EPSILON )
    return glm::quat(1.f, 0.f, 0.f, 0.f);
  return glm::normalize(quat);
}

static Vec4 Vec4FromEuler( const Vec3 & iRotation )
{
  glm::quat quat = glm::quat_cast(glm::mat3(BuildEulerTransform(Vec3(0.f), iRotation, Vec3(1.f))));
  return Vec4(quat.x, quat.y, quat.z, quat.w);
}

static Mat4x4 BuildObjectRotationTransform( const FpsSceneObject & iObject )
{
  Vec4 orientation = iObject._Orientation;
  if ( glm::length(orientation) <= EPSILON )
    orientation = Vec4FromEuler(iObject._Rotation);

  return glm::toMat4(QuatFromVec4(orientation));
}

static Mat4x4 BuildSceneObjectTransform( const FpsSceneObject & iObject, const Vec3 & iScale )
{
  Mat4x4 transform = glm::translate(iObject._Center);
  transform = transform * BuildObjectRotationTransform(iObject);
  transform = transform * glm::scale(iScale);
  return transform;
}

static Vec3 ObjectCollisionHalfExtents( const FpsSceneObject & iObject )
{
  if ( ( glm::length(iObject._Rotation) <= EPSILON ) && ( glm::length(iObject._Orientation - Vec4(0.f, 0.f, 0.f, 1.f)) <= EPSILON ) )
    return iObject._HalfExtents;

  const Mat4x4 rotation = BuildObjectRotationTransform(iObject);
  Vec3 corners[8] =
  {
    Vec3(-iObject._HalfExtents.x, -iObject._HalfExtents.y, -iObject._HalfExtents.z),
    Vec3( iObject._HalfExtents.x, -iObject._HalfExtents.y, -iObject._HalfExtents.z),
    Vec3(-iObject._HalfExtents.x,  iObject._HalfExtents.y, -iObject._HalfExtents.z),
    Vec3( iObject._HalfExtents.x,  iObject._HalfExtents.y, -iObject._HalfExtents.z),
    Vec3(-iObject._HalfExtents.x, -iObject._HalfExtents.y,  iObject._HalfExtents.z),
    Vec3( iObject._HalfExtents.x, -iObject._HalfExtents.y,  iObject._HalfExtents.z),
    Vec3(-iObject._HalfExtents.x,  iObject._HalfExtents.y,  iObject._HalfExtents.z),
    Vec3( iObject._HalfExtents.x,  iObject._HalfExtents.y,  iObject._HalfExtents.z)
  };

  Vec3 halfExtents(0.f);
  for ( int i = 0; i < 8; ++i )
  {
    const Vec3 corner = Vec3(rotation * Vec4(corners[i], 1.f));
    halfExtents = MathUtil::Max(halfExtents, Vec3(std::abs(corner.x), std::abs(corner.y), std::abs(corner.z)));
  }

  return halfExtents;
}

static AABB<Vec3> TransformAABB( const AABB<Vec3> & iBox, const Mat4x4 & iTransform )
{
  Vec3 corners[8];
  iBox.Corners(corners);

  AABB<Vec3> result;
  for ( int i = 0; i < 8; ++i )
    result.Insert(MathUtil::TransformPoint(corners[i], iTransform));

  return result;
}

static Material MakeMaterial( const Vec3 & iAlbedo, float iRoughness, float iMetallic = 0.f, float iReflectance = 0.5f )
{
  Material material;
  material._Albedo = iAlbedo;
  material._Roughness = iRoughness;
  material._Metallic = iMetallic;
  material._Reflectance = iReflectance;
  return material;
}

// ----------------------------------------------------------------------------
// FpsGameSettings
// ----------------------------------------------------------------------------
FpsGameSettings::FpsGameSettings()
{
  FpsWeaponSlotConfig & launcher = _WeaponSlots[(int)FpsWeaponId::GrenadeLauncher];
  launcher._Id = FpsWeaponId::GrenadeLauncher;
  launcher._Name = "GRENADE LAUNCHER";
  launcher._FireMode = FpsWeaponFireMode::Projectile;
  launcher._AssetPath = "overwatch_junkrats_grenade_launcher/scene.gltf";
  launcher._Automatic = false;
  launcher._FireCooldown = _ProjectileCooldown;
  launcher._MaxRange = 0.f;
  launcher._ClipCapacity = _MaxProjectileAmmo;
  launcher._ReloadDuration = 0.f;
  launcher._DrawDuration = 0.28f;
  launcher._ShootAnimDuration = 0.18f;
  launcher._View._Offset = _ViewWeaponOffset;
  launcher._View._Rotation = _ViewWeaponRotation;
  launcher._View._Scale = _ViewWeaponScale;
  launcher._View._ModelPivot = Vec3(0.f);
  launcher._View._FlipModelX = false;

  FpsWeaponSlotConfig & mark23 = _WeaponSlots[(int)FpsWeaponId::Mark23Pistol];
  mark23._Id = FpsWeaponId::Mark23Pistol;
  mark23._Name = "MARK 23 PISTOL";
  mark23._FireMode = FpsWeaponFireMode::Hitscan;
  mark23._AssetPath = "mark_23__animated_free/scene.gltf";
  mark23._Automatic = false;
  mark23._FireCooldown = 0.22f;
  mark23._MaxRange = 120.f;
  mark23._ClipCapacity = 12;
  mark23._ReloadDuration = 3.7667f;
  mark23._DrawDuration = 0.8333f;
  mark23._ShootAnimDuration = 0.3333f;
  mark23._View._Offset = Vec3(0.16f, -0.18f, 0.48f);
  mark23._View._Rotation = Vec3(0.f, -4.5f, 0.f);
  mark23._View._Scale = 0.010f;
  mark23._View._ModelPivot = Vec3(-11.135f, 142.974f, -1.07f);
  mark23._View._FlipModelX = true;

  FpsWeaponSlotConfig & carbine = _WeaponSlots[(int)FpsWeaponId::CarbineRifle];
  carbine._Id = FpsWeaponId::CarbineRifle;
  carbine._Name = "CARBINE RIFLE";
  carbine._FireMode = FpsWeaponFireMode::Hitscan;
  carbine._AssetPath = "fps_animated_carbine/scene.gltf";
  carbine._Automatic = true;
  carbine._FireCooldown = 0.10f;
  carbine._MaxRange = 160.f;
  carbine._ClipCapacity = 30;
  carbine._ReloadDuration = 1.9667f;
  carbine._DrawDuration = 1.4000f;
  carbine._ShootAnimDuration = 0.2000f;
  carbine._View._Offset = Vec3(0.16f, -0.24f, 0.36f);
  carbine._View._Rotation = Vec3(0.f);
  carbine._View._Scale = 0.55f;
  carbine._View._ModelPivot = Vec3(0.f, 0.11f, 0.f);
  carbine._View._FlipModelX = true;
}

// ----------------------------------------------------------------------------
// EyePosition
// ----------------------------------------------------------------------------
Vec3 FpsPlayer::EyePosition( const FpsGameSettings & iSettings ) const
{
  return _Position + Vec3(0.f, iSettings._EyeHeight, 0.f);
}

// ----------------------------------------------------------------------------
// ViewPosition
// ----------------------------------------------------------------------------
Vec3 FpsPlayer::ViewPosition( const FpsGameSettings & iSettings ) const
{
  if ( iSettings._FreeLook )
    return EyePosition(iSettings);
  return EyePosition(iSettings) + _HeadBob.GetOffset();
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int FpsGameWorld::Initialize( const FpsGameSettings & iSettings )
{
  BuildDefaultArena();
  return Reset(iSettings);
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int FpsGameWorld::Initialize( const FpsGameSettings & iSettings, const FpsGameMap & iMap )
{
  BuildFromMap(iMap);
  return Reset(iSettings);
}

// ----------------------------------------------------------------------------
// Reset
// ----------------------------------------------------------------------------
int FpsGameWorld::Reset( const FpsGameSettings & iSettings )
{
  _Player._Position = _SpawnPosition;
  _Player._Velocity = Vec3(0.f);
  _Player._Yaw = _SpawnYaw;
  _Player._Pitch = _SpawnPitch;
  _Player._Grounded = false;
  _Player._Health = std::max(0, ( _SpawnHealth >= 0 ) ? _SpawnHealth : iSettings._MaxHealth);
  _Player._Armor = std::max(0, ( _SpawnArmor >= 0 ) ? _SpawnArmor : iSettings._MaxArmor);
  _Player._HeadBob.Reset();

  _ActiveWeaponSlot = MathUtil::Clamp(iSettings._ActiveWeaponSlot, 0, (int)FpsWeaponId::Count - 1);
  _WeaponAnimAction = FpsWeaponAnimAction::Idle;
  _WeaponAnimTimer = 0.f;
  _WeaponFireCooldown = 0.f;
  _WeaponDrawCooldown = 0.f;
  _WeaponRecoil = 0.f;
  _HitMarkerTimer = 0.f;
  _WeaponFiredDirty = false;
  _LastFiredWeaponSlot = _ActiveWeaponSlot;
  _WeaponReloadDirty = false;
  _LastReloadWeaponSlot = _ActiveWeaponSlot;
  _PrevFireHeld = false;
  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
    _WeaponAmmo[s] = std::max(1, iSettings._WeaponSlots[s]._ClipCapacity);

  if ( 0 != _Decals.Initialize(iSettings) )
    return 1;

  return _Projectiles.Initialize(iSettings);
}

// ----------------------------------------------------------------------------
// GetWeaponAmmo
// ----------------------------------------------------------------------------
int FpsGameWorld::GetWeaponAmmo( int iSlot, const FpsGameSettings & iSettings ) const
{
  const int slot = MathUtil::Clamp(iSlot, 0, (int)FpsWeaponId::Count - 1);
  if ( 0 == slot )
    return _Projectiles.GetAmmo();

  return MathUtil::Clamp(_WeaponAmmo[slot], 0, std::max(1, iSettings._WeaponSlots[slot]._ClipCapacity));
}

// ----------------------------------------------------------------------------
// GetWeaponMaxAmmo
// ----------------------------------------------------------------------------
int FpsGameWorld::GetWeaponMaxAmmo( int iSlot, const FpsGameSettings & iSettings ) const
{
  const int slot = MathUtil::Clamp(iSlot, 0, (int)FpsWeaponId::Count - 1);
  if ( 0 == slot )
    return std::max(1, iSettings._MaxProjectileAmmo);

  return std::max(1, iSettings._WeaponSlots[slot]._ClipCapacity);
}

// ----------------------------------------------------------------------------
// SelectWeaponSlot
// ----------------------------------------------------------------------------
bool FpsGameWorld::SelectWeaponSlot( int iSlot, const FpsGameSettings & )
{
  const int slot = MathUtil::Clamp(iSlot, 0, (int)FpsWeaponId::Count - 1);
  if ( slot == _ActiveWeaponSlot )
    return false;

  _ActiveWeaponSlot = slot;
  _WeaponAnimAction = FpsWeaponAnimAction::Draw;
  _WeaponAnimTimer = 0.f;
  _WeaponFireCooldown = 0.f;
  _WeaponDrawCooldown = 0.25f;
  _WeaponRecoil = 0.f;
  return true;
}

// ----------------------------------------------------------------------------
// CycleWeaponSlot
// ----------------------------------------------------------------------------
bool FpsGameWorld::CycleWeaponSlot( int iDelta, const FpsGameSettings & iSettings )
{
  if ( 0 == iDelta )
    return false;

  const int count = (int)FpsWeaponId::Count;
  const int nextSlot = ( _ActiveWeaponSlot + ( iDelta % count ) + count ) % count;
  return SelectWeaponSlot(nextSlot, iSettings);
}

// ----------------------------------------------------------------------------
// TriggerReload
// ----------------------------------------------------------------------------
bool FpsGameWorld::TriggerReload( const FpsGameSettings & iSettings )
{
  const int slot = MathUtil::Clamp(_ActiveWeaponSlot, 0, (int)FpsWeaponId::Count - 1);
  const FpsWeaponSlotConfig & slotCfg = iSettings._WeaponSlots[slot];
  if ( ( 0 == slot ) || ( slotCfg._ReloadDuration <= 0.f ) )
    return false;
  if ( FpsWeaponAnimAction::Reload == _WeaponAnimAction )
    return false;
  if ( _WeaponAmmo[slot] >= slotCfg._ClipCapacity )
    return false;

  _WeaponAnimAction = FpsWeaponAnimAction::Reload;
  _WeaponAnimTimer = 0.f;
  _WeaponFireCooldown = 0.f;
  _WeaponReloadDirty = true;
  _LastReloadWeaponSlot = slot;
  return true;
}

// ----------------------------------------------------------------------------
// ConsumeWeaponFired
// ----------------------------------------------------------------------------
bool FpsGameWorld::ConsumeWeaponFired( int * oWeaponSlot )
{
  const bool fired = _WeaponFiredDirty;
  _WeaponFiredDirty = false;
  if ( fired && oWeaponSlot )
    *oWeaponSlot = _LastFiredWeaponSlot;
  return fired;
}

// ----------------------------------------------------------------------------
// ConsumeWeaponReloaded
// ----------------------------------------------------------------------------
bool FpsGameWorld::ConsumeWeaponReloaded( int * oWeaponSlot )
{
  const bool reloaded = _WeaponReloadDirty;
  _WeaponReloadDirty = false;
  if ( reloaded && oWeaponSlot )
    *oWeaponSlot = _LastReloadWeaponSlot;
  return reloaded;
}

// ----------------------------------------------------------------------------
// FireHitscanWeapon
// ----------------------------------------------------------------------------
bool FpsGameWorld::FireHitscanWeapon( const FpsWeaponSlotConfig & iSlotConfig, const FpsGameSettings & iSettings )
{
  const Vec3 rayOrigin = _Player.EyePosition(iSettings);
  const Vec3 rayDir = PlayerForward();
  const float maxDistance = std::max(1.f, iSlotConfig._MaxRange);

  FpsCollisionRayResult bestHit;
  float bestDist = maxDistance;

  for ( int i = 0; i < static_cast<int>(_Objects.size()); ++i )
  {
    const FpsSceneObject & obj = _Objects[i];
    if ( !obj._Collidable )
      continue;

    FpsCollisionRayResult candidate;
    bool hit = false;
    if ( ( glm::length(obj._Rotation) <= EPSILON ) && ( glm::length(obj._Orientation - Vec4(0.f, 0.f, 0.f, 1.f)) <= EPSILON ) )
    {
      hit = FpsCollision::RaycastAabb(rayOrigin, rayDir, bestDist, obj._Center, obj._HalfExtents, candidate);
    }
    else
    {
      const Mat4x4 rot = BuildObjectRotationTransform(obj);
      FpsCollisionObb obb;
      obb._Center = obj._Center;
      obb._Axis[0] = glm::normalize(Vec3(rot[0]));
      obb._Axis[1] = glm::normalize(Vec3(rot[1]));
      obb._Axis[2] = glm::normalize(Vec3(rot[2]));
      obb._HalfExtents = obj._HalfExtents;
      hit = FpsCollision::RaycastObb(rayOrigin, rayDir, bestDist, obb, candidate);
    }

    if ( hit && ( candidate._Distance < bestDist ) )
    {
      bestDist = candidate._Distance;
      bestHit = candidate;
      bestHit._ObjectIndex = i;
    }
  }

  for ( int i = 0; i < static_cast<int>(_PropCollisionColliders.size()); ++i )
  {
    FpsCollisionRayResult candidate;
    if ( FpsCollision::RaycastObb(rayOrigin, rayDir, bestDist, _PropCollisionColliders[i], candidate) && ( candidate._Distance < bestDist ) )
    {
      bestDist = candidate._Distance;
      bestHit = candidate;
      bestHit._PropIndex = i;
    }
  }

  const size_t nbTerrains = std::min(_Terrains.size(), _TerrainRuntimes.size());
  for ( size_t t = 0; t < nbTerrains; ++t )
  {
    if ( !_Terrains[t]._Collidable )
      continue;

    FpsCollisionRayResult candidate;
    if ( FpsTerrain::Raycast(_Terrains[t], _TerrainRuntimes[t], rayOrigin, rayDir, bestDist, candidate) && ( candidate._Distance < bestDist ) )
    {
      bestDist = candidate._Distance;
      bestHit = candidate;
    }
  }

  if ( bestHit._Hit )
  {
    _Decals.Spawn(iSettings, bestHit._Point, bestHit._Normal);
    _HitMarkerTimer = 0.16f;
  }

  return bestHit._Hit;
}

// ----------------------------------------------------------------------------
// Update
// ----------------------------------------------------------------------------
int FpsGameWorld::Update( float iDeltaTime, const FpsGameInput & iInput, const FpsGameSettings & iSettings )
{
  if ( iInput._ResetPressed )
    Reset(iSettings);

  const float realDt = MathUtil::Clamp(iDeltaTime, 0.f, 0.25f);
  const float dt = MathUtil::Clamp(iDeltaTime, 0.f, 0.05f);
  if ( realDt <= 0.f )
    return 0;

  _WeaponFireCooldown = std::max(0.f, _WeaponFireCooldown - realDt);
  _WeaponDrawCooldown = std::max(0.f, _WeaponDrawCooldown - realDt);
  _HitMarkerTimer = std::max(0.f, _HitMarkerTimer - realDt);
  _WeaponRecoil = std::max(0.f, _WeaponRecoil - realDt * 4.5f);

  if ( iInput._RequestedWeaponSlot >= 0 )
    SelectWeaponSlot(iInput._RequestedWeaponSlot, iSettings);
  else if ( 0 != iInput._WeaponSwitchDelta )
    CycleWeaponSlot(iInput._WeaponSwitchDelta, iSettings);

  const FpsWeaponSlotConfig & slotCfg = iSettings._WeaponSlots[_ActiveWeaponSlot];
  if ( FpsWeaponAnimAction::Idle != _WeaponAnimAction )
  {
    _WeaponAnimTimer += realDt;
    if ( ( FpsWeaponAnimAction::Draw == _WeaponAnimAction ) && ( _WeaponAnimTimer >= slotCfg._DrawDuration ) )
    {
      _WeaponAnimAction = FpsWeaponAnimAction::Idle;
      _WeaponAnimTimer = 0.f;
    }
    else if ( ( FpsWeaponAnimAction::Shoot == _WeaponAnimAction ) && ( _WeaponAnimTimer >= slotCfg._ShootAnimDuration ) )
    {
      _WeaponAnimAction = FpsWeaponAnimAction::Idle;
      _WeaponAnimTimer = 0.f;
    }
    else if ( ( FpsWeaponAnimAction::Reload == _WeaponAnimAction ) && ( _WeaponAnimTimer >= slotCfg._ReloadDuration ) )
    {
      _WeaponAmmo[_ActiveWeaponSlot] = std::max(1, slotCfg._ClipCapacity);
      _WeaponAnimAction = FpsWeaponAnimAction::Idle;
      _WeaponAnimTimer = 0.f;
    }
  }

  if ( iInput._ReloadPressed )
    TriggerReload(iSettings);

  FpsProjectilesUpdateContext projectilesContext(iSettings, _Player, _Objects, _PropCollisionColliders, &_Terrains, &_TerrainRuntimes);
  _Projectiles.Update(realDt, 0.f, projectilesContext);
  _Decals.Update(realDt, iSettings);

  const bool fireDown = iInput._FirePressed || iInput._FireHeld;
  const bool fireJustPressed = fireDown && !_PrevFireHeld;
  _PrevFireHeld = fireDown;
  const bool wantFire = slotCfg._Automatic ? fireDown : fireJustPressed;
  if ( wantFire && ( _WeaponDrawCooldown <= 0.f ) && ( _WeaponFireCooldown <= 0.f ) && ( FpsWeaponAnimAction::Reload != _WeaponAnimAction ) )
  {
    if ( FpsWeaponFireMode::Projectile == slotCfg._FireMode )
    {
      if ( _Projectiles.RequestFire(iSettings, _Player) )
      {
        _WeaponFireCooldown = std::max(0.02f, iSettings._ProjectileCooldown);
        _WeaponAnimAction = FpsWeaponAnimAction::Shoot;
        _WeaponAnimTimer = 0.f;
        _WeaponRecoil = 1.f;
        _LastFiredWeaponSlot = _ActiveWeaponSlot;
        _WeaponFiredDirty = true;
      }
    }
    else
    {
      if ( _WeaponAmmo[_ActiveWeaponSlot] > 0 )
      {
        --_WeaponAmmo[_ActiveWeaponSlot];
        FireHitscanWeapon(slotCfg, iSettings);
        _WeaponFireCooldown = std::max(0.02f, slotCfg._FireCooldown);
        _WeaponAnimAction = FpsWeaponAnimAction::Shoot;
        _WeaponAnimTimer = 0.f;
        _WeaponRecoil = ( _ActiveWeaponSlot == (int)FpsWeaponId::Mark23Pistol ) ? 0.65f : 0.45f;
        _LastFiredWeaponSlot = _ActiveWeaponSlot;
        _WeaponFiredDirty = true;
      }
      else
      {
        TriggerReload(iSettings);
      }
    }
  }

  if ( dt <= 0.f )
    return 0;

  _Player._Yaw += iInput._MouseDeltaX * iSettings._MouseSensitivity;
  _Player._Pitch -= iInput._MouseDeltaY * iSettings._MouseSensitivity;

  if ( fabs(_Player._Yaw) > 360.f )
    _Player._Yaw -= MathUtil::Sign(_Player._Yaw) * 360.f * floor( fabs( _Player._Yaw / 360.f ) );
  _Player._Pitch = MathUtil::Clamp(_Player._Pitch, -89.f, 89.f);

  const float speed = iInput._Sprint ? iSettings._SprintSpeed : iSettings._MoveSpeed;

  if ( iSettings._FreeLook )
  {
    const Vec3 forward = PlayerForward();
    const Vec3 right = glm::normalize(glm::cross(forward, Vec3(0.f, 1.f, 0.f)));

    Vec3 wishDir(0.f);
    if ( iInput._MoveForward )
      wishDir += forward;
    if ( iInput._MoveBackward )
      wishDir -= forward;
    if ( iInput._MoveRight )
      wishDir += right;
    if ( iInput._MoveLeft )
      wishDir -= right;
    if ( iInput._MoveUp )
      wishDir += Vec3(0.f, 1.f, 0.f);
    if ( iInput._MoveDown )
      wishDir -= Vec3(0.f, 1.f, 0.f);

    const float wishLen = glm::length(wishDir);
    if ( wishLen > EPSILON )
      wishDir /= wishLen;

    _Player._Velocity = wishDir * speed;
    _Player._Position += _Player._Velocity * dt;
    _Player._Grounded = false;
  }
  else
  {
    const float yawRad = MathUtil::ToRadians(_Player._Yaw);
    Vec3 forward(std::cos(yawRad), 0.f, std::sin(yawRad));
    Vec3 right = glm::normalize(glm::cross(forward, Vec3(0.f, 1.f, 0.f)));

    Vec3 wishDir(0.f);
    if ( iInput._MoveForward )
      wishDir += forward;
    if ( iInput._MoveBackward )
      wishDir -= forward;
    if ( iInput._MoveRight )
      wishDir += right;
    if ( iInput._MoveLeft )
      wishDir -= right;

    const float wishLen = glm::length(wishDir);
    if ( wishLen > EPSILON )
      wishDir /= wishLen;

    _Player._Velocity.x = wishDir.x * speed;
    _Player._Velocity.z = wishDir.z * speed;

    if ( _Player._Grounded && ( _Player._Velocity.y < 0.f ) )
      _Player._Velocity.y = 0.f;

    if ( iInput._JumpPressed && _Player._Grounded )
    {
      _Player._Velocity.y = iSettings._JumpSpeed;
      _Player._Grounded = false;
    }

    _Player._Velocity.y -= iSettings._Gravity * dt;

    MoveAxis(0, _Player._Velocity.x * dt, iSettings);
    MoveAxis(2, _Player._Velocity.z * dt, iSettings);

    _Player._Grounded = false;
    MoveAxis(1, _Player._Velocity.y * dt, iSettings);
  }

  const float horizontalSpeed = glm::length(Vec2(_Player._Velocity.x, _Player._Velocity.z));
  const float yawRad = MathUtil::ToRadians(_Player._Yaw);
  const Vec3 right(-std::sin(yawRad), 0.f, std::cos(yawRad));
  FpsHeadBobUpdate headBobUpdate;
  headBobUpdate._DeltaTime = dt;
  headBobUpdate._HorizontalSpeed = horizontalSpeed;
  headBobUpdate._Grounded = _Player._Grounded;
  headBobUpdate._Enabled = !iSettings._FreeLook;
  headBobUpdate._Right = right;
  headBobUpdate._Up = Vec3(0.f, 1.f, 0.f);
  _Player._HeadBob.Update(iSettings._HeadBob, headBobUpdate);

  _Projectiles.Update(0.f, dt, projectilesContext);

  return 0;
}

// ----------------------------------------------------------------------------
// ResizeProjectilePool
// ----------------------------------------------------------------------------
int FpsGameWorld::ResizeProjectilePool( const FpsGameSettings & iSettings )
{
  return _Projectiles.ResizePool(iSettings);
}

// ----------------------------------------------------------------------------
// ClearProjectiles
// ----------------------------------------------------------------------------
void FpsGameWorld::ClearProjectiles()
{
  _Projectiles.Clear();
}

// ----------------------------------------------------------------------------
// ResizeDecalPool
// ----------------------------------------------------------------------------
int FpsGameWorld::ResizeDecalPool( const FpsGameSettings & iSettings )
{
  return _Decals.ResizePool(iSettings);
}

// ----------------------------------------------------------------------------
// ClearDecals
// ----------------------------------------------------------------------------
void FpsGameWorld::ClearDecals()
{
  _Decals.Clear();
}

// ----------------------------------------------------------------------------
// PlayerForward
// ----------------------------------------------------------------------------
Vec3 FpsGameWorld::PlayerForward() const
{
  const float yawRad = MathUtil::ToRadians(_Player._Yaw);
  const float pitchRad = MathUtil::ToRadians(_Player._Pitch);
  Vec3 forward(std::cos(yawRad) * std::cos(pitchRad),
               std::sin(pitchRad),
               std::sin(yawRad) * std::cos(pitchRad));
  return glm::normalize(forward);
}

// ----------------------------------------------------------------------------
// BuildDefaultArena
// ----------------------------------------------------------------------------
void FpsGameWorld::BuildDefaultArena()
{
  _Objects.clear();
  _PropCollisionColliders.clear();
  _Terrains.clear();
  _TerrainRuntimes.clear();
  _SpawnPosition = Vec3(0.f, 0.05f, -8.f);
  _SpawnYaw = 90.f;
  _SpawnPitch = 0.f;
  _SpawnHealth = -1;
  _SpawnArmor = -1;

  _Objects.push_back(MakeBox("Floor", Vec3(0.f, -0.25f, 0.f), Vec3(14.f, 0.25f, 14.f), FpsMaterialSlot::Floor));
  _Objects.push_back(MakeBox("North Wall", Vec3(0.f, 2.f, 14.f), Vec3(14.f, 2.f, 0.35f), FpsMaterialSlot::Wall));
  _Objects.push_back(MakeBox("South Wall", Vec3(0.f, 2.f, -14.f), Vec3(14.f, 2.f, 0.35f), FpsMaterialSlot::Wall));
  _Objects.push_back(MakeBox("East Wall", Vec3(14.f, 2.f, 0.f), Vec3(0.35f, 2.f, 14.f), FpsMaterialSlot::Wall));
  _Objects.push_back(MakeBox("West Wall", Vec3(-14.f, 2.f, 0.f), Vec3(0.35f, 2.f, 14.f), FpsMaterialSlot::Wall));

  _Objects.push_back(MakeBox("Pillar A", Vec3(-5.f, 1.5f, -2.f), Vec3(0.8f, 1.5f, 0.8f), FpsMaterialSlot::Pillar));
  _Objects.push_back(MakeBox("Pillar B", Vec3(5.f, 1.5f, 3.f), Vec3(0.8f, 1.5f, 0.8f), FpsMaterialSlot::Pillar));
  _Objects.push_back(MakeBox("Low Block A", Vec3(-2.f, 0.5f, 4.f), Vec3(2.0f, 0.5f, 1.0f), FpsMaterialSlot::Accent));
  _Objects.push_back(MakeBox("Low Block B", Vec3(3.f, 0.75f, -5.f), Vec3(1.2f, 0.75f, 1.2f), FpsMaterialSlot::Accent));

  _Objects.push_back(MakeBox("Target Crate A", Vec3(-7.f, 0.6f, 6.f), Vec3(0.6f), FpsMaterialSlot::Crate));
  _Objects.push_back(MakeBox("Target Crate B", Vec3(7.f, 0.6f, -7.f), Vec3(0.6f), FpsMaterialSlot::Crate));
  _Objects.push_back(MakeBox("Target Crate C", Vec3(0.f, 0.6f, 8.f), Vec3(0.6f), FpsMaterialSlot::Crate));
}

// ----------------------------------------------------------------------------
// BuildFromMap
// ----------------------------------------------------------------------------
void FpsGameWorld::BuildFromMap( const FpsGameMap & iMap )
{
  _Objects = iMap._Objects;
  _PropCollisionColliders.clear();
  _Terrains = iMap._Terrains;
  _TerrainRuntimes.clear();
  _TerrainRuntimes.resize(_Terrains.size());
  for ( size_t i = 0; i < _Terrains.size(); ++i )
    FpsTerrain::LoadOrGenerateRuntime(_Terrains[i], _TerrainRuntimes[i]);
  _SpawnPosition = iMap._Player._Position;
  _SpawnYaw = iMap._Player._Yaw;
  _SpawnPitch = iMap._Player._Pitch;
  _SpawnHealth = iMap._Player._Health;
  _SpawnArmor = iMap._Player._Armor;
}

// ----------------------------------------------------------------------------
// RebuildTerrainRuntime
// ----------------------------------------------------------------------------
void FpsGameWorld::RebuildTerrainRuntime( int iTerrainIndex, bool iReloadHeightmap )
{
  if ( ( iTerrainIndex < 0 ) || ( iTerrainIndex >= static_cast<int>(_Terrains.size()) ) )
    return;
  if ( _TerrainRuntimes.size() < _Terrains.size() )
    _TerrainRuntimes.resize(_Terrains.size());

  if ( iReloadHeightmap || _TerrainRuntimes[iTerrainIndex]._SourceHeights.empty() )
    FpsTerrain::LoadOrGenerateRuntime(_Terrains[iTerrainIndex], _TerrainRuntimes[iTerrainIndex], iReloadHeightmap);
  else
    FpsTerrain::RebuildGridFromSource(_Terrains[iTerrainIndex], _TerrainRuntimes[iTerrainIndex]);
}

// ----------------------------------------------------------------------------
// MoveAxis
// ----------------------------------------------------------------------------
void FpsGameWorld::MoveAxis( int iAxis, float iDelta, const FpsGameSettings & iSettings )
{
  if ( ( 1 != iAxis ) && ( fabs(iDelta) <= EPSILON ) )
    return;

  _Player._Position[iAxis] += iDelta;

  if ( fabs(iDelta) > EPSILON )
  {
    for ( const FpsSceneObject & object : _Objects )
    {
      if ( !object._Collidable )
        continue;

      Vec3 overlap(0.f);
      if ( !OverlapPlayerObject(object, iSettings, overlap) )
        continue;

      int minAxis = 0;
      if ( overlap.y < overlap[minAxis] )
        minAxis = 1;
      if ( overlap.z < overlap[minAxis] )
        minAxis = 2;
      if ( minAxis != iAxis )
        continue;

      if ( iDelta > 0.f )
        _Player._Position[iAxis] -= overlap[iAxis];
      else
        _Player._Position[iAxis] += overlap[iAxis];

      _Player._Velocity[iAxis] = 0.f;
      if ( ( 1 == iAxis ) && ( iDelta < 0.f ) )
        _Player._Grounded = true;
    }

    for ( const FpsCollisionObb & collider : _PropCollisionColliders )
    {
      const Vec3 playerHalf(std::max(iSettings._PlayerRadius, 0.05f),
                            std::max(iSettings._PlayerHeight * 0.5f, 0.1f),
                            std::max(iSettings._PlayerRadius, 0.05f));
      const Vec3 playerCenter = _Player._Position + Vec3(0.f, playerHalf.y, 0.f);
      FpsCollisionAxisResult result;
      if ( !FpsCollision::ResolveAabbObbAxis(playerCenter, playerHalf, collider, iAxis, iDelta, result) )
        continue;

      _Player._Position[iAxis] += result._Correction;

      _Player._Velocity[iAxis] = 0.f;
      if ( ( 1 == iAxis ) && ( iDelta < 0.f ) )
        _Player._Grounded = true;
    }
  }

  const size_t nbTerrains = std::min(_Terrains.size(), _TerrainRuntimes.size());
  for ( size_t t = 0; t < nbTerrains; ++t )
  {
    const FpsMapTerrain & terrain = _Terrains[t];
    const FpsTerrainRuntime & runtime = _TerrainRuntimes[t];
    if ( !terrain._Collidable )
      continue;

    float terrainY = 0.f;
    Vec3 terrainNormal(0.f, 1.f, 0.f);
    if ( !FpsTerrain::SampleHeightAndNormal(terrain, runtime, _Player._Position.x, _Player._Position.z, terrainY, terrainNormal) )
      continue;

    if ( 1 == iAxis )
    {
      if ( ( _Player._Position.y < terrainY ) || ( ( iDelta <= 0.f ) && ( _Player._Position.y <= terrainY + 0.08f ) ) )
      {
        _Player._Position.y = terrainY;
        if ( _Player._Velocity.y < 0.f )
          _Player._Velocity.y = 0.f;
        if ( terrainNormal.y > 0.1f )
          _Player._Grounded = true;
      }
    }
    else
    {
      if ( ( terrainNormal.y < 0.5f ) && ( terrainY > _Player._Position.y + 0.45f ) )
      {
        _Player._Position[iAxis] -= iDelta;
        _Player._Velocity[iAxis] = 0.f;
      }
    }
  }
}

// ----------------------------------------------------------------------------
// OverlapPlayerObject
// ----------------------------------------------------------------------------
bool FpsGameWorld::OverlapPlayerObject( const FpsSceneObject & iObject, const FpsGameSettings & iSettings, Vec3 & oOverlap ) const
{
  const Vec3 playerHalf(std::max(iSettings._PlayerRadius, 0.05f),
                        std::max(iSettings._PlayerHeight * 0.5f, 0.1f),
                        std::max(iSettings._PlayerRadius, 0.05f));
  const Vec3 playerCenter = _Player._Position + Vec3(0.f, playerHalf.y, 0.f);
  const Vec3 delta = playerCenter - iObject._Center;
  const Vec3 sumHalf = playerHalf + ObjectCollisionHalfExtents(iObject);

  if ( ( std::abs(delta.x) >= sumHalf.x )
    || ( std::abs(delta.y) >= sumHalf.y )
    || ( std::abs(delta.z) >= sumHalf.z ) )
    return false;

  oOverlap = sumHalf - Vec3(std::abs(delta.x), std::abs(delta.y), std::abs(delta.z));
  return true;
}

// Reset
// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------
// HasViewWeapon
// ----------------------------------------------------------------------------
bool FpsGameSceneBinding::HasViewWeapon() const
{
  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
  {
    if ( !_WeaponModels[s]._InstanceIDs.empty() )
      return true;
  }
  return false;
}

// ----------------------------------------------------------------------------
// Reset
// ----------------------------------------------------------------------------
void FpsGameSceneBinding::Reset()
{
  _CubeMeshID = -1;
  _SphereMeshID = -1;
  _QuadMeshID = -1;
  _ProjectileMaterialID = -1;
  _BulletDecalMaterialID = -1;
  for ( int i = 0; i < (int)FpsMaterialSlot::Count; ++i )
    _MaterialIDs[i] = -1;
  _MapMaterialIDs.clear();
  _ObjectInstanceIDs.clear();
  _PropInstanceIDs.clear();
  _PropBaseTransforms.clear();
  _Terrains.clear();
  _DynamicWorld.Clear();
  _ProjectilesRoot = Core::EntityHandle::Invalid();
  _DecalsRoot      = Core::EntityHandle::Invalid();
  _ProjectileEntities.clear();
  _DecalEntities.clear();
  _ProjectileInstanceIDs.clear();
  _DecalInstanceIDs.clear();
  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
  {
    _WeaponModels[s]._InstanceIDs.clear();
    _WeaponModels[s]._BaseTransforms.clear();
    _WeaponModels[s]._AnimStartIndex = -1;
    _WeaponModels[s]._AnimCount = 0;
  }
  _LastEvaluatedSlot = -1;
  _LastEvaluatedClip = -1;
  _LastEvaluatedTime = -1.f;
}

// ----------------------------------------------------------------------------
// Attach
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::Attach( Scene & iScene, const FpsGameWorld & iWorld, const FpsGameSettings & iSettings )
{
  FpsGameMap fallbackMap;
  fallbackMap._Weapon._Path = "overwatch_junkrats_grenade_launcher/scene.gltf";
  return Attach(iScene, iWorld, iSettings, fallbackMap);
}

// ----------------------------------------------------------------------------
// Attach
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::Attach( Scene & iScene, const FpsGameWorld & iWorld, const FpsGameSettings & iSettings, const FpsGameMap & iMap )
{
  Reset();

  if ( 0 != EnsureResources(iScene, &iMap) )
    return 1;

  if ( 0 != AddLights(iScene, iMap._Lights.empty() ? nullptr : &iMap) )
    return 1;

  if ( 0 != LoadProps(iScene, iMap) )
    std::cout << "FpsGameSceneBinding : failed to load one or more map props" << std::endl;

  if ( 0 != LoadTerrains(iScene, iMap, iWorld) )
    std::cout << "FpsGameSceneBinding : failed to load one or more map terrains" << std::endl;

  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
  {
    std::string weaponPath = iSettings._WeaponSlots[s]._AssetPath ? iSettings._WeaponSlots[s]._AssetPath : "";
    if ( ( 0 == s ) && !iMap._Weapon._Path.empty() )
      weaponPath = iMap._Weapon._Path;

    if ( !weaponPath.empty() && ( 0 != LoadViewWeaponSlot(iScene, s, weaponPath) ) )
      std::cout << "FpsGameSceneBinding : failed to load view weapon slot " << s << " (" << weaponPath << ")" << std::endl;
  }

  const std::vector<FpsSceneObject> & objects = iWorld.GetObjects();
  _ObjectInstanceIDs.reserve(objects.size());

  for ( const FpsSceneObject & object : objects )
  {
    if ( !object._Visible )
    {
      _ObjectInstanceIDs.push_back(-1);
      continue;
    }

    const int materialID = MaterialID(object._MaterialName, object._Material);
    if ( ( _CubeMeshID < 0 ) || ( materialID < 0 ) )
      return 1;

    MeshInstance instance(object._Name, _CubeMeshID, materialID, BuildObjectTransform(object));
    _ObjectInstanceIDs.push_back(iScene.AddMeshInstance(instance));
  }

  _ProjectilesRoot = _DynamicWorld.CreateEntity("ProjectilesRoot");
  _DecalsRoot      = _DynamicWorld.CreateEntity("DecalsRoot");

  const std::vector<FpsProjectile> & projectiles = iWorld.GetProjectiles();
  _ProjectileInstanceIDs.reserve(projectiles.size());
  _ProjectileEntities.resize(projectiles.size(), Core::EntityHandle::Invalid());
  for ( int i = 0; i < static_cast<int>(projectiles.size()); ++i )
  {
    if ( ( _SphereMeshID < 0 ) || ( _ProjectileMaterialID < 0 ) )
      return 1;

    MeshInstance instance("Projectile " + std::to_string(i), _SphereMeshID, _ProjectileMaterialID, BuildProjectileTransform(projectiles[i], iSettings));
    _ProjectileInstanceIDs.push_back(iScene.AddMeshInstance(instance));
  }

  const std::vector<FpsDecal> & decals = iWorld.GetDecals();
  _DecalInstanceIDs.reserve(decals.size());
  _DecalEntities.resize(decals.size(), Core::EntityHandle::Invalid());
  for ( int i = 0; i < static_cast<int>(decals.size()); ++i )
  {
    if ( ( _QuadMeshID < 0 ) || ( _BulletDecalMaterialID < 0 ) )
      return 1;

    MeshInstance instance("Decal " + std::to_string(i), _QuadMeshID, _BulletDecalMaterialID, BuildDecalTransform(decals[i], iSettings));
    instance._Visible = decals[i]._Active;
    _DecalInstanceIDs.push_back(iScene.AddMeshInstance(instance));
  }

  if ( 0 != SyncCamera(iScene, iWorld, iSettings) )
    return 1;

  return SyncTransforms(iScene, iWorld, iSettings);
}

// ----------------------------------------------------------------------------
// SyncCamera
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SyncCamera( Scene & iScene, const FpsGameWorld & iWorld, const FpsGameSettings & iSettings, bool iAllowOrthographic )
{
  Camera & camera = iScene.GetCamera();
  const FpsPlayer & player = iWorld.GetPlayer();
  camera.SetFreeLookPose(player.ViewPosition(iSettings), player._Yaw, player._Pitch);
  camera.SetFOVInDegrees(MathUtil::Clamp(iSettings._CameraFOV, 30.f, 140.f));
  camera.SetProjection(( iAllowOrthographic && iSettings._CameraOrthographic ) ? CameraProjection::Orthographic : CameraProjection::Perspective);
  camera.SetOrthographicHeight(std::max(0.001f, iSettings._CameraOrthographicHeight));
  const float zNear = std::max(0.001f, iSettings._CameraZNear);
  const float zFar = std::max(zNear + 0.001f, iSettings._CameraZFar);
  camera.SetZNearFar(zNear, zFar);
  return 0;
}

// ----------------------------------------------------------------------------
// SyncTransforms
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SyncTransforms( Scene & iScene, const FpsGameWorld & iWorld, const FpsGameSettings & iSettings, bool * oMeshDataDirty )
{
  if ( oMeshDataDirty )
    *oMeshDataDirty = false;

  const std::vector<FpsSceneObject> & objects = iWorld.GetObjects();
  if ( objects.size() != _ObjectInstanceIDs.size() )
    return 1;

  const std::vector<FpsProjectile> & projectiles = iWorld.GetProjectiles();
  if ( projectiles.size() != _ProjectileInstanceIDs.size() )
    return 1;

  const std::vector<FpsDecal> & decals = iWorld.GetDecals();
  if ( decals.size() != _DecalInstanceIDs.size() )
    return 1;

  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  for ( int i = 0; i < static_cast<int>(_ObjectInstanceIDs.size()); ++i )
  {
    const int instanceID = _ObjectInstanceIDs[i];
    if ( instanceID < 0 )
      continue;
    if ( instanceID >= static_cast<int>(instances.size()) )
      return 1;

    instances[instanceID]._Visible = objects[i]._Visible;
    instances[instanceID]._Transform = BuildObjectTransform(objects[i]);
  }

  _DynamicWorld.SnapshotPreviousTransforms();

  for ( int i = 0; i < static_cast<int>(_ProjectileInstanceIDs.size()); ++i )
  {
    const int instanceID = _ProjectileInstanceIDs[i];
    if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
      return 1;

    if ( projectiles[i]._Active )
    {
      if ( !_DynamicWorld.IsAlive(_ProjectileEntities[i]) )
      {
        _ProjectileEntities[i] = _DynamicWorld.CreateEntity("Projectile_" + std::to_string(i));
        _DynamicWorld.SetParent(_ProjectileEntities[i], _ProjectilesRoot);
      }
      if ( World::TransformComponent * t = _DynamicWorld.GetTransform(_ProjectileEntities[i]) )
      {
        t->_LocalPos   = projectiles[i]._Position;
        t->_LocalScale = Vec3(iSettings._ProjectileRadius);
        _DynamicWorld.MarkTransformDirty(_ProjectileEntities[i]);
      }
    }
    else if ( _DynamicWorld.IsAlive(_ProjectileEntities[i]) )
    {
      _DynamicWorld.DestroyEntity(_ProjectileEntities[i]);
      _ProjectileEntities[i] = Core::EntityHandle::Invalid();
    }

    instances[instanceID]._Visible = projectiles[i]._Active;
    instances[instanceID]._Transform = BuildProjectileTransform(projectiles[i], iSettings);
  }

  for ( int i = 0; i < static_cast<int>(_DecalInstanceIDs.size()); ++i )
  {
    const int instanceID = _DecalInstanceIDs[i];
    if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
      return 1;

    if ( decals[i]._Active )
    {
      if ( !_DynamicWorld.IsAlive(_DecalEntities[i]) )
      {
        _DecalEntities[i] = _DynamicWorld.CreateEntity("Decal_" + std::to_string(i));
        _DynamicWorld.SetParent(_DecalEntities[i], _DecalsRoot);
      }
      if ( World::TransformComponent * t = _DynamicWorld.GetTransform(_DecalEntities[i]) )
      {
        t->_LocalPos = decals[i]._Position;
        _DynamicWorld.MarkTransformDirty(_DecalEntities[i]);
      }
    }
    else if ( _DynamicWorld.IsAlive(_DecalEntities[i]) )
    {
      _DynamicWorld.DestroyEntity(_DecalEntities[i]);
      _DecalEntities[i] = Core::EntityHandle::Invalid();
    }

    instances[instanceID]._Visible = decals[i]._Active;
    instances[instanceID]._Transform = BuildDecalTransform(decals[i], iSettings);
  }

  _DynamicWorld.UpdateTransformHierarchy();

  const int activeSlot = MathUtil::Clamp(iWorld.GetActiveWeaponSlot(), 0, (int)FpsWeaponId::Count - 1);
  FpsLoadedWeaponModel & activeModel = _WeaponModels[activeSlot];
  if ( activeModel._InstanceIDs.size() != activeModel._BaseTransforms.size() )
    return 1;

  if ( ( activeModel._AnimCount > 0 ) && ( activeModel._AnimStartIndex >= 0 ) )
  {
    int localClipIdx = 0;
    float sampleTime = 0.f;
    const FpsWeaponAnimAction action = iWorld.GetWeaponAnimAction();
    const float animTimer = iWorld.GetWeaponAnimTimer();

    if ( activeSlot == (int)FpsWeaponId::Mark23Pistol )
    {
      switch ( action )
      {
      case FpsWeaponAnimAction::Draw:
        localClipIdx = 3;
        sampleTime = 4.5000f + std::min(animTimer, 0.8333f);
        break;
      case FpsWeaponAnimAction::Shoot:
        localClipIdx = 1;
        sampleTime = 3.7667f + std::min(animTimer, 0.3333f);
        break;
      case FpsWeaponAnimAction::Reload:
        localClipIdx = 0;
        sampleTime = std::min(animTimer, 3.7667f);
        break;
      case FpsWeaponAnimAction::Idle:
      default:
        localClipIdx = 1;
        sampleTime = 3.7667f;
        break;
      }
    }
    else if ( activeSlot == (int)FpsWeaponId::CarbineRifle )
    {
      localClipIdx = 0;
      switch ( action )
      {
      case FpsWeaponAnimAction::Draw:
        sampleTime = 4.5000f + std::min(animTimer, 1.4000f);
        break;
      case FpsWeaponAnimAction::Shoot:
        sampleTime = std::min(animTimer, 0.2000f);
        break;
      case FpsWeaponAnimAction::Reload:
        sampleTime = 0.3000f + std::min(animTimer, 1.9667f);
        break;
      case FpsWeaponAnimAction::Idle:
      default:
        sampleTime = 0.0000f;
        break;
      }
    }

    const int sceneClipIdx = activeModel._AnimStartIndex + std::min(localClipIdx, activeModel._AnimCount - 1);
    if ( ( activeSlot != _LastEvaluatedSlot )
      || ( sceneClipIdx != _LastEvaluatedClip )
      || ( std::abs(sampleTime - _LastEvaluatedTime) > 1e-4f ) )
    {
      if ( iScene.EvaluateAnimationAtTime(sceneClipIdx, sampleTime) )
      {
        iScene.RefitBLASData();
        for ( int i = 0; i < static_cast<int>(activeModel._InstanceIDs.size()); ++i )
        {
          const int instanceID = activeModel._InstanceIDs[i];
          if ( ( instanceID >= 0 ) && ( instanceID < static_cast<int>(instances.size()) ) )
            activeModel._BaseTransforms[i] = instances[instanceID]._Transform;
        }
        _LastEvaluatedSlot = activeSlot;
        _LastEvaluatedClip = sceneClipIdx;
        _LastEvaluatedTime = sampleTime;
        if ( oMeshDataDirty )
          *oMeshDataDirty = true;
      }
    }
  }

  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
  {
    if ( s == activeSlot )
      continue;
    for ( int instanceID : _WeaponModels[s]._InstanceIDs )
    {
      if ( ( instanceID >= 0 ) && ( instanceID < static_cast<int>(instances.size()) ) )
        instances[instanceID]._Visible = false;
    }
  }

  const Mat4x4 weaponTransform = BuildViewWeaponTransform(iWorld, iSettings, activeSlot);
  for ( int i = 0; i < static_cast<int>(activeModel._InstanceIDs.size()); ++i )
  {
    const int instanceID = activeModel._InstanceIDs[i];
    if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
      return 1;

    instances[instanceID]._Visible = iSettings._ShowViewWeapon;
    instances[instanceID]._Transform = weaponTransform * activeModel._BaseTransforms[i];
  }

  return 0;
}

// ----------------------------------------------------------------------------
// SyncTitleCamera
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SyncTitleCamera( Scene & iScene, const FpsGameWorld & iWorld, const FpsGameSettings & iSettings, float iTime )
{
  Camera & camera = iScene.GetCamera();

  const Vec3 drift(std::cos(iTime * 0.15f) * 2.5f,
                   1.5f + std::sin(iTime * 0.21f) * 0.6f,
                   std::sin(iTime * 0.15f) * 2.5f);
  const Vec3 position = iWorld.GetSpawnPosition() + Vec3(0.f, iSettings._EyeHeight, 0.f) + drift;
  const float yaw = iWorld.GetSpawnYaw() + 40.f * std::sin(iTime * 0.17f);
  const float pitch = MathUtil::Clamp(iWorld.GetSpawnPitch() - 4.f + 5.f * std::sin(iTime * 0.23f), -89.f, 89.f);

  camera.SetFreeLookPose(position, yaw, pitch);
  camera.SetFOVInDegrees(MathUtil::Clamp(iSettings._CameraFOV, 30.f, 140.f));
  camera.SetProjection(CameraProjection::Perspective);
  const float zNear = std::max(0.001f, iSettings._CameraZNear);
  camera.SetZNearFar(zNear, std::max(zNear + 0.001f, iSettings._CameraZFar));
  return 0;
}

// ----------------------------------------------------------------------------
// SetViewWeaponVisible
// ----------------------------------------------------------------------------
void FpsGameSceneBinding::SetViewWeaponVisible( Scene & iScene, bool iVisible )
{
  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  const int activeSlot = ( _LastEvaluatedSlot >= 0 ) ? _LastEvaluatedSlot : 0;
  for ( int s = 0; s < (int)FpsWeaponId::Count; ++s )
  {
    const bool showSlot = iVisible && ( s == activeSlot );
    for ( int instanceID : _WeaponModels[s]._InstanceIDs )
    {
      if ( ( instanceID >= 0 ) && ( instanceID < static_cast<int>(instances.size()) ) )
        instances[instanceID]._Visible = showSlot;
    }
  }
}

// ----------------------------------------------------------------------------
// SetObjectInstanceVisible
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SetObjectInstanceVisible( Scene & iScene, int iObjectIndex, bool iVisible )
{
  if ( ( iObjectIndex < 0 ) || ( iObjectIndex >= static_cast<int>(_ObjectInstanceIDs.size()) ) )
    return 1;

  const int instanceID = _ObjectInstanceIDs[iObjectIndex];
  if ( instanceID < 0 )
    return 0;

  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  if ( instanceID >= static_cast<int>(instances.size()) )
    return 1;

  instances[instanceID]._Visible = iVisible;
  return 0;
}

// ----------------------------------------------------------------------------
// SyncProp
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SyncProp( Scene & iScene, const FpsGameMap & iMap, int iPropIndex )
{
  if ( ( iPropIndex < 0 ) || ( iPropIndex >= static_cast<int>(iMap._Props.size()) ) )
    return 1;
  if ( ( iPropIndex >= static_cast<int>(_PropInstanceIDs.size()) )
    || ( iPropIndex >= static_cast<int>(_PropBaseTransforms.size()) ) )
    return 1;

  const FpsMapProp & prop = iMap._Props[iPropIndex];
  const Mat4x4 propTransform = BuildPropTransform(prop);
  const std::vector<int> & instanceIDs = _PropInstanceIDs[iPropIndex];
  const std::vector<Mat4x4> & baseTransforms = _PropBaseTransforms[iPropIndex];
  if ( instanceIDs.size() != baseTransforms.size() )
    return 1;

  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  for ( int i = 0; i < static_cast<int>(instanceIDs.size()); ++i )
  {
    const int instanceID = instanceIDs[i];
    if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
      return 1;

    instances[instanceID]._Visible = prop._Visible;
    instances[instanceID]._Transform = propTransform * baseTransforms[i];
  }

  return 0;
}

// ----------------------------------------------------------------------------
// GetObjectInstanceID
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::GetObjectInstanceID( int iObjectIndex ) const
{
  if ( ( iObjectIndex < 0 ) || ( iObjectIndex >= static_cast<int>(_ObjectInstanceIDs.size()) ) )
    return -1;
  return _ObjectInstanceIDs[iObjectIndex];
}

// ----------------------------------------------------------------------------
// GetPropInstanceIDs
// ----------------------------------------------------------------------------
const std::vector<int> * FpsGameSceneBinding::GetPropInstanceIDs( int iPropIndex ) const
{
  if ( ( iPropIndex < 0 ) || ( iPropIndex >= static_cast<int>(_PropInstanceIDs.size()) ) )
    return nullptr;
  return &_PropInstanceIDs[iPropIndex];
}

// ----------------------------------------------------------------------------
// BuildPropCollisionColliders
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::BuildPropCollisionColliders( Scene & iScene, const FpsGameMap & iMap, std::vector<FpsCollisionObb> & oColliders ) const
{
  oColliders.clear();

  const std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  const std::vector<Mesh*> & meshes = iScene.GetMeshes();

  for ( int propIndex = 0; propIndex < static_cast<int>(iMap._Props.size()); ++propIndex )
  {
    const FpsMapProp & prop = iMap._Props[propIndex];
    if ( ( FpsPropCollisionMode::None == prop._CollisionMode ) || !prop._Visible )
      continue;

    if ( FpsPropCollisionMode::Compound == prop._CollisionMode )
    {
      const Mat4x4 propTransform = BuildPropTransform(prop);
      const Mat4x4 propRotation = BuildEulerTransform(Vec3(0.f), prop._Rotation, Vec3(1.f));
      for ( int colliderIndex = 0; colliderIndex < static_cast<int>(prop._Colliders.size()); ++colliderIndex )
      {
        const FpsMapPropCollider & collider = prop._Colliders[colliderIndex];
        const Mat4x4 colliderRotation = BuildEulerTransform(Vec3(0.f), collider._Rotation, Vec3(1.f));
        const Vec3 localAxes[3] = { Vec3(colliderRotation[0]), Vec3(colliderRotation[1]), Vec3(colliderRotation[2]) };
        Vec3 worldAxes[3];
        Vec3 scaledEdges[3];
        for ( int axis = 0; axis < 3; ++axis )
        {
          worldAxes[axis] = glm::normalize(Vec3(propRotation * Vec4(localAxes[axis], 0.f)));
          scaledEdges[axis] = Vec3(propRotation * Vec4(prop._Scale * ( localAxes[axis] * collider._HalfExtents[axis] ), 0.f));
        }

        Vec3 worldHalfExtents(0.f);
        for ( int axis = 0; axis < 3; ++axis )
        {
          for ( int edge = 0; edge < 3; ++edge )
            worldHalfExtents[axis] += std::abs(glm::dot(scaledEdges[edge], worldAxes[axis]));
        }

        oColliders.push_back(FpsCollision::MakeObb(propIndex, colliderIndex, MathUtil::TransformPoint(collider._Center, propTransform), worldAxes, worldHalfExtents));
      }
      continue;
    }

    if ( FpsPropCollisionMode::Bounds == prop._CollisionMode )
    {
      if ( propIndex >= static_cast<int>(_PropInstanceIDs.size()) )
        continue;

      const std::vector<int> & instanceIDs = _PropInstanceIDs[propIndex];
      for ( int instanceID : instanceIDs )
      {
        if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
          continue;

        const MeshInstance & instance = instances[instanceID];
        if ( !instance._Visible )
          continue;
        if ( ( instance._MeshID < 0 ) || ( instance._MeshID >= static_cast<int>(meshes.size()) ) )
          continue;

        const Mesh * mesh = meshes[instance._MeshID];
        if ( !mesh )
          continue;

        oColliders.push_back(FpsCollision::MakeObb(propIndex, -1, mesh -> GetBoundingBox(), instance._Transform));
      }
    }
  }

  return 0;
}

// ----------------------------------------------------------------------------
// BuildPropBoundsColliders
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::BuildPropBoundsColliders( Scene & iScene, const FpsGameMap & iMap, int iPropIndex, std::vector<FpsMapPropCollider> & oColliders ) const
{
  oColliders.clear();

  if ( ( iPropIndex < 0 ) || ( iPropIndex >= static_cast<int>(iMap._Props.size()) ) )
    return 1;
  if ( ( iPropIndex >= static_cast<int>(_PropInstanceIDs.size()) )
    || ( iPropIndex >= static_cast<int>(_PropBaseTransforms.size()) ) )
    return 1;

  const std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  const std::vector<Mesh*> & meshes = iScene.GetMeshes();
  const std::vector<int> & instanceIDs = _PropInstanceIDs[iPropIndex];
  const std::vector<Mat4x4> & baseTransforms = _PropBaseTransforms[iPropIndex];
  if ( instanceIDs.size() != baseTransforms.size() )
    return 1;

  for ( int i = 0; i < static_cast<int>(instanceIDs.size()); ++i )
  {
    const int instanceID = instanceIDs[i];
    if ( ( instanceID < 0 ) || ( instanceID >= static_cast<int>(instances.size()) ) )
      continue;

    const MeshInstance & instance = instances[instanceID];
    if ( !instance._Visible )
      continue;
    if ( ( instance._MeshID < 0 ) || ( instance._MeshID >= static_cast<int>(meshes.size()) ) )
      continue;

    const Mesh * mesh = meshes[instance._MeshID];
    if ( !mesh )
      continue;

    const AABB<Vec3> localBounds = TransformAABB(mesh -> GetBoundingBox(), baseTransforms[i]);
    FpsMapPropCollider collider;
    collider._Name = "Collider " + std::to_string(static_cast<int>(oColliders.size()));
    collider._Center = 0.5f * ( localBounds._Low + localBounds._High );
    collider._Rotation = Vec3(0.f);
    collider._HalfExtents = MathUtil::Max(0.5f * ( localBounds._High - localBounds._Low ), Vec3(0.001f));
    oColliders.push_back(collider);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// EnsureResources
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::EnsureResources( Scene & iScene, const FpsGameMap * iMap )
{
  Mesh * cubeMesh = ProceduralMesh::CreateCube("__FpsCubeMesh");
  _CubeMeshID = iScene.AddMesh(cubeMesh);
  if ( _CubeMeshID < 0 )
  {
    delete cubeMesh;
    return 1;
  }

  Mesh * sphereMesh = ProceduralMesh::CreateUVSphere("__FpsProjectileSphere", 8, 16);
  _SphereMeshID = iScene.AddMesh(sphereMesh);
  if ( _SphereMeshID < 0 )
  {
    delete sphereMesh;
    return 1;
  }

  Mesh * quadMesh = ProceduralMesh::CreateQuad("__FpsDecalQuad", 0.5f);
  _QuadMeshID = iScene.AddMesh(quadMesh);
  if ( _QuadMeshID < 0 )
  {
    delete quadMesh;
    return 1;
  }

  Material projectile = MakeMaterial(Vec3(1.0f, 0.04f, 0.02f), 0.28f, 0.f, 0.75f);

  Material bulletDecal = MakeMaterial(Vec3(1.f), 0.85f, 0.f, 0.25f);
  bulletDecal._Opacity = 1.f;
  bulletDecal._AlphaMode = (float)AlphaMode::Blend;
  const std::string decalTexPath = PathUtils::GetAssetPath("Decals/bullet_hole.png");
  if ( !decalTexPath.empty() && std::filesystem::exists(decalTexPath) )
  {
    const int decalTexID = iScene.AddTexture(decalTexPath, 4, TexFormat::TEX_UNSIGNED_BYTE);
    if ( decalTexID >= 0 )
      bulletDecal._BaseColorTexId = static_cast<float>(decalTexID);
  }

  FpsGameMap materialMap = iMap ? *iMap : FpsGameMap();
  FpsGameMapLoader::SeedDefaultMaterials(materialMap);

  for ( const FpsMapMaterial & mapMaterial : materialMap._Materials )
  {
    Material material = mapMaterial._Material;
    const int materialID = iScene.AddMaterial(material, "__FpsMap_" + mapMaterial._Name);
    _MapMaterialIDs[mapMaterial._Name] = materialID;

    if ( "floor" == mapMaterial._Name )
      _MaterialIDs[(int)FpsMaterialSlot::Floor] = materialID;
    else if ( "wall" == mapMaterial._Name )
      _MaterialIDs[(int)FpsMaterialSlot::Wall] = materialID;
    else if ( "pillar" == mapMaterial._Name )
      _MaterialIDs[(int)FpsMaterialSlot::Pillar] = materialID;
    else if ( "crate" == mapMaterial._Name )
      _MaterialIDs[(int)FpsMaterialSlot::Crate] = materialID;
    else if ( "accent" == mapMaterial._Name )
      _MaterialIDs[(int)FpsMaterialSlot::Accent] = materialID;
  }

  _ProjectileMaterialID = iScene.AddMaterial(projectile, "__FpsProjectile");
  _BulletDecalMaterialID = iScene.AddMaterial(bulletDecal, "__FpsBulletDecal");

  for ( int i = 0; i < (int)FpsMaterialSlot::Count; ++i )
  {
    if ( _MaterialIDs[i] < 0 )
      return 1;
  }
  if ( ( _ProjectileMaterialID < 0 ) || ( _BulletDecalMaterialID < 0 ) )
    return 1;

  return 0;
}

// ----------------------------------------------------------------------------
// LoadViewWeaponSlot
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::LoadViewWeaponSlot( Scene & iScene, int iSlotIndex, const std::string & iPath )
{
  if ( ( iSlotIndex < 0 ) || ( iSlotIndex >= (int)FpsWeaponId::Count ) || iPath.empty() )
    return 1;

  FpsLoadedWeaponModel & model = _WeaponModels[iSlotIndex];
  model._InstanceIDs.clear();
  model._BaseTransforms.clear();
  model._AnimStartIndex = -1;
  model._AnimCount = 0;

  const int firstInstanceID = iScene.GetNbMeshInstances();
  const int firstAnimID = static_cast<int>(iScene.GetAnimations().size());
  RenderSettings loaderSettings;

  if ( !Loader::LoadScene(PathUtils::GetAssetPath(iPath), iScene, loaderSettings) )
    return 1;

  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  for ( int instanceID = firstInstanceID; instanceID < static_cast<int>(instances.size()); ++instanceID )
  {
    model._InstanceIDs.push_back(instanceID);
    model._BaseTransforms.push_back(instances[instanceID]._Transform);
  }

  model._AnimStartIndex = firstAnimID;
  model._AnimCount = static_cast<int>(iScene.GetAnimations().size()) - firstAnimID;

  return model._InstanceIDs.empty() ? 1 : 0;
}

// ----------------------------------------------------------------------------
// LoadProps
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::LoadProps( Scene & iScene, const FpsGameMap & iMap )
{
  int result = 0;
  for ( int propIndex = 0; propIndex < static_cast<int>(iMap._Props.size()); ++propIndex )
  {
    if ( 0 != LoadProp(iScene, iMap, propIndex) )
      result = 1;
  }

  return result;
}

// ----------------------------------------------------------------------------
// LoadProp
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::LoadProp( Scene & iScene, const FpsGameMap & iMap, int iPropIndex )
{
  if ( ( iPropIndex < 0 ) || ( iPropIndex >= static_cast<int>(iMap._Props.size()) ) )
    return 1;

  if ( iPropIndex >= static_cast<int>(_PropInstanceIDs.size()) )
    _PropInstanceIDs.resize(iPropIndex + 1);
  if ( iPropIndex >= static_cast<int>(_PropBaseTransforms.size()) )
    _PropBaseTransforms.resize(iPropIndex + 1);

  _PropInstanceIDs[iPropIndex].clear();
  _PropBaseTransforms[iPropIndex].clear();

  const FpsMapProp & prop = iMap._Props[iPropIndex];
  const std::filesystem::path filepath(GetPropFilePath(prop._Path));
  std::string ext = filepath.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });

  if ( ".obj" == ext )
  {
    const int meshID = iScene.AddMesh(filepath.string());
    const int materialID = MaterialID(FpsMaterialSlot::Wall);
    if ( ( meshID < 0 ) || ( materialID < 0 ) )
    {
      std::cout << "FpsGameSceneBinding : failed to load obj prop " << prop._Path << std::endl;
      return 1;
    }

    MeshInstance instance(prop._Name, meshID, materialID, BuildPropTransform(prop));
    instance._Visible = prop._Visible;
    const int instanceID = iScene.AddMeshInstance(instance);
    _PropInstanceIDs[iPropIndex].push_back(instanceID);
    _PropBaseTransforms[iPropIndex].push_back(Mat4x4(1.f));
    return 0;
  }

  if ( ( ".gltf" != ext ) && ( ".glb" != ext ) )
  {
    std::cout << "FpsGameSceneBinding : unsupported prop format " << prop._Path << std::endl;
    return 1;
  }

  Scene propScene;
  RenderSettings loaderSettings;
  if ( !Loader::LoadScene(filepath.string(), propScene, loaderSettings) )
  {
    std::cout << "FpsGameSceneBinding : failed to load prop " << prop._Path << std::endl;
    return 1;
  }

  std::vector<int> textureIDs(propScene.GetNbTextures(), -1);
  for ( int textureID = 0; textureID < propScene.GetNbTextures(); ++textureID )
  {
    Texture * texture = propScene.GetTextures()[textureID];
    if ( !texture )
      continue;

    const std::string textureName = MakePropResourceName(prop, iPropIndex, texture -> Filename());
    const int dstTextureID = iScene.AddTexture(textureName, texture -> GetUCData(), texture -> GetWidth(), texture -> GetHeight(), texture -> GetNbComponents());
    if ( dstTextureID < 0 )
    {
      std::cout << "FpsGameSceneBinding : failed to merge prop texture " << textureName << std::endl;
      return 1;
    }
    textureIDs[textureID] = dstTextureID;
  }

  std::vector<int> materialIDs(propScene.GetNbMaterials(), -1);
  for ( int materialID = 0; materialID < propScene.GetNbMaterials(); ++materialID )
  {
    Material material = propScene.GetMaterials()[materialID];
    if ( 0 != RemapMaterialTextureID(material._BaseColorTexId, textureIDs)
      || 0 != RemapMaterialTextureID(material._MetallicRoughnessTexID, textureIDs)
      || 0 != RemapMaterialTextureID(material._NormalMapTexID, textureIDs)
      || 0 != RemapMaterialTextureID(material._EmissionMapTexID, textureIDs) )
    {
      std::cout << "FpsGameSceneBinding : failed to remap prop material textures " << prop._Path << std::endl;
      return 1;
    }

    std::string materialName = propScene.FindMaterialName(materialID);
    if ( materialName.empty() )
      materialName = "Material_" + std::to_string(materialID);

    const int dstMaterialID = iScene.AddMaterial(material, MakePropResourceName(prop, iPropIndex, materialName));
    if ( dstMaterialID < 0 )
    {
      std::cout << "FpsGameSceneBinding : failed to merge prop material " << materialName << std::endl;
      return 1;
    }
    materialIDs[materialID] = dstMaterialID;
  }

  std::vector<int> meshIDs(propScene.GetNbMeshes(), -1);
  for ( int meshID = 0; meshID < propScene.GetNbMeshes(); ++meshID )
  {
    Mesh * mesh = propScene.GetMeshes()[meshID];
    if ( !mesh )
      continue;

    Mesh * newMesh = new Mesh(MakePropResourceName(prop, iPropIndex, mesh -> Filename()),
                              mesh -> GetVertices(),
                              mesh -> GetNormals(),
                              mesh -> GetUVs(),
                              mesh -> GetIndices());
    const int dstMeshID = iScene.AddMesh(newMesh);
    if ( dstMeshID < 0 )
    {
      delete newMesh;
      std::cout << "FpsGameSceneBinding : failed to merge prop mesh " << mesh -> Filename() << std::endl;
      return 1;
    }
    meshIDs[meshID] = dstMeshID;
  }

  const Mat4x4 propTransform = BuildPropTransform(prop);
  std::vector<MeshInstance> & propInstances = propScene.GetMeshInstances();
  for ( int instanceID = 0; instanceID < static_cast<int>(propInstances.size()); ++instanceID )
  {
    MeshInstance instance = propInstances[instanceID];
    if ( ( instance._MeshID < 0 ) || ( instance._MeshID >= static_cast<int>(meshIDs.size()) )
      || ( instance._MaterialID < 0 ) || ( instance._MaterialID >= static_cast<int>(materialIDs.size()) ) )
    {
      std::cout << "FpsGameSceneBinding : failed to remap prop instance " << prop._Path << std::endl;
      return 1;
    }

    instance._Filename = MakePropResourceName(prop, iPropIndex, instance._Filename);
    instance._MeshID = meshIDs[instance._MeshID];
    instance._MaterialID = materialIDs[instance._MaterialID];
    instance._Visible = prop._Visible;

    _PropBaseTransforms[iPropIndex].push_back(instance._Transform);
    instance._Transform = propTransform * _PropBaseTransforms[iPropIndex].back();

    const int dstInstanceID = iScene.AddMeshInstance(instance);
    _PropInstanceIDs[iPropIndex].push_back(dstInstanceID);
  }

  if ( _PropInstanceIDs[iPropIndex].empty() )
  {
    std::cout << "FpsGameSceneBinding : prop loaded no instances " << prop._Path << std::endl;
    return 1;
  }

  return 0;
}

// ----------------------------------------------------------------------------
// AddLights
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::AddLights( Scene & iScene, const FpsGameMap * iMap )
{
  if ( iMap && !iMap -> _Lights.empty() )
  {
    for ( const Light & light : iMap -> _Lights )
      iScene.AddLight(light);
    return 0;
  }

  Light sun;
  sun._Type = (float)LightType::DistantLight;
  sun._Pos = Vec3(-0.4f, 0.8f, -0.3f);
  sun._Emission = Vec3(1.f, 0.94f, 0.86f);
  sun._Intensity = 2.0f;
  sun._CastShadow = true;
  iScene.AddLight(sun);

  Light warm;
  warm._Type = (float)LightType::SphereLight;
  warm._Pos = Vec3(-6.f, 3.5f, -6.f);
  warm._Emission = Vec3(1.f, 0.55f, 0.25f);
  warm._Intensity = 35.f;
  warm._Radius = 0.25f;
  warm._Area = 4.0f * static_cast<float>(M_PI) * warm._Radius * warm._Radius;
  warm._CastShadow = true;
  warm._ShadowRadius = 14.f;
  iScene.AddLight(warm);

  Light cool;
  cool._Type = (float)LightType::SphereLight;
  cool._Pos = Vec3(6.f, 3.0f, 5.f);
  cool._Emission = Vec3(0.25f, 0.55f, 1.f);
  cool._Intensity = 25.f;
  cool._Radius = 0.25f;
  cool._Area = 4.0f * static_cast<float>(M_PI) * cool._Radius * cool._Radius;
  cool._CastShadow = false;
  iScene.AddLight(cool);

  return 0;
}

// ----------------------------------------------------------------------------
// BuildObjectTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildObjectTransform( const FpsSceneObject & iObject ) const
{
  return BuildSceneObjectTransform(iObject, iObject._HalfExtents * 2.f);
}

// ----------------------------------------------------------------------------
// BuildProjectileTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildProjectileTransform( const FpsProjectile & iProjectile, const FpsGameSettings & iSettings ) const
{
  if ( !iProjectile._Active )
    return glm::translate(iProjectile._Position) * glm::scale(Vec3(0.001f));

  const float radius = std::max(0.005f, iSettings._ProjectileRadius * std::max(0.05f, iProjectile._RadiusScale));
  return glm::translate(iProjectile._Position) * glm::scale(Vec3(radius * 2.f));
}

// ----------------------------------------------------------------------------
// BuildDecalTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildDecalTransform( const FpsDecal & iDecal, const FpsGameSettings & iSettings ) const
{
  if ( !iDecal._Active )
    return glm::translate(iDecal._Position) * glm::scale(Vec3(0.0001f));

  const float normalLen = glm::length(iDecal._Normal);
  const Vec3 normal = ( normalLen > EPSILON ) ? ( iDecal._Normal / normalLen ) : Vec3(0.f, 1.f, 0.f);

  const Vec3 refUp = ( std::abs(normal.y) < 0.99f ) ? Vec3(0.f, 1.f, 0.f) : Vec3(1.f, 0.f, 0.f);
  const Vec3 baseTangent = glm::normalize(glm::cross(refUp, normal));
  const Vec3 baseBitangent = glm::normalize(glm::cross(normal, baseTangent));

  const float c = std::cos(iDecal._Rotation);
  const float s = std::sin(iDecal._Rotation);
  const Vec3 tangent = baseTangent * c + baseBitangent * s;
  const Vec3 bitangent = -baseTangent * s + baseBitangent * c;

  const float size = std::max(0.01f, ( iDecal._Size > 0.f ) ? iDecal._Size : iSettings._DecalSize);
  const float normalOffset = std::max(0.0005f, iSettings._DecalNormalOffset)
                           + static_cast<float>(std::max(0, iDecal._LayerOrder) % 32) * 0.0001f;
  const Vec3 worldPos = iDecal._Position + normal * normalOffset;

  Mat4x4 transform(1.f);
  transform[0] = Vec4(tangent * size, 0.f);
  transform[1] = Vec4(bitangent * size, 0.f);
  transform[2] = Vec4(normal, 0.f);
  transform[3] = Vec4(worldPos, 1.f);
  return transform;
}

// ----------------------------------------------------------------------------
// BuildViewWeaponTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildViewWeaponTransform( const FpsGameWorld & iWorld, const FpsGameSettings & iSettings, int iSlotIndex ) const
{
  const FpsPlayer & player = iWorld.GetPlayer();
  const int slotIdx = MathUtil::Clamp(iSlotIndex, 0, (int)FpsWeaponId::Count - 1);
  const FpsWeaponSlotConfig & slotCfg = iSettings._WeaponSlots[slotIdx];

  FpsWeaponViewSettings view = slotCfg._View;
  if ( 0 == slotIdx )
  {
    view._Offset = iSettings._ViewWeaponOffset;
    view._Rotation = iSettings._ViewWeaponRotation;
    view._Scale = iSettings._ViewWeaponScale;
  }

  const float scale = std::max(0.0001f, view._Scale);
  if ( !iSettings._ShowViewWeapon )
    return glm::translate(player.ViewPosition(iSettings)) * glm::scale(Vec3(scale));

  const float yawRad = MathUtil::ToRadians(player._Yaw);
  const float pitchRad = MathUtil::ToRadians(player._Pitch);
  Vec3 forward(std::cos(yawRad) * std::cos(pitchRad),
               std::sin(pitchRad),
               std::sin(yawRad) * std::cos(pitchRad));
  forward = glm::normalize(forward);

  const Vec3 worldUp(0.f, 1.f, 0.f);
  const Vec3 right = glm::normalize(glm::cross(forward, worldUp));
  const Vec3 up = glm::normalize(glm::cross(right, forward));

  Mat4x4 cameraTransform(1.f);
  cameraTransform[0] = Vec4(right, 0.f);
  cameraTransform[1] = Vec4(up, 0.f);
  cameraTransform[2] = Vec4(forward, 0.f);
  cameraTransform[3] = Vec4(player.ViewPosition(iSettings), 1.f);

  Vec3 offset = view._Offset;
  Vec3 rotation = view._Rotation;
  const float recoil = iWorld.GetWeaponRecoil();
  const FpsWeaponAnimAction action = iWorld.GetWeaponAnimAction();
  const float animTimer = iWorld.GetWeaponAnimTimer();

  if ( 0 == slotIdx )
  {
    offset.z -= recoil * 0.09f;
    offset.y -= recoil * 0.02f;
    rotation.x -= recoil * 7.f;

    if ( ( FpsWeaponAnimAction::Draw == action ) && ( slotCfg._DrawDuration > 0.f ) )
    {
      const float t = MathUtil::Clamp(1.f - animTimer / slotCfg._DrawDuration, 0.f, 1.f);
      offset.y -= t * 0.22f;
      rotation.x += t * 18.f;
    }
  }
  else
  {
    offset.z -= recoil * 0.02f;
    rotation.x -= recoil * 1.5f;
  }

  const Vec3 rotRad(MathUtil::ToRadians(rotation.x),
                    MathUtil::ToRadians(rotation.y),
                    MathUtil::ToRadians(rotation.z));

  Mat4x4 localTransform = glm::translate(offset);
  localTransform = localTransform * glm::rotate(rotRad.y, Vec3(0.f, 1.f, 0.f));
  localTransform = localTransform * glm::rotate(rotRad.x, Vec3(1.f, 0.f, 0.f));
  localTransform = localTransform * glm::rotate(rotRad.z, Vec3(0.f, 0.f, 1.f));
  localTransform = localTransform * glm::scale(Vec3(view._FlipModelX ? -scale : scale, scale, scale));
  localTransform = localTransform * glm::translate(-view._ModelPivot);

  return cameraTransform * localTransform;
}

// ----------------------------------------------------------------------------
// BuildPropTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildPropTransform( const FpsMapProp & iProp ) const
{
  return BuildEulerTransform(iProp._Position, iProp._Rotation, iProp._Scale);
}

// ----------------------------------------------------------------------------
// BuildTerrainTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildTerrainTransform( const FpsMapTerrain & iTerrain ) const
{
  return glm::translate(iTerrain._Center);
}

// ----------------------------------------------------------------------------
// BuildTerrainWaterTransform
// ----------------------------------------------------------------------------
Mat4x4 FpsGameSceneBinding::BuildTerrainWaterTransform( const FpsMapTerrain & iTerrain ) const
{
  if ( !iTerrain._Visible || !iTerrain._WaterEnabled )
    return glm::translate(iTerrain._Center) * glm::scale(Vec3(0.0001f));

  const Vec3 waterCenter(iTerrain._Center.x, iTerrain._Center.y + iTerrain._WaterLevel, iTerrain._Center.z);
  Mat4x4 transform = glm::translate(waterCenter);
  transform = transform * glm::rotate(MathUtil::ToRadians(-90.f), Vec3(1.f, 0.f, 0.f));
  transform = transform * glm::scale(Vec3(std::max(0.1f, iTerrain._Size.x), std::max(0.1f, iTerrain._Size.y), 1.f));
  return transform;
}

// ----------------------------------------------------------------------------
// LoadTerrains
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::LoadTerrains( Scene & iScene, const FpsGameMap & iMap, const FpsGameWorld & iWorld )
{
  int result = 0;
  const int nbTerrains = static_cast<int>(iWorld.GetTerrains().size());
  for ( int terrainIndex = 0; terrainIndex < nbTerrains; ++terrainIndex )
  {
    if ( 0 != LoadTerrain(iScene, iMap, iWorld, terrainIndex) )
      result = 1;
  }
  return result;
}

// ----------------------------------------------------------------------------
// LoadTerrain
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::LoadTerrain( Scene & iScene, const FpsGameMap & iMap, const FpsGameWorld & iWorld, int iTerrainIndex )
{
  const std::vector<FpsMapTerrain> & terrains = iWorld.GetTerrains();
  const std::vector<FpsTerrainRuntime> & runtimes = iWorld.GetTerrainRuntimes();
  if ( ( iTerrainIndex < 0 )
    || ( iTerrainIndex >= static_cast<int>(terrains.size()) )
    || ( iTerrainIndex >= static_cast<int>(runtimes.size()) ) )
    return 1;

  if ( iTerrainIndex >= static_cast<int>(_Terrains.size()) )
    _Terrains.resize(iTerrainIndex + 1);

  const FpsMapTerrain & terrain = terrains[iTerrainIndex];
  const FpsTerrainRuntime & runtime = runtimes[iTerrainIndex];

  std::vector<Vec3> vertices;
  std::vector<Vec3> normals;
  std::vector<Vec2> uvs;
  std::vector<Vec3i> indices;
  FpsTerrain::BuildMeshGeometry(terrain, runtime, vertices, normals, uvs, indices);
  if ( vertices.empty() || indices.empty() )
    return 1;

  Mesh * terrainMesh = new Mesh("__FpsTerrainMesh_" + std::to_string(iTerrainIndex), vertices, normals, uvs, indices);
  terrainMesh -> SetDynamic(true);
  const int meshID = iScene.AddMesh(terrainMesh);
  if ( meshID < 0 )
  {
    delete terrainMesh;
    return 1;
  }

  FpsGameMap materialMap = iMap;
  FpsGameMapLoader::SeedDefaultMaterials(materialMap);

  std::vector<unsigned char> albedoPixels;
  std::vector<unsigned char> mrPixels;
  const int texRes = 256;
  FpsTerrain::BuildBlendedTextures(terrain, runtime, materialMap._Materials, &iScene, texRes, albedoPixels, mrPixels);

  const int albedoTexID = iScene.AddTexture("__FpsTerrainAlbedo_" + std::to_string(iTerrainIndex), albedoPixels.data(), texRes, texRes, 4);
  const int mrTexID = iScene.AddTexture("__FpsTerrainMR_" + std::to_string(iTerrainIndex), mrPixels.data(), texRes, texRes, 4);
  if ( ( albedoTexID < 0 ) || ( mrTexID < 0 ) )
    return 1;

  Material terrainMaterial = MakeMaterial(Vec3(1.f), 1.f, 1.f, 0.35f);
  terrainMaterial._BaseColorTexId = static_cast<float>(albedoTexID);
  terrainMaterial._MetallicRoughnessTexID = static_cast<float>(mrTexID);
  const int materialID = iScene.AddMaterial(terrainMaterial, "__FpsTerrainMat_" + std::to_string(iTerrainIndex));
  if ( materialID < 0 )
    return 1;

  const std::string terrainName = terrain._Name.empty() ? ( "Terrain " + std::to_string(iTerrainIndex) ) : terrain._Name;
  MeshInstance terrainInst(terrainName, meshID, materialID, BuildTerrainTransform(terrain));
  terrainInst._Visible = terrain._Visible;
  const int instanceID = iScene.AddMeshInstance(terrainInst);

  int waterInstanceID = -1;
  if ( _QuadMeshID >= 0 )
  {
    const int waterMatID = MaterialID(terrain._WaterMaterialName, FpsMaterialSlot::Accent);
    MeshInstance waterInst(terrainName + " Water", _QuadMeshID, waterMatID, BuildTerrainWaterTransform(terrain));
    waterInst._Visible = terrain._Visible && terrain._WaterEnabled;
    waterInstanceID = iScene.AddMeshInstance(waterInst);
  }

  int waterSurfaceIndex = -1;
  {
    WaterSurface surface;
    surface._Enabled = terrain._Visible && terrain._WaterEnabled;
    surface._Center = terrain._Center;
    surface._Size = terrain._Size;
    surface._WaterLevel = terrain._WaterLevel;
    surface._FallbackInstanceID = waterInstanceID;
    surface._Settings = terrain._Water;
    std::vector<WaterSurface> & surfaces = iScene.GetWaterSurfaces();
    waterSurfaceIndex = static_cast<int>(surfaces.size());
    surfaces.push_back(surface);
  }

  FpsLoadedTerrain & loaded = _Terrains[iTerrainIndex];
  loaded._MeshID = meshID;
  loaded._InstanceID = instanceID;
  loaded._MaterialID = materialID;
  loaded._AlbedoTexID = albedoTexID;
  loaded._MetallicRoughnessTexID = mrTexID;
  loaded._WaterInstanceID = waterInstanceID;
  loaded._WaterSurfaceIndex = waterSurfaceIndex;
  loaded._BuiltGridResolution = runtime._GridResolution;
  return 0;
}

// ----------------------------------------------------------------------------
// SyncTerrain
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::SyncTerrain( Scene & iScene,
                                      const FpsGameMap & iMap,
                                      const FpsGameWorld & iWorld,
                                      int iTerrainIndex,
                                      bool iUpdateMesh,
                                      bool iUpdateTextures,
                                      bool * oTopologyChanged )
{
  if ( oTopologyChanged )
    *oTopologyChanged = false;

  const std::vector<FpsMapTerrain> & terrains = iWorld.GetTerrains();
  const std::vector<FpsTerrainRuntime> & runtimes = iWorld.GetTerrainRuntimes();
  if ( ( iTerrainIndex < 0 )
    || ( iTerrainIndex >= static_cast<int>(terrains.size()) )
    || ( iTerrainIndex >= static_cast<int>(runtimes.size()) )
    || ( iTerrainIndex >= static_cast<int>(_Terrains.size()) ) )
    return 1;

  const FpsMapTerrain & terrain = terrains[iTerrainIndex];
  const FpsTerrainRuntime & runtime = runtimes[iTerrainIndex];
  FpsLoadedTerrain & loaded = _Terrains[iTerrainIndex];

  std::vector<MeshInstance> & instances = iScene.GetMeshInstances();
  if ( ( loaded._InstanceID < 0 ) || ( loaded._InstanceID >= static_cast<int>(instances.size()) ) )
    return 1;

  instances[loaded._InstanceID]._Visible = terrain._Visible;
  instances[loaded._InstanceID]._Transform = BuildTerrainTransform(terrain);

  if ( ( loaded._WaterInstanceID >= 0 ) && ( loaded._WaterInstanceID < static_cast<int>(instances.size()) ) )
  {
    instances[loaded._WaterInstanceID]._Visible = terrain._Visible && terrain._WaterEnabled;
    instances[loaded._WaterInstanceID]._Transform = BuildTerrainWaterTransform(terrain);
    const int waterMatID = MaterialID(terrain._WaterMaterialName, FpsMaterialSlot::Accent);
    if ( waterMatID >= 0 )
      instances[loaded._WaterInstanceID]._MaterialID = waterMatID;
  }

  std::vector<WaterSurface> & surfaces = iScene.GetWaterSurfaces();
  if ( ( loaded._WaterSurfaceIndex >= 0 ) && ( loaded._WaterSurfaceIndex < static_cast<int>(surfaces.size()) ) )
  {
    WaterSurface & surface = surfaces[loaded._WaterSurfaceIndex];
    surface._Enabled = terrain._Visible && terrain._WaterEnabled;
    surface._Center = terrain._Center;
    surface._Size = terrain._Size;
    surface._WaterLevel = terrain._WaterLevel;
    surface._FallbackInstanceID = loaded._WaterInstanceID;
    surface._Settings = terrain._Water;
  }

  if ( iUpdateMesh )
  {
    std::vector<Vec3> vertices;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<Vec3i> indices;
    FpsTerrain::BuildMeshGeometry(terrain, runtime, vertices, normals, uvs, indices);

    std::vector<Mesh*> & meshes = iScene.GetMeshes();
    bool updatedInPlace = false;
    if ( ( loaded._BuiltGridResolution == runtime._GridResolution )
      && ( loaded._MeshID >= 0 )
      && ( loaded._MeshID < static_cast<int>(meshes.size()) )
      && meshes[loaded._MeshID] )
    {
      if ( meshes[loaded._MeshID] -> UpdateGeometry(vertices, normals) )
      {
        iScene.RefitBLASData();
        updatedInPlace = true;
      }
    }

    if ( !updatedInPlace && !vertices.empty() && !indices.empty() )
    {
      const std::string meshName = "__FpsTerrainMesh_" + std::to_string(iTerrainIndex) + "_" + std::to_string(runtime._GridResolution.x) + "x" + std::to_string(runtime._GridResolution.y);
      Mesh * newMesh = new Mesh(meshName, vertices, normals, uvs, indices);
      newMesh -> SetDynamic(true);
      const int newMeshID = iScene.AddMesh(newMesh);
      if ( newMeshID < 0 )
      {
        delete newMesh;
        return 1;
      }

      loaded._MeshID = newMeshID;
      loaded._BuiltGridResolution = runtime._GridResolution;
      instances[loaded._InstanceID]._MeshID = newMeshID;
      if ( oTopologyChanged )
        *oTopologyChanged = true;
    }
  }

  if ( iUpdateTextures )
  {
    FpsGameMap materialMap = iMap;
    FpsGameMapLoader::SeedDefaultMaterials(materialMap);

    std::vector<unsigned char> albedoPixels;
    std::vector<unsigned char> mrPixels;
    const int texRes = 256;
    FpsTerrain::BuildBlendedTextures(terrain, runtime, materialMap._Materials, &iScene, texRes, albedoPixels, mrPixels);

    std::vector<Texture*> & textures = iScene.GetTextures();
    if ( ( loaded._AlbedoTexID >= 0 ) && ( loaded._AlbedoTexID < static_cast<int>(textures.size()) ) && textures[loaded._AlbedoTexID] )
      textures[loaded._AlbedoTexID] -> UpdateData(albedoPixels.data(), texRes, texRes, 4);
    if ( ( loaded._MetallicRoughnessTexID >= 0 ) && ( loaded._MetallicRoughnessTexID < static_cast<int>(textures.size()) ) && textures[loaded._MetallicRoughnessTexID] )
      textures[loaded._MetallicRoughnessTexID] -> UpdateData(mrPixels.data(), texRes, texRes, 4);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// UpdateWaterTime
// ----------------------------------------------------------------------------
void FpsGameSceneBinding::UpdateWaterTime( Scene & iScene, float iDeltaTime )
{
  const float dt = MathUtil::Clamp(iDeltaTime, 0.f, 0.1f);
  for ( WaterSurface & surface : iScene.GetWaterSurfaces() )
  {
    if ( surface._Enabled && !surface._Settings._Paused )
      surface._SimulationTime += dt * surface._Settings._TimeScale;
  }
}

// ----------------------------------------------------------------------------
// GetTerrainInstanceID
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::GetTerrainInstanceID( int iTerrainIndex ) const
{
  if ( ( iTerrainIndex < 0 ) || ( iTerrainIndex >= static_cast<int>(_Terrains.size()) ) )
    return -1;
  return _Terrains[iTerrainIndex]._InstanceID;
}

// ----------------------------------------------------------------------------
// MaterialID
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::MaterialID( FpsMaterialSlot iMaterial ) const
{
  const int materialIndex = (int)iMaterial;
  if ( ( materialIndex < 0 ) || ( materialIndex >= (int)FpsMaterialSlot::Count ) )
    return -1;
  return _MaterialIDs[materialIndex];
}

// ----------------------------------------------------------------------------
// MaterialID
// ----------------------------------------------------------------------------
int FpsGameSceneBinding::MaterialID( const std::string & iMaterialName, FpsMaterialSlot iFallback ) const
{
  const auto found = _MapMaterialIDs.find(iMaterialName);
  if ( found != _MapMaterialIDs.end() )
    return found -> second;

  return MaterialID(iFallback);
}

}
