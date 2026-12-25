#ifndef _Renderer_
#define _Renderer_

#include "RenderSettings.h"
#include <filesystem> // C++17
#include <vector>

namespace RTRT
{

class Scene;
class SoftwareRasterizer;

enum class DeferredDebugModes
{
  ColorBuffer    = 0x000,
  DepthBuffer    = 0x001,
  Normals        = 0x002,
  Wires          = 0x004,
  Shadows        = 0x008,
  SSAO           = 0x010,
  SpecularIBL    = 0x020,
  MaterialParams = 0x040,
  SSR            = 0x080,
  DirectDiffuse  = 0x100,
  DirectSpecular = 0x200,
  Diagnostic     = 0x400,
  Position       = 0x800
};

enum class DirtyState
{
  Clean          = 0x00,
  SceneCamera    = 0x01,
  SceneLights    = 0x02,
  SceneMaterials = 0x04,
  SceneInstances = 0x08,
  SceneEnvMap    = 0x10,
  RenderSettings = 0x20,
  Textures       = 0x40,
  SceneMeshData  = 0x80,
  Water          = 0x100
};

struct RenderPassTiming
{
  const char * _Name = "";
  double       _Seconds = 0.;
  bool         _GPU = false;
  bool         _Enabled = false;
  bool         _Inclusive = false;
};

struct RenderImage
{
  int                _Width = 0;
  int                _Height = 0;
  std::vector<float> _Pixels;

  bool IsValid() const { return ( _Width > 0 ) && ( _Height > 0 ) && ( _Pixels.size() == (size_t)(_Width * _Height * 4) ); }
};

class Renderer
{
public:
  Renderer( Scene & iScene, RenderSettings & iSettings );
  virtual ~Renderer();

  virtual int Initialize() = 0;
  virtual int Update() = 0;
  virtual int Done() = 0;

  virtual int RenderToTexture() = 0;
  virtual int RenderToScreen() = 0;
  virtual int RenderToFile( const std::filesystem::path & iFilePath ) = 0;
  virtual int ReadbackFinalColor( RenderImage & oImage ) = 0;
  virtual int GetRenderPassTimings( std::vector<RenderPassTiming> & oTimings ) const;

  void Notify( DirtyState iState ) { _DirtyStates |= (unsigned long)iState; };

  void SetDebugMode( const int iDebugMode );
  int GetDebugMode() const { return _DebugMode; }

  virtual bool IsPathTracer() const { return false; }
  virtual bool IsDeferredRenderer() const { return false; }
  virtual bool SupportsDlssSr() const { return false; }
  virtual bool SupportsDlssRr() const { return false; }
  virtual int  GetPathTracerFrameNum() const { return 0; }
  virtual int  GetPathTracerCompleteFrames() const { return 0; }
  virtual SoftwareRasterizer * AsSoftwareRasterizer() { return nullptr; }

protected:

  static void FlipImageVertically( RenderImage & ioImage );

  bool Dirty() const { return ( _DirtyStates != (unsigned long)DirtyState::Clean ); }
  void CleanStates() { _DirtyStates = (unsigned long)DirtyState::Clean; }

  float RenderScale()       const { return ( _Settings._RenderScale * 0.01f ); }
  int RenderWidth()         const { return _Settings._RenderResolution.x; }
  int RenderHeight()        const { return _Settings._RenderResolution.y; }
  
  Scene          & _Scene;
  RenderSettings & _Settings;

  unsigned long    _DirtyStates = 0xFF;

  int              _DebugMode = 0;
};

}

#endif /* _Renderer_ */
