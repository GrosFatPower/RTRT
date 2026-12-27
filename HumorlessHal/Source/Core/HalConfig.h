#ifndef _Hal_Config_
#define _Hal_Config_

#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalMovementConfig
// Arcade locomotion tuning matching GDD v1.0 Section 5.1.
// ----------------------------------------------------------------------------
struct HalMovementConfig
{
  float _MaxGroundSpeed             = 10.5f;
  float _CrouchSpeed                = 5.5f;
  float _WalkModifierSpeed          = 5.0f;
  float _GroundAccel                = 85.0f;
  float _GroundDecel                = 75.0f;
  float _AirControl                 = 0.65f;
  float _JumpSpeed                  = 7.8f;
  float _Gravity                    = 22.0f;
  float _JumpBufferSec              = 0.12f;
  float _CoyoteTimeSec              = 0.10f;
  float _StandingHeight             = 1.80f;
  float _StandingEyeHeight          = 1.62f;
  float _CrouchHeight               = 1.05f;
  float _CrouchEyeHeight            = 0.90f;
  float _CapsuleRadius              = 0.35f;
  float _StepUpHeight               = 0.45f;
  float _StepDownHeight             = 0.45f;
  float _MaxSlopeDeg                = 46.0f;
  float _RocketJumpImpulse          = 14.5f;
  float _RocketJumpPlayerMultiplier = 1.35f;
  float _DefaultFovDeg              = 95.0f;
  float _MouseSensitivity           = 0.12f;

  static bool LoadFromJsonFile( const std::string & iPath, HalMovementConfig & ioConfig );
  static bool SaveToJsonFile( const std::string & iPath, const HalMovementConfig & iConfig );
};

} // namespace Hal

#endif /* _Hal_Config_ */
