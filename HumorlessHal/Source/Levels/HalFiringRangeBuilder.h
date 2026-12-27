#ifndef _Hal_FiringRangeBuilder_
#define _Hal_FiringRangeBuilder_

#include <RTRT/Assets/Registry.h>
#include <RTRT/World/EntityWorld.h>

#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalFiringRangeBuilder
// Builds Greybox_02_FiringRange using 100% procedural RTRT GreyboxPrimitives:
//   - Distance-marked lanes (5 m, 15 m, 30 m, 60 m) w/ Armored & Unarmored dummies
//   - Overkill gib cluster (5 light dummies) & 2-target Laser Repeater pierce lane
//   - Angled 45° bank-shot wall bay shielding a dummy for Bounce Grenades
//   - Rocket-jump meter wall & self-damage calibration bay
//   - Respawning pickup / Overcharge / Dual-Pistol / Full-Restock pedestal row
// ----------------------------------------------------------------------------
bool BuildFiringRangeWorld( RTRT::World::EntityWorld & ioWorld, RTRT::Assets::Registry & ioAssets );

bool SaveFiringRangeAsset( const std::string & iFilePath );

} // namespace Hal

#endif /* _Hal_FiringRangeBuilder_ */
