#ifndef _RTRT_Render_GLSoftwarePresenter_
#define _RTRT_Render_GLSoftwarePresenter_

#include <RTRT/Render/ISoftwarePresenter.h>

#include "GLUtil.h"
#include "QuadMesh.h"
#include "ShaderProgram.h"

#include <GL/glew.h>

#include <array>
#include <cstddef>
#include <memory>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GLSoftwarePresenter (Private OpenGL 4.1 presenter; replaced in Phase 3)
// ----------------------------------------------------------------------------
class GLSoftwarePresenter final : public ISoftwarePresenter
{
public:
  GLSoftwarePresenter() = default;
  ~GLSoftwarePresenter() override { Shutdown(); }

  int  Initialize( int iRenderWidth, int iRenderHeight ) override;
  void Shutdown() override;
  int  Resize( int iRenderWidth, int iRenderHeight ) override;

  int UploadColorBuffer( const RGBA8 * iPixels,
                         int iWidth,
                         int iHeight,
                         bool iEnablePBO ) override;

  int PresentToTexture( int iRenderWidth, int iRenderHeight ) override;
  int PresentToScreen( const RenderSettings & iSettings ) override;
  int RenderToFile( const std::filesystem::path & iFilePath,
                    const RGBA8 * iPixels,
                    int iRenderWidth,
                    int iRenderHeight,
                    const RenderSettings & iSettings ) override;

  void UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec ) override;

private:
  int RecompileShaders();
  void BeginTimer( int iTimerSlot );
  void EndTimer( int iTimerSlot );
  double ReadTimer( int iTimerSlot );

  static constexpr TextureSlot kSlotRenderTarget = 0;
  static constexpr TextureSlot kSlotColorBuffer  = 1;
  static constexpr TextureSlot kSlotTemporary    = 4;

  QuadMesh                       _Quad;
  GLFrameBuffer                  _RenderTargetFBO;
  GLTexture                      _RenderTargetTEX = { 0, GL_TEXTURE_2D, kSlotRenderTarget, GL_RGBA32F, GL_RGBA, GL_FLOAT };
  GLTexture                      _ColorBufferTEX  = { 0, GL_TEXTURE_2D, kSlotColorBuffer,  GL_RGBA8,   GL_RGBA, GL_UNSIGNED_BYTE };
  std::unique_ptr<ShaderProgram> _RenderToTextureShader;
  std::unique_ptr<ShaderProgram> _RenderToScreenShader;

  std::array<GLuint, 2>          _UploadPBOs   = { 0, 0 };
  std::array<GLsync, 2>          _UploadFences = { nullptr, nullptr };
  size_t                         _UploadPBOSize  = 0;
  unsigned int                   _UploadPBOIndex = 0;

  std::array<std::array<GLuint, 2>, 2> _TimerIDs     = {};
  std::array<bool, 2>                  _TimerWritten = { false, false };
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_GLSoftwarePresenter_ */
