#include "AudioEngine.h"
#include <RTRT/Assets/Vfs.h>

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace RTRT
{

// ----------------------------------------------------------------------------
// Internal Sound Data & Voice Structures
// ----------------------------------------------------------------------------
namespace
{
constexpr float PI_F = 3.14159265358979323846f;
constexpr size_t MAX_VOICES = AudioEngine::kMaxVoices;

struct SoundResource
{
  std::vector<float> _PcmFrames;
  ma_uint32          _Channels   = 1;
  ma_uint32          _SampleRate = 44100;
  AudioBus           _Bus        = AudioBus::Sfx;

  float DurationSeconds() const noexcept
  {
    if ( ( _Channels == 0u ) || ( _SampleRate == 0u ) )
      return 0.0f;
    return static_cast<float>(_PcmFrames.size() / _Channels) / static_cast<float>(_SampleRate);
  }
};

struct AudioVoice
{
  ma_sound        _Sound;
  ma_audio_buffer _Buffer;
  bool            _HasHardwareSound  = false;
  bool            _InUse             = false;
  uint64_t        _StartFrame        = 0u;
  AudioPriority   _Priority          = AudioPriority::Normal;
  float           _AttenuatedGain    = 1.0f;
  float           _RemainingDuration = 0.0f;
  bool            _Loop              = false;
  std::string     _SoundId;
};

struct MusicDeck
{
  ma_sound        _Sound;
  ma_audio_buffer _Buffer;
  bool            _HasHardwareSound = false;
  bool            _Active           = false;
  std::string     _SoundId;
  float           _Gain             = 0.0f;
  float           _TargetGain       = 0.0f;
  float           _FadeRate         = 1.0f; // gain change per second
};

float ComputeDistanceAttenuation( const Vec3 & iListenerPos,
                                  const Vec3 & iSourcePos,
                                  float iMinDist,
                                  float iMaxDist ) noexcept
{
  const float minD = std::max(0.1f, iMinDist);
  const float maxD = std::max(minD + 0.1f, iMaxDist);
  const float d    = glm::length(iSourcePos - iListenerPos);
  if ( d <= minD )
    return 1.0f;
  if ( d >= maxD )
    return 0.0f;
  const float t = ( d - minD ) / ( maxD - minD );
  return std::clamp(1.0f - t, 0.0f, 1.0f);
}

bool IsBetterVictim( const AudioVoice & iCandidate, const AudioVoice & iCurrentWorst ) noexcept
{
  if ( static_cast<uint8_t>(iCandidate._Priority) != static_cast<uint8_t>(iCurrentWorst._Priority) )
    return static_cast<uint8_t>(iCandidate._Priority) < static_cast<uint8_t>(iCurrentWorst._Priority);
  if ( std::fabs(iCandidate._AttenuatedGain - iCurrentWorst._AttenuatedGain) > 1e-4f )
    return iCandidate._AttenuatedGain < iCurrentWorst._AttenuatedGain;
  return iCandidate._StartFrame < iCurrentWorst._StartFrame;
}

} // namespace

// ----------------------------------------------------------------------------
// AudioEngine::Impl
// ----------------------------------------------------------------------------
struct AudioEngine::Impl
{
  ma_engine      _Engine;
  ma_sound_group _SfxGroup;
  ma_sound_group _MusicGroup;
  bool           _Initialized = false;

  float _MasterVolume = 1.0f;
  float _SfxVolume    = 0.8f;
  float _MusicVolume  = 0.7f;
  bool  _Muted        = false;

  Vec3  _ListenerPos = Vec3(0.0f);

  std::unordered_map<std::string, SoundResource> _SoundBank;
  std::unordered_map<std::string, double>        _LastPlayTime;

  AudioVoice _Voices[MAX_VOICES];
  MusicDeck  _MusicDecks[2];
  int        _ActiveMusicDeck = 0;

  uint64_t _FrameCounter         = 0u;
  double   _SimTime              = 0.0;
  uint32_t _StolenVoicesTotal    = 0u;
  uint32_t _CooldownSkippedTotal = 0u;

  ~Impl()
  {
    Shutdown();
  }

  void ReleaseVoiceHardware( AudioVoice & ioVoice )
  {
    if ( ioVoice._HasHardwareSound )
    {
      ma_sound_stop(&ioVoice._Sound);
      ma_sound_uninit(&ioVoice._Sound);
      ma_audio_buffer_uninit(&ioVoice._Buffer);
      ioVoice._HasHardwareSound = false;
    }
    ioVoice._InUse = false;
    ioVoice._SoundId.clear();
    ioVoice._RemainingDuration = 0.0f;
  }

  void ReleaseDeckHardware( MusicDeck & ioDeck )
  {
    if ( ioDeck._HasHardwareSound )
    {
      ma_sound_stop(&ioDeck._Sound);
      ma_sound_uninit(&ioDeck._Sound);
      ma_audio_buffer_uninit(&ioDeck._Buffer);
      ioDeck._HasHardwareSound = false;
    }
    ioDeck._Active = false;
    ioDeck._SoundId.clear();
    ioDeck._Gain       = 0.0f;
    ioDeck._TargetGain = 0.0f;
  }

  void Shutdown()
  {
    for ( size_t i = 0; i < MAX_VOICES; ++i )
      ReleaseVoiceHardware(_Voices[i]);
    ReleaseDeckHardware(_MusicDecks[0]);
    ReleaseDeckHardware(_MusicDecks[1]);

    if ( _Initialized )
    {
      ma_sound_group_uninit(&_SfxGroup);
      ma_sound_group_uninit(&_MusicGroup);
      ma_engine_uninit(&_Engine);
      _Initialized = false;
    }

    _SoundBank.clear();
    _LastPlayTime.clear();
  }

  AudioVoice * AcquireVoice( AudioPriority iPriority, float iAttenuatedGain )
  {
    ++_FrameCounter;

    // 1. Reuse free or finished voice slot.
    for ( size_t i = 0; i < MAX_VOICES; ++i )
    {
      if ( !_Voices[i]._InUse )
        return &_Voices[i];

      if ( _Voices[i]._HasHardwareSound && ma_sound_at_end(&_Voices[i]._Sound) )
      {
        ReleaseVoiceHardware(_Voices[i]);
        return &_Voices[i];
      }
    }

    // 2. All voices busy: pick worst victim by (Priority, AttenuatedGain, Age).
    size_t worstIdx = 0u;
    for ( size_t i = 1; i < MAX_VOICES; ++i )
    {
      if ( IsBetterVictim(_Voices[i], _Voices[worstIdx]) )
        worstIdx = i;
    }

    AudioVoice & victim = _Voices[worstIdx];
    // Never steal a strictly higher-priority voice.
    if ( static_cast<uint8_t>(iPriority) < static_cast<uint8_t>(victim._Priority) )
      return nullptr;
    // Equal priority: only steal if incoming sound is at least as loud (or equal gain steals oldest).
    if ( ( static_cast<uint8_t>(iPriority) == static_cast<uint8_t>(victim._Priority) )
      && ( iAttenuatedGain + 1e-4f < victim._AttenuatedGain ) )
    {
      return nullptr;
    }

    ReleaseVoiceHardware(victim);
    ++_StolenVoicesTotal;
    return &victim;
  }

  bool CheckAndRecordCooldown( const std::string & iSoundId, float iCooldownSeconds )
  {
    if ( iCooldownSeconds <= 0.0f )
    {
      _LastPlayTime[iSoundId] = _SimTime;
      return true;
    }

    auto it = _LastPlayTime.find(iSoundId);
    if ( ( it != _LastPlayTime.end() ) && ( ( _SimTime - it->second ) < static_cast<double>(iCooldownSeconds) ) )
    {
      ++_CooldownSkippedTotal;
      return false;
    }

    _LastPlayTime[iSoundId] = _SimTime;
    return true;
  }

  void ApplyMasterVolume()
  {
    if ( !_Initialized )
      return;
    const float vol = _Muted ? 0.0f : _MasterVolume;
    ma_engine_set_volume(&_Engine, vol);
  }

  void ApplySfxVolume()
  {
    if ( !_Initialized )
      return;
    ma_sound_group_set_volume(&_SfxGroup, _SfxVolume);
  }

  void ApplyMusicVolume()
  {
    if ( !_Initialized )
      return;
    ma_sound_group_set_volume(&_MusicGroup, _MusicVolume);
  }

  bool PlayInternal( const std::string & iSoundId,
                     bool iSpatial3D,
                     const Vec3 & iWorldPos,
                     const AudioPlayOptions & iOptions )
  {
    auto it = _SoundBank.find(iSoundId);
    if ( it == _SoundBank.end() )
      return false;

    const SoundResource & res = it->second;
    if ( res._PcmFrames.empty() )
      return false;

    if ( !CheckAndRecordCooldown(iSoundId, iOptions._CooldownSeconds) )
      return false;

    const float distGain = iSpatial3D
      ? ComputeDistanceAttenuation(_ListenerPos, iWorldPos, iOptions._MinDistance, iOptions._MaxDistance)
      : 1.0f;
    const float clampedVol = std::clamp(iOptions._Volume, 0.0f, 2.0f);
    const float attenuatedGain = clampedVol * distGain;

    AudioVoice * voice = AcquireVoice(iOptions._Priority, attenuatedGain);
    if ( !voice )
      return false;

    const float pitch = std::clamp(iOptions._Pitch, 0.1f, 4.0f);
    voice->_InUse             = true;
    voice->_StartFrame        = _FrameCounter;
    voice->_Priority          = iOptions._Priority;
    voice->_AttenuatedGain    = attenuatedGain;
    voice->_Loop              = iOptions._Loop;
    voice->_RemainingDuration = std::max(0.01f, res.DurationSeconds() / pitch);
    voice->_SoundId           = iSoundId;
    voice->_HasHardwareSound  = false;

    if ( _Initialized )
    {
      ma_audio_buffer_config bufConfig = ma_audio_buffer_config_init(
        ma_format_f32,
        res._Channels,
        res._PcmFrames.size() / res._Channels,
        res._PcmFrames.data(),
        nullptr);

      if ( ma_audio_buffer_init(&bufConfig, &voice->_Buffer) == MA_SUCCESS )
      {
        ma_sound_group * targetGroup = ( res._Bus == AudioBus::Music ) ? &_MusicGroup : &_SfxGroup;
        if ( ma_sound_init_from_data_source(&_Engine, &voice->_Buffer, 0, targetGroup, &voice->_Sound) == MA_SUCCESS )
        {
          voice->_HasHardwareSound = true;
          ma_sound_set_looping(&voice->_Sound, iOptions._Loop ? MA_TRUE : MA_FALSE);
          ma_sound_set_volume(&voice->_Sound, clampedVol);
          ma_sound_set_pitch(&voice->_Sound, pitch);
          if ( iSpatial3D )
          {
            ma_sound_set_spatialization_enabled(&voice->_Sound, MA_TRUE);
            ma_sound_set_position(&voice->_Sound, iWorldPos.x, iWorldPos.y, iWorldPos.z);
            ma_sound_set_min_distance(&voice->_Sound, std::max(0.1f, iOptions._MinDistance));
            ma_sound_set_max_distance(&voice->_Sound, std::max(iOptions._MinDistance + 0.1f, iOptions._MaxDistance));
            ma_sound_set_attenuation_model(&voice->_Sound, ma_attenuation_model_inverse);
          }
          else
          {
            ma_sound_set_spatialization_enabled(&voice->_Sound, MA_FALSE);
          }
          ma_sound_start(&voice->_Sound);
        }
        else
        {
          ma_audio_buffer_uninit(&voice->_Buffer);
        }
      }
    }

    return true;
  }
};

// ----------------------------------------------------------------------------
// AudioEngine
// ----------------------------------------------------------------------------
AudioEngine::AudioEngine()
  : _Impl(std::make_unique<Impl>())
{
}

AudioEngine::~AudioEngine() = default;

bool AudioEngine::Initialize()
{
  if ( _Impl->_Initialized )
    return true;

  ma_engine_config engineConfig = ma_engine_config_init();
  engineConfig.listenerCount = 1;

  ma_result res = ma_engine_init(&engineConfig, &_Impl->_Engine);
  if ( res != MA_SUCCESS )
  {
    std::cerr << "[AudioEngine] Warning: Failed to initialize audio device (code " << res
              << "). Sound will run in silent fallback mode." << std::endl;
    _Impl->_Initialized = false;
    return false;
  }

  ma_sound_group_init(&_Impl->_Engine, 0, nullptr, &_Impl->_SfxGroup);
  ma_sound_group_init(&_Impl->_Engine, 0, nullptr, &_Impl->_MusicGroup);

  for ( size_t i = 0; i < MAX_VOICES; ++i )
  {
    _Impl->_Voices[i]._InUse            = false;
    _Impl->_Voices[i]._HasHardwareSound = false;
    _Impl->_Voices[i]._StartFrame       = 0u;
  }

  _Impl->_Initialized = true;
  _Impl->ApplyMasterVolume();
  _Impl->ApplySfxVolume();
  _Impl->ApplyMusicVolume();

  return true;
}

void AudioEngine::Shutdown()
{
  if ( _Impl )
    _Impl->Shutdown();
}

bool AudioEngine::IsInitialized() const
{
  return _Impl && _Impl->_Initialized;
}

void AudioEngine::SetMasterVolume( float iVolume )
{
  if ( !_Impl )
    return;
  _Impl->_MasterVolume = std::clamp(iVolume, 0.0f, 1.0f);
  _Impl->ApplyMasterVolume();
}

float AudioEngine::GetMasterVolume() const
{
  return _Impl ? _Impl->_MasterVolume : 1.0f;
}

void AudioEngine::SetSfxVolume( float iVolume )
{
  if ( !_Impl )
    return;
  _Impl->_SfxVolume = std::clamp(iVolume, 0.0f, 1.0f);
  _Impl->ApplySfxVolume();
}

float AudioEngine::GetSfxVolume() const
{
  return _Impl ? _Impl->_SfxVolume : 0.8f;
}

void AudioEngine::SetMusicVolume( float iVolume )
{
  if ( !_Impl )
    return;
  _Impl->_MusicVolume = std::clamp(iVolume, 0.0f, 1.0f);
  _Impl->ApplyMusicVolume();
}

float AudioEngine::GetMusicVolume() const
{
  return _Impl ? _Impl->_MusicVolume : 0.7f;
}

void AudioEngine::SetMuted( bool iMuted )
{
  if ( !_Impl )
    return;
  _Impl->_Muted = iMuted;
  _Impl->ApplyMasterVolume();
}

bool AudioEngine::IsMuted() const
{
  return _Impl ? _Impl->_Muted : false;
}

bool AudioEngine::RegisterSoundFile( const std::string & iSoundId,
                                     const std::string & iFilePath,
                                     AudioBus iBus )
{
  if ( !_Impl )
    return false;

  ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 2, 44100);
  ma_uint64 totalFrameCount = 0;
  void * pFrames = nullptr;

  ma_result res = MA_ERROR;
  std::vector<uint8_t> vfsBytes;
  if ( RTRT::Assets::Vfs::Get().ReadBytes(iFilePath, vfsBytes) && !vfsBytes.empty() )
    res = ma_decode_memory(vfsBytes.data(), vfsBytes.size(), &decoderConfig, &totalFrameCount, &pFrames);
  else
    res = ma_decode_file(iFilePath.c_str(), &decoderConfig, &totalFrameCount, &pFrames);

  if ( ( res != MA_SUCCESS ) || !pFrames || ( totalFrameCount == 0 ) )
    return false;

  SoundResource resource;
  resource._Channels   = 2;
  resource._SampleRate = 44100;
  resource._Bus        = iBus;
  const float * floatData = static_cast<const float *>(pFrames);
  resource._PcmFrames.assign(floatData, floatData + ( totalFrameCount * 2 ));

  ma_free(pFrames, nullptr);

  _Impl->_SoundBank[iSoundId] = std::move(resource);
  return true;
}

namespace
{
float EvaluateOscillator( WaveformType iType, float iPhase, float iDutyCycle )
{
  float p = std::fmod(iPhase, 2.0f * PI_F);
  if ( p < 0.0f )
    p += 2.0f * PI_F;

  switch ( iType )
  {
  case WaveformType::Sine:
    return std::sin(p);

  case WaveformType::Square:
    return ( p < ( 2.0f * PI_F * std::clamp(iDutyCycle, 0.05f, 0.95f) ) ) ? 1.0f : -1.0f;

  case WaveformType::Triangle:
  {
    const float norm = p / ( 2.0f * PI_F );
    return 2.0f * std::fabs(2.0f * ( norm - std::floor(norm + 0.5f) )) - 1.0f;
  }

  case WaveformType::Sawtooth:
  {
    const float norm = p / ( 2.0f * PI_F );
    return 2.0f * ( norm - std::floor(norm + 0.5f) );
  }

  case WaveformType::Noise:
  default:
    return ( ( static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) ) * 2.0f ) - 1.0f;
  }
}
} // namespace

bool AudioEngine::RegisterProceduralSound( const std::string & iSoundId,
                                           const ProceduralSoundDesc & iDesc,
                                           AudioBus iBus )
{
  if ( !_Impl )
    return false;

  const uint32_t sampleRate = 44100;
  const float duration = std::max(0.01f, iDesc._Duration);
  const size_t totalFrames = static_cast<size_t>(duration * sampleRate);

  SoundResource resource;
  resource._Channels   = 1;
  resource._SampleRate = sampleRate;
  resource._Bus        = iBus;
  resource._PcmFrames.resize(totalFrames);

  float aTime = std::max(0.001f, iDesc._AttackTime);
  float dTime = std::max(0.001f, iDesc._DecayTime);
  float rTime = std::max(0.001f, iDesc._ReleaseTime);
  const float sLevel = std::clamp(iDesc._SustainLevel, 0.0f, 1.0f);

  const float totalEnv = aTime + dTime + rTime;
  if ( totalEnv > duration )
  {
    const float scale = ( duration * 0.95f ) / totalEnv;
    aTime *= scale;
    dTime *= scale;
    rTime *= scale;
  }
  const float sTime = std::max(0.0f, duration - aTime - dTime - rTime);

  float phase = 0.0f;
  float phaseHarm2 = 0.0f;
  float phaseHarm3 = 0.0f;

  for ( size_t i = 0; i < totalFrames; ++i )
  {
    const float t = static_cast<float>(i) / static_cast<float>(sampleRate);

    float env = 0.0f;
    if ( t < aTime )
      env = t / aTime;
    else if ( t < ( aTime + dTime ) )
      env = 1.0f - ( 1.0f - sLevel ) * ( ( t - aTime ) / dTime );
    else if ( t < ( aTime + dTime + sTime ) )
      env = sLevel;
    else
      env = sLevel * std::max(0.0f, 1.0f - ( ( t - ( aTime + dTime + sTime ) ) / rTime ));

    const float progress = static_cast<float>(i) / static_cast<float>(totalFrames);
    const float curve = std::pow(progress, std::max(0.01f, iDesc._FrequencyExp));
    const float baseFreq = iDesc._StartFrequency + ( iDesc._EndFrequency - iDesc._StartFrequency ) * curve;

    float semitones = 0.0f;
    if ( iDesc._ArpSpeed > 0.001f )
    {
      const int step = static_cast<int>(t / iDesc._ArpSpeed) % 4;
      if ( step == 1 )      semitones = iDesc._ArpInterval2;
      else if ( step == 2 ) semitones = iDesc._ArpInterval3;
      else if ( step == 3 ) semitones = iDesc._ArpInterval4;
    }

    const float activeFreq = baseFreq * std::pow(2.0f, semitones / 12.0f);
    const float dtPhase = ( 2.0f * PI_F * activeFreq ) / static_cast<float>(sampleRate);
    phase += dtPhase;
    phaseHarm2 += dtPhase * 2.0f;
    phaseHarm3 += dtPhase * 3.0f;

    float wave = EvaluateOscillator(iDesc._Waveform, phase, iDesc._DutyCycle);
    if ( iDesc._Harmonic2Weight > 0.0f )
      wave += iDesc._Harmonic2Weight * EvaluateOscillator(iDesc._Waveform, phaseHarm2, iDesc._DutyCycle);
    if ( iDesc._Harmonic3Weight > 0.0f )
      wave += iDesc._Harmonic3Weight * EvaluateOscillator(iDesc._Waveform, phaseHarm3, iDesc._DutyCycle);

    if ( ( iDesc._ArpSpeed <= 0.001f ) && ( ( iDesc._ArpInterval2 != 0.0f ) || ( iDesc._ArpInterval3 != 0.0f ) ) )
    {
      float count = 1.0f;
      if ( iDesc._ArpInterval2 != 0.0f )
      {
        const float f2 = baseFreq * std::pow(2.0f, iDesc._ArpInterval2 / 12.0f);
        wave += EvaluateOscillator(iDesc._Waveform, ( 2.0f * PI_F * f2 * t ), iDesc._DutyCycle);
        count += 1.0f;
      }
      if ( iDesc._ArpInterval3 != 0.0f )
      {
        const float f3 = baseFreq * std::pow(2.0f, iDesc._ArpInterval3 / 12.0f);
        wave += EvaluateOscillator(iDesc._Waveform, ( 2.0f * PI_F * f3 * t ), iDesc._DutyCycle);
        count += 1.0f;
      }
      wave /= count;
    }

    if ( iDesc._NoiseMix > 0.0f )
    {
      const float noise = ( ( static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) ) * 2.0f ) - 1.0f;
      wave = ( wave * ( 1.0f - iDesc._NoiseMix ) ) + ( noise * iDesc._NoiseMix );
    }

    resource._PcmFrames[i] = std::clamp(wave * env * iDesc._Volume, -1.0f, 1.0f);
  }

  _Impl->_SoundBank[iSoundId] = std::move(resource);
  return true;
}

bool AudioEngine::HasSound( const std::string & iSoundId ) const
{
  if ( !_Impl )
    return false;
  return _Impl->_SoundBank.find(iSoundId) != _Impl->_SoundBank.end();
}

void AudioEngine::PlaySound2D( const std::string & iSoundId,
                               float iVolume,
                               float iPitch )
{
  AudioPlayOptions opts;
  opts._Volume = iVolume;
  opts._Pitch  = iPitch;
  PlaySound2DEx(iSoundId, opts);
}

bool AudioEngine::PlaySound2DEx( const std::string & iSoundId,
                                 const AudioPlayOptions & iOptions )
{
  if ( !_Impl )
    return false;
  return _Impl->PlayInternal(iSoundId, false, Vec3(0.0f), iOptions);
}

void AudioEngine::UpdateListener( const Vec3 & iPosition,
                                  const Vec3 & iForward,
                                  const Vec3 & iUp,
                                  const Vec3 & iVelocity )
{
  if ( !_Impl )
    return;

  _Impl->_ListenerPos = iPosition;

  if ( !_Impl->_Initialized )
    return;

  ma_engine_listener_set_position(&_Impl->_Engine, 0, iPosition.x, iPosition.y, iPosition.z);
  ma_engine_listener_set_direction(&_Impl->_Engine, 0, iForward.x, iForward.y, iForward.z);
  ma_engine_listener_set_world_up(&_Impl->_Engine, 0, iUp.x, iUp.y, iUp.z);
  ma_engine_listener_set_velocity(&_Impl->_Engine, 0, iVelocity.x, iVelocity.y, iVelocity.z);
}

void AudioEngine::PlaySound3D( const std::string & iSoundId,
                               const Vec3 & iWorldPos,
                               float iVolume,
                               float iPitch,
                               float iMinDistance,
                               float iMaxDistance )
{
  AudioPlayOptions opts;
  opts._Volume      = iVolume;
  opts._Pitch       = iPitch;
  opts._MinDistance = iMinDistance;
  opts._MaxDistance = iMaxDistance;
  PlaySound3DEx(iSoundId, iWorldPos, opts);
}

bool AudioEngine::PlaySound3DEx( const std::string & iSoundId,
                                 const Vec3 & iWorldPos,
                                 const AudioPlayOptions & iOptions )
{
  if ( !_Impl )
    return false;
  return _Impl->PlayInternal(iSoundId, true, iWorldPos, iOptions);
}

// ----------------------------------------------------------------------------
// Dual-Deck Music Crossfader
// ----------------------------------------------------------------------------
bool AudioEngine::PlayMusic( const std::string & iSoundId,
                             float iFadeSeconds,
                             bool iLoop )
{
  if ( !_Impl )
    return false;

  auto it = _Impl->_SoundBank.find(iSoundId);
  if ( it == _Impl->_SoundBank.end() )
    return false;

  const SoundResource & res = it->second;
  if ( res._PcmFrames.empty() )
    return false;

  const float fade = std::max(0.0f, iFadeSeconds);
  const float fadeRate = ( fade > 1e-4f ) ? ( 1.0f / fade ) : 1e6f;

  // Fade out current active deck.
  MusicDeck & outgoing = _Impl->_MusicDecks[_Impl->_ActiveMusicDeck];
  if ( outgoing._Active && ( outgoing._SoundId == iSoundId ) && ( outgoing._TargetGain > 0.0f ) )
    return true;
  if ( outgoing._Active )
  {
    outgoing._TargetGain = 0.0f;
    outgoing._FadeRate   = fadeRate;
    if ( fade <= 1e-4f )
      _Impl->ReleaseDeckHardware(outgoing);
  }

  // Switch to the other deck for incoming track (first track always starts on Deck A = 0).
  const int nextDeckIdx = ( !_Impl->_MusicDecks[0]._Active && !_Impl->_MusicDecks[1]._Active )
    ? 0
    : ( 1 - _Impl->_ActiveMusicDeck );
  _Impl->_ActiveMusicDeck = nextDeckIdx;
  MusicDeck & incoming = _Impl->_MusicDecks[nextDeckIdx];
  _Impl->ReleaseDeckHardware(incoming);

  incoming._Active     = true;
  incoming._SoundId    = iSoundId;
  incoming._Gain       = ( fade > 1e-4f ) ? 0.0f : 1.0f;
  incoming._TargetGain = 1.0f;
  incoming._FadeRate   = fadeRate;

  if ( _Impl->_Initialized )
  {
    ma_audio_buffer_config bufConfig = ma_audio_buffer_config_init(
      ma_format_f32,
      res._Channels,
      res._PcmFrames.size() / res._Channels,
      res._PcmFrames.data(),
      nullptr);

    if ( ma_audio_buffer_init(&bufConfig, &incoming._Buffer) == MA_SUCCESS )
    {
      if ( ma_sound_init_from_data_source(&_Impl->_Engine, &incoming._Buffer, 0, &_Impl->_MusicGroup, &incoming._Sound) == MA_SUCCESS )
      {
        incoming._HasHardwareSound = true;
        ma_sound_set_spatialization_enabled(&incoming._Sound, MA_FALSE);
        ma_sound_set_looping(&incoming._Sound, iLoop ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&incoming._Sound, incoming._Gain);
        ma_sound_start(&incoming._Sound);
      }
      else
      {
        ma_audio_buffer_uninit(&incoming._Buffer);
      }
    }
  }

  return true;
}

void AudioEngine::StopMusic( float iFadeSeconds )
{
  if ( !_Impl )
    return;

  const float fade = std::max(0.0f, iFadeSeconds);
  const float fadeRate = ( fade > 1e-4f ) ? ( 1.0f / fade ) : 1e6f;

  for ( int i = 0; i < 2; ++i )
  {
    MusicDeck & deck = _Impl->_MusicDecks[i];
    if ( !deck._Active )
      continue;
    deck._TargetGain = 0.0f;
    deck._FadeRate   = fadeRate;
    if ( fade <= 1e-4f )
      _Impl->ReleaseDeckHardware(deck);
  }
}

void AudioEngine::UpdateMusic( float iDeltaTime )
{
  if ( !_Impl || ( iDeltaTime <= 0.0f ) )
    return;

  for ( int i = 0; i < 2; ++i )
  {
    MusicDeck & deck = _Impl->_MusicDecks[i];
    if ( !deck._Active )
      continue;

    const float diff = deck._TargetGain - deck._Gain;
    const float maxStep = deck._FadeRate * iDeltaTime;
    if ( std::fabs(diff) <= maxStep )
      deck._Gain = deck._TargetGain;
    else
      deck._Gain += ( diff > 0.0f ? maxStep : -maxStep );

    deck._Gain = std::clamp(deck._Gain, 0.0f, 1.0f);

    if ( deck._HasHardwareSound )
      ma_sound_set_volume(&deck._Sound, deck._Gain);

    if ( ( deck._TargetGain <= 0.0f ) && ( deck._Gain <= 1e-4f ) )
      _Impl->ReleaseDeckHardware(deck);
  }
}

void AudioEngine::Update( float iDeltaTime )
{
  if ( !_Impl )
    return;

  const float dt = std::max(0.0f, iDeltaTime);
  _Impl->_SimTime += static_cast<double>(dt);

  for ( size_t i = 0; i < MAX_VOICES; ++i )
  {
    AudioVoice & v = _Impl->_Voices[i];
    if ( !v._InUse )
      continue;

    if ( v._HasHardwareSound && ma_sound_at_end(&v._Sound) )
    {
      _Impl->ReleaseVoiceHardware(v);
      continue;
    }

    if ( !v._Loop )
    {
      v._RemainingDuration -= dt;
      if ( v._RemainingDuration <= 0.0f )
        _Impl->ReleaseVoiceHardware(v);
    }
  }

  UpdateMusic(dt);
}

AudioStats AudioEngine::GetStats() const
{
  AudioStats stats;
  stats._MaxVoices = kMaxVoices;
  if ( !_Impl )
    return stats;

  uint32_t active = 0u;
  for ( size_t i = 0; i < MAX_VOICES; ++i )
  {
    if ( _Impl->_Voices[i]._InUse )
      ++active;
  }

  stats._ActiveVoices         = active;
  stats._StolenVoicesTotal    = _Impl->_StolenVoicesTotal;
  stats._CooldownSkippedTotal = _Impl->_CooldownSkippedTotal;
  stats._MusicDeckAGain       = _Impl->_MusicDecks[0]._Gain;
  stats._MusicDeckBGain       = _Impl->_MusicDecks[1]._Gain;

  const MusicDeck & activeDeck = _Impl->_MusicDecks[_Impl->_ActiveMusicDeck];
  if ( activeDeck._Active )
    stats._ActiveMusicId = activeDeck._SoundId;

  return stats;
}

float AudioEngine::GetSoundDuration( const std::string & iSoundId ) const
{
  if ( !_Impl )
    return 0.0f;
  auto it = _Impl->_SoundBank.find(iSoundId);
  if ( it == _Impl->_SoundBank.end() )
    return 0.0f;
  return it->second.DurationSeconds();
}

bool AudioEngine::IsSoundPlaying( const std::string & iSoundId ) const
{
  if ( !_Impl )
    return false;
  for ( size_t i = 0; i < MAX_VOICES; ++i )
  {
    const AudioVoice & v = _Impl->_Voices[i];
    if ( !v._InUse || ( v._SoundId != iSoundId ) )
      continue;
    if ( v._HasHardwareSound && ma_sound_at_end(&v._Sound) )
      continue;
    return true;
  }
  return false;
}

void AudioEngine::StopSound( const std::string & iSoundId )
{
  if ( !_Impl )
    return;
  for ( size_t i = 0; i < MAX_VOICES; ++i )
  {
    AudioVoice & v = _Impl->_Voices[i];
    if ( v._InUse && ( v._SoundId == iSoundId ) )
      _Impl->ReleaseVoiceHardware(v);
  }
}

void AudioEngine::StopAllSounds()
{
  if ( !_Impl )
    return;

  for ( size_t i = 0; i < MAX_VOICES; ++i )
    _Impl->ReleaseVoiceHardware(_Impl->_Voices[i]);
}

} // namespace RTRT
