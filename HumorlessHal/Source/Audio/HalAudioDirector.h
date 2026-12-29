#ifndef _Hal_AudioDirector_
#define _Hal_AudioDirector_

#include "Combat/HalCombatEvents.h"
#include "Encounters/HalWaveDirector.h"

#include <RTRT/Framework/Audio/AudioEngine.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalVoicePriority
// Priority order for Hal's 80s action-hero voice callouts. Major encounter
// lines interrupt lower-priority Flavor lines; equal/lower priority lines queue.
// ----------------------------------------------------------------------------
enum class HalVoicePriority : uint8_t
{
  Flavor   = 1,
  Tactical = 2,
  Major    = 3
};

// ----------------------------------------------------------------------------
// HalAudioDirector
// Registers all 56 generated ElevenLabs audio assets (with procedural fallback),
// applies per-SFX priority/attenuation/anti-stacking cooldowns, manages dynamic
// music & ambience loops, and drives Hal's queued voice callouts + subtitles.
// ----------------------------------------------------------------------------
class HalAudioDirector
{
public:
  static constexpr uint32_t kTotalGeneratedAssets = 56u;

  HalAudioDirector() = default;
  ~HalAudioDirector() = default;

  // Returns the number of generated .mp3 files loaded from disk (56 when complete).
  uint32_t RegisterSoundBank( RTRT::AudioEngine & ioAudio );

  void PlaySfxEvent( RTRT::AudioEngine & ioAudio, const HalSfxEvent & iEvent );
  void PlaySfx2D( RTRT::AudioEngine & ioAudio,
                  const std::string & iSoundId,
                  float iVolume = 1.0f,
                  float iPitch = 1.0f );
  void PlaySfx3D( RTRT::AudioEngine & ioAudio,
                  const std::string & iSoundId,
                  const Vec3 & iWorldPos,
                  float iVolume = 1.0f,
                  float iPitch = 1.0f );

  bool TriggerVoiceLine( RTRT::AudioEngine & ioAudio,
                         const std::string & iVoiceId,
                         float iDelaySec = 0.0f );
  void StopActiveVoice( RTRT::AudioEngine & ioAudio );
  void ResetEncounterState( RTRT::AudioEngine & ioAudio );

  void StartAmbientLoop( RTRT::AudioEngine & ioAudio,
                         const std::string & iAmbienceId,
                         float iVolume = 0.16f );
  void StopAmbientLoop( RTRT::AudioEngine & ioAudio );

  void SyncMusic( RTRT::AudioEngine & ioAudio,
                  const std::string & iMapPreset,
                  HalMusicState iWaveMusic,
                  bool iPaused,
                  bool iEditorIdle );

  void Update( RTRT::AudioEngine & ioAudio, float iDeltaTime );

  const std::string & GetActiveSubtitle() const noexcept { return _ActiveSubtitle; }
  const std::string & GetActiveVoiceId() const noexcept { return _ActiveVoiceId; }
  const std::string & GetActiveMusicId() const noexcept { return _ActiveMusicId; }
  const std::string & GetActiveAmbienceId() const noexcept { return _ActiveAmbienceId; }
  uint32_t            GetLoadedFileCount() const noexcept { return _LoadedFileCount; }

private:
  struct PendingVoice
  {
    std::string      _VoiceId;
    HalVoicePriority _Priority      = HalVoicePriority::Flavor;
    float            _ReadyDelaySec = 0.0f;
  };

  struct SfxMixRule
  {
    RTRT::AudioPriority _Priority        = RTRT::AudioPriority::Normal;
    float               _CooldownSeconds = 0.0f;
    float               _MinDistance     = 2.5f;
    float               _MaxDistance     = 80.0f;
  };

  struct VoiceLineDef
  {
    const char *     _Id;
    const char *     _Subtitle;
    HalVoicePriority _Priority;
    float            _CooldownSec;
  };

  const VoiceLineDef * FindVoiceDef( const std::string & iVoiceId ) const noexcept;
  SfxMixRule           GetSfxRule( const std::string & iSoundId ) const noexcept;
  void                 StartVoiceNow( RTRT::AudioEngine & ioAudio, const VoiceLineDef & iDef );

  uint32_t                               _LoadedFileCount          = 0u;
  double                                 _ElapsedSec               = 0.0;
  std::string                            _ActiveVoiceId;
  std::string                            _ActiveSubtitle;
  HalVoicePriority                       _ActiveVoicePriority      = HalVoicePriority::Flavor;
  float                                  _ActiveVoiceRemainingSec  = 0.0f;
  float                                  _VoiceGapCooldownSec      = 0.0f;
  std::vector<PendingVoice>              _PendingVoiceQueue;
  std::unordered_map<std::string, double> _VoiceLastPlayedSec;

  std::string                            _ActiveMusicId;
  std::string                            _ActiveAmbienceId;
  bool                                   _MusicStoppedExplicitly   = true;
};

} // namespace Hal

#endif /* _Hal_AudioDirector_ */
