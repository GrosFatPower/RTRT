#ifndef _RTRT_Assets_GreyboxPrimitives_
#define _RTRT_Assets_GreyboxPrimitives_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <cstdint>
#include <string>

namespace RTRT::Assets::GreyboxPrimitives
{

// ----------------------------------------------------------------------------
// Canonical URI Builders ("greybox://...")
// Allows procedural blockout meshes/materials to round-trip through .world.json
// and Play-In-Editor snapshots without writing temporary mesh files to disk.
// ----------------------------------------------------------------------------
std::string MakeBoxUri( const Vec3 & iSize );
std::string MakeRampUri( float iWidth, float iHeight, float iDepth );
std::string MakeStairsUri( float iWidth, float iHeight, float iDepth, uint32_t iSteps );
std::string MakeCylinderUri( float iRadius, float iHeight, uint32_t iSides = 24u );
std::string MakeArchUri( float iWidth,
                         float iHeight,
                         float iDepth,
                         float iOpeningWidth,
                         float iOpeningHeight,
                         uint32_t iSides = 16u );
std::string MakeSphereUri( float iRadius,
                           uint32_t iSlices = 64u,
                           uint32_t iStacks = 32u,
                           const Vec2 & iUvScale = Vec2(2.0f, 1.0f) );
std::string MakeMetricGridTexUri( const Vec3 & iBaseColor, float iSubGridM = 1.0f, float iMajorGridM = 5.0f );
std::string MakeMetricGridMatUri( const Vec3 & iBaseColor, float iSubGridM = 1.0f, float iMajorGridM = 5.0f );

// ----------------------------------------------------------------------------
// Procedural Mesh & Material Generators (World-Space 1 UV = 1.0 m Metric Grid)
// ----------------------------------------------------------------------------
Core::MeshHandle     GetOrCreateBox( Registry & ioAssets, const Vec3 & iSize );
Core::MeshHandle     GetOrCreateRamp( Registry & ioAssets, float iWidth, float iHeight, float iDepth );
Core::MeshHandle     GetOrCreateStairs( Registry & ioAssets, float iWidth, float iHeight, float iDepth, uint32_t iSteps );
Core::MeshHandle     GetOrCreateCylinder( Registry & ioAssets, float iRadius, float iHeight, uint32_t iSides = 24u );
Core::MeshHandle     GetOrCreateArch( Registry & ioAssets,
                                      float iWidth,
                                      float iHeight,
                                      float iDepth,
                                      float iOpeningWidth,
                                      float iOpeningHeight,
                                      uint32_t iSides = 16u );

Core::MeshHandle     GetOrCreateSphere( Registry & ioAssets,
                                        float iRadius,
                                        uint32_t iSlices = 64u,
                                        uint32_t iStacks = 32u,
                                        const Vec2 & iUvScale = Vec2(2.0f, 1.0f) );

Core::TextureHandle  GetOrCreateMetricGridTexture( Registry & ioAssets,
                                                   const Vec3 & iBaseColor,
                                                   float iSubGridM = 1.0f,
                                                   float iMajorGridM = 5.0f );

Core::MaterialHandle GetOrCreateMetricGridMaterial( Registry & ioAssets,
                                                    const Vec3 & iBaseColor,
                                                    float iSubGridM = 1.0f,
                                                    float iMajorGridM = 5.0f );

// Parses and populates any "greybox://..." mesh, texture, or material URI in ioAssets.
bool TryResolveProceduralUri( const std::string & iUri, Registry & ioAssets );

// Rebuilds/assigns RenderableComponent (and auto ColliderComponent when enabled)
// on an entity carrying World::GreyboxBrushComponent.
bool SyncEntityGreyboxBrush( World::EntityWorld & ioWorld,
                             Registry & ioAssets,
                             Core::EntityHandle iEntity );

} // namespace RTRT::Assets::GreyboxPrimitives

#endif /* _RTRT_Assets_GreyboxPrimitives_ */
