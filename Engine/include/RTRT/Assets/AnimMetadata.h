#ifndef _RTRT_Assets_AnimMetadata_
#define _RTRT_Assets_AnimMetadata_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>

#include <string>
#include <vector>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// AnimMetadata
// JSON sidecar (.animmeta.json) persistence for SkeletonSockets & AnimEvents
// so re-exporting .glb/.gltf models never overwrites socket/event authoring.
// ----------------------------------------------------------------------------
class AnimMetadata
{
public:
  static bool SaveToString( const Registry & iAssets,
                            const std::vector<Core::SkeletonHandle> & iSkeletons,
                            const std::vector<Core::AnimClipHandle> & iClips,
                            std::string & oJsonString );

  static bool LoadFromString( const std::string & iJsonString,
                              Registry & ioAssets );

  static bool SaveSidecarFile( const std::string & iFilePath,
                               const Registry & iAssets,
                               const std::vector<Core::SkeletonHandle> & iSkeletons,
                               const std::vector<Core::AnimClipHandle> & iClips );

  static bool LoadSidecarFile( const std::string & iFilePath,
                               Registry & ioAssets );
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_AnimMetadata_ */
