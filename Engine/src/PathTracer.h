#ifndef _PathTracer_
#define _PathTracer_

#include "Renderer.h"
#include "RenderSettings.h"
#include "Scene.h"
#include "QuadMesh.h"
#include "GLUtil.h"
#include "OceanSimulationGL.h"

#include "GL/glew.h"

#include <memory>

namespace RTRT
{

class Scene;

struct PathTracerTexSlot
{
  // RenderTarget / Accumulate / Denoise pass slots (kept in 0..10 for macOS 16-sampler limit)
  static const TextureSlot _RenderTarget            = 0;
  static const TextureSlot _RenderTargetLowRes      = 0;
  static const TextureSlot _RenderTargetTile        = 0;
  static const TextureSlot _RenderTargetNormals     = 1;
  static const TextureSlot _RenderTargetPos         = 2;
  static const TextureSlot _RenderTargetAlbedo      = 3;
  static const TextureSlot _Accumulate              = 4;
  static const TextureSlot _AccumulateNormals       = 5;
  static const TextureSlot _AccumulatePos           = 6;
  static const TextureSlot _AccumulateAlbedo        = 7;
  static const TextureSlot _Denoised                = 8;
  static const TextureSlot _DenoisePingPong         = 9;
  static const TextureSlot _Temporary               = 10;

  // PathTrace scene data slots
  static const TextureSlot _OceanNormalFoam0        = 7;
  static const TextureSlot _OceanNormalFoam1        = 8;
  static const TextureSlot _Vertices                = 9;
  static const TextureSlot _Normals                 = 10;
  static const TextureSlot _UVs                     = 11;
  static const TextureSlot _VertInd                 = 12;
  static const TextureSlot _TexInd                  = 13;
  static const TextureSlot _TexArray0               = 14;
  static const TextureSlot _MeshBBox                = 19;
  static const TextureSlot _MeshIdRange             = 20;
  static const TextureSlot _Materials               = 21;
  static const TextureSlot _TLASNodes               = 22;
  static const TextureSlot _TLASTransformsID        = 23;
  static const TextureSlot _TLASMeshMatID           = 24;
  static const TextureSlot _BLASNodes               = 25;
  static const TextureSlot _BLASNodesRange          = 26;
  static const TextureSlot _BLASPackedIndices       = 27;
  static const TextureSlot _BLASPackedIndicesRange  = 28;
  static const TextureSlot _BLASPackedVertices      = 29;
  static const TextureSlot _BLASPackedNormals       = 30;
  static const TextureSlot _BLASPackedUVs           = 31;
  static const TextureSlot _EnvMap                  = 32;
  static const TextureSlot _EnvMapCDF               = 33;
};

class PathTracer : public Renderer
{
public:
  PathTracer( Scene & iScene, RenderSettings & iSettings );
  virtual ~PathTracer();

  virtual int Initialize() override;
  virtual int Update() override;
  virtual int Done() override;

  virtual int RenderToTexture() override;
  virtual int DenoiseOutput();
  virtual int DenoiseOutputOIDN();
  virtual int RenderToScreen() override;
  virtual int RenderToFile( const std::filesystem::path & iFilePath ) override;
  virtual int ReadbackFinalColor( RenderImage & oImage ) override;

  unsigned int GetNbCompleteFrames()  const { return _NbCompleteFrames; }
  unsigned int GetFrameNum()          const { return _FrameNum; }
  double GetPathTraceTime()           const { return _PathTraceTime; }
  double GetAccumulateTime()          const { return _AccumulateTime; }
  double GetDenoiseTime()             const { return _DenoiseTime; }
  double GetRenderToScreenTime()      const { return _RenderToScreenTime; }
  virtual int GetRenderPassTimings( std::vector<RenderPassTiming> & oTimings ) const override;

  virtual PathTracer * AsPathTracer() override { return this; }

protected:

  int UpdateRenderResolution();
  int ResizeRenderTarget();

  int InitializeFrameBuffers();
  int RecompileShaders();

  int UnloadScene( bool iDeleteOutputTextures = false );
  int ReloadScene();
  int ReloadSceneInstances();
  int ReloadSceneMeshes();
  int ReloadEnvMap();

  int UploadTLASData();
  int UploadTLASTransforms();
  int UploadOrCreateTBO( GLTextureBuffer & ioTBO, GLsizeiptr iSize, const void * iData, GLenum iInternalformat );

  int UpdatePathTraceUniforms();
  int UpdateAccumulateUniforms();
  int UpdateDenoiserUniforms();
  int UpdateRenderToScreenUniforms();

  int BindPathTraceTextures();
  int BindAccumulateTextures();
  int BindDenoiserTextures();
  int BindDenoiserImageTextures( GLuint iInputHandle = 0, GLuint iOutputHandle = 0 );
  int BindRenderToScreenTextures();
  void CopyAccumulateBuffer( int iSourceIndex, int iDestinationIndex );

  int InitializeStats();
  int UpdateStats();
  void BeginTimer( GLuint iTimerId[2] );
  void EndTimer( GLuint iTimerId[2] );
  double ReadTimer( GLuint iTimerId[2] );

  float LowResRenderScale() const { return ( RenderScale() * _Settings._LowResRatio ); }

  bool LowResPass()         const { return ( Dirty() && !_Settings._AutoScale ); }
  int LowResRenderWidth()   const { return std::max(int( _Settings._RenderResolution.x * LowResRenderScale() ), 32); }
  int LowResRenderHeight()  const { return std::max(int( _Settings._RenderResolution.y * LowResRenderScale() ), 32); }

  bool Denoise()            const { return (_Settings._Denoise); }// && !LowResPass());}

  bool TiledRendering()      const { return _Settings._TiledRendering; }
  bool IsTileFrameComplete() const { return !Dirty() && ( _CurTile.x == ( NbTiles().x - 1 ) ) && ( _CurTile.y == 0 ); }
  int TileWidth()            const { return ( _Settings._TileResolution.x > 0 ) ? ( _Settings._TileResolution.x ) : ( 64 ); }
  int TileHeight()           const { return ( _Settings._TileResolution.y > 0 ) ? ( _Settings._TileResolution.y ) : ( 64 ); }
  Vec2i NbTiles()            const { return Vec2i(std::ceil(((float)RenderWidth())/_Settings._TileResolution.x), std::ceil(((float)RenderHeight())/_Settings._TileResolution.y)); }
  Vec2  TileOffset()         const { return Vec2(_CurTile.x * InvNbTiles().x, _CurTile.y * InvNbTiles().y); }
  Vec2  InvNbTiles()         const { return Vec2(((float)_Settings._TileResolution.x)/RenderWidth(), ((float)_Settings._TileResolution.y)/RenderHeight()); }
  void  NextTile();
  void  ResetTiles();

protected:

  QuadMesh _Quad;

  // Frame buffers
  GLFrameBuffer _RenderTargetFBO;
  GLFrameBuffer _RenderTargetLowResFBO;
  GLFrameBuffer _RenderTargetTileFBO;
  GLFrameBuffer _AccumulateFBO[2];
  GLFrameBuffer _DenoiseFBO;

  // Texture buffers
  GLTextureBuffer _VtxTBO                     = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_Vertices               } };
  GLTextureBuffer _VtxNormTBO                 = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_Normals                } };
  GLTextureBuffer _VtxUVTBO                   = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_UVs                    } };
  GLTextureBuffer _VtxIndTBO                  = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_VertInd                } };
  GLTextureBuffer _TexIndTBO                  = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_TexInd                 } };
  GLTextureBuffer _MeshBBoxTBO                = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_MeshBBox               } };
  GLTextureBuffer _MeshIdRangeTBO             = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_MeshIdRange            } };
  GLTextureBuffer _TLASNodesTBO               = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_TLASNodes              } };
  GLTextureBuffer _TLASMeshMatIDTBO           = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_TLASMeshMatID          } };
  GLTextureBuffer _BLASNodesTBO               = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASNodes              } };
  GLTextureBuffer _BLASNodesRangeTBO          = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASNodesRange         } };
  GLTextureBuffer _BLASPackedIndicesTBO       = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASPackedIndices      } };
  GLTextureBuffer _BLASPackedIndicesRangeTBO  = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASPackedIndicesRange } };
  GLTextureBuffer _BLASPackedVerticesTBO      = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASPackedVertices     } };
  GLTextureBuffer _BLASPackedNormalsTBO       = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASPackedNormals      } };
  GLTextureBuffer _BLASPackedUVsTBO           = { 0, { 0, GL_TEXTURE_BUFFER, PathTracerTexSlot::_BLASPackedUVs          } };

  // Textures
  GLTexture _RenderTargetTEX[4] =
  {
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTarget,        GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetNormals, GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetPos,     GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetAlbedo,  GL_RGBA32F, GL_RGBA, GL_FLOAT }
  };
  GLTexture _RenderTargetTileTEX[4] =
  {
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetTile,    GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetNormals, GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetPos,     GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetAlbedo,  GL_RGBA32F, GL_RGBA, GL_FLOAT }
  };
  GLTexture _RenderTargetLowResTEX[4] =
  {
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetLowRes,  GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetNormals, GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetPos,     GL_RGBA32F, GL_RGBA, GL_FLOAT },
    { 0, GL_TEXTURE_2D, PathTracerTexSlot::_RenderTargetAlbedo,  GL_RGBA32F, GL_RGBA, GL_FLOAT }
  };
  GLTexture _AccumulateTEX[2][4] =
  {
    {
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_Accumulate,        GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulateNormals, GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulatePos,     GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulateAlbedo,  GL_RGBA32F, GL_RGBA, GL_FLOAT }
    },
    {
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_Accumulate,        GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulateNormals, GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulatePos,     GL_RGBA32F, GL_RGBA, GL_FLOAT },
      { 0, GL_TEXTURE_2D, PathTracerTexSlot::_AccumulateAlbedo,  GL_RGBA32F, GL_RGBA, GL_FLOAT }
    }
  };
  GLTexture _DenoisedTEX         = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_Denoised,         GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture _DenoisePingPongTEX  = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_DenoisePingPong,  GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture _TexArrayTEX[S_TextureBucketCount];
  GLTexture _MaterialsTEX        = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_Materials,        GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture _TLASTransformsIDTEX = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_TLASTransformsID, GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture _EnvMapTEX           = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_EnvMap,           GL_RGB32F,  GL_RGB,  GL_FLOAT };
  GLTexture _EnvMapCDFTEX        = { 0, GL_TEXTURE_2D, PathTracerTexSlot::_EnvMapCDF,        GL_R32F,    GL_RED,  GL_FLOAT };

  // Shaders
  std::unique_ptr<ShaderProgram> _PathTraceShader;
  std::unique_ptr<ShaderProgram> _AccumulateShader;
  std::unique_ptr<ShaderProgram> _DenoiserShader;
  std::unique_ptr<ShaderProgram> _RenderToScreenShader;

  // Tiled rendering
  Vec2i        _CurTile;
  Vec2i        _NbTiles;

  // Accumulate
  unsigned int _FrameNum          = 1;
  unsigned int _NbCompleteFrames  = 0;
  int          _AccumulateReadIndex = 0;
  bool         _DenoisedThisFrame = false;
  bool         _HasDenoisedFrame  = false;
  int          _LastDenoisingMethod = -1;
  bool         _PathTraceTimerWritten = false;
  bool         _AccumulateTimerWritten = false;
  bool         _DenoiseTimerWritten = false;
  bool         _RenderToScreenTimerWritten = false;

  // Scene data
  int _NbTriangles     = 0;
  int _NbMeshInstances = 0;

  // Stats
  double _PathTraceTime      = 0.;
  double _AccumulateTime     = 0.;
  double _DenoiseTime        = 0.;
  double _RenderToScreenTime = 0.;

  bool _UseTextureBuckets = true;

  GLuint _PathTraceTimeId[2]      = { 0, 0 };
  GLuint _AccumulateTimeId[2]     = { 0, 0 };
  GLuint _DenoiseTimeId[2]        = { 0, 0 };
  GLuint _RenderToScreenTimeId[2] = { 0, 0 };

  // OIDN Scratch buffers
  std::vector<float> _OIDNColorBuf;
  std::vector<float> _OIDNAlbedoBuf;
  std::vector<float> _OIDNNormalBuf;
  std::vector<float> _OIDNOutputBuf;

  // Ocean water simulation
  std::unique_ptr<OceanSimulationGL> _OceanSim;
  bool  _OceanWaterActive     = false;
  int   _OceanWaterMatID      = -1;
  float _LastOceanSimTime     = -1.f;
};

}

#endif /* _PathTracer_ */
