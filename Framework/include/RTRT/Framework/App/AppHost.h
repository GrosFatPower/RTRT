#ifndef _RTRT_Framework_AppHost_
#define _RTRT_Framework_AppHost_

#include <RTRT/Framework/App/IApplication.h>

#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// GraphicsApi
// ----------------------------------------------------------------------------
enum class GraphicsApi
{
  OpenGL41 = 0,
  Vulkan13
};

// ----------------------------------------------------------------------------
// AppHostConfig
// ----------------------------------------------------------------------------
struct AppHostConfig
{
  std::string _Title            = "RTRT";
  int         _Width            = 1280;
  int         _Height           = 720;
  double      _FixedStepSeconds = 1.0 / 60.0;
  bool        _VSync            = true;
  bool        _Visible          = true;
  GraphicsApi _GraphicsApi      = GraphicsApi::OpenGL41;
};

// ----------------------------------------------------------------------------
// AppHost
// Owns GLFW windowing, graphics context initialization, fixed-timestep loop,
// and clean teardown so apps never touch low-level window/GL/Vulkan init.
// ----------------------------------------------------------------------------
class AppHost
{
public:
  explicit AppHost( const AppHostConfig & iConfig = {} );
  ~AppHost();

  int Run( IApplication & ioApp );

  const AppHostConfig & GetConfig() const noexcept { return _Config; }

private:
  bool InitializeWindowAndContext();
  void ShutdownWindowAndContext();

  AppHostConfig _Config;
  AppContext    _Context;
  bool          _GlfwInitialized = false;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_AppHost_ */
