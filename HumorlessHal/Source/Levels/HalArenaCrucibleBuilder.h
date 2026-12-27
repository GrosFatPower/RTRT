#ifndef _Hal_ArenaCrucibleBuilder_
#define _Hal_ArenaCrucibleBuilder_

#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>

#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalArenaCrucibleBuilder
// Builds Greybox_03_ArenaCrucible (120 m x 120 m horde validation courtyard):
//   - Central stepped obelisk plinth + encounter start trigger
//   - 12 colonnade sightline-breaking / Minotaur bullfight pillars
//   - West & East elevated side terraces (4 m high) w/ 30° ramps
//   - 4 perimeter spawn alcoves with cyan sliding lock-in gates
//   - Respawning perimeter ammo/HP/armor depots
//   - Deadpan "+2 HP bait pill" trap alcove flanked by a rocket crate
// ----------------------------------------------------------------------------
bool BuildArenaCrucibleWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets );

bool BakeAndSaveArenaCrucible( const std::string & iWorldPath, const std::string & iFlowPath );

} // namespace Hal

#endif /* _Hal_ArenaCrucibleBuilder_ */
