#ifndef _RTRT_Framework_ParticleEditorPanel_
#define _RTRT_Framework_ParticleEditorPanel_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Render/ParticleSystem.h>

#include "MathUtil.h"

#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// ParticleEditorPanel
// Live .vfx.json authoring panel for billboard & 3D mesh particle presets.
// ----------------------------------------------------------------------------
class ParticleEditorPanel
{
public:
  ParticleEditorPanel() = default;
  ~ParticleEditorPanel() = default;

  bool Draw( bool & ioOpen,
             Render::ParticleSystem * ioParticles,
             const Assets::Registry * iRegistry = nullptr,
             float iDeltaTime = 0.016f );

  const Render::ParticlePresetDesc & GetPreset() const noexcept { return _Preset; }
  void SetPreset( const Render::ParticlePresetDesc & iPreset ) { _Preset = iPreset; }
  void SetBurstOrigin( const Vec3 & iOrigin ) noexcept { _BurstOrigin = iOrigin; }

private:
  Render::ParticlePresetDesc _Preset;
  std::string                _PresetFilePath = "Assets/Vfx/custom_burst.vfx.json";
  std::string                _StatusMessage;
  Vec3                       _BurstOrigin       = Vec3(0.0f, 1.0f, 0.0f);
  bool                       _AutoRepeatBurst   = false;
  float                      _RepeatIntervalSec = 1.5f;
  float                      _RepeatTimer       = 0.0f;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_ParticleEditorPanel_ */
