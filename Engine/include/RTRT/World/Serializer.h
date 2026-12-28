#ifndef _RTRT_World_Serializer_
#define _RTRT_World_Serializer_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include <string>

namespace RTRT::World
{

// ----------------------------------------------------------------------------
// Serializer
// JSON persistence for .world.json worlds, .prefab.json entity subtrees, and
// zero-disk in-memory Play-In-Editor (PIE) snapshots.
// ----------------------------------------------------------------------------
class Serializer
{
public:
  static bool SaveWorld( const std::string & iFilePath,
                         const EntityWorld & iWorld,
                         const Assets::Registry & iAssets );

  static bool LoadWorld( const std::string & iFilePath,
                         EntityWorld & oWorld,
                         Assets::Registry & ioAssets );

  static bool SaveWorldToString( const EntityWorld & iWorld,
                                 const Assets::Registry & iAssets,
                                 std::string & oJsonString );

  static bool LoadWorldFromString( const std::string & iJsonString,
                                   EntityWorld & oWorld,
                                   Assets::Registry & ioAssets );

  static bool SavePrefab( const std::string & iFilePath,
                          Core::EntityHandle iRootEntity,
                          const EntityWorld & iWorld,
                          const Assets::Registry & iAssets );

  static Core::EntityHandle InstantiatePrefab( const std::string & iFilePath,
                                               EntityWorld & ioWorld,
                                               Assets::Registry & ioAssets,
                                               Core::EntityHandle iParent = Core::EntityHandle::Invalid() );

  static bool SavePrefabToString( Core::EntityHandle iRootEntity,
                                  const EntityWorld & iWorld,
                                  const Assets::Registry & iAssets,
                                  std::string & oJsonString );

  static Core::EntityHandle InstantiatePrefabFromString(
    const std::string & iJsonString,
    EntityWorld & ioWorld,
    Assets::Registry & ioAssets,
    Core::EntityHandle iParent = Core::EntityHandle::Invalid() );
};

} // namespace RTRT::World

#endif /* _RTRT_World_Serializer_ */
