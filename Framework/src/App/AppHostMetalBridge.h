#ifndef _RTRT_Framework_AppHostMetalBridge_
#define _RTRT_Framework_AppHostMetalBridge_

#include <cstdint>

struct ImDrawData;

namespace RTRT::Framework
{

bool AppHostMetal_InitImGui( void * iMtlDevice );
void AppHostMetal_ShutdownImGui();
void AppHostMetal_NewFrameImGui( uint32_t iColorPixelFormat );
void AppHostMetal_RenderImGui( ImDrawData * iDrawData, void * iMtlCommandBuffer, void * iMtlRenderEncoder );

} // namespace RTRT::Framework

#endif // _RTRT_Framework_AppHostMetalBridge_
