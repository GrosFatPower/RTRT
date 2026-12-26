#include <RTRT/Framework/Input/InputActionMap.h>

#include "GamepadInput.h"

#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace RTRT::Framework
{

namespace
{

using Json = nlohmann::json;

const char * DeviceTypeToString( InputDeviceType iType ) noexcept
{
  switch ( iType )
  {
  case InputDeviceType::Keyboard:      return "keyboard";
  case InputDeviceType::MouseButton:   return "mouseButton";
  case InputDeviceType::MouseWheel:    return "mouseWheel";
  case InputDeviceType::GamepadButton: return "gamepadButton";
  case InputDeviceType::GamepadAxis:   return "gamepadAxis";
  default:                             return "keyboard";
  }
}

InputDeviceType StringToDeviceType( const std::string & iStr ) noexcept
{
  if ( iStr == "mouseButton" )   return InputDeviceType::MouseButton;
  if ( iStr == "mouseWheel" )    return InputDeviceType::MouseWheel;
  if ( iStr == "gamepadButton" ) return InputDeviceType::GamepadButton;
  if ( iStr == "gamepadAxis" )   return InputDeviceType::GamepadAxis;
  return InputDeviceType::Keyboard;
}

} // namespace

// ----------------------------------------------------------------------------
// Binding Management
// ----------------------------------------------------------------------------
void InputActionMap::BindAction( const std::string & iAction, const InputBinding & iBinding )
{
  _ActionBindings[iAction].push_back(iBinding);
  _ActionStates.try_emplace(iAction, ActionState{});
}

void InputActionMap::ClearActionBindings( const std::string & iAction )
{
  _ActionBindings.erase(iAction);
  _ActionStates.erase(iAction);
}

void InputActionMap::BindAxis( const std::string & iAxis, const AxisBinding & iBinding )
{
  _AxisBindings[iAxis].push_back(iBinding);
}

void InputActionMap::ClearAxisBindings( const std::string & iAxis )
{
  _AxisBindings.erase(iAxis);
}

void InputActionMap::ClearAll()
{
  _ActionBindings.clear();
  _AxisBindings.clear();
  _ActionStates.clear();
  _KeyStates.clear();
  _MouseButtonStates.clear();
  _GamepadButtonStates.clear();
  _GamepadAxisStates.clear();
  _MouseDelta = Vec2(0.0f);
  _MouseWheel = Vec2(0.0f);
}

void InputActionMap::SetBufferDuration( float iSeconds ) noexcept
{
  _BufferDuration = std::max(0.0f, iSeconds);
}

// ----------------------------------------------------------------------------
// Frame State & Feed API
// ----------------------------------------------------------------------------
void InputActionMap::BeginFrame( float iDeltaTime )
{
  _LastDeltaTime = std::max(0.0f, iDeltaTime);
  _MouseDelta    = Vec2(0.0f);
  _MouseWheel    = Vec2(0.0f);

  for ( auto & kv : _ActionStates )
  {
    kv.second._PrevDown = kv.second._Down;
    if ( kv.second._BufferTimer > 0.0f )
      kv.second._BufferTimer = std::max(0.0f, kv.second._BufferTimer - _LastDeltaTime);
  }
}

void InputActionMap::FeedKeyState( int iKey, bool iDown )
{
  _KeyStates[iKey] = iDown;
  UpdateActionTransitions(0.0f);
}

void InputActionMap::FeedMouseButtonState( int iButton, bool iDown )
{
  _MouseButtonStates[iButton] = iDown;
  UpdateActionTransitions(0.0f);
}

void InputActionMap::FeedMouseDelta( float iDx, float iDy )
{
  _MouseDelta.x += iDx;
  _MouseDelta.y += iDy;
}

void InputActionMap::FeedMouseWheel( float iScrollX, float iScrollY )
{
  _MouseWheel.x += iScrollX;
  _MouseWheel.y += iScrollY;
  UpdateActionTransitions(0.0f);
}

void InputActionMap::FeedGamepadButton( int iButton, bool iDown )
{
  _GamepadButtonStates[iButton] = iDown;
  UpdateActionTransitions(0.0f);
}

void InputActionMap::FeedGamepadAxis( int iAxis, float iValue )
{
  _GamepadAxisStates[iAxis] = std::clamp(iValue, -1.0f, 1.0f);
  UpdateActionTransitions(0.0f);
}

void InputActionMap::FeedGamepad( const GamepadInput & iGamepad )
{
  if ( !iGamepad.IsConnected() )
  {
    _GamepadButtonStates.clear();
    _GamepadAxisStates.clear();
    UpdateActionTransitions(0.0f);
    return;
  }

  for ( int b = 0; b <= GLFW_GAMEPAD_BUTTON_LAST; ++b )
    _GamepadButtonStates[b] = iGamepad.IsButtonDown(b);
  for ( int a = 0; a <= GLFW_GAMEPAD_AXIS_LAST; ++a )
    _GamepadAxisStates[a] = iGamepad.GetAxis(a, 0.0f);
  UpdateActionTransitions(0.0f);
}

void InputActionMap::PollGlfwWindow( GLFWwindow * iWindow,
                                     const GamepadInput * iGamepad,
                                     float iDeltaTime )
{
  BeginFrame(iDeltaTime);

  if ( iWindow )
  {
    if ( _RawMouseMotion && !_RawMouseConfigured && glfwRawMouseMotionSupported() )
    {
      glfwSetInputMode(iWindow, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
      _RawMouseConfigured = true;
    }
    else if ( !_RawMouseMotion && _RawMouseConfigured )
    {
      glfwSetInputMode(iWindow, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
      _RawMouseConfigured = false;
    }

    double cx = 0.0, cy = 0.0;
    glfwGetCursorPos(iWindow, &cx, &cy);
    const Vec2 curPos(static_cast<float>(cx), static_cast<float>(cy));
    if ( _HasCursorPos )
      _MouseDelta = curPos - _LastCursorPos;
    _LastCursorPos = curPos;
    _HasCursorPos  = true;

    for ( const auto & kv : _ActionBindings )
    {
      for ( const InputBinding & b : kv.second )
      {
        if ( ( b._Device == InputDeviceType::Keyboard ) && ( b._Code >= 0 ) )
          _KeyStates[b._Code] = ( glfwGetKey(iWindow, b._Code) == GLFW_PRESS );
        else if ( ( b._Device == InputDeviceType::MouseButton ) && ( b._Code >= 0 ) )
          _MouseButtonStates[b._Code] = ( glfwGetMouseButton(iWindow, b._Code) == GLFW_PRESS );
      }
    }

    for ( const auto & kv : _AxisBindings )
    {
      for ( const AxisBinding & b : kv.second )
      {
        if ( b._Device == InputDeviceType::Keyboard )
        {
          if ( b._PositiveCode >= 0 ) _KeyStates[b._PositiveCode] = ( glfwGetKey(iWindow, b._PositiveCode) == GLFW_PRESS );
          if ( b._NegativeCode >= 0 ) _KeyStates[b._NegativeCode] = ( glfwGetKey(iWindow, b._NegativeCode) == GLFW_PRESS );
        }
        else if ( b._Device == InputDeviceType::MouseButton )
        {
          if ( b._PositiveCode >= 0 ) _MouseButtonStates[b._PositiveCode] = ( glfwGetMouseButton(iWindow, b._PositiveCode) == GLFW_PRESS );
          if ( b._NegativeCode >= 0 ) _MouseButtonStates[b._NegativeCode] = ( glfwGetMouseButton(iWindow, b._NegativeCode) == GLFW_PRESS );
        }
      }
    }
  }

  if ( iGamepad )
    FeedGamepad(*iGamepad);
  else
    UpdateActionTransitions(0.0f);
}

// ----------------------------------------------------------------------------
// Evaluation & Queries
// ----------------------------------------------------------------------------
bool InputActionMap::EvaluateBindingDown( const InputBinding & iBinding ) const
{
  switch ( iBinding._Device )
  {
  case InputDeviceType::Keyboard:
  {
    auto it = _KeyStates.find(iBinding._Code);
    return ( it != _KeyStates.end() ) && it->second;
  }
  case InputDeviceType::MouseButton:
  {
    auto it = _MouseButtonStates.find(iBinding._Code);
    return ( it != _MouseButtonStates.end() ) && it->second;
  }
  case InputDeviceType::MouseWheel:
  {
    if ( iBinding._Code == 0 ) return _MouseWheel.y > iBinding._Threshold;
    if ( iBinding._Code == 1 ) return _MouseWheel.y < -iBinding._Threshold;
    return false;
  }
  case InputDeviceType::GamepadButton:
  {
    auto it = _GamepadButtonStates.find(iBinding._Code);
    return ( it != _GamepadButtonStates.end() ) && it->second;
  }
  case InputDeviceType::GamepadAxis:
  {
    auto it = _GamepadAxisStates.find(iBinding._Code);
    if ( it == _GamepadAxisStates.end() )
      return false;
    return ( it->second * iBinding._Scale ) >= iBinding._Threshold;
  }
  default:
    return false;
  }
}

float InputActionMap::EvaluateAxisBinding( const AxisBinding & iBinding ) const
{
  auto keyDown = [&]( int iCode ) -> float
  {
    auto it = _KeyStates.find(iCode);
    return ( ( it != _KeyStates.end() ) && it->second ) ? 1.0f : 0.0f;
  };
  auto btnDown = [&]( int iCode ) -> float
  {
    auto it = _MouseButtonStates.find(iCode);
    return ( ( it != _MouseButtonStates.end() ) && it->second ) ? 1.0f : 0.0f;
  };
  auto padBtnDown = [&]( int iCode ) -> float
  {
    auto it = _GamepadButtonStates.find(iCode);
    return ( ( it != _GamepadButtonStates.end() ) && it->second ) ? 1.0f : 0.0f;
  };

  float raw = 0.0f;
  switch ( iBinding._Device )
  {
  case InputDeviceType::Keyboard:
    raw = keyDown(iBinding._PositiveCode) - keyDown(iBinding._NegativeCode);
    break;
  case InputDeviceType::MouseButton:
    raw = btnDown(iBinding._PositiveCode) - btnDown(iBinding._NegativeCode);
    break;
  case InputDeviceType::GamepadButton:
    raw = padBtnDown(iBinding._PositiveCode) - padBtnDown(iBinding._NegativeCode);
    break;
  case InputDeviceType::GamepadAxis:
  {
    auto it = _GamepadAxisStates.find(iBinding._PositiveCode);
    if ( it != _GamepadAxisStates.end() )
    {
      const float v = it->second;
      const float absV = std::fabs(v);
      const float dz = std::clamp(iBinding._Deadzone, 0.0f, 0.95f);
      if ( absV > dz )
      {
        const float norm = ( absV - dz ) / ( 1.0f - dz );
        const float curved = std::pow(std::clamp(norm, 0.0f, 1.0f), std::max(0.1f, iBinding._ResponseExponent));
        raw = ( v >= 0.0f ) ? curved : -curved;
      }
    }
    break;
  }
  case InputDeviceType::MouseWheel:
    raw = _MouseWheel.y;
    break;
  default:
    break;
  }

  return raw * iBinding._Scale;
}

void InputActionMap::UpdateActionTransitions( float /*iDeltaTime*/ )
{
  for ( const auto & kv : _ActionBindings )
  {
    bool down = false;
    for ( const InputBinding & b : kv.second )
    {
      if ( EvaluateBindingDown(b) )
      {
        down = true;
        break;
      }
    }

    ActionState & st = _ActionStates[kv.first];
    const bool wasDown = st._Down;
    st._Down = down;
    if ( down && !wasDown && !st._PrevDown )
      st._BufferTimer = _BufferDuration;
  }
}

bool InputActionMap::IsActionDown( const std::string & iAction ) const
{
  auto it = _ActionStates.find(iAction);
  return ( it != _ActionStates.end() ) && it->second._Down;
}

bool InputActionMap::IsActionPressed( const std::string & iAction ) const
{
  auto it = _ActionStates.find(iAction);
  return ( it != _ActionStates.end() ) && it->second._Down && !it->second._PrevDown;
}

bool InputActionMap::IsActionReleased( const std::string & iAction ) const
{
  auto it = _ActionStates.find(iAction);
  return ( it != _ActionStates.end() ) && !it->second._Down && it->second._PrevDown;
}

bool InputActionMap::ConsumeBufferedActionPress( const std::string & iAction )
{
  auto it = _ActionStates.find(iAction);
  if ( it == _ActionStates.end() )
    return false;

  if ( it->second._BufferTimer > 0.0f )
  {
    it->second._BufferTimer = 0.0f;
    return true;
  }
  return false;
}

float InputActionMap::GetAxis( const std::string & iAxis ) const
{
  auto it = _AxisBindings.find(iAxis);
  if ( it == _AxisBindings.end() )
    return 0.0f;

  float total = 0.0f;
  for ( const AxisBinding & b : it->second )
    total += EvaluateAxisBinding(b);
  return std::clamp(total, -1.0f, 1.0f);
}

Vec2 InputActionMap::ApplyRadialDeadzone( const Vec2 & iRawStick,
                                          float iDeadzone,
                                          float iResponseExponent ) noexcept
{
  const float dz  = std::clamp(iDeadzone, 0.0f, 0.95f);
  const float len = glm::length(iRawStick);
  if ( len <= dz )
    return Vec2(0.0f);

  const float normLen = std::clamp(( len - dz ) / ( 1.0f - dz ), 0.0f, 1.0f);
  const float curved  = std::pow(normLen, std::max(0.1f, iResponseExponent));
  return ( iRawStick / len ) * curved;
}

// ----------------------------------------------------------------------------
// JSON Serialization
// ----------------------------------------------------------------------------
bool InputActionMap::SaveToJsonString( std::string & oJson ) const
{
  Json root;
  root["version"]          = 1;
  root["bufferDuration"]   = _BufferDuration;
  root["mouseSensitivity"] = _MouseSensitivity;
  root["rawMouseMotion"]   = _RawMouseMotion;

  Json actions = Json::object();
  for ( const auto & kv : _ActionBindings )
  {
    Json arr = Json::array();
    for ( const InputBinding & b : kv.second )
    {
      arr.push_back({
        { "device",    DeviceTypeToString(b._Device) },
        { "code",      b._Code                       },
        { "scale",     b._Scale                      },
        { "threshold", b._Threshold                  }
      });
    }
    actions[kv.first] = std::move(arr);
  }
  root["actions"] = std::move(actions);

  Json axes = Json::object();
  for ( const auto & kv : _AxisBindings )
  {
    Json arr = Json::array();
    for ( const AxisBinding & b : kv.second )
    {
      arr.push_back({
        { "device",           DeviceTypeToString(b._Device) },
        { "positiveCode",     b._PositiveCode               },
        { "negativeCode",     b._NegativeCode               },
        { "scale",            b._Scale                      },
        { "deadzone",         b._Deadzone                   },
        { "responseExponent", b._ResponseExponent           }
      });
    }
    axes[kv.first] = std::move(arr);
  }
  root["axes"] = std::move(axes);

  oJson = root.dump(2);
  return !oJson.empty();
}

bool InputActionMap::LoadFromJsonString( const std::string & iJson )
{
  if ( iJson.empty() )
    return false;

  Json root;
  try
  {
    root = Json::parse(iJson);
  }
  catch ( ... )
  {
    return false;
  }

  ClearAll();
  _BufferDuration   = root.value("bufferDuration", 0.12f);
  _MouseSensitivity = root.value("mouseSensitivity", 1.0f);
  _RawMouseMotion   = root.value("rawMouseMotion", true);

  if ( root.contains("actions") && root["actions"].is_object() )
  {
    for ( auto it = root["actions"].begin(); it != root["actions"].end(); ++it )
    {
      if ( !it.value().is_array() )
        continue;
      for ( const Json & bj : it.value() )
      {
        InputBinding b;
        b._Device    = StringToDeviceType(bj.value("device", "keyboard"));
        b._Code      = bj.value("code", -1);
        b._Scale     = bj.value("scale", 1.0f);
        b._Threshold = bj.value("threshold", 0.5f);
        BindAction(it.key(), b);
      }
    }
  }

  if ( root.contains("axes") && root["axes"].is_object() )
  {
    for ( auto it = root["axes"].begin(); it != root["axes"].end(); ++it )
    {
      if ( !it.value().is_array() )
        continue;
      for ( const Json & bj : it.value() )
      {
        AxisBinding b;
        b._Device           = StringToDeviceType(bj.value("device", "keyboard"));
        b._PositiveCode     = bj.value("positiveCode", -1);
        b._NegativeCode     = bj.value("negativeCode", -1);
        b._Scale            = bj.value("scale", 1.0f);
        b._Deadzone         = bj.value("deadzone", 0.15f);
        b._ResponseExponent = bj.value("responseExponent", 1.0f);
        BindAxis(it.key(), b);
      }
    }
  }

  return true;
}

bool InputActionMap::SaveToJsonFile( const std::string & iFilePath ) const
{
  std::string text;
  if ( !SaveToJsonString(text) )
    return false;
  std::ofstream out(iFilePath);
  if ( !out.is_open() )
    return false;
  out << text << "\n";
  return out.good();
}

bool InputActionMap::LoadFromJsonFile( const std::string & iFilePath )
{
  std::ifstream in(iFilePath);
  if ( !in.is_open() )
    return false;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return LoadFromJsonString(text);
}

} // namespace RTRT::Framework
