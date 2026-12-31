#include "App/AppHostMetalBridge.h"

#if defined(RTRT_HAS_METAL) && RTRT_HAS_METAL

#import <Metal/Metal.h>
#include "imgui.h"
#include "backends/imgui_impl_metal.h"

namespace RTRT::Framework
{

namespace
{
id<MTLDevice>  gImGuiMtlDevice   = nil;
id<MTLTexture> gImGuiFormatTex   = nil;
uint32_t       gImGuiFormatValue = 0u;
} // namespace

bool AppHostMetal_InitImGui( void * iMtlDevice )
{
  if ( !iMtlDevice )
    return false;
  gImGuiMtlDevice = reinterpret_cast<id<MTLDevice>>(iMtlDevice);
  return ImGui_ImplMetal_Init(gImGuiMtlDevice);
}

void AppHostMetal_UpdateTexture( ImTextureData * ioTexture )
{
  ImGui_ImplMetal_UpdateTexture(ioTexture);
}

void AppHostMetal_ShutdownImGui()
{
  ImGui_ImplMetal_Shutdown();
  if ( gImGuiFormatTex != nil )
  {
    [gImGuiFormatTex release];
    gImGuiFormatTex = nil;
  }
  gImGuiFormatValue = 0u;
  gImGuiMtlDevice   = nil;
}

void AppHostMetal_NewFrameImGui( uint32_t iColorPixelFormat )
{
  if ( !gImGuiMtlDevice )
    return;

  @autoreleasepool
  {
    if ( ( gImGuiFormatTex == nil ) || ( gImGuiFormatValue != iColorPixelFormat ) )
    {
      if ( gImGuiFormatTex != nil )
      {
        [gImGuiFormatTex release];
        gImGuiFormatTex = nil;
      }
      MTLTextureDescriptor * td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:static_cast<MTLPixelFormat>(iColorPixelFormat)
                                                                                     width:1
                                                                                    height:1
                                                                                 mipmapped:NO];
      td.usage       = MTLTextureUsageRenderTarget;
      td.storageMode = MTLStorageModePrivate;
      gImGuiFormatTex   = [gImGuiMtlDevice newTextureWithDescriptor:td];
      gImGuiFormatValue = iColorPixelFormat;
    }

    MTLRenderPassDescriptor * rpd = [MTLRenderPassDescriptor renderPassDescriptor];
    rpd.colorAttachments[0].texture = gImGuiFormatTex;
    ImGui_ImplMetal_NewFrame(rpd);
  }
}

void AppHostMetal_RenderImGui( ImDrawData * iDrawData, void * iMtlCommandBuffer, void * iMtlRenderEncoder )
{
  if ( !iDrawData || !iMtlCommandBuffer || !iMtlRenderEncoder )
    return;
  @autoreleasepool
  {
    ImGui_ImplMetal_RenderDrawData(
      iDrawData,
      reinterpret_cast<id<MTLCommandBuffer>>(iMtlCommandBuffer),
      reinterpret_cast<id<MTLRenderCommandEncoder>>(iMtlRenderEncoder));
  }
}

} // namespace RTRT::Framework

#endif // RTRT_HAS_METAL
