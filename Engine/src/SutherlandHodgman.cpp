#include "SutherlandHodgman.h"

namespace RTRT
{

// ----------------------------------------------------------------------------
// ClipPlane
// ----------------------------------------------------------------------------
void SutherlandHodgman::ClipPlane( uint32_t iClipPlane, const Polygon & iInPolygon, Polygon & oOutPolygon, Predicate iIsInside, Clip iClip )
{
  oOutPolygon.Clear();

  const int nbPoints = iInPolygon.Size();
  // For each edge/segment
  for ( int i = 0, j = 1; i < nbPoints; ++i, ++j )
  {
    if ( nbPoints == j )
      j = 0;

    const Polygon::Point & pA = iInPolygon[i]; // Point A on the segment
    const Polygon::Point & pB = iInPolygon[j]; // Point B on the segment

    const bool aInside = iIsInside(pA._Pos);
    const bool bInside = iIsInside(pB._Pos);

    if ( aInside && bInside )
    {
      oOutPolygon.Add(pB);
    }
    else if ( aInside != bInside )
    {
      const float t = Point2PlaneDistance(iClipPlane, pA._Pos, pB._Pos);

      Polygon::Point pNew;
      pNew._Pos       = glm::mix(pA._Pos, pB._Pos, t);             // aPos * (1 - t) + bPos * t
      pNew._Distances = glm::mix(pA._Distances, pB._Distances, t); // aDist * (1 - t) + bDist * t
      iClip(pNew._Pos);

      if ( aInside )
      {
        oOutPolygon.Add(pNew);
      }
      else
      {
        oOutPolygon.Add(pNew);
        oOutPolygon.Add(pB);
      }
    }
  }
}

// ----------------------------------------------------------------------------
// ClipTriangle
// ----------------------------------------------------------------------------
Polygon SutherlandHodgman::ClipTriangle( const Vec4 & iV0, const Vec4 & iV1, const Vec4 & iV2, uint32_t iClipCode )
{
  Polygon polyA;
  Polygon polyB;
  polyA.SetFromTriangle(iV0, iV1, iV2);

  Polygon * cur  = &polyA;
  Polygon * next = &polyB;

  auto clipAgainstPlane = [&]( uint32_t iPlaneBit, Predicate iIsInside, Clip iClip )
  {
    if ( ( iClipCode & iPlaneBit ) && ( cur -> Size() > 0 ) )
    {
      ClipPlane(iPlaneBit, *cur, *next, iIsInside, iClip);
      std::swap(cur, next);
    }
  };

  // ===================================================================== //

  clipAgainstPlane(
    LEFT_BIT,
    []( const glm::vec4 & v ) { return v.x >= -v.w; },
    []( glm::vec4 & v ) { v.x = -v.w; });

  clipAgainstPlane(
    RIGHT_BIT,
    []( const glm::vec4 & v ) { return v.x <= v.w; },
    []( glm::vec4 & v ) { v.x = v.w; });

  // ===================================================================== //

  clipAgainstPlane(
    BOTTOM_BIT,
    []( const glm::vec4 & v ) { return v.y >= -v.w; },
    []( glm::vec4 & v ) { v.y = -v.w; });

  clipAgainstPlane(
    TOP_BIT,
    []( const glm::vec4 & v ) { return v.y <= v.w; },
    []( glm::vec4 & v ) { v.y = v.w; });

  // ===================================================================== //

  clipAgainstPlane(
    NEAR_BIT,
    []( const glm::vec4 & v ) { return v.z >= -v.w; },
    []( glm::vec4 & v ) { v.z = -v.w; });

  clipAgainstPlane(
    FAR_BIT,
    []( const glm::vec4 & v ) { return v.z <= v.w; },
    []( glm::vec4 & v ) { v.z = v.w; });

  // ===================================================================== //

  for ( int i = 0; i < cur -> Size(); ++i )
  {
    if ( ( *cur )[i]._Pos.w <= 0.f ) // ? -1.f
    {
      cur -> Clear();
      break;
    }
  }

  return *cur;
}

}
