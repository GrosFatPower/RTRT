#ifndef _OceanSimulationGL_
#define _OceanSimulationGL_

#include "WaterSettings.h"
#include "ShaderProgram.h"

#include <GL/glew.h>
#include <array>
#include <memory>
#include <vector>

namespace RTRT
{

static constexpr int S_OceanCascadeCount = 2;

class OceanSimulationGL
{
public:
  OceanSimulationGL();
  ~OceanSimulationGL();

  int Initialize();
  int Done();
  int RecompileShaders();

  bool IsSupported() const { return _Supported; }

  int Update( const WaterSettings & iSettings, float iSimTime, bool iForceInit = false );

  int EnsureGridMesh( int iMeshResolution );
  void DrawGrid() const;

  GLuint GetDisplacementTex( int iCascade ) const;
  GLuint GetNormalFoamTex( int iCascade ) const;
  float  GetCascadePatchSize( int iCascade ) const;

  // CPU helpers (also used by automated unit tests)
  static int  SanitizeFftResolution( int iResolution );
  static void BuildTwiddleIndices( int iN, std::vector<Vec4> & oTwiddleData );
  static bool EvaluateReferenceIFFT2D( int iN, std::vector<Vec2> & ioData );

protected:
  struct CascadeResources
  {
    GLuint _H0Tex           = 0;
    GLuint _SpectrumDyDxTex = 0;
    GLuint _SpectrumDzTex   = 0;
    GLuint _SpatialDyDxTex  = 0;
    GLuint _SpatialDzTex    = 0;
    GLuint _DisplacementTex = 0;
    GLuint _NormalFoamTex   = 0;
    float  _PatchSize       = 64.0f;
  };

  int  AllocateTextures( int iN );
  void ReleaseTextures();
  void ReleaseGridMesh();

  void DispatchSpectrumInit( int iCascade, const WaterSettings & iSettings );
  void DispatchSpectrumTime( int iCascade, float iSimTime );
  void DispatchIFFT2D( GLuint iInputTex, GLuint iOutputTex );
  void DispatchCombine( int iCascade, const WaterSettings & iSettings );

  bool  NeedsSpectrumReinit( const WaterSettings & iSettings ) const;

protected:
  bool _Supported     = false;
  bool _Initialized   = false;
  int  _FftResolution = 0;
  int  _Log2N         = 0;

  GLuint _TwiddleTex    = 0;
  GLuint _PingPongTex[2] = { 0, 0 };
  std::array<CascadeResources, S_OceanCascadeCount> _Cascades;

  std::unique_ptr<ShaderProgram> _SpectrumInitShader;
  std::unique_ptr<ShaderProgram> _SpectrumTimeShader;
  std::unique_ptr<ShaderProgram> _FFTShader;
  std::unique_ptr<ShaderProgram> _CombineShader;

  // Cached spectrum parameters for lazy re-initialization
  bool  _HasCachedSpectrum     = false;
  float _CachedPatchSize       = 0.f;
  float _CachedDetailScale     = 0.f;
  float _CachedWindSpeed       = 0.f;
  float _CachedWindDirection   = 0.f;
  float _CachedAmplitude       = 0.f;
  float _CachedSmallWaveDamp   = 0.f;
  int   _CachedSeed            = 0;

  // Shared subdivided water grid mesh (unit XZ in [0, 1]^2)
  GLuint _GridVAO        = 0;
  GLuint _GridVBO        = 0;
  GLuint _GridEBO        = 0;
  int    _GridResolution = 0;
  int    _GridIndexCount = 0;
};

}

#endif /* _OceanSimulationGL_ */
