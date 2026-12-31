#include "Audio/HalAudioDirector.h"
#include "Core/HalWorld.h"

#include <algorithm>
#include <iostream>

namespace Hal
{

namespace
{

struct AssetEntry
{
  const char *   _Id;
  const char *   _RelPath;
  RTRT::AudioBus _Bus;
};

constexpr AssetEntry kSoundBank[] = {
  // 6 Music tracks (AudioBus::Music)
  { "music_peace",           "Assets/Audio/Music/music_peace.mp3",           RTRT::AudioBus::Music },
  { "music_war",             "Assets/Audio/Music/music_war.mp3",             RTRT::AudioBus::Music },
  { "music_climax",          "Assets/Audio/Music/music_climax.mp3",          RTRT::AudioBus::Music },
  { "music_menu",            "Assets/Audio/Music/music_menu.mp3",            RTRT::AudioBus::Music },
  { "music_catacombs_peace", "Assets/Audio/Music/music_catacombs_peace.mp3", RTRT::AudioBus::Music },
  { "music_boss_titan",      "Assets/Audio/Music/music_boss_titan.mp3",      RTRT::AudioBus::Music },

  // 2 Ambience loops (AudioBus::Sfx so they run independently of the dual-deck music crossfader)
  { "ambience_desert_wind",  "Assets/Audio/Music/ambience_desert_wind.mp3",  RTRT::AudioBus::Sfx },
  { "ambience_catacomb_hum", "Assets/Audio/Music/ambience_catacomb_hum.mp3", RTRT::AudioBus::Sfx },

  // 36 SFX (AudioBus::Sfx)
  { "sfx_pistol",            "Assets/Audio/Sfx/sfx_pistol.mp3",              RTRT::AudioBus::Sfx },
  { "sfx_shotgun",           "Assets/Audio/Sfx/sfx_shotgun.mp3",             RTRT::AudioBus::Sfx },
  { "sfx_minigun",           "Assets/Audio/Sfx/sfx_minigun.mp3",             RTRT::AudioBus::Sfx },
  { "sfx_minigun_spinup",    "Assets/Audio/Sfx/sfx_minigun_spinup.mp3",      RTRT::AudioBus::Sfx },
  { "sfx_minigun_spindown",  "Assets/Audio/Sfx/sfx_minigun_spindown.mp3",    RTRT::AudioBus::Sfx },
  { "sfx_dry_fire",          "Assets/Audio/Sfx/sfx_dry_fire.mp3",            RTRT::AudioBus::Sfx },
  { "sfx_rocket",            "Assets/Audio/Sfx/sfx_rocket.mp3",              RTRT::AudioBus::Sfx },
  { "sfx_grenade",           "Assets/Audio/Sfx/sfx_grenade.mp3",             RTRT::AudioBus::Sfx },
  { "sfx_grenade_bounce",    "Assets/Audio/Sfx/sfx_grenade_bounce.mp3",      RTRT::AudioBus::Sfx },
  { "sfx_laser",             "Assets/Audio/Sfx/sfx_laser.mp3",               RTRT::AudioBus::Sfx },
  { "sfx_explosion",         "Assets/Audio/Sfx/sfx_explosion.mp3",           RTRT::AudioBus::Sfx },
  { "sfx_gib",               "Assets/Audio/Sfx/sfx_gib.mp3",                 RTRT::AudioBus::Sfx },
  { "sfx_hit",               "Assets/Audio/Sfx/sfx_hit.mp3",                 RTRT::AudioBus::Sfx },
  { "sfx_kill",              "Assets/Audio/Sfx/sfx_kill.mp3",                RTRT::AudioBus::Sfx },
  { "sfx_swap",              "Assets/Audio/Sfx/sfx_swap.mp3",                RTRT::AudioBus::Sfx },
  { "sfx_zealot_scream",     "Assets/Audio/Sfx/sfx_zealot_scream.mp3",       RTRT::AudioBus::Sfx },
  { "sfx_minotaur_roar",     "Assets/Audio/Sfx/sfx_minotaur_roar.mp3",       RTRT::AudioBus::Sfx },
  { "sfx_enemy_fire",        "Assets/Audio/Sfx/sfx_enemy_fire.mp3",          RTRT::AudioBus::Sfx },
  { "sfx_gate_slam",         "Assets/Audio/Sfx/sfx_gate_slam.mp3",           RTRT::AudioBus::Sfx },
  { "sfx_victory_sting",     "Assets/Audio/Sfx/sfx_victory_sting.mp3",       RTRT::AudioBus::Sfx },
  { "sfx_jump",              "Assets/Audio/Sfx/sfx_jump.mp3",                RTRT::AudioBus::Sfx },
  { "sfx_land",              "Assets/Audio/Sfx/sfx_land.mp3",                RTRT::AudioBus::Sfx },
  { "sfx_rocket_jump",       "Assets/Audio/Sfx/sfx_rocket_jump.mp3",         RTRT::AudioBus::Sfx },
  { "sfx_pickup",            "Assets/Audio/Sfx/sfx_pickup.mp3",              RTRT::AudioBus::Sfx },
  { "sfx_checkpoint",        "Assets/Audio/Sfx/sfx_checkpoint.mp3",          RTRT::AudioBus::Sfx },
  { "sfx_player_hurt",       "Assets/Audio/Sfx/sfx_player_hurt.mp3",         RTRT::AudioBus::Sfx },
  { "sfx_player_death",      "Assets/Audio/Sfx/sfx_player_death.mp3",        RTRT::AudioBus::Sfx },
  { "sfx_jackal_lunge",      "Assets/Audio/Sfx/sfx_jackal_lunge.mp3",        RTRT::AudioBus::Sfx },
  { "sfx_caster_windup",     "Assets/Audio/Sfx/sfx_caster_windup.mp3",       RTRT::AudioBus::Sfx },
  { "sfx_gargoyle_screech",  "Assets/Audio/Sfx/sfx_gargoyle_screech.mp3",    RTRT::AudioBus::Sfx },
  { "sfx_boss_roar",         "Assets/Audio/Sfx/sfx_boss_roar.mp3",           RTRT::AudioBus::Sfx },
  { "sfx_boss_shockwave",    "Assets/Audio/Sfx/sfx_boss_shockwave.mp3",      RTRT::AudioBus::Sfx },
  { "sfx_secret_found",      "Assets/Audio/Sfx/sfx_secret_found.mp3",        RTRT::AudioBus::Sfx },
  { "sfx_wall_crumble",      "Assets/Audio/Sfx/sfx_wall_crumble.mp3",        RTRT::AudioBus::Sfx },
  { "sfx_ui_click",          "Assets/Audio/Sfx/sfx_ui_click.mp3",            RTRT::AudioBus::Sfx },
  { "sfx_codex_open",        "Assets/Audio/Sfx/sfx_codex_open.mp3",          RTRT::AudioBus::Sfx },

  // 12 Hal Voice Lines (Henry - Dark & Grizzly, bUIk5f5Psl7xDfeYppSR)
  { "vox_level_start",       "Assets/Audio/Voice/vox_level_start.mp3",       RTRT::AudioBus::Sfx },
  { "vox_arena_lock",        "Assets/Audio/Voice/vox_arena_lock.mp3",        RTRT::AudioBus::Sfx },
  { "vox_bait_trap",         "Assets/Audio/Voice/vox_bait_trap.mp3",         RTRT::AudioBus::Sfx },
  { "vox_minotaur_spotted",  "Assets/Audio/Voice/vox_minotaur_spotted.mp3",  RTRT::AudioBus::Sfx },
  { "vox_wave_cleared",      "Assets/Audio/Voice/vox_wave_cleared.mp3",      RTRT::AudioBus::Sfx },
  { "vox_low_health",        "Assets/Audio/Voice/vox_low_health.mp3",        RTRT::AudioBus::Sfx },
  { "vox_heavy_weapon",      "Assets/Audio/Voice/vox_heavy_weapon.mp3",      RTRT::AudioBus::Sfx },
  { "vox_secret_found",      "Assets/Audio/Voice/vox_secret_found.mp3",      RTRT::AudioBus::Sfx },
  { "vox_overcharged",       "Assets/Audio/Voice/vox_overcharged.mp3",       RTRT::AudioBus::Sfx },
  { "vox_flyers_spotted",    "Assets/Audio/Voice/vox_flyers_spotted.mp3",    RTRT::AudioBus::Sfx },
  { "vox_boss_spotted",      "Assets/Audio/Voice/vox_boss_spotted.mp3",      RTRT::AudioBus::Sfx },
  { "vox_boss_defeated",     "Assets/Audio/Voice/vox_boss_defeated.mp3",     RTRT::AudioBus::Sfx },
};

void RegisterFallbackTone( RTRT::AudioEngine & ioAudio, const char * iId, RTRT::AudioBus iBus )
{
  RTRT::ProceduralSoundDesc d;
  d._Waveform       = ( iBus == RTRT::AudioBus::Music ) ? RTRT::WaveformType::Sine : RTRT::WaveformType::Triangle;
  d._StartFrequency = ( iBus == RTRT::AudioBus::Music ) ? 110.0f : 320.0f;
  d._EndFrequency   = ( iBus == RTRT::AudioBus::Music ) ? 110.0f : 140.0f;
  d._Duration       = ( iBus == RTRT::AudioBus::Music ) ? 1.5f : 0.12f;
  d._AttackTime     = 0.005f;
  d._ReleaseTime    = d._Duration * 0.55f;
  d._Volume         = ( iBus == RTRT::AudioBus::Music ) ? 0.16f : 0.35f;
  ioAudio.RegisterProceduralSound(iId, d, iBus);
}

} // namespace

// ----------------------------------------------------------------------------
// Sound Bank Registration
// ----------------------------------------------------------------------------
uint32_t HalAudioDirector::RegisterSoundBank( RTRT::AudioEngine & ioAudio )
{
  _LoadedFileCount = 0u;
  for ( const AssetEntry & entry : kSoundBank )
  {
    const std::string fullPath = ResolveHalPath(entry._RelPath);
    if ( ioAudio.RegisterSoundFile(entry._Id, fullPath, entry._Bus) )
    {
      ++_LoadedFileCount;
    }
    else
    {
      std::cerr << "[HalAudioDirector] Warning: failed to load '" << fullPath
                << "', registering procedural fallback for '" << entry._Id << "'." << std::endl;
      RegisterFallbackTone(ioAudio, entry._Id, entry._Bus);
    }
  }

  std::cout << "[HalAudioDirector] Loaded " << _LoadedFileCount << " / "
            << kTotalGeneratedAssets << " generated audio assets." << std::endl;
  return _LoadedFileCount;
}

// ----------------------------------------------------------------------------
// Per-SFX Mixing Rules & Playback
// ----------------------------------------------------------------------------
HalAudioDirector::SfxMixRule HalAudioDirector::GetSfxRule( const std::string & iSoundId ) const noexcept
{
  using RTRT::AudioPriority;

  if ( iSoundId == "sfx_hit" )              return SfxMixRule{ AudioPriority::Normal,   0.035f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_kill" )             return SfxMixRule{ AudioPriority::High,     0.045f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_gib" )              return SfxMixRule{ AudioPriority::High,     0.055f, 3.5f,  85.0f };
  if ( iSoundId == "sfx_explosion" )        return SfxMixRule{ AudioPriority::High,     0.045f, 4.5f, 110.0f };
  if ( iSoundId == "sfx_player_hurt" )      return SfxMixRule{ AudioPriority::High,     0.320f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_player_death" )     return SfxMixRule{ AudioPriority::Critical, 0.000f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_gate_slam" )        return SfxMixRule{ AudioPriority::Critical, 0.000f, 4.0f, 110.0f };
  if ( iSoundId == "sfx_victory_sting" )    return SfxMixRule{ AudioPriority::Critical, 0.000f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_secret_found" )     return SfxMixRule{ AudioPriority::Critical, 0.000f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_minotaur_roar" )    return SfxMixRule{ AudioPriority::High,     0.180f, 4.0f,  95.0f };
  if ( iSoundId == "sfx_boss_shockwave" )   return SfxMixRule{ AudioPriority::High,     0.180f, 4.0f,  95.0f };
  if ( iSoundId == "sfx_boss_roar" )        return SfxMixRule{ AudioPriority::Critical, 0.180f, 6.0f, 120.0f };
  if ( iSoundId == "sfx_zealot_scream" )    return SfxMixRule{ AudioPriority::High,     0.140f, 3.5f,  75.0f };
  if ( iSoundId == "sfx_gargoyle_screech" ) return SfxMixRule{ AudioPriority::Normal,   0.350f, 4.0f,  85.0f };
  if ( iSoundId == "sfx_jackal_lunge" )     return SfxMixRule{ AudioPriority::Normal,   0.120f, 2.5f,  45.0f };
  if ( iSoundId == "sfx_caster_windup" )    return SfxMixRule{ AudioPriority::Normal,   0.150f, 3.0f,  75.0f };
  if ( iSoundId == "sfx_enemy_fire" )       return SfxMixRule{ AudioPriority::Low,      0.080f, 3.0f,  75.0f };
  if ( iSoundId == "sfx_grenade_bounce" )   return SfxMixRule{ AudioPriority::Normal,   0.050f, 2.5f,  65.0f };
  if ( iSoundId == "sfx_dry_fire" )         return SfxMixRule{ AudioPriority::Normal,   0.200f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_ui_click" )         return SfxMixRule{ AudioPriority::Critical, 0.040f, 2.5f,  80.0f };
  if ( iSoundId == "sfx_codex_open" )       return SfxMixRule{ AudioPriority::High,     0.250f, 2.5f,  80.0f };

  return SfxMixRule{ AudioPriority::High, 0.0f, 2.5f, 80.0f };
}

void HalAudioDirector::PlaySfxEvent( RTRT::AudioEngine & ioAudio, const HalSfxEvent & iEvent )
{
  if ( iEvent._Is3D )
    PlaySfx3D(ioAudio, iEvent._SoundId, iEvent._WorldPos, iEvent._Volume, iEvent._Pitch);
  else
  {
    if ( iEvent._SoundId == "sfx_minigun_spinup" )
      ioAudio.StopSound("sfx_minigun_spindown");
    else if ( iEvent._SoundId == "sfx_minigun_spindown" )
      ioAudio.StopSound("sfx_minigun_spinup");

    float pitch = iEvent._Pitch;
    if ( iEvent._DurationSec > 0.0f )
      pitch = ioAudio.GetSoundDuration(iEvent._SoundId) / iEvent._DurationSec;
    PlaySfx2D(ioAudio, iEvent._SoundId, iEvent._Volume, pitch);
  }
}

void HalAudioDirector::PlaySfx2D( RTRT::AudioEngine & ioAudio,
                                  const std::string & iSoundId,
                                  float iVolume,
                                  float iPitch )
{
  const SfxMixRule rule = GetSfxRule(iSoundId);
  RTRT::AudioPlayOptions opts;
  opts._Volume          = iVolume;
  opts._Pitch           = iPitch;
  opts._Priority        = rule._Priority;
  opts._CooldownSeconds = rule._CooldownSeconds;
  ioAudio.PlaySound2DEx(iSoundId, opts);
}

void HalAudioDirector::PlaySfx3D( RTRT::AudioEngine & ioAudio,
                                  const std::string & iSoundId,
                                  const Vec3 & iWorldPos,
                                  float iVolume,
                                  float iPitch )
{
  const SfxMixRule rule = GetSfxRule(iSoundId);
  RTRT::AudioPlayOptions opts;
  opts._Volume          = iVolume;
  opts._Pitch           = iPitch;
  opts._Priority        = rule._Priority;
  opts._CooldownSeconds = rule._CooldownSeconds;
  opts._MinDistance     = rule._MinDistance;
  opts._MaxDistance     = rule._MaxDistance;
  ioAudio.PlaySound3DEx(iSoundId, iWorldPos, opts);
}

// ----------------------------------------------------------------------------
// Hal Voice Line Definitions, Priority Interruption & Queueing
// ----------------------------------------------------------------------------
const HalAudioDirector::VoiceLineDef * HalAudioDirector::FindVoiceDef( const std::string & iVoiceId ) const noexcept
{
  static constexpr VoiceLineDef kVoices[] = {
    { "vox_level_start",      "Boots on the sand, guns loaded, and a whole alien army waiting for me! Oh yeah—this is my kind of vacation!", HalVoicePriority::Flavor,    0.0f },
    { "vox_arena_lock",       "They locked the gates?! Good! Now none of 'em can run away!",                                                 HalVoicePriority::Major,     0.0f },
    { "vox_bait_trap",        "Knew it was a trap—and I took it anyway! BRING IT ON!",                                                       HalVoicePriority::Major,     0.0f },
    { "vox_minotaur_spotted", "Look at the size of that bull! Aim for that glowing chest and LIGHT HIM UP!",                                 HalVoicePriority::Tactical,  0.0f },
    { "vox_wave_cleared",     "That's all you've got?! Come on, I was just getting warmed up!",                                              HalVoicePriority::Major,     0.0f },
    { "vox_low_health",       "Bleeding hard... good! Means it's finally a fair fight! Need a medkit, FAST!",                                HalVoicePriority::Tactical, 20.0f },
    { "vox_heavy_weapon",     "Oh, HELL yeah! Heavy firepower! Time to redecorate these ruins!",                                             HalVoicePriority::Flavor,   30.0f },
    { "vox_secret_found",     "Jackpot behind the wall! Always pays to blow stuff up!",                                                      HalVoicePriority::Flavor,    0.0f },
    { "vox_overcharged",      "Juiced to two hundred percent! Go ahead—hit me with EVERYTHING you've got!",                                  HalVoicePriority::Flavor,   25.0f },
    { "vox_flyers_spotted",   "Eyes on the sky! Winged bastards incoming—clip 'em out of the air!",                                          HalVoicePriority::Tactical,  0.0f },
    { "vox_boss_spotted",     "Fifty feet of ugly alien metal! The bigger they are, the LOUDER they fall!",                                  HalVoicePriority::Major,     0.0f },
    { "vox_boss_defeated",    "TIMBER! Scratch one giant tin god! Who's next?!",                                                             HalVoicePriority::Major,     0.0f },
  };

  for ( const VoiceLineDef & def : kVoices )
  {
    if ( iVoiceId == def._Id )
      return &def;
  }
  return nullptr;
}

void HalAudioDirector::StartVoiceNow( RTRT::AudioEngine & ioAudio, const VoiceLineDef & iDef )
{
  if ( !_ActiveVoiceId.empty() )
    ioAudio.StopSound(_ActiveVoiceId);

  RTRT::AudioPlayOptions opts;
  opts._Volume   = 1.0f;
  opts._Pitch    = 1.0f;
  opts._Priority = RTRT::AudioPriority::Critical;
  ioAudio.PlaySound2DEx(iDef._Id, opts);

  _ActiveVoiceId           = iDef._Id;
  _ActiveSubtitle          = iDef._Subtitle;
  _ActiveVoicePriority     = iDef._Priority;
  const float dur          = ioAudio.GetSoundDuration(iDef._Id);
  _ActiveVoiceRemainingSec = std::max(1.5f, dur) + 0.25f;
  _VoiceGapCooldownSec     = 0.0f;
  _VoiceLastPlayedSec[iDef._Id] = _ElapsedSec;
}

bool HalAudioDirector::TriggerVoiceLine( RTRT::AudioEngine & ioAudio,
                                         const std::string & iVoiceId,
                                         float iDelaySec )
{
  const VoiceLineDef * def = FindVoiceDef(iVoiceId);
  if ( !def )
    return false;

  if ( def->_CooldownSec > 0.0f )
  {
    auto it = _VoiceLastPlayedSec.find(iVoiceId);
    if ( ( it != _VoiceLastPlayedSec.end() ) && ( ( _ElapsedSec - it->second ) < static_cast<double>(def->_CooldownSec) ) )
      return false;
  }

  // Deduplicate active or already-queued line.
  if ( ( _ActiveVoiceId == iVoiceId ) && ( _ActiveVoiceRemainingSec > 0.0f ) )
    return false;
  for ( const PendingVoice & pv : _PendingVoiceQueue )
  {
    if ( pv._VoiceId == iVoiceId )
      return false;
  }

  const bool canInterrupt = ( _ActiveVoiceRemainingSec > 0.0f ) &&
    ( def->_Priority == HalVoicePriority::Major ) &&
    ( _ActiveVoicePriority == HalVoicePriority::Flavor );

  if ( ( iDelaySec <= 0.0f ) && ( ( _ActiveVoiceRemainingSec <= 0.0f ) || canInterrupt ) )
  {
    StartVoiceNow(ioAudio, *def);
    return true;
  }

  if ( _PendingVoiceQueue.size() >= 3u )
  {
    // Replace lowest-priority queued item if incoming line is strictly higher priority.
    size_t worst = 0u;
    for ( size_t i = 1u; i < _PendingVoiceQueue.size(); ++i )
    {
      if ( static_cast<uint8_t>(_PendingVoiceQueue[i]._Priority) < static_cast<uint8_t>(_PendingVoiceQueue[worst]._Priority) )
        worst = i;
    }
    if ( static_cast<uint8_t>(def->_Priority) <= static_cast<uint8_t>(_PendingVoiceQueue[worst]._Priority) )
      return false;
    _PendingVoiceQueue.erase(_PendingVoiceQueue.begin() + static_cast<ptrdiff_t>(worst));
  }

  PendingVoice pv;
  pv._VoiceId       = iVoiceId;
  pv._Priority      = def->_Priority;
  pv._ReadyDelaySec = std::max(0.0f, iDelaySec);
  _PendingVoiceQueue.push_back(std::move(pv));

  std::stable_sort(_PendingVoiceQueue.begin(), _PendingVoiceQueue.end(),
    []( const PendingVoice & iA, const PendingVoice & iB ) {
      return static_cast<uint8_t>(iA._Priority) > static_cast<uint8_t>(iB._Priority);
    });
  return true;
}

void HalAudioDirector::StopActiveVoice( RTRT::AudioEngine & ioAudio )
{
  if ( !_ActiveVoiceId.empty() )
    ioAudio.StopSound(_ActiveVoiceId);
  _ActiveVoiceId.clear();
  _ActiveSubtitle.clear();
  _ActiveVoiceRemainingSec = 0.0f;
  _VoiceGapCooldownSec     = 0.0f;
}

void HalAudioDirector::ResetEncounterState( RTRT::AudioEngine & ioAudio )
{
  StopActiveVoice(ioAudio);
  _PendingVoiceQueue.clear();
  _VoiceLastPlayedSec.clear();
}

// ----------------------------------------------------------------------------
// Ambience & Dynamic Music Crossfading
// ----------------------------------------------------------------------------
void HalAudioDirector::StartAmbientLoop( RTRT::AudioEngine & ioAudio,
                                         const std::string & iAmbienceId,
                                         float iVolume )
{
  if ( !_ActiveAmbienceId.empty() && ( _ActiveAmbienceId != iAmbienceId ) )
    ioAudio.StopSound(_ActiveAmbienceId);

  _ActiveAmbienceId = iAmbienceId;
  if ( !ioAudio.IsSoundPlaying(iAmbienceId) )
  {
    RTRT::AudioPlayOptions opts;
    opts._Volume   = iVolume;
    opts._Pitch    = 1.0f;
    opts._Priority = RTRT::AudioPriority::High;
    opts._Loop     = true;
    ioAudio.PlaySound2DEx(iAmbienceId, opts);
  }
}

void HalAudioDirector::StopAmbientLoop( RTRT::AudioEngine & ioAudio )
{
  if ( !_ActiveAmbienceId.empty() )
  {
    ioAudio.StopSound(_ActiveAmbienceId);
    _ActiveAmbienceId.clear();
  }
}

void HalAudioDirector::SyncMusic( RTRT::AudioEngine & ioAudio,
                                  const std::string & iMapPreset,
                                  HalMusicState iWaveMusic,
                                  bool iPaused,
                                  bool iEditorIdle )
{
  std::string wantTrack;
  float fadeSec = 1.2f;

  if ( iPaused )
  {
    wantTrack = "music_menu";
    fadeSec   = 0.8f;
  }
  else if ( iEditorIdle )
  {
    wantTrack.clear();
    fadeSec = 0.6f;
  }
  else if ( iMapPreset == "crucible" || iMapPreset == "colonnade" )
  {
    if ( iWaveMusic == HalMusicState::Climax )
    {
      wantTrack = "music_climax";
      fadeSec   = 1.0f;
    }
    else if ( iWaveMusic == HalMusicState::War )
    {
      wantTrack = "music_war";
      fadeSec   = 1.1f;
    }
    else
    {
      wantTrack = "music_peace";
      fadeSec   = 1.6f;
    }
  }
  else
  {
    wantTrack = "music_peace";
    fadeSec   = 1.2f;
  }

  if ( wantTrack.empty() )
  {
    if ( !_MusicStoppedExplicitly )
    {
      ioAudio.StopMusic(fadeSec);
      _ActiveMusicId.clear();
      _MusicStoppedExplicitly = true;
    }
    return;
  }

  if ( _MusicStoppedExplicitly || ( _ActiveMusicId != wantTrack ) )
  {
    if ( ioAudio.PlayMusic(wantTrack, fadeSec, true) )
    {
      _ActiveMusicId          = wantTrack;
      _MusicStoppedExplicitly = false;
    }
  }
}

// ----------------------------------------------------------------------------
// Per-Tick Update
// ----------------------------------------------------------------------------
void HalAudioDirector::Update( RTRT::AudioEngine & ioAudio, float iDeltaTime )
{
  if ( iDeltaTime <= 0.0f )
    return;

  _ElapsedSec += static_cast<double>(iDeltaTime);

  for ( PendingVoice & pv : _PendingVoiceQueue )
  {
    if ( pv._ReadyDelaySec > 0.0f )
      pv._ReadyDelaySec = std::max(0.0f, pv._ReadyDelaySec - iDeltaTime);
  }

  if ( _ActiveVoiceRemainingSec > 0.0f )
  {
    _ActiveVoiceRemainingSec = std::max(0.0f, _ActiveVoiceRemainingSec - iDeltaTime);
    if ( _ActiveVoiceRemainingSec <= 0.0f )
    {
      _ActiveVoiceId.clear();
      _ActiveSubtitle.clear();
      _VoiceGapCooldownSec = 0.35f;
    }
    return;
  }

  if ( _VoiceGapCooldownSec > 0.0f )
  {
    _VoiceGapCooldownSec = std::max(0.0f, _VoiceGapCooldownSec - iDeltaTime);
    if ( _VoiceGapCooldownSec > 0.0f )
      return;
  }

  for ( size_t i = 0u; i < _PendingVoiceQueue.size(); ++i )
  {
    if ( _PendingVoiceQueue[i]._ReadyDelaySec <= 0.0f )
    {
      const std::string nextId = _PendingVoiceQueue[i]._VoiceId;
      _PendingVoiceQueue.erase(_PendingVoiceQueue.begin() + static_cast<ptrdiff_t>(i));
      if ( const VoiceLineDef * def = FindVoiceDef(nextId) )
      {
        StartVoiceNow(ioAudio, *def);
        break;
      }
    }
  }
}

} // namespace Hal
