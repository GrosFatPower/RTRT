#include "OceanSimulationGL.h"
#include "PathUtils.h"
#include "Shader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace RTRT
{

// ----------------------------------------------------------------------------
// Local helpers
// ----------------------------------------------------------------------------
static unsigned int BitReverse( unsigned int iValue, int iBits )
{
  unsigned int reversed = 0;
  for ( int i = 0; i < iBits; ++i )
  {
    reversed = ( reversed << 1 ) | ( iValue & 1u );
    iValue >>= 1;
  }
  return reversed;
}

static GLuint CreateComputeTexture( int iWidth, int iHeight, GLenum iInternalFormat, GLenum iFormat, GLenum iType, GLenum iWrap, GLenum iMinFilter, GLenum iMagFilter, const void * iData = nullptr )
{
  glActiveTexture(GL_TEXTURE0);
  GLuint tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, iInternalFormat, iWidth, iHeight, 0, iFormat, iType, iData);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, iWrap);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, iWrap);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iMagFilter);
  glBindTexture(GL_TEXTURE_2D, 0);
  return tex;
}

static void DeleteTextureIfValid( GLuint & ioTex )
{
  if ( ioTex )
  {
    glDeleteTextures(1, &ioTex);
    ioTex = 0;
  }
}

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
OceanSimulationGL::OceanSimulationGL()
{
}

OceanSimulationGL::~OceanSimulationGL()
{
  Done();
}

// ----------------------------------------------------------------------------
// SanitizeFftResolution
// ----------------------------------------------------------------------------
int OceanSimulationGL::SanitizeFftResolution( int iResolution )
{
  if ( iResolution <= 64 )
    return 64;
  if ( iResolution <= 128 )
    return 128;
  return 256;
}

// ----------------------------------------------------------------------------
// BuildTwiddleIndices
// ----------------------------------------------------------------------------
void OceanSimulationGL::BuildTwiddleIndices( int iN, std::vector<Vec4> & oTwiddleData )
{
  oTwiddleData.clear();
  if ( ( iN < 2 ) || ( ( iN & ( iN - 1 ) ) != 0 ) )
    return;

  int log2N = 0;
  for ( int tmp = iN; tmp > 1; tmp >>= 1 )
    ++log2N;

  // Layout: width = log2N (x = stage), height = iN (y = butterfly index)
  oTwiddleData.resize(static_cast<size_t>(log2N) * static_cast<size_t>(iN));

  for ( int stage = 0; stage < log2N; ++stage )
  {
    const int span = 1 << stage;
    const int block = span << 1;

    for ( int x = 0; x < iN; ++x )
    {
      const int k = x % block;
      const float angle = ( TWO_PI * static_cast<float>(k) ) / static_cast<float>(block);
      const float twiddleRe = std::cos(angle);
      const float twiddleIm = std::sin(angle);

      int idxA = 0;
      int idxB = 0;
      if ( k < span )
      {
        idxA = x;
        idxB = x + span;
      }
      else
      {
        idxA = x - span;
        idxB = x;
      }

      if ( 0 == stage )
      {
        idxA = static_cast<int>(BitReverse(static_cast<unsigned int>(idxA), log2N));
        idxB = static_cast<int>(BitReverse(static_cast<unsigned int>(idxB), log2N));
      }

      oTwiddleData[static_cast<size_t>(x) * log2N + stage] = Vec4(twiddleRe, twiddleIm, static_cast<float>(idxA), static_cast<float>(idxB));
    }
  }
}

// ----------------------------------------------------------------------------
// EvaluateReferenceIFFT2D
// ----------------------------------------------------------------------------
bool OceanSimulationGL::EvaluateReferenceIFFT2D( int iN, std::vector<Vec2> & ioData )
{
  if ( ( iN < 2 ) || ( ( iN & ( iN - 1 ) ) != 0 ) )
    return false;
  if ( static_cast<int>(ioData.size()) != iN * iN )
    return false;

  int log2N = 0;
  for ( int tmp = iN; tmp > 1; tmp >>= 1 )
    ++log2N;

  std::vector<Vec4> twiddle;
  BuildTwiddleIndices(iN, twiddle);
  if ( static_cast<int>(twiddle.size()) != log2N * iN )
    return false;

  std::vector<Vec2> ping = ioData;
  std::vector<Vec2> pong(ioData.size(), Vec2(0.f));

  auto complexMul = []( const Vec2 & a, const Vec2 & b ) -> Vec2 {
    return Vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
  };

  // Horizontal passes
  for ( int stage = 0; stage < log2N; ++stage )
  {
    for ( int y = 0; y < iN; ++y )
    {
      for ( int x = 0; x < iN; ++x )
      {
        const Vec4 & tw = twiddle[static_cast<size_t>(x) * log2N + stage];
        const int idxA = static_cast<int>(tw.z + 0.5f);
        const int idxB = static_cast<int>(tw.w + 0.5f);
        const Vec2 & p = ping[static_cast<size_t>(y) * iN + idxA];
        const Vec2 & q = ping[static_cast<size_t>(y) * iN + idxB];
        pong[static_cast<size_t>(y) * iN + x] = p + complexMul(Vec2(tw.x, tw.y), q);
      }
    }
    ping.swap(pong);
  }

  // Vertical passes
  for ( int stage = 0; stage < log2N; ++stage )
  {
    for ( int y = 0; y < iN; ++y )
    {
      const Vec4 & tw = twiddle[static_cast<size_t>(y) * log2N + stage];
      const int idxA = static_cast<int>(tw.z + 0.5f);
      const int idxB = static_cast<int>(tw.w + 0.5f);
      for ( int x = 0; x < iN; ++x )
      {
        const Vec2 & p = ping[static_cast<size_t>(idxA) * iN + x];
        const Vec2 & q = ping[static_cast<size_t>(idxB) * iN + x];
        pong[static_cast<size_t>(y) * iN + x] = p + complexMul(Vec2(tw.x, tw.y), q);
      }
    }
    ping.swap(pong);
  }

  ioData.swap(ping);
  return true;
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int OceanSimulationGL::Initialize()
{
  if ( _Initialized )
    return 0;

  _Supported = false;

#if defined(_WIN32) || defined(_WIN64)
  if ( !glDispatchCompute || !glBindImageTexture || !glMemoryBarrier )
  {
    std::cout << "OceanSimulationGL : OpenGL compute shaders unavailable; falling back to basic water plane." << std::endl;
    _Initialized = true;
    return 0;
  }

  if ( 0 != RecompileShaders() )
  {
    std::cout << "OceanSimulationGL : Failed to compile ocean compute shaders; falling back to basic water plane." << std::endl;
    _Initialized = true;
    return 0;
  }

  _Supported = true;
#endif

  _Initialized = true;
  return 0;
}

// ----------------------------------------------------------------------------
// RecompileShaders
// ----------------------------------------------------------------------------
int OceanSimulationGL::RecompileShaders()
{
#if defined(_WIN32) || defined(_WIN64)
  auto loadCompute = []( const char * iFilename, std::unique_ptr<ShaderProgram> & oShader ) -> bool
  {
    ShaderSource src = Shader::LoadShader(PathUtils::GetShaderPath(iFilename));
    ShaderProgram * prog = ShaderProgram::LoadShaders(src);
    if ( !prog )
      return false;
    oShader.reset(prog);
    return true;
  };

  if ( !loadCompute("compute_OceanSpectrumInit.glsl", _SpectrumInitShader) )
    return 1;
  if ( !loadCompute("compute_OceanSpectrumTime.glsl", _SpectrumTimeShader) )
    return 1;
  if ( !loadCompute("compute_OceanFFT.glsl", _FFTShader) )
    return 1;
  if ( !loadCompute("compute_OceanCombine.glsl", _CombineShader) )
    return 1;

  _HasCachedSpectrum = false;
  return 0;
#else
  return 0;
#endif
}

// ----------------------------------------------------------------------------
// Done
// ----------------------------------------------------------------------------
int OceanSimulationGL::Done()
{
  ReleaseTextures();
  ReleaseGridMesh();

  _SpectrumInitShader.reset();
  _SpectrumTimeShader.reset();
  _FFTShader.reset();
  _CombineShader.reset();

  _Supported = false;
  _Initialized = false;
  _HasCachedSpectrum = false;
  return 0;
}

// ----------------------------------------------------------------------------
// AllocateTextures
// ----------------------------------------------------------------------------
int OceanSimulationGL::AllocateTextures( int iN )
{
  ReleaseTextures();

  _FftResolution = SanitizeFftResolution(iN);
  _Log2N = 0;
  for ( int tmp = _FftResolution; tmp > 1; tmp >>= 1 )
    ++_Log2N;

  std::vector<Vec4> twiddleData;
  BuildTwiddleIndices(_FftResolution, twiddleData);

  _TwiddleTex = CreateComputeTexture(_Log2N, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_CLAMP_TO_EDGE, GL_NEAREST, GL_NEAREST, twiddleData.data());
  _PingPongTex[0] = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
  _PingPongTex[1] = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);

  for ( int c = 0; c < S_OceanCascadeCount; ++c )
  {
    CascadeResources & cas = _Cascades[c];
    cas._H0Tex           = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
    cas._SpectrumDyDxTex = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
    cas._SpectrumDzTex   = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
    cas._SpatialDyDxTex  = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
    cas._SpatialDzTex    = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_NEAREST, GL_NEAREST);
    cas._DisplacementTex = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR);
    cas._NormalFoamTex   = CreateComputeTexture(_FftResolution, _FftResolution, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_REPEAT, GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR);
  }

  _HasCachedSpectrum = false;
  return 0;
}

// ----------------------------------------------------------------------------
// ReleaseTextures
// ----------------------------------------------------------------------------
void OceanSimulationGL::ReleaseTextures()
{
  DeleteTextureIfValid(_TwiddleTex);
  DeleteTextureIfValid(_PingPongTex[0]);
  DeleteTextureIfValid(_PingPongTex[1]);

  for ( int c = 0; c < S_OceanCascadeCount; ++c )
  {
    CascadeResources & cas = _Cascades[c];
    DeleteTextureIfValid(cas._H0Tex);
    DeleteTextureIfValid(cas._SpectrumDyDxTex);
    DeleteTextureIfValid(cas._SpectrumDzTex);
    DeleteTextureIfValid(cas._SpatialDyDxTex);
    DeleteTextureIfValid(cas._SpatialDzTex);
    DeleteTextureIfValid(cas._DisplacementTex);
    DeleteTextureIfValid(cas._NormalFoamTex);
  }

  _FftResolution = 0;
  _Log2N = 0;
}

// ----------------------------------------------------------------------------
// NeedsSpectrumReinit
// ----------------------------------------------------------------------------
bool OceanSimulationGL::NeedsSpectrumReinit( const WaterSettings & iSettings ) const
{
  if ( !_HasCachedSpectrum )
    return true;

  return ( std::abs(_CachedPatchSize - iSettings._PatchSize) > 1e-4f )
      || ( std::abs(_CachedDetailScale - iSettings._DetailPatchScale) > 1e-4f )
      || ( std::abs(_CachedWindSpeed - iSettings._WindSpeed) > 1e-4f )
      || ( std::abs(_CachedWindDirection - iSettings._WindDirection) > 1e-4f )
      || ( std::abs(_CachedAmplitude - iSettings._Amplitude) > 1e-4f )
      || ( std::abs(_CachedSmallWaveDamp - iSettings._SmallWaveDamping) > 1e-4f )
      || ( _CachedSeed != iSettings._Seed );
}

// ----------------------------------------------------------------------------
// DispatchSpectrumInit
// ----------------------------------------------------------------------------
void OceanSimulationGL::DispatchSpectrumInit( int iCascade, const WaterSettings & iSettings )
{
#if defined(_WIN32) || defined(_WIN64)
  if ( !_SpectrumInitShader )
    return;

  CascadeResources & cas = _Cascades[iCascade];
  const float patchSize = ( 0 == iCascade )
                        ? std::max(4.0f, iSettings._PatchSize)
                        : std::max(2.0f, iSettings._PatchSize * MathUtil::Clamp(iSettings._DetailPatchScale, 0.08f, 0.85f));
  cas._PatchSize = patchSize;

  const float windRad = MathUtil::ToRadians(iSettings._WindDirection);
  const Vec2 windDir(std::cos(windRad), std::sin(windRad));
  const float cascadeAmp = ( 0 == iCascade ) ? iSettings._Amplitude : ( iSettings._Amplitude * 0.55f );

  _SpectrumInitShader -> Use();
  _SpectrumInitShader -> SetUniform("u_N", _FftResolution);
  _SpectrumInitShader -> SetUniform("u_PatchSize", patchSize);
  _SpectrumInitShader -> SetUniform("u_WindSpeed", std::max(0.25f, iSettings._WindSpeed));
  _SpectrumInitShader -> SetUniform("u_WindDir", windDir);
  _SpectrumInitShader -> SetUniform("u_Amplitude", std::max(0.0f, cascadeAmp));
  _SpectrumInitShader -> SetUniform("u_SmallWaveDamping", std::max(0.001f, iSettings._SmallWaveDamping));
  _SpectrumInitShader -> SetUniform("u_Seed", iSettings._Seed + iCascade * 977);

  glBindImageTexture(0, cas._H0Tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
  const GLuint groups = static_cast<GLuint>(( _FftResolution + 15 ) / 16);
  glDispatchCompute(groups, groups, 1);
  glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
  _SpectrumInitShader -> StopUsing();
#else
  (void)iCascade;
  (void)iSettings;
#endif
}

// ----------------------------------------------------------------------------
// DispatchSpectrumTime
// ----------------------------------------------------------------------------
void OceanSimulationGL::DispatchSpectrumTime( int iCascade, float iSimTime )
{
#if defined(_WIN32) || defined(_WIN64)
  if ( !_SpectrumTimeShader )
    return;

  CascadeResources & cas = _Cascades[iCascade];

  _SpectrumTimeShader -> Use();
  _SpectrumTimeShader -> SetUniform("u_N", _FftResolution);
  _SpectrumTimeShader -> SetUniform("u_PatchSize", cas._PatchSize);
  _SpectrumTimeShader -> SetUniform("u_Time", iSimTime);

  glBindImageTexture(0, cas._H0Tex, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
  glBindImageTexture(1, cas._SpectrumDyDxTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
  glBindImageTexture(2, cas._SpectrumDzTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);

  const GLuint groups = static_cast<GLuint>(( _FftResolution + 15 ) / 16);
  glDispatchCompute(groups, groups, 1);
  glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
  _SpectrumTimeShader -> StopUsing();
#else
  (void)iCascade;
  (void)iSimTime;
#endif
}

// ----------------------------------------------------------------------------
// DispatchIFFT2D
// ----------------------------------------------------------------------------
void OceanSimulationGL::DispatchIFFT2D( GLuint iInputTex, GLuint iOutputTex )
{
#if defined(_WIN32) || defined(_WIN64)
  if ( !_FFTShader || ( _Log2N <= 0 ) )
    return;

  const GLuint groups = static_cast<GLuint>(( _FftResolution + 15 ) / 16);

  _FFTShader -> Use();
  _FFTShader -> SetUniform("u_N", _FftResolution);
  glBindImageTexture(0, _TwiddleTex, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);

  int pingpong = 0;
  // Horizontal passes
  _FFTShader -> SetUniform("u_Direction", 0);
  for ( int stage = 0; stage < _Log2N; ++stage )
  {
    const GLuint src = ( 0 == stage ) ? iInputTex : _PingPongTex[pingpong];
    const GLuint dst = _PingPongTex[1 - pingpong];
    _FFTShader -> SetUniform("u_Stage", stage);
    glBindImageTexture(1, src, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
    glBindImageTexture(2, dst, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    glDispatchCompute(groups, groups, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    pingpong = 1 - pingpong;
  }

  // Vertical passes
  _FFTShader -> SetUniform("u_Direction", 1);
  for ( int stage = 0; stage < _Log2N; ++stage )
  {
    const GLuint src = _PingPongTex[pingpong];
    const GLuint dst = ( stage == _Log2N - 1 ) ? iOutputTex : _PingPongTex[1 - pingpong];
    _FFTShader -> SetUniform("u_Stage", stage);
    glBindImageTexture(1, src, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
    glBindImageTexture(2, dst, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    glDispatchCompute(groups, groups, 1);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    pingpong = 1 - pingpong;
  }

  _FFTShader -> StopUsing();
#else
  (void)iInputTex;
  (void)iOutputTex;
#endif
}

// ----------------------------------------------------------------------------
// DispatchCombine
// ----------------------------------------------------------------------------
void OceanSimulationGL::DispatchCombine( int iCascade, const WaterSettings & iSettings )
{
#if defined(_WIN32) || defined(_WIN64)
  if ( !_CombineShader )
    return;

  CascadeResources & cas = _Cascades[iCascade];

  _CombineShader -> Use();
  _CombineShader -> SetUniform("u_N", _FftResolution);
  _CombineShader -> SetUniform("u_PatchSize", cas._PatchSize);
  _CombineShader -> SetUniform("u_Choppiness", std::max(0.0f, iSettings._Choppiness));

  glBindImageTexture(0, cas._SpatialDyDxTex, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
  glBindImageTexture(1, cas._SpatialDzTex, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA32F);
  glBindImageTexture(2, cas._DisplacementTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
  glBindImageTexture(3, cas._NormalFoamTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);

  const GLuint groups = static_cast<GLuint>(( _FftResolution + 15 ) / 16);
  glDispatchCompute(groups, groups, 1);
  glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
  _CombineShader -> StopUsing();

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, cas._DisplacementTex);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, cas._NormalFoamTex);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, 0);
#else
  (void)iCascade;
  (void)iSettings;
#endif
}

// ----------------------------------------------------------------------------
// Update
// ----------------------------------------------------------------------------
int OceanSimulationGL::Update( const WaterSettings & iSettings, float iSimTime, bool iForceInit )
{
  if ( !_Supported )
    return 0;

  const int targetN = SanitizeFftResolution(iSettings._FftResolution);
  if ( targetN != _FftResolution )
    AllocateTextures(targetN);

  if ( iForceInit || NeedsSpectrumReinit(iSettings) )
  {
    for ( int c = 0; c < S_OceanCascadeCount; ++c )
      DispatchSpectrumInit(c, iSettings);

    _HasCachedSpectrum   = true;
    _CachedPatchSize     = iSettings._PatchSize;
    _CachedDetailScale   = iSettings._DetailPatchScale;
    _CachedWindSpeed     = iSettings._WindSpeed;
    _CachedWindDirection = iSettings._WindDirection;
    _CachedAmplitude     = iSettings._Amplitude;
    _CachedSmallWaveDamp = iSettings._SmallWaveDamping;
    _CachedSeed          = iSettings._Seed;
  }

  for ( int c = 0; c < S_OceanCascadeCount; ++c )
  {
    DispatchSpectrumTime(c, iSimTime);
    DispatchIFFT2D(_Cascades[c]._SpectrumDyDxTex, _Cascades[c]._SpatialDyDxTex);
    DispatchIFFT2D(_Cascades[c]._SpectrumDzTex, _Cascades[c]._SpatialDzTex);
    DispatchCombine(c, iSettings);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// EnsureGridMesh
// ----------------------------------------------------------------------------
int OceanSimulationGL::EnsureGridMesh( int iMeshResolution )
{
  const int res = MathUtil::Clamp(iMeshResolution, 16, 384);
  if ( _GridVAO && ( res == _GridResolution ) )
    return 0;

  ReleaseGridMesh();

  const int vertsPerSide = res + 1;
  std::vector<Vec2> uvs;
  uvs.reserve(static_cast<size_t>(vertsPerSide) * static_cast<size_t>(vertsPerSide));
  for ( int z = 0; z < vertsPerSide; ++z )
  {
    const float v = static_cast<float>(z) / static_cast<float>(res);
    for ( int x = 0; x < vertsPerSide; ++x )
    {
      const float u = static_cast<float>(x) / static_cast<float>(res);
      uvs.emplace_back(u, v);
    }
  }

  std::vector<uint32_t> indices;
  indices.reserve(static_cast<size_t>(res) * static_cast<size_t>(res) * 6);
  for ( int z = 0; z < res; ++z )
  {
    for ( int x = 0; x < res; ++x )
    {
      const uint32_t i00 = static_cast<uint32_t>(z * vertsPerSide + x);
      const uint32_t i10 = static_cast<uint32_t>(z * vertsPerSide + ( x + 1 ));
      const uint32_t i01 = static_cast<uint32_t>(( z + 1 ) * vertsPerSide + x);
      const uint32_t i11 = static_cast<uint32_t>(( z + 1 ) * vertsPerSide + ( x + 1 ));

      // CCW looking from +Y
      indices.push_back(i00);
      indices.push_back(i01);
      indices.push_back(i10);

      indices.push_back(i10);
      indices.push_back(i01);
      indices.push_back(i11);
    }
  }

  glGenVertexArrays(1, &_GridVAO);
  glGenBuffers(1, &_GridVBO);
  glGenBuffers(1, &_GridEBO);

  glBindVertexArray(_GridVAO);
  glBindBuffer(GL_ARRAY_BUFFER, _GridVBO);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(uvs.size() * sizeof(Vec2)), uvs.data(), GL_STATIC_DRAW);

  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vec2), (void*)0);

  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _GridEBO);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)), indices.data(), GL_STATIC_DRAW);

  glBindVertexArray(0);

  _GridResolution = res;
  _GridIndexCount = static_cast<int>(indices.size());
  return 0;
}

// ----------------------------------------------------------------------------
// ReleaseGridMesh
// ----------------------------------------------------------------------------
void OceanSimulationGL::ReleaseGridMesh()
{
  if ( _GridEBO ) { glDeleteBuffers(1, &_GridEBO); _GridEBO = 0; }
  if ( _GridVBO ) { glDeleteBuffers(1, &_GridVBO); _GridVBO = 0; }
  if ( _GridVAO ) { glDeleteVertexArrays(1, &_GridVAO); _GridVAO = 0; }
  _GridResolution = 0;
  _GridIndexCount = 0;
}

// ----------------------------------------------------------------------------
// DrawGrid
// ----------------------------------------------------------------------------
void OceanSimulationGL::DrawGrid() const
{
  if ( !_GridVAO || ( _GridIndexCount <= 0 ) )
    return;

  glBindVertexArray(_GridVAO);
  glDrawElements(GL_TRIANGLES, _GridIndexCount, GL_UNSIGNED_INT, 0);
  glBindVertexArray(0);
}

// ----------------------------------------------------------------------------
// Accessors
// ----------------------------------------------------------------------------
GLuint OceanSimulationGL::GetDisplacementTex( int iCascade ) const
{
  if ( ( iCascade < 0 ) || ( iCascade >= S_OceanCascadeCount ) )
    return 0;
  return _Cascades[iCascade]._DisplacementTex;
}

GLuint OceanSimulationGL::GetNormalFoamTex( int iCascade ) const
{
  if ( ( iCascade < 0 ) || ( iCascade >= S_OceanCascadeCount ) )
    return 0;
  return _Cascades[iCascade]._NormalFoamTex;
}

float OceanSimulationGL::GetCascadePatchSize( int iCascade ) const
{
  if ( ( iCascade < 0 ) || ( iCascade >= S_OceanCascadeCount ) )
    return 64.0f;
  return _Cascades[iCascade]._PatchSize;
}

}
