#ifndef _Hal_MovementGymBuilder_
#define _Hal_MovementGymBuilder_

#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>

#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalMovementGymBuilder
// Builds Greybox_01_MovementGym using 100% procedural RTRT GreyboxPrimitives:
//   Station 1: Step-Height Ladder (0.15 m, 0.30 m, 0.44 m walkable, 0.55 m wall)
//   Station 2: Slope Ramp Battery (15°, 30°, 45° walkable, 52° steep slide)
//   Station 3: 12 m Multi-Tier Drop Tower (0 fall damage & air control)
//   Station 4: Crouch Vent (1.15 m clearance) & Monumental Greybox Arch
//   Station 5: Rocket-Jump Vertical Meter Wall (3 m / 5 m / 7 m / 10 m ledges)
//   Station 6: Timed Figure-8 Kiting Track (8 ordered emerald checkpoints)
// ----------------------------------------------------------------------------
bool BuildMovementGymWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets );

bool SaveMovementGymAsset( const std::string & iFilePath );

} // namespace Hal

#endif /* _Hal_MovementGymBuilder_ */
