#include <RTRT/Framework/Audio/AudioSourceComponent.h>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// RegisterAudioSourceComponentPool
// ----------------------------------------------------------------------------
void RegisterAudioSourceComponentPool( World::EntityWorld & ioWorld )
{
  World::ComponentHooks<AudioSourceComponent> hooks;
  hooks._Serialize = []( const AudioSourceComponent & iComp, World::JsonArchiveWriter & ioW )
  {
    ioW.WriteString("soundId", iComp._SoundId);
    ioW.WriteFloat("volume", iComp._Volume);
    ioW.WriteFloat("pitch", iComp._Pitch);
    ioW.WriteFloat("minDistance", iComp._MinDistance);
    ioW.WriteFloat("maxDistance", iComp._MaxDistance);
    ioW.WriteInt("priority", static_cast<int>(iComp._Priority));
    ioW.WriteFloat("cooldownSeconds", iComp._CooldownSeconds);
    ioW.WriteBool("spatial3D", iComp._Spatial3D);
    ioW.WriteBool("loop", iComp._Loop);
    ioW.WriteBool("playOnStart", iComp._PlayOnStart);
  };
  hooks._Deserialize = []( AudioSourceComponent & oComp, const World::JsonArchiveReader & iR )
  {
    oComp._SoundId         = iR.ReadString("soundId", oComp._SoundId);
    oComp._Volume          = iR.ReadFloat("volume", oComp._Volume);
    oComp._Pitch           = iR.ReadFloat("pitch", oComp._Pitch);
    oComp._MinDistance     = iR.ReadFloat("minDistance", oComp._MinDistance);
    oComp._MaxDistance     = iR.ReadFloat("maxDistance", oComp._MaxDistance);
    oComp._Priority        = static_cast<AudioPriority>(iR.ReadInt("priority", static_cast<int>(oComp._Priority)));
    oComp._CooldownSeconds = iR.ReadFloat("cooldownSeconds", oComp._CooldownSeconds);
    oComp._Spatial3D       = iR.ReadBool("spatial3D", oComp._Spatial3D);
    oComp._Loop            = iR.ReadBool("loop", oComp._Loop);
    oComp._PlayOnStart     = iR.ReadBool("playOnStart", oComp._PlayOnStart);
    oComp._Playing         = false;
    oComp._HasTriggered    = false;
  };
  ioWorld.RegisterComponentPool<AudioSourceComponent>("audioSource", std::move(hooks));
}

// ----------------------------------------------------------------------------
// SyncWorldAudioSources
// ----------------------------------------------------------------------------
void SyncWorldAudioSources( World::EntityWorld & ioWorld,
                            AudioEngine & ioAudio,
                            float iDeltaTime )
{
  ioAudio.Update(iDeltaTime);

  auto * pool = ioWorld.TryGetPool<AudioSourceComponent>();
  if ( !pool || pool->Empty() )
    return;

  const auto & handles = pool->Handles();
  auto & data          = pool->Data();

  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    AudioSourceComponent & src = data[i];
    if ( src._SoundId.empty() )
      continue;

    const bool shouldTrigger = ( src._PlayOnStart && !src._HasTriggered ) || src._Playing;
    if ( !shouldTrigger )
      continue;

    if ( src._HasTriggered && !src._Loop && !src._Playing )
      continue;

    if ( src._HasTriggered && src._Loop && src._Playing )
      continue;

    AudioPlayOptions opts;
    opts._Volume          = src._Volume;
    opts._Pitch           = src._Pitch;
    opts._Priority        = src._Priority;
    opts._CooldownSeconds = src._CooldownSeconds;
    opts._MinDistance     = src._MinDistance;
    opts._MaxDistance     = src._MaxDistance;
    opts._Loop            = src._Loop;

    bool started = false;
    if ( src._Spatial3D )
    {
      const World::TransformComponent * tr = ioWorld.GetTransform(handles[i]);
      const Vec3 worldPos = tr ? Vec3(tr->_WorldMatrix[3]) : Vec3(0.0f);
      started = ioAudio.PlaySound3DEx(src._SoundId, worldPos, opts);
    }
    else
    {
      started = ioAudio.PlaySound2DEx(src._SoundId, opts);
    }

    if ( started )
    {
      src._HasTriggered = true;
      src._Playing      = src._Loop;
    }
  }
}

} // namespace RTRT::Framework
