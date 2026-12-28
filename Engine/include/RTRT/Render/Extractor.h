#ifndef _RTRT_Render_Extractor_
#define _RTRT_Render_Extractor_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Render/FramePacket.h>
#include <RTRT/World/EntityWorld.h>

#include <cstdint>
#include <unordered_map>

namespace RTRT
{
class Scene;
class Renderer;
}

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Extractor
// Consumes EntityWorld + Assets::Registry dirty deltas into a backend-neutral
// FramePacket, and provides a Phase 1 SyncToLegacyScene bridge for existing
// OpenGL renderers.
// ----------------------------------------------------------------------------
class Extractor
{
public:
  Extractor() = default;
  ~Extractor() = default;

  void Extract( World::EntityWorld & ioWorld,
                Assets::Registry & ioAssets,
                FramePacket & oPacket );

  // Phase 1 transitional adapter: applies FramePacket deltas onto legacy RTRT::Scene.
  void SyncToLegacyScene( const FramePacket & iPacket,
                          const World::EntityWorld & iWorld,
                          const Assets::Registry & iAssets,
                          Scene & ioLegacyScene,
                          Renderer * ioRenderer = nullptr );

  void ResetLegacyMapping();
  int  GetLegacyInstanceId( Core::EntityHandle iEntity ) const noexcept;

private:
  int ResolveOrUploadLegacyTexture( Core::TextureHandle iHandle, const Assets::Registry & iAssets, Scene & ioLegacyScene );
  int ResolveOrUploadLegacyMaterial( Core::MaterialHandle iHandle, const Assets::Registry & iAssets, Scene & ioLegacyScene );
  int ResolveOrUploadLegacyMesh( Core::MeshHandle iHandle, const Assets::Registry & iAssets, Scene & ioLegacyScene );

  uint64_t _FrameCounter         = 0u;
  bool     _HasSyncedWorldLights = false;

  std::unordered_map<Core::TextureHandle, int>  _TexToLegacyId;
  std::unordered_map<Core::MaterialHandle, int> _MatToLegacyId;
  std::unordered_map<Core::MeshHandle, int>     _MeshToLegacyId;
  std::unordered_map<Core::EntityHandle, int>   _EntityToLegacyInstId;
  std::unordered_map<Core::EntityHandle, int>   _SkinnedEntityToLegacyMeshId; // per-entity posed mesh copies
  std::unordered_map<Core::EntityHandle, Core::MeshHandle> _SkinnedEntityLegacyMeshSrc;
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_Extractor_ */
