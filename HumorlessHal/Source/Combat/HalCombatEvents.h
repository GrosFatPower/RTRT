#ifndef _Hal_CombatEvents_
#define _Hal_CombatEvents_

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalTracerSegment
// Short-lived visual streak rendered via DebugDrawPass during combat.
// ----------------------------------------------------------------------------
struct HalTracerSegment
{
  Vec3  _Start  = Vec3(0.0f);
  Vec3  _End    = Vec3(0.0f);
  Vec4  _Color  = Vec4(1.0f, 0.9f, 0.45f, 1.0f);
  float _Age    = 0.0f;
  float _MaxAge = 0.08f;
};

struct HalSfxEvent
{
  std::string _SoundId;
  Vec3        _WorldPos = Vec3(0.0f);
  bool        _Is3D     = false;
  float       _Volume   = 1.0f;
  float       _Pitch    = 1.0f;
  float       _DurationSec = 0.0f; // Optional playback duration for timed 2D effects
};

struct HalVfxEvent
{
  std::string _PresetName;
  Vec3        _Origin    = Vec3(0.0f);
  Vec3        _Direction = Vec3(0.0f, 1.0f, 0.0f);
  uint32_t    _Count     = 0u; // 0 = preset default burst count
};

enum class HalDecalKind : uint8_t
{
  BulletHole   = 0,
  ScorchCrater = 1
};

struct HalDecalEvent
{
  Vec3         _Center  = Vec3(0.0f);
  Vec3         _Normal  = Vec3(0.0f, 1.0f, 0.0f);
  float        _Radius  = 0.14f;
  Vec3         _Color   = Vec3(0.08f, 0.08f, 0.08f);
  float        _Opacity = 0.85f;
  HalDecalKind _Kind    = HalDecalKind::BulletHole;
};

// ----------------------------------------------------------------------------
// HalCombatFeedbackBuffer
// Decouples headless gameplay simulation from audio, VFX, decals, and HUD.
// ----------------------------------------------------------------------------
struct HalCombatFeedbackBuffer
{
  std::vector<HalSfxEvent>      _Sfx;
  std::vector<HalVfxEvent>      _Vfx;
  std::vector<HalDecalEvent>    _Decals;
  std::vector<HalTracerSegment> _Tracers;

  bool                          _HitConfirmed       = false;
  bool                          _KillConfirmed      = false;
  bool                          _GibConfirmed       = false;
  float                         _PlayerDamageTaken  = 0.0f;
  Vec3                          _LastDamageOrigin   = Vec3(0.0f);
  bool                          _HasDamageOrigin    = false;
  uint32_t                      _EnemiesKilled       = 0u;
  uint32_t                      _ScoreEarned         = 0u;
  bool                          _EncounterLockedIn   = false;
  bool                          _EncounterVictory    = false;
  bool                          _MinotaurSpawned     = false;
  bool                          _FlyerSpawned        = false;
  bool                          _HeavyWeaponAcquired = false;
  bool                          _PlayerOvercharged   = false;
  bool                          _SecretFound         = false;
  std::string                   _TriggeredBaitId;
  std::string                   _LastPickupToast;

  void ClearFrameEvents()
  {
    _Sfx.clear();
    _Vfx.clear();
    _Decals.clear();
    _HitConfirmed       = false;
    _KillConfirmed      = false;
    _GibConfirmed       = false;
    _PlayerDamageTaken  = 0.0f;
    _HasDamageOrigin    = false;
    _EnemiesKilled      = 0u;
    _ScoreEarned        = 0u;
    _EncounterLockedIn  = false;
    _EncounterVictory   = false;
    _MinotaurSpawned    = false;
    _FlyerSpawned       = false;
    _HeavyWeaponAcquired = false;
    _PlayerOvercharged  = false;
    _SecretFound        = false;
    _TriggeredBaitId.clear();
    _LastPickupToast.clear();
  }

  void PushSfx2D( const std::string & iId, float iVolume = 1.0f, float iPitch = 1.0f, float iDurationSec = 0.0f )
  {
    _Sfx.push_back(HalSfxEvent{ iId, Vec3(0.0f), false, iVolume, iPitch, iDurationSec });
  }

  void PushSfx3D( const std::string & iId, const Vec3 & iPos, float iVolume = 1.0f, float iPitch = 1.0f )
  {
    _Sfx.push_back(HalSfxEvent{ iId, iPos, true, iVolume, iPitch });
  }

  void PushVfx( const std::string & iPreset, const Vec3 & iOrigin, const Vec3 & iDir, uint32_t iCount = 0u )
  {
    _Vfx.push_back(HalVfxEvent{ iPreset, iOrigin, iDir, iCount });
  }

  void PushDecal( const Vec3 & iCenter,
                  const Vec3 & iNormal,
                  float iRadius,
                  const Vec3 & iColor,
                  float iOpacity = 0.85f,
                  HalDecalKind iKind = HalDecalKind::BulletHole )
  {
    _Decals.push_back(HalDecalEvent{ iCenter, iNormal, iRadius, iColor, iOpacity, iKind });
  }

  void PushTracer( const Vec3 & iStart, const Vec3 & iEnd, const Vec4 & iColor, float iDuration = 0.08f )
  {
    _Tracers.push_back(HalTracerSegment{ iStart, iEnd, iColor, 0.0f, iDuration });
  }

  void TickTracers( float iDeltaTime )
  {
    size_t write = 0u;
    for ( size_t i = 0u; i < _Tracers.size(); ++i )
    {
      _Tracers[i]._Age += iDeltaTime;
      if ( _Tracers[i]._Age < _Tracers[i]._MaxAge )
        _Tracers[write++] = _Tracers[i];
    }
    _Tracers.resize(write);
  }
};

} // namespace Hal

#endif /* _Hal_CombatEvents_ */
