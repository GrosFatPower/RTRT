#ifndef _RTRT_Framework_AudioSourceComponent_
#define _RTRT_Framework_AudioSourceComponent_

#include <RTRT/World/EntityWorld.h>

#include "AudioEngine.h"

#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// AudioSourceComponent
// Declarative ECS component bound to an AudioEngine sound ID for spatial or
// non-spatial playback, persisted automatically via EntityWorld custom pools.
// ----------------------------------------------------------------------------
struct AudioSourceComponent
{
  std::string   _SoundId;
  float         _Volume          = 1.0f;
  float         _Pitch           = 1.0f;
  float         _MinDistance     = 1.5f;
  float         _MaxDistance     = 40.0f;
  AudioPriority _Priority        = AudioPriority::Normal;
  float         _CooldownSeconds = 0.05f;
  bool          _Spatial3D       = true;
  bool          _Loop            = false;
  bool          _PlayOnStart     = false;
  bool          _Playing         = false;
  bool          _HasTriggered    = false;
};

void RegisterAudioSourceComponentPool( World::EntityWorld & ioWorld );

void SyncWorldAudioSources( World::EntityWorld & ioWorld,
                            AudioEngine & ioAudio,
                            float iDeltaTime );

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_AudioSourceComponent_ */
