#include "GLSoftwarePresenter.h"

#include "PathUtils.h"
#include "Shader.h"
#include "stb_image_write.h"

#include <cstring>
#include <iostream>

namespace fs = std::filesystem;

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// NullSoftwarePresenter::RenderToFile
// ----------------------------------------------------------------------------
int NullSoftwarePresenter::RenderToFile( const std::filesystem::path & iFilePath,
                                         const RGBA8 * iPixels,
                                         int iRenderWidth,
                                         int iRenderHeight,
                                         const RenderSettings & iSettings )
{
  (void)iSettings;
  if ( !iPixels || ( iRenderWidth <= 0 ) || ( iRenderHeight <= 0 ) )
    return 1;

  stbi_flip_vertically_on_write(true);
  const int saved = stbi_write_png(iFilePath.string().c_str(), iRenderWidth, iRenderHeight, 4, iPixels, iRenderWidth * 4);
  return saved ? 0 : 1;
}

// ----------------------------------------------------------------------------
// CreateDefaultSoftwarePresenter
// ----------------------------------------------------------------------------
std::unique_ptr<ISoftwarePresenter> CreateDefaultSoftwarePresenter()
{
  return std::make_unique<GLSoftwarePresenter>();
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::Initialize
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::Initialize( int iRenderWidth, int iRenderHeight )
{
  if ( ( 0 != RecompileShaders() ) || !_RenderToTextureShader || !_RenderToScreenShader )
    return 1;

  GLTextureDesc renderTargetDesc;
  renderTargetDesc._Target         = _RenderTargetTEX._Target;
  renderTargetDesc._Slot           = _RenderTargetTEX._Slot;
  renderTargetDesc._Width          = iRenderWidth;
  renderTargetDesc._Height         = iRenderHeight;
  renderTargetDesc._InternalFormat = _RenderTargetTEX._InternalFormat;
  renderTargetDesc._DataFormat     = _RenderTargetTEX._DataFormat;
  renderTargetDesc._DataType       = _RenderTargetTEX._DataType;
  renderTargetDesc._MinFilter      = GL_LINEAR;
  renderTargetDesc._MagFilter      = GL_LINEAR;
  GLUtil::CreateTexture(renderTargetDesc, _RenderTargetTEX);

  GLFrameBufferDesc renderTargetFBODesc;
  renderTargetFBODesc._Attachments.push_back({ GL_COLOR_ATTACHMENT0, &_RenderTargetTEX });
  if ( !GLUtil::CreateFrameBuffer(renderTargetFBODesc, _RenderTargetFBO) )
    return 1;

  GLTextureDesc colorBufferDesc;
  colorBufferDesc._Target         = _ColorBufferTEX._Target;
  colorBufferDesc._Slot           = _ColorBufferTEX._Slot;
  colorBufferDesc._Width          = iRenderWidth;
  colorBufferDesc._Height         = iRenderHeight;
  colorBufferDesc._InternalFormat = _ColorBufferTEX._InternalFormat;
  colorBufferDesc._DataFormat     = _ColorBufferTEX._DataFormat;
  colorBufferDesc._DataType       = _ColorBufferTEX._DataType;
  colorBufferDesc._MinFilter      = GL_LINEAR;
  colorBufferDesc._MagFilter      = GL_LINEAR;
  GLUtil::CreateTexture(colorBufferDesc, _ColorBufferTEX);

  for ( auto & timerIDs : _TimerIDs )
  {
    if ( !timerIDs[0] )
      glGenQueries(1, &timerIDs[0]);
    if ( !timerIDs[1] )
      glGenQueries(1, &timerIDs[1]);
  }
  _TimerWritten.fill(false);

  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::Shutdown
// ----------------------------------------------------------------------------
void GLSoftwarePresenter::Shutdown()
{
  for ( GLsync & fence : _UploadFences )
  {
    if ( fence )
      glDeleteSync(fence);
    fence = nullptr;
  }
  if ( _UploadPBOs[0] || _UploadPBOs[1] )
  {
    glDeleteBuffers(2, _UploadPBOs.data());
    _UploadPBOs = { 0, 0 };
  }
  _UploadPBOSize = 0;

  for ( auto & timerIDs : _TimerIDs )
  {
    if ( timerIDs[0] )
    {
      glDeleteQueries(1, &timerIDs[0]);
      timerIDs[0] = 0;
    }
    if ( timerIDs[1] )
    {
      glDeleteQueries(1, &timerIDs[1]);
      timerIDs[1] = 0;
    }
  }
  _TimerWritten.fill(false);

  GLUtil::DeleteFBO(_RenderTargetFBO);
  GLUtil::DeleteTEX(_RenderTargetTEX);
  GLUtil::DeleteTEX(_ColorBufferTEX);

  _RenderToTextureShader.reset();
  _RenderToScreenShader.reset();
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::RecompileShaders
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::RecompileShaders()
{
  ShaderSource vertexShaderSrc   = Shader::LoadShader(PathUtils::GetShaderPath("vertex_Default.glsl"));
  ShaderSource fragmentShaderSrc = Shader::LoadShader(PathUtils::GetShaderPath("fragment_drawTexture.glsl"));

  ShaderProgram * newShader = ShaderProgram::LoadShaders(vertexShaderSrc, fragmentShaderSrc);
  if ( !newShader )
    return 1;
  _RenderToTextureShader.reset(newShader);

  fragmentShaderSrc = Shader::LoadShader(PathUtils::GetShaderPath("fragment_Postprocess.glsl"));
  newShader = ShaderProgram::LoadShaders(vertexShaderSrc, fragmentShaderSrc);
  if ( !newShader )
    return 1;
  _RenderToScreenShader.reset(newShader);

  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::Resize
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::Resize( int iRenderWidth, int iRenderHeight )
{
  if ( _RenderTargetFBO._Handle )
    GLUtil::ResizeFBO(_RenderTargetFBO, iRenderWidth, iRenderHeight);
  if ( _ColorBufferTEX._Handle )
    GLUtil::ResizeTexture(_ColorBufferTEX, iRenderWidth, iRenderHeight);
  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::UploadColorBuffer
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::UploadColorBuffer( const RGBA8 * iPixels,
                                            int iWidth,
                                            int iHeight,
                                            bool iEnablePBO )
{
  if ( !_ColorBufferTEX._Handle || ( iWidth <= 0 ) || ( iHeight <= 0 ) || !iPixels )
    return 0;

  const size_t expectedSize = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight);

  if ( iEnablePBO )
  {
    const size_t uploadSize = expectedSize * sizeof(RGBA8);
    if ( !_UploadPBOs[0] )
      glGenBuffers(2, _UploadPBOs.data());
    if ( _UploadPBOSize != uploadSize )
    {
      for ( unsigned int index = 0; index < _UploadPBOs.size(); ++index )
      {
        if ( _UploadFences[index] )
        {
          glClientWaitSync(_UploadFences[index], GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
          glDeleteSync(_UploadFences[index]);
          _UploadFences[index] = nullptr;
        }
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, _UploadPBOs[index]);
        glBufferData(GL_PIXEL_UNPACK_BUFFER, uploadSize, nullptr, GL_STREAM_DRAW);
      }
      _UploadPBOSize = uploadSize;
    }

    const unsigned int pboIndex = _UploadPBOIndex++ % 2;
    if ( _UploadFences[pboIndex] )
    {
      glClientWaitSync(_UploadFences[pboIndex], GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
      glDeleteSync(_UploadFences[pboIndex]);
      _UploadFences[pboIndex] = nullptr;
    }

    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, _UploadPBOs[pboIndex]);
    void * mapped = glMapBufferRange(GL_PIXEL_UNPACK_BUFFER, 0, uploadSize, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    if ( !mapped )
    {
      glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
      return 1;
    }
    std::memcpy(mapped, iPixels, uploadSize);
    glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);
    glActiveTexture(GL_TEXTURE0 + _ColorBufferTEX._Slot);
    glBindTexture(_ColorBufferTEX._Target, _ColorBufferTEX._Handle);
    glTexSubImage2D(_ColorBufferTEX._Target, 0, 0, 0, iWidth, iHeight, _ColorBufferTEX._DataFormat, _ColorBufferTEX._DataType, nullptr);
    _UploadFences[pboIndex] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  }
  else if ( !GLUtil::UpdateTexture2D(_ColorBufferTEX, iWidth, iHeight, iPixels) )
  {
    return 1;
  }

  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::PresentToTexture
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::PresentToTexture( int iRenderWidth, int iRenderHeight )
{
  if ( !_RenderToTextureShader )
    return 1;

  _RenderToTextureShader->Use();
  _RenderToTextureShader->SetUniform("u_ImageTexture", static_cast<int>(kSlotColorBuffer));
  _RenderToTextureShader->StopUsing();

  BeginTimer(0);
  glBindFramebuffer(GL_FRAMEBUFFER, _RenderTargetFBO._Handle);
  glViewport(0, 0, iRenderWidth, iRenderHeight);
  GLUtil::ActivateTexture(_ColorBufferTEX);
  GLUtil::ActivateTextures(_RenderTargetFBO);
  _Quad.Render(*_RenderToTextureShader);
  EndTimer(0);

  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::PresentToScreen
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::PresentToScreen( const RenderSettings & iSettings )
{
  if ( !_RenderToScreenShader )
    return 1;

  _RenderToScreenShader->Use();
  _RenderToScreenShader->SetUniform("u_ScreenTexture", static_cast<int>(kSlotRenderTarget));
  _RenderToScreenShader->SetUniform("u_RenderRes", static_cast<float>(iSettings._WindowResolution.x), static_cast<float>(iSettings._WindowResolution.y));
  _RenderToScreenShader->SetUniform("u_Gamma", iSettings._Gamma);
  _RenderToScreenShader->SetUniform("u_Exposure", iSettings._Exposure);
  _RenderToScreenShader->SetUniform("u_ToneMapping", iSettings._ToneMapping);
  _RenderToScreenShader->SetUniform("u_FXAA", ( iSettings._FXAA ? 1 : 0 ));
  _RenderToScreenShader->StopUsing();

  BeginTimer(1);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, iSettings._WindowResolution.x, iSettings._WindowResolution.y);
  GLUtil::ActivateTextures(_RenderTargetFBO);
  _Quad.Render(*_RenderToScreenShader);
  EndTimer(1);

  return 0;
}

// ----------------------------------------------------------------------------
// GLSoftwarePresenter::RenderToFile
// ----------------------------------------------------------------------------
int GLSoftwarePresenter::RenderToFile( const std::filesystem::path & iFilePath,
                                       const RGBA8 * iPixels,
                                       int iRenderWidth,
                                       int iRenderHeight,
                                       const RenderSettings & iSettings )
{
  (void)iPixels;
  (void)iRenderWidth;
  (void)iRenderHeight;
  if ( !_RenderToScreenShader )
    return 1;

  GLFrameBuffer temporaryFBO;
  GLTexture temporaryTEX = { 0, GL_TEXTURE_2D, kSlotTemporary };

  GLTextureDesc tempDesc;
  tempDesc._Target         = temporaryTEX._Target;
  tempDesc._Slot           = temporaryTEX._Slot;
  tempDesc._Width          = iSettings._WindowResolution.x;
  tempDesc._Height         = iSettings._WindowResolution.y;
  tempDesc._InternalFormat = GL_RGBA32F;
  tempDesc._DataFormat     = GL_RGBA;
  tempDesc._DataType       = GL_FLOAT;
  tempDesc._MinFilter      = GL_LINEAR;
  tempDesc._MagFilter      = GL_LINEAR;
  GLUtil::CreateTexture(tempDesc, temporaryTEX);

  GLFrameBufferDesc tempFBODesc;
  tempFBODesc._Attachments.push_back({ GL_COLOR_ATTACHMENT0, &temporaryTEX });
  if ( !GLUtil::CreateFrameBuffer(tempFBODesc, temporaryFBO) )
  {
    GLUtil::DeleteTEX(temporaryTEX);
    return 1;
  }

  glBindFramebuffer(GL_FRAMEBUFFER, temporaryFBO._Handle);
  glViewport(0, 0, iSettings._WindowResolution.x, iSettings._WindowResolution.y);
  glActiveTexture(GL_TEX_UNIT(temporaryTEX));
  glBindTexture(GL_TEXTURE_2D, temporaryTEX._Handle);
  GLUtil::ActivateTextures(_RenderTargetFBO);
  _Quad.Render(*_RenderToScreenShader);

  const int w = iSettings._WindowResolution.x;
  const int h = iSettings._WindowResolution.y;
  std::vector<unsigned char> frameData(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
  glActiveTexture(GL_TEX_UNIT(temporaryTEX));
  glBindTexture(GL_TEXTURE_2D, temporaryTEX._Handle);
  glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, frameData.data());
  stbi_flip_vertically_on_write(true);
  const int saved = stbi_write_png(iFilePath.string().c_str(), w, h, 4, frameData.data(), w * 4);

  if ( saved && fs::exists(iFilePath) )
    std::cout << "Frame saved in " << fs::absolute(iFilePath) << std::endl;
  else
    std::cout << "ERROR : Failed to save screen capture in " << fs::absolute(iFilePath) << std::endl;

  GLUtil::DeleteFBO(temporaryFBO);
  GLUtil::DeleteTEX(temporaryTEX);
  return saved ? 0 : 1;
}

// ----------------------------------------------------------------------------
// GPU Timer Queries
// ----------------------------------------------------------------------------
void GLSoftwarePresenter::BeginTimer( int iTimerSlot )
{
  if ( ( iTimerSlot < 0 ) || ( iTimerSlot >= 2 ) || !_TimerIDs[iTimerSlot][0] )
    return;
  _TimerWritten[iTimerSlot] = true;
#if defined(__APPLE__)
  glBeginQuery(GL_TIME_ELAPSED, _TimerIDs[iTimerSlot][0]);
#else
  glQueryCounter(_TimerIDs[iTimerSlot][0], GL_TIMESTAMP);
#endif
}

void GLSoftwarePresenter::EndTimer( int iTimerSlot )
{
  if ( ( iTimerSlot < 0 ) || ( iTimerSlot >= 2 ) || !_TimerIDs[iTimerSlot][0] )
    return;
#if defined(__APPLE__)
  glEndQuery(GL_TIME_ELAPSED);
#else
  if ( _TimerIDs[iTimerSlot][1] )
    glQueryCounter(_TimerIDs[iTimerSlot][1], GL_TIMESTAMP);
#endif
}

double GLSoftwarePresenter::ReadTimer( int iTimerSlot )
{
  if ( ( iTimerSlot < 0 ) || ( iTimerSlot >= 2 ) || !_TimerWritten[iTimerSlot] || !_TimerIDs[iTimerSlot][0] )
    return 0.0;

  GLuint64 startTime = 0, endTime = 0, executionTime = 0;
  GLint resultAvailable = 0;
#if defined(__APPLE__)
  while ( !resultAvailable )
    glGetQueryObjectiv(_TimerIDs[iTimerSlot][0], GL_QUERY_RESULT_AVAILABLE, &resultAvailable);
  glGetQueryObjectui64v(_TimerIDs[iTimerSlot][0], GL_QUERY_RESULT, &executionTime);
#else
  while ( !resultAvailable )
    glGetQueryObjectiv(_TimerIDs[iTimerSlot][0], GL_QUERY_RESULT_AVAILABLE, &resultAvailable);
  glGetQueryObjectui64v(_TimerIDs[iTimerSlot][0], GL_QUERY_RESULT, &startTime);
  resultAvailable = 0;
  while ( !resultAvailable )
    glGetQueryObjectiv(_TimerIDs[iTimerSlot][1], GL_QUERY_RESULT_AVAILABLE, &resultAvailable);
  glGetQueryObjectui64v(_TimerIDs[iTimerSlot][1], GL_QUERY_RESULT, &endTime);
  executionTime = ( endTime >= startTime ) ? ( endTime - startTime ) : 0;
#endif
  return executionTime / 1e9;
}

void GLSoftwarePresenter::UpdateTimings( double & oCopyToRenderTargetSec, double & oCompositeScreenSec )
{
  oCopyToRenderTargetSec = _TimerWritten[0] ? ReadTimer(0) : 0.0;
  oCompositeScreenSec    = _TimerWritten[1] ? ReadTimer(1) : 0.0;
}

} // namespace RTRT::Render
