#include <RTRT/Framework/App/AppHost.h>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <iostream>

namespace RTRT::Framework
{

namespace
{

void GlfwErrorCallback( int iError, const char * iDescription )
{
  std::cerr << "GLFW Error " << iError << ": " << ( iDescription ? iDescription : "" ) << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
AppHost::AppHost( const AppHostConfig & iConfig )
  : _Config(iConfig)
{
}

AppHost::~AppHost()
{
  ShutdownWindowAndContext();
}

// ----------------------------------------------------------------------------
// InitializeWindowAndContext
// ----------------------------------------------------------------------------
bool AppHost::InitializeWindowAndContext()
{
  glfwSetErrorCallback(GlfwErrorCallback);
  if ( !glfwInit() )
  {
    std::cerr << "AppHost : Failed to initialize GLFW!" << std::endl;
    return false;
  }
  _GlfwInitialized = true;

  if ( GraphicsApi::OpenGL41 == _Config._GraphicsApi )
  {
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
  }
  else
  {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  }

  glfwWindowHint(GLFW_VISIBLE, _Config._Visible ? GLFW_TRUE : GLFW_FALSE);

  GLFWwindow * rawWindow = glfwCreateWindow(_Config._Width, _Config._Height, _Config._Title.c_str(), nullptr, nullptr);
  if ( !rawWindow )
  {
    std::cerr << "AppHost : Failed to create GLFW window!" << std::endl;
    ShutdownWindowAndContext();
    return false;
  }

  _Context._Window = std::shared_ptr<GLFWwindow>(rawWindow, []( GLFWwindow * iWindow )
  {
    if ( iWindow )
      glfwDestroyWindow(iWindow);
  });
  _Context._Width      = _Config._Width;
  _Context._Height     = _Config._Height;
  _Context._ShouldQuit = false;

  if ( GraphicsApi::OpenGL41 == _Config._GraphicsApi )
  {
    glfwMakeContextCurrent(_Context._Window.get());
    glfwSwapInterval(_Config._VSync ? 1 : 0);

    glewExperimental = GL_TRUE;
    const GLenum err = glewInit();
    if ( GLEW_OK != err )
    {
      std::cerr << "AppHost : Failed to initialize GLEW: " << glewGetErrorString(err) << std::endl;
      ShutdownWindowAndContext();
      return false;
    }
    glGetError();
  }

  return true;
}

// ----------------------------------------------------------------------------
// ShutdownWindowAndContext
// ----------------------------------------------------------------------------
void AppHost::ShutdownWindowAndContext()
{
  _Context._Window.reset();
  if ( _GlfwInitialized )
  {
    glfwTerminate();
    _GlfwInitialized = false;
  }
}

// ----------------------------------------------------------------------------
// Run
// ----------------------------------------------------------------------------
int AppHost::Run( IApplication & ioApp )
{
  if ( !InitializeWindowAndContext() )
    return 1;

  int exitCode = 0;

  if ( !ioApp.RunCustomLoop(_Context, exitCode) )
  {
    exitCode = ioApp.OnInit(_Context);
    if ( 0 == exitCode )
    {
      double prevTime    = glfwGetTime();
      double accumulator = 0.0;
      const double fixedDt = std::max(0.001, _Config._FixedStepSeconds);

      while ( !glfwWindowShouldClose(_Context._Window.get()) && !_Context._ShouldQuit )
      {
        glfwPollEvents();

        const double now = glfwGetTime();
        const double dt  = std::clamp(now - prevTime, 0.0, 0.25);
        prevTime = now;

        _Context._DeltaTime   = dt;
        _Context._ElapsedTime = now;
        glfwGetFramebufferSize(_Context._Window.get(), &_Context._Width, &_Context._Height);

        accumulator += dt;
        while ( accumulator >= fixedDt )
        {
          ioApp.OnFixedUpdate(_Context, static_cast<float>(fixedDt));
          accumulator -= fixedDt;
        }

        ioApp.OnUpdate(_Context, static_cast<float>(dt));
        ioApp.OnRenderUI(_Context);

        if ( GraphicsApi::OpenGL41 == _Config._GraphicsApi )
          glfwSwapBuffers(_Context._Window.get());
      }
    }

    ioApp.OnShutdown(_Context);
  }

  ShutdownWindowAndContext();
  return exitCode;
}

} // namespace RTRT::Framework
