#ifndef _Hal_World_
#define _Hal_World_

#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include <string>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalWorld Helpers
// Registers Humorless Hal custom SparseSet component pools + JSON hooks onto
// an RTRT EntityWorld and resolves project-relative runtime asset paths.
// ----------------------------------------------------------------------------
void RegisterHalComponentPools( RTRT::World::EntityWorld & ioWorld );

RTRT::Core::EntityHandle FindPlayerSpawnEntity( const RTRT::World::EntityWorld & iWorld );

std::string ResolveHalPath( const std::string & iRelativePath );

} // namespace Hal

#endif /* _Hal_World_ */
