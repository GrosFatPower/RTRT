// Shared clip-space conversion helper (canonical Vulkan Y-down NDC -> active backend clip space)

module ClipSpace;

public float4 ClipPosToApi( float4 iClipPos )
{
#if defined(RTRT_BACKEND_METAL)
  return float4(iClipPos.x, -iClipPos.y, iClipPos.z, iClipPos.w);
#else
  return iClipPos;
#endif
}
