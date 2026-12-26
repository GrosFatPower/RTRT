#ifndef _RTRT_Framework_InputActionMap_
#define _RTRT_Framework_InputActionMap_

#include "MathUtil.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct GLFWwindow;

namespace RTRT
{
class GamepadInput;
}

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// InputDeviceType, InputBinding & AxisBinding
// ----------------------------------------------------------------------------
enum class InputDeviceType : uint8_t
{
  Keyboard = 0,
  MouseButton,
  MouseWheel,
  GamepadButton,
  GamepadAxis
};

struct InputBinding
{
  InputDeviceType _Device    = InputDeviceType::Keyboard;
  int             _Code      = -1;
  float           _Scale     = 1.0f;
  float           _Threshold = 0.5f;
};

struct AxisBinding
{
  InputDeviceType _Device           = InputDeviceType::Keyboard;
  int             _PositiveCode     = -1;
  int             _NegativeCode     = -1;
  float           _Scale            = 1.0f;
  float           _Deadzone         = 0.15f;
  float           _ResponseExponent = 1.0f;
};

// ----------------------------------------------------------------------------
// InputActionMap
// Unified KBM + Gamepad action/axis mapper with raw mouse motion, radial
// deadzones, response curves, buffered action presses, and JSON persistence.
// ----------------------------------------------------------------------------
class InputActionMap
{
public:
  InputActionMap() = default;
  ~InputActionMap() = default;

  void BindAction( const std::string & iAction, const InputBinding & iBinding );
  void ClearActionBindings( const std::string & iAction );
  void BindAxis( const std::string & iAxis, const AxisBinding & iBinding );
  void ClearAxisBindings( const std::string & iAxis );
  void ClearAll();

  void  SetBufferDuration( float iSeconds ) noexcept;
  float GetBufferDuration() const noexcept { return _BufferDuration; }

  void  SetMouseSensitivity( float iSensitivity ) noexcept { _MouseSensitivity = iSensitivity; }
  float GetMouseSensitivity() const noexcept { return _MouseSensitivity; }

  void SetRawMouseMotionEnabled( bool iEnabled ) noexcept { _RawMouseMotion = iEnabled; }
  bool IsRawMouseMotionEnabled() const noexcept { return _RawMouseMotion; }

  void BeginFrame( float iDeltaTime );

  void FeedKeyState( int iKey, bool iDown );
  void FeedMouseButtonState( int iButton, bool iDown );
  void FeedMouseDelta( float iDx, float iDy );
  void FeedMouseWheel( float iScrollX, float iScrollY );
  void FeedGamepadButton( int iButton, bool iDown );
  void FeedGamepadAxis( int iAxis, float iValue );
  void FeedGamepad( const GamepadInput & iGamepad );

  // Advances frame state, enables raw mouse motion when supported, and polls GLFW + optional gamepad.
  void PollGlfwWindow( GLFWwindow * iWindow,
                       const GamepadInput * iGamepad,
                       float iDeltaTime );

  bool  IsActionDown( const std::string & iAction ) const;
  bool  IsActionPressed( const std::string & iAction ) const;
  bool  IsActionReleased( const std::string & iAction ) const;
  bool  ConsumeBufferedActionPress( const std::string & iAction );

  float GetAxis( const std::string & iAxis ) const;
  Vec2  GetMouseDelta() const noexcept { return _MouseDelta * _MouseSensitivity; }
  Vec2  GetMouseWheel() const noexcept { return _MouseWheel; }

  static Vec2 ApplyRadialDeadzone( const Vec2 & iRawStick,
                                   float iDeadzone,
                                   float iResponseExponent = 1.0f ) noexcept;

  bool SaveToJsonString( std::string & oJson ) const;
  bool LoadFromJsonString( const std::string & iJson );
  bool SaveToJsonFile( const std::string & iFilePath ) const;
  bool LoadFromJsonFile( const std::string & iFilePath );

private:
  bool  EvaluateBindingDown( const InputBinding & iBinding ) const;
  float EvaluateAxisBinding( const AxisBinding & iBinding ) const;
  void  UpdateActionTransitions( float iDeltaTime );

  struct ActionState
  {
    bool  _Down        = false;
    bool  _PrevDown    = false;
    float _BufferTimer = 0.0f;
  };

  std::unordered_map<std::string, std::vector<InputBinding>> _ActionBindings;
  std::unordered_map<std::string, std::vector<AxisBinding>>  _AxisBindings;
  mutable std::unordered_map<std::string, ActionState>       _ActionStates;

  std::unordered_map<int, bool>  _KeyStates;
  std::unordered_map<int, bool>  _MouseButtonStates;
  std::unordered_map<int, bool>  _GamepadButtonStates;
  std::unordered_map<int, float> _GamepadAxisStates;

  Vec2   _MouseDelta          = Vec2(0.0f);
  Vec2   _MouseWheel          = Vec2(0.0f);
  Vec2   _LastCursorPos       = Vec2(0.0f);
  bool   _HasCursorPos        = false;
  bool   _RawMouseMotion      = true;
  bool   _RawMouseConfigured  = false;
  float  _MouseSensitivity    = 1.0f;
  float  _BufferDuration      = 0.12f;
  float  _LastDeltaTime       = 0.0f;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_InputActionMap_ */
