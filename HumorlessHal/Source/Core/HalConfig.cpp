#include "Core/HalConfig.h"

#include <RTRT/Assets/Vfs.h>

#include <nlohmann/json.hpp>

#include <fstream>
#include <iostream>

namespace Hal
{

namespace
{

using Json = nlohmann::json;

void ReadFloat( const Json & iObj, const char * iKey, float & ioVal )
{
  auto it = iObj.find(iKey);
  if ( ( it != iObj.end() ) && it->is_number() )
    ioVal = it->get<float>();
}

} // namespace

// ----------------------------------------------------------------------------
// LoadFromJsonFile
// ----------------------------------------------------------------------------
bool HalMovementConfig::LoadFromJsonFile( const std::string & iPath, HalMovementConfig & ioConfig )
{
  std::string text;
  if ( !RTRT::Assets::Vfs::Get().ReadText(iPath, text) )
  {
    std::ifstream file(iPath);
    if ( !file.is_open() )
      return false;
    text.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  }

  Json root;
  try
  {
    root = Json::parse(text);
  }
  catch ( const std::exception & e )
  {
    std::cerr << "HalMovementConfig: JSON parse error in " << iPath << ": " << e.what() << std::endl;
    return false;
  }

  const Json & mov = root.contains("movement") && root["movement"].is_object()
    ? root["movement"]
    : root;

  ReadFloat(mov, "maxGroundSpeed",             ioConfig._MaxGroundSpeed);
  ReadFloat(mov, "crouchSpeed",                ioConfig._CrouchSpeed);
  ReadFloat(mov, "walkModifierSpeed",          ioConfig._WalkModifierSpeed);
  ReadFloat(mov, "groundAccel",                ioConfig._GroundAccel);
  ReadFloat(mov, "groundDecel",                ioConfig._GroundDecel);
  ReadFloat(mov, "airControl",                 ioConfig._AirControl);
  ReadFloat(mov, "jumpSpeed",                  ioConfig._JumpSpeed);
  ReadFloat(mov, "gravity",                    ioConfig._Gravity);
  ReadFloat(mov, "jumpBufferSec",              ioConfig._JumpBufferSec);
  ReadFloat(mov, "coyoteTimeSec",              ioConfig._CoyoteTimeSec);
  ReadFloat(mov, "standingHeight",             ioConfig._StandingHeight);
  ReadFloat(mov, "standingEyeHeight",          ioConfig._StandingEyeHeight);
  ReadFloat(mov, "crouchHeight",               ioConfig._CrouchHeight);
  ReadFloat(mov, "crouchEyeHeight",            ioConfig._CrouchEyeHeight);
  ReadFloat(mov, "capsuleRadius",              ioConfig._CapsuleRadius);
  ReadFloat(mov, "stepUpHeight",               ioConfig._StepUpHeight);
  ReadFloat(mov, "stepDownHeight",             ioConfig._StepDownHeight);
  ReadFloat(mov, "maxSlopeDeg",                ioConfig._MaxSlopeDeg);
  ReadFloat(mov, "rocketJumpImpulse",          ioConfig._RocketJumpImpulse);
  ReadFloat(mov, "rocketJumpPlayerMultiplier", ioConfig._RocketJumpPlayerMultiplier);
  ReadFloat(mov, "defaultFovDeg",              ioConfig._DefaultFovDeg);
  ReadFloat(mov, "mouseSensitivity",           ioConfig._MouseSensitivity);

  return true;
}

// ----------------------------------------------------------------------------
// SaveToJsonFile
// ----------------------------------------------------------------------------
bool HalMovementConfig::SaveToJsonFile( const std::string & iPath, const HalMovementConfig & iConfig )
{
  Json mov;
  mov["maxGroundSpeed"]             = iConfig._MaxGroundSpeed;
  mov["crouchSpeed"]                = iConfig._CrouchSpeed;
  mov["walkModifierSpeed"]          = iConfig._WalkModifierSpeed;
  mov["groundAccel"]                = iConfig._GroundAccel;
  mov["groundDecel"]                = iConfig._GroundDecel;
  mov["airControl"]                 = iConfig._AirControl;
  mov["jumpSpeed"]                  = iConfig._JumpSpeed;
  mov["gravity"]                    = iConfig._Gravity;
  mov["jumpBufferSec"]              = iConfig._JumpBufferSec;
  mov["coyoteTimeSec"]              = iConfig._CoyoteTimeSec;
  mov["standingHeight"]             = iConfig._StandingHeight;
  mov["standingEyeHeight"]          = iConfig._StandingEyeHeight;
  mov["crouchHeight"]               = iConfig._CrouchHeight;
  mov["crouchEyeHeight"]            = iConfig._CrouchEyeHeight;
  mov["capsuleRadius"]              = iConfig._CapsuleRadius;
  mov["stepUpHeight"]               = iConfig._StepUpHeight;
  mov["stepDownHeight"]             = iConfig._StepDownHeight;
  mov["maxSlopeDeg"]                = iConfig._MaxSlopeDeg;
  mov["rocketJumpImpulse"]          = iConfig._RocketJumpImpulse;
  mov["rocketJumpPlayerMultiplier"] = iConfig._RocketJumpPlayerMultiplier;
  mov["defaultFovDeg"]              = iConfig._DefaultFovDeg;
  mov["mouseSensitivity"]           = iConfig._MouseSensitivity;

  Json root;
  root["movement"] = std::move(mov);

  std::ofstream file(iPath);
  if ( !file.is_open() )
    return false;
  file << root.dump(2) << std::endl;
  return file.good();
}

} // namespace Hal
