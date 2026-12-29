#include "UI/HalHudIcons.h"

#include "imgui.h"

#include <algorithm>
#include <initializer_list>

namespace Hal
{

namespace
{

constexpr float kWeaponAspect   = 2.2f;
constexpr float kSquareAspect   = 1.0f;

// ----------------------------------------------------------------------------
// Primitive Push Helpers
// ----------------------------------------------------------------------------
void PushRect( std::vector<HalHudIconPrimitive> & ioPrims,
               HalHudColorRole iRole,
               float iMinX, float iMinY, float iMaxX, float iMaxY,
               float iRounding = 0.0f )
{
  HalHudIconPrimitive p;
  p._Type       = HalHudPrimType::RoundedRect;
  p._Role       = iRole;
  p._Points[0]  = Vec2(iMinX, iMinY);
  p._Points[1]  = Vec2(iMaxX, iMaxY);
  p._PointCount = 2u;
  p._Radius     = iRounding;
  ioPrims.push_back(p);
}

void PushPoly( std::vector<HalHudIconPrimitive> & ioPrims,
               HalHudColorRole iRole,
               std::initializer_list<Vec2> iVerts )
{
  HalHudIconPrimitive p;
  p._Type = HalHudPrimType::ConvexPoly;
  p._Role = iRole;
  uint32_t idx = 0u;
  for ( const Vec2 & v : iVerts )
  {
    if ( idx >= 8u )
      break;
    p._Points[idx++] = v;
  }
  p._PointCount = idx;
  ioPrims.push_back(p);
}

void PushCircleFilled( std::vector<HalHudIconPrimitive> & ioPrims,
                       HalHudColorRole iRole,
                       float iCx, float iCy, float iRadius )
{
  HalHudIconPrimitive p;
  p._Type       = HalHudPrimType::CircleFilled;
  p._Role       = iRole;
  p._Points[0]  = Vec2(iCx, iCy);
  p._PointCount = 1u;
  p._Radius     = iRadius;
  ioPrims.push_back(p);
}

void PushCircleStroke( std::vector<HalHudIconPrimitive> & ioPrims,
                       HalHudColorRole iRole,
                       float iCx, float iCy, float iRadius, float iThickness )
{
  HalHudIconPrimitive p;
  p._Type       = HalHudPrimType::CircleStroke;
  p._Role       = iRole;
  p._Points[0]  = Vec2(iCx, iCy);
  p._PointCount = 1u;
  p._Radius     = iRadius;
  p._Thickness  = iThickness;
  ioPrims.push_back(p);
}

void PushLine( std::vector<HalHudIconPrimitive> & ioPrims,
               HalHudColorRole iRole,
               float iX0, float iY0, float iX1, float iY1, float iThickness )
{
  HalHudIconPrimitive p;
  p._Type       = HalHudPrimType::Line;
  p._Role       = iRole;
  p._Points[0]  = Vec2(iX0, iY0);
  p._Points[1]  = Vec2(iX1, iY1);
  p._PointCount = 2u;
  p._Thickness  = iThickness;
  ioPrims.push_back(p);
}

// ----------------------------------------------------------------------------
// Transform helper for Dual Pistols compositing
// ----------------------------------------------------------------------------
void AppendTransformed( std::vector<HalHudIconPrimitive> & ioDst,
                        const std::vector<HalHudIconPrimitive> & iSrc,
                        Vec2 iOffset,
                        float iScale,
                        float iMaxX,
                        float iMaxY,
                        bool iForceSecondaryForPrimary )
{
  const Vec2 pivot(1.1f, 0.5f);
  for ( HalHudIconPrimitive p : iSrc )
  {
    if ( iForceSecondaryForPrimary && ( p._Role == HalHudColorRole::Primary ) )
      p._Role = HalHudColorRole::Secondary;

    for ( uint32_t i = 0u; i < p._PointCount; ++i )
    {
      const Vec2 rel = ( p._Points[i] - pivot ) * iScale + pivot + iOffset;
      p._Points[i].x = std::clamp(rel.x, 0.0f, iMaxX);
      p._Points[i].y = std::clamp(rel.y, 0.0f, iMaxY);
    }
    p._Radius    *= iScale;
    p._Thickness *= iScale;
    ioDst.push_back(p);
  }
}

uint32_t DeriveSecondaryColor( uint32_t iPrimaryCol ) noexcept
{
  const uint32_t r = ( iPrimaryCol >> IM_COL32_R_SHIFT ) & 0xFFu;
  const uint32_t g = ( iPrimaryCol >> IM_COL32_G_SHIFT ) & 0xFFu;
  const uint32_t b = ( iPrimaryCol >> IM_COL32_B_SHIFT ) & 0xFFu;
  const uint32_t a = ( iPrimaryCol >> IM_COL32_A_SHIFT ) & 0xFFu;

  const uint32_t avg = ( r + g + b ) / 3u;
  const uint32_t nr  = static_cast<uint32_t>(( r * 0.70f + avg * 0.12f ) * 0.90f);
  const uint32_t ng  = static_cast<uint32_t>(( g * 0.70f + avg * 0.12f ) * 0.90f);
  const uint32_t nb  = static_cast<uint32_t>(( b * 0.70f + avg * 0.12f ) * 0.90f);
  return IM_COL32(nr, ng, nb, a);
}

// ----------------------------------------------------------------------------
// Weapon Silhouette Builders (aspect = 2.2 x 1.0, pointing +X)
// ----------------------------------------------------------------------------
void BuildSinglePistol( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Angled ergonomic grip
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(0.54f, 0.44f),
    Vec2(0.84f, 0.44f),
    Vec2(0.73f, 0.88f),
    Vec2(0.41f, 0.88f)
  });
  // Magazine baseplate
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.39f, 0.85f, 0.75f, 0.93f, 0.02f);

  // Trigger guard & trigger
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.83f, 0.56f, 1.12f, 0.56f, 0.045f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 1.12f, 0.56f, 1.17f, 0.40f, 0.045f);
  PushLine(ioPrims, HalHudColorRole::Primary,   0.92f, 0.42f, 0.96f, 0.52f, 0.032f);

  // Lower dust cover / tactical rail
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.56f, 0.36f, 1.62f, 0.45f, 0.02f);
  PushRect(ioPrims, HalHudColorRole::Cutout,    1.28f, 0.41f, 1.34f, 0.44f, 0.0f);
  PushRect(ioPrims, HalHudColorRole::Cutout,    1.40f, 0.41f, 1.46f, 0.44f, 0.0f);

  // Beavertail & hammer spur
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.45f, 0.45f),
    Vec2(0.58f, 0.35f),
    Vec2(0.60f, 0.46f),
    Vec2(0.48f, 0.48f)
  });
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.49f, 0.25f),
    Vec2(0.57f, 0.16f),
    Vec2(0.63f, 0.25f)
  });

  // Heavy upper slide
  PushRect(ioPrims, HalHudColorRole::Primary, 0.54f, 0.16f, 1.72f, 0.38f, 0.03f);
  // Muzzle barrel tip
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.70f, 0.20f, 1.80f, 0.34f, 0.015f);

  // Rear & front iron sights
  PushRect(ioPrims, HalHudColorRole::Primary, 0.59f, 0.10f, 0.69f, 0.17f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Primary, 1.60f, 0.10f, 1.68f, 0.17f, 0.01f);

  // Ejection port cutout & rear slide serrations
  PushRect(ioPrims, HalHudColorRole::Cutout, 0.99f, 0.19f, 1.24f, 0.28f, 0.015f);
  PushLine(ioPrims, HalHudColorRole::Cutout, 0.64f, 0.21f, 0.61f, 0.34f, 0.025f);
  PushLine(ioPrims, HalHudColorRole::Cutout, 0.72f, 0.21f, 0.69f, 0.34f, 0.025f);
  PushLine(ioPrims, HalHudColorRole::Cutout, 0.80f, 0.21f, 0.77f, 0.34f, 0.025f);

  // Grip texture cutout panel
  PushPoly(ioPrims, HalHudColorRole::Cutout, {
    Vec2(0.58f, 0.52f),
    Vec2(0.73f, 0.52f),
    Vec2(0.65f, 0.80f),
    Vec2(0.50f, 0.80f)
  });
}

void BuildShotgun( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Flared shoulder buttstock
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.08f, 0.48f),
    Vec2(0.52f, 0.42f),
    Vec2(0.54f, 0.60f),
    Vec2(0.10f, 0.84f)
  });
  // Buttpad trim
  PushLine(ioPrims, HalHudColorRole::Primary, 0.08f, 0.49f, 0.10f, 0.83f, 0.045f);

  // Angled stock wrist
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.49f, 0.43f),
    Vec2(0.74f, 0.34f),
    Vec2(0.76f, 0.51f),
    Vec2(0.52f, 0.60f)
  });

  // Trigger guard
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.62f, 0.56f, 0.84f, 0.56f, 0.036f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.84f, 0.56f, 0.87f, 0.44f, 0.036f);
  PushLine(ioPrims, HalHudColorRole::Primary,   0.71f, 0.46f, 0.74f, 0.54f, 0.025f);

  // External hammer spurs
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.68f, 0.32f),
    Vec2(0.74f, 0.21f),
    Vec2(0.81f, 0.32f)
  });

  // Break-action receiver block
  PushRect(ioPrims, HalHudColorRole::Primary, 0.71f, 0.29f, 1.04f, 0.49f, 0.025f);
  PushLine(ioPrims, HalHudColorRole::Cutout,  1.00f, 0.30f, 1.00f, 0.48f, 0.022f);

  // Chunky wooden forend
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(1.03f, 0.39f),
    Vec2(1.52f, 0.39f),
    Vec2(1.48f, 0.51f),
    Vec2(1.03f, 0.51f)
  });

  // Twin side-by-side heavy barrels
  PushRect(ioPrims, HalHudColorRole::Primary, 1.03f, 0.25f, 2.11f, 0.41f, 0.015f);
  // Muzzle band
  PushRect(ioPrims, HalHudColorRole::Secondary, 2.02f, 0.24f, 2.11f, 0.42f, 0.01f);
  // Front bead sight
  PushCircleFilled(ioPrims, HalHudColorRole::Primary, 2.05f, 0.21f, 0.032f);
  // Horizontal groove separating top rib / barrels
  PushLine(ioPrims, HalHudColorRole::Cutout, 1.05f, 0.33f, 2.02f, 0.33f, 0.028f);
}

void BuildMinigun( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Rear spade grip strut
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.14f, 0.38f, 0.14f, 0.62f, 0.055f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.14f, 0.40f, 0.28f, 0.40f, 0.045f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.14f, 0.60f, 0.28f, 0.60f, 0.045f);

  // Under-slung rotary ammo drum
  PushCircleFilled(ioPrims, HalHudColorRole::Secondary, 0.68f, 0.72f, 0.21f);
  PushCircleFilled(ioPrims, HalHudColorRole::Cutout,    0.68f, 0.72f, 0.075f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.56f, 0.56f, 0.80f, 0.64f, 0.01f);

  // Top chainsaw carry handle
  PushRect(ioPrims, HalHudColorRole::Primary,   0.46f, 0.12f, 1.02f, 0.20f, 0.03f);
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.42f, 0.33f),
    Vec2(0.50f, 0.16f),
    Vec2(0.58f, 0.16f),
    Vec2(0.52f, 0.33f)
  });
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.94f, 0.16f),
    Vec2(1.02f, 0.16f),
    Vec2(1.08f, 0.33f),
    Vec2(0.98f, 0.33f)
  });

  // Heavy motor receiver housing
  PushRect(ioPrims, HalHudColorRole::Primary, 0.26f, 0.31f, 0.92f, 0.63f, 0.04f);
  PushRect(ioPrims, HalHudColorRole::Cutout,  0.35f, 0.39f, 0.76f, 0.45f, 0.015f);
  PushRect(ioPrims, HalHudColorRole::Cutout,  0.35f, 0.50f, 0.76f, 0.56f, 0.015f);

  // Forward receiver shroud collar
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.90f, 0.30f, 1.08f, 0.64f, 0.02f);

  // Three distinct parallel rotary barrels
  PushRect(ioPrims, HalHudColorRole::Primary, 1.06f, 0.32f, 2.09f, 0.395f, 0.015f);
  PushRect(ioPrims, HalHudColorRole::Primary, 1.06f, 0.435f, 2.11f, 0.505f, 0.015f);
  PushRect(ioPrims, HalHudColorRole::Primary, 1.06f, 0.545f, 2.09f, 0.62f, 0.015f);

  // Two vertical barrel-clamp collars
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.44f, 0.295f, 1.54f, 0.645f, 0.015f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.90f, 0.295f, 2.01f, 0.645f, 0.015f);
}

void BuildRocketLauncher( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Flared rear venturi exhaust cone
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.08f, 0.27f),
    Vec2(0.34f, 0.35f),
    Vec2(0.34f, 0.63f),
    Vec2(0.08f, 0.71f)
  });

  // Shoulder rest pad
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.56f, 0.60f, 0.90f, 0.71f, 0.03f);

  // Pistol grip & forward vertical foregrip
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(0.95f, 0.60f),
    Vec2(1.09f, 0.60f),
    Vec2(1.03f, 0.90f),
    Vec2(0.87f, 0.90f)
  });
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(1.42f, 0.60f),
    Vec2(1.55f, 0.60f),
    Vec2(1.51f, 0.88f),
    Vec2(1.38f, 0.88f)
  });

  // Top optical sight housing
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.82f, 0.14f, 1.24f, 0.28f, 0.03f);
  PushRect(ioPrims, HalHudColorRole::Cutout,    0.88f, 0.18f, 1.18f, 0.24f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Primary,   0.92f, 0.27f, 1.14f, 0.36f, 0.01f);

  // Thick shoulder launch tube
  PushRect(ioPrims, HalHudColorRole::Primary, 0.32f, 0.33f, 1.80f, 0.65f, 0.03f);

  // Mid reinforcement bands
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.70f, 0.31f, 0.80f, 0.67f, 0.015f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.28f, 0.31f, 1.38f, 0.67f, 0.015f);

  // Heavy front blast collar
  PushRect(ioPrims, HalHudColorRole::Primary, 1.72f, 0.28f, 1.88f, 0.70f, 0.025f);

  // Protruding conical warhead nosecone peeking from muzzle
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(1.88f, 0.34f),
    Vec2(1.98f, 0.35f),
    Vec2(2.13f, 0.49f),
    Vec2(1.98f, 0.63f),
    Vec2(1.88f, 0.64f)
  });
  PushLine(ioPrims, HalHudColorRole::Cutout, 1.88f, 0.34f, 1.88f, 0.64f, 0.03f);
}

void BuildGrenadeLauncher( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Compact tactical stock
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.10f, 0.41f),
    Vec2(0.56f, 0.41f),
    Vec2(0.56f, 0.56f),
    Vec2(0.14f, 0.73f)
  });
  PushRect(ioPrims, HalHudColorRole::Primary, 0.08f, 0.39f, 0.16f, 0.74f, 0.02f);

  // Angled pistol grip
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(0.62f, 0.57f),
    Vec2(0.79f, 0.57f),
    Vec2(0.72f, 0.90f),
    Vec2(0.53f, 0.90f)
  });

  // Trigger guard
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.78f, 0.69f, 0.94f, 0.69f, 0.036f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 0.94f, 0.69f, 0.96f, 0.58f, 0.036f);

  // Receiver bridge & top rail
  PushRect(ioPrims, HalHudColorRole::Secondary, 0.52f, 0.31f, 1.44f, 0.45f, 0.02f);
  PushRect(ioPrims, HalHudColorRole::Primary,   0.52f, 0.44f, 0.86f, 0.60f, 0.02f);

  // Flip-up ladder sight
  PushLine(ioPrims, HalHudColorRole::Primary, 1.38f, 0.31f, 1.38f, 0.12f, 0.038f);
  PushLine(ioPrims, HalHudColorRole::Primary, 1.46f, 0.31f, 1.46f, 0.12f, 0.038f);
  PushLine(ioPrims, HalHudColorRole::Primary, 1.37f, 0.14f, 1.47f, 0.14f, 0.03f);
  PushLine(ioPrims, HalHudColorRole::Primary, 1.37f, 0.22f, 1.47f, 0.22f, 0.025f);

  // Prominent central revolving 6-chamber drum
  PushRect(ioPrims, HalHudColorRole::Primary, 0.84f, 0.32f, 1.36f, 0.75f, 0.08f);
  PushRect(ioPrims, HalHudColorRole::Cutout,  0.90f, 0.40f, 1.30f, 0.46f, 0.025f);
  PushRect(ioPrims, HalHudColorRole::Cutout,  0.90f, 0.51f, 1.30f, 0.57f, 0.025f);
  PushRect(ioPrims, HalHudColorRole::Cutout,  0.90f, 0.62f, 1.30f, 0.68f, 0.025f);

  // Wide-bore snub barrel & ribbed muzzle collar
  PushRect(ioPrims, HalHudColorRole::Primary,   1.34f, 0.35f, 1.96f, 0.61f, 0.025f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.54f, 0.33f, 1.62f, 0.63f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.72f, 0.33f, 1.80f, 0.63f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Primary,   1.92f, 0.32f, 2.08f, 0.64f, 0.02f);
}

void BuildLaserRepeater( std::vector<HalHudIconPrimitive> & ioPrims )
{
  // Angled bullpup grip
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.84f, 0.58f),
    Vec2(1.01f, 0.58f),
    Vec2(0.92f, 0.90f),
    Vec2(0.75f, 0.90f)
  });

  // Rear angled alien bullpup chassis
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(0.12f, 0.44f),
    Vec2(0.42f, 0.25f),
    Vec2(1.18f, 0.25f),
    Vec2(1.18f, 0.66f),
    Vec2(0.22f, 0.66f)
  });

  // Upper sweep fin / optic spine
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.46f, 0.26f),
    Vec2(0.74f, 0.14f),
    Vec2(1.14f, 0.18f),
    Vec2(1.18f, 0.26f)
  });

  // Recessed diamond energy core housing
  PushPoly(ioPrims, HalHudColorRole::Cutout, {
    Vec2(0.56f, 0.455f),
    Vec2(0.80f, 0.31f),
    Vec2(1.04f, 0.455f),
    Vec2(0.80f, 0.60f)
  });
  PushPoly(ioPrims, HalHudColorRole::Secondary, {
    Vec2(0.65f, 0.455f),
    Vec2(0.80f, 0.36f),
    Vec2(0.95f, 0.455f),
    Vec2(0.80f, 0.55f)
  });

  // Upper & lower tuning-fork emitter rails
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(1.16f, 0.25f),
    Vec2(1.98f, 0.30f),
    Vec2(2.12f, 0.38f),
    Vec2(1.16f, 0.39f)
  });
  PushPoly(ioPrims, HalHudColorRole::Primary, {
    Vec2(1.16f, 0.52f),
    Vec2(2.12f, 0.53f),
    Vec2(1.98f, 0.61f),
    Vec2(1.16f, 0.66f)
  });

  // Vertical cooling fins along emitter rails
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.32f, 0.21f, 1.39f, 0.30f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.48f, 0.22f, 1.55f, 0.30f, 0.01f);
  PushRect(ioPrims, HalHudColorRole::Secondary, 1.64f, 0.23f, 1.71f, 0.31f, 0.01f);

  // Focal plasma orb suspended between emitter rails
  PushCircleFilled(ioPrims, HalHudColorRole::Secondary, 1.88f, 0.455f, 0.075f);
  PushLine(ioPrims, HalHudColorRole::Secondary, 1.18f, 0.455f, 1.84f, 0.455f, 0.035f);
}

} // namespace

// ----------------------------------------------------------------------------
// BuildWeaponIconPrimitives
// ----------------------------------------------------------------------------
float BuildWeaponIconPrimitives( HalWeaponId iWeapon, bool iDualPistols, std::vector<HalHudIconPrimitive> & oPrims )
{
  oPrims.clear();
  switch ( iWeapon )
  {
    case HalWeaponId::Pistol:
      if ( iDualPistols )
      {
        std::vector<HalHudIconPrimitive> single;
        BuildSinglePistol(single);
        AppendTransformed(oPrims, single, Vec2(-0.14f, -0.09f), 0.88f, kWeaponAspect, 1.0f, true);
        // Subtle shadow separator between back and front pistols
        PushPoly(oPrims, HalHudColorRole::Cutout, {
          Vec2(0.56f, 0.24f),
          Vec2(1.66f, 0.24f),
          Vec2(1.66f, 0.49f),
          Vec2(0.56f, 0.49f)
        });
        AppendTransformed(oPrims, single, Vec2(0.12f, 0.08f), 0.88f, kWeaponAspect, 1.0f, false);
      }
      else
      {
        BuildSinglePistol(oPrims);
      }
      break;

    case HalWeaponId::Shotgun:
      BuildShotgun(oPrims);
      break;

    case HalWeaponId::Minigun:
      BuildMinigun(oPrims);
      break;

    case HalWeaponId::RocketLauncher:
      BuildRocketLauncher(oPrims);
      break;

    case HalWeaponId::GrenadeLauncher:
      BuildGrenadeLauncher(oPrims);
      break;

    case HalWeaponId::LaserRepeater:
      BuildLaserRepeater(oPrims);
      break;

    default:
      BuildSinglePistol(oPrims);
      break;
  }
  return kWeaponAspect;
}

// ----------------------------------------------------------------------------
// BuildAmmoPoolIconPrimitives
// ----------------------------------------------------------------------------
float BuildAmmoPoolIconPrimitives( HalAmmoPool iPool, std::vector<HalHudIconPrimitive> & oPrims )
{
  oPrims.clear();
  switch ( iPool )
  {
    case HalAmmoPool::Infinite:
      PushCircleStroke(oPrims, HalHudColorRole::Primary, 0.32f, 0.50f, 0.18f, 0.085f);
      PushCircleStroke(oPrims, HalHudColorRole::Primary, 0.68f, 0.50f, 0.18f, 0.085f);
      break;

    case HalAmmoPool::Shells:
      // Left upright buckshot shell
      PushRect(oPrims, HalHudColorRole::Primary,   0.18f, 0.16f, 0.45f, 0.72f, 0.04f);
      PushRect(oPrims, HalHudColorRole::Secondary, 0.17f, 0.69f, 0.46f, 0.88f, 0.025f);
      PushRect(oPrims, HalHudColorRole::Primary,   0.15f, 0.84f, 0.48f, 0.90f, 0.015f);
      PushLine(oPrims, HalHudColorRole::Cutout,    0.20f, 0.28f, 0.43f, 0.28f, 0.035f);
      // Right upright buckshot shell
      PushRect(oPrims, HalHudColorRole::Primary,   0.55f, 0.16f, 0.82f, 0.72f, 0.04f);
      PushRect(oPrims, HalHudColorRole::Secondary, 0.54f, 0.69f, 0.83f, 0.88f, 0.025f);
      PushRect(oPrims, HalHudColorRole::Primary,   0.52f, 0.84f, 0.85f, 0.90f, 0.015f);
      PushLine(oPrims, HalHudColorRole::Cutout,    0.57f, 0.28f, 0.80f, 0.28f, 0.035f);
      break;

    case HalAmmoPool::Bullets:
      // Three upright 7.62mm cartridges
      for ( int i = 0; i < 3; ++i )
      {
        const float cx = 0.22f + static_cast<float>(i) * 0.28f;
        PushRect(oPrims, HalHudColorRole::Secondary, cx - 0.085f, 0.36f, cx + 0.085f, 0.86f, 0.02f);
        PushPoly(oPrims, HalHudColorRole::Primary, {
          Vec2(cx - 0.085f, 0.36f),
          Vec2(cx, 0.11f),
          Vec2(cx + 0.085f, 0.36f)
        });
        PushRect(oPrims, HalHudColorRole::Primary, cx - 0.095f, 0.84f, cx + 0.095f, 0.90f, 0.01f);
      }
      // Horizontal belt link band
      PushRect(oPrims, HalHudColorRole::Primary, 0.10f, 0.56f, 0.90f, 0.68f, 0.02f);
      PushRect(oPrims, HalHudColorRole::Cutout,  0.33f, 0.59f, 0.39f, 0.65f, 0.0f);
      PushRect(oPrims, HalHudColorRole::Cutout,  0.61f, 0.59f, 0.67f, 0.65f, 0.0f);
      break;

    case HalAmmoPool::Rockets:
      // Left & right swept tail fins
      PushPoly(oPrims, HalHudColorRole::Secondary, {
        Vec2(0.36f, 0.62f),
        Vec2(0.36f, 0.84f),
        Vec2(0.18f, 0.90f),
        Vec2(0.20f, 0.72f)
      });
      PushPoly(oPrims, HalHudColorRole::Secondary, {
        Vec2(0.64f, 0.62f),
        Vec2(0.80f, 0.72f),
        Vec2(0.82f, 0.90f),
        Vec2(0.64f, 0.84f)
      });
      // Center exhaust nozzle
      PushRect(oPrims, HalHudColorRole::Secondary, 0.42f, 0.80f, 0.58f, 0.90f, 0.015f);
      // Cylindrical rocket body
      PushRect(oPrims, HalHudColorRole::Primary,   0.36f, 0.34f, 0.64f, 0.82f, 0.03f);
      // Collar band
      PushRect(oPrims, HalHudColorRole::Secondary, 0.34f, 0.48f, 0.66f, 0.57f, 0.015f);
      // Pointed conical warhead nosecone
      PushPoly(oPrims, HalHudColorRole::Primary, {
        Vec2(0.36f, 0.36f),
        Vec2(0.50f, 0.09f),
        Vec2(0.64f, 0.36f)
      });
      PushLine(oPrims, HalHudColorRole::Cutout, 0.36f, 0.36f, 0.64f, 0.36f, 0.03f);
      break;

    case HalAmmoPool::Grenades:
      // Safety spoon lever split into two convex quads (top cap tab + side blade)
      PushPoly(oPrims, HalHudColorRole::Secondary, {
        Vec2(0.56f, 0.20f),
        Vec2(0.74f, 0.25f),
        Vec2(0.72f, 0.33f),
        Vec2(0.56f, 0.27f)
      });
      PushPoly(oPrims, HalHudColorRole::Secondary, {
        Vec2(0.67f, 0.27f),
        Vec2(0.76f, 0.28f),
        Vec2(0.82f, 0.66f),
        Vec2(0.73f, 0.66f)
      });
      // Pull ring on left of fuse
      PushCircleStroke(oPrims, HalHudColorRole::Primary, 0.29f, 0.25f, 0.085f, 0.038f);
      // Top fuse neck
      PushRect(oPrims, HalHudColorRole::Secondary, 0.39f, 0.14f, 0.61f, 0.32f, 0.025f);
      // Segmented canister / frag body
      PushRect(oPrims, HalHudColorRole::Primary, 0.25f, 0.30f, 0.72f, 0.90f, 0.17f);
      // Two horizontal segmentation grooves
      PushLine(oPrims, HalHudColorRole::Cutout, 0.25f, 0.50f, 0.72f, 0.50f, 0.04f);
      PushLine(oPrims, HalHudColorRole::Cutout, 0.25f, 0.69f, 0.72f, 0.69f, 0.04f);
      PushLine(oPrims, HalHudColorRole::Cutout, 0.485f, 0.31f, 0.485f, 0.89f, 0.035f);
      break;

    case HalAmmoPool::Energy:
      // Hexagonal alien power cell outer frame
      PushPoly(oPrims, HalHudColorRole::Primary, {
        Vec2(0.50f, 0.09f),
        Vec2(0.86f, 0.295f),
        Vec2(0.86f, 0.705f),
        Vec2(0.50f, 0.91f),
        Vec2(0.14f, 0.705f),
        Vec2(0.14f, 0.295f)
      });
      // Inner hexagon recess
      PushPoly(oPrims, HalHudColorRole::Cutout, {
        Vec2(0.50f, 0.21f),
        Vec2(0.75f, 0.355f),
        Vec2(0.75f, 0.645f),
        Vec2(0.50f, 0.79f),
        Vec2(0.25f, 0.645f),
        Vec2(0.25f, 0.355f)
      });
      // Glowing diamond obelisk crystal core (two convex triangles for crisp bolt/crystal feel)
      PushPoly(oPrims, HalHudColorRole::Secondary, {
        Vec2(0.50f, 0.26f),
        Vec2(0.65f, 0.50f),
        Vec2(0.50f, 0.74f),
        Vec2(0.35f, 0.50f)
      });
      PushCircleFilled(oPrims, HalHudColorRole::Primary, 0.50f, 0.50f, 0.07f);
      break;

    default:
      break;
  }

  return kSquareAspect;
}

// ----------------------------------------------------------------------------
// BuildVitalityIconPrimitives
// ----------------------------------------------------------------------------
float BuildVitalityIconPrimitives( HalVitalityIcon iKind, std::vector<HalHudIconPrimitive> & oPrims )
{
  oPrims.clear();
  if ( iKind == HalVitalityIcon::Health )
  {
    PushRect(oPrims, HalHudColorRole::Primary,   0.34f, 0.10f, 0.66f, 0.90f, 0.06f);
    PushRect(oPrims, HalHudColorRole::Primary,   0.10f, 0.34f, 0.90f, 0.66f, 0.06f);
    PushRect(oPrims, HalHudColorRole::Secondary, 0.41f, 0.18f, 0.59f, 0.82f, 0.03f);
    PushRect(oPrims, HalHudColorRole::Secondary, 0.18f, 0.41f, 0.82f, 0.59f, 0.03f);
  }
  else
  {
    // Faceted tactical shield crest
    PushPoly(oPrims, HalHudColorRole::Primary, {
      Vec2(0.14f, 0.14f),
      Vec2(0.86f, 0.14f),
      Vec2(0.82f, 0.58f),
      Vec2(0.50f, 0.92f),
      Vec2(0.18f, 0.58f)
    });
    PushPoly(oPrims, HalHudColorRole::Cutout, {
      Vec2(0.24f, 0.24f),
      Vec2(0.76f, 0.24f),
      Vec2(0.73f, 0.54f),
      Vec2(0.50f, 0.80f),
      Vec2(0.27f, 0.54f)
    });
    PushPoly(oPrims, HalHudColorRole::Secondary, {
      Vec2(0.32f, 0.32f),
      Vec2(0.68f, 0.32f),
      Vec2(0.65f, 0.52f),
      Vec2(0.50f, 0.70f),
      Vec2(0.35f, 0.52f)
    });
  }
  return kSquareAspect;
}

// ----------------------------------------------------------------------------
// DrawHudIconPrimitives
// ----------------------------------------------------------------------------
void DrawHudIconPrimitives( ImDrawList * ioDrawList,
                            float iAspect,
                            const std::vector<HalHudIconPrimitive> & iPrims,
                            Vec2 iMin,
                            Vec2 iMax,
                            uint32_t iPrimaryCol,
                            uint32_t iSecondaryCol,
                            uint32_t iCutoutCol )
{
  if ( !ioDrawList || ( iAspect <= 0.0f ) )
    return;

  const float boxW = iMax.x - iMin.x;
  const float boxH = iMax.y - iMin.y;
  if ( ( boxW <= 1.0f ) || ( boxH <= 1.0f ) )
    return;

  const float scale  = std::min(boxW / iAspect, boxH);
  const float drawW  = iAspect * scale;
  const float drawH  = scale;
  const float offX   = iMin.x + ( boxW - drawW ) * 0.5f;
  const float offY   = iMin.y + ( boxH - drawH ) * 0.5f;

  const uint32_t secCol = ( iSecondaryCol != 0u ) ? iSecondaryCol : DeriveSecondaryColor(iPrimaryCol);
  const uint32_t cutCol = ( iCutoutCol != 0u ) ? iCutoutCol : IM_COL32(16, 20, 28, 235);

  auto pickCol = [&]( HalHudColorRole iRole ) -> uint32_t {
    if ( iRole == HalHudColorRole::Secondary ) return secCol;
    if ( iRole == HalHudColorRole::Cutout )    return cutCol;
    return iPrimaryCol;
  };

  auto xf = [&]( const Vec2 & iPt ) -> ImVec2 {
    return ImVec2(offX + iPt.x * scale, offY + iPt.y * scale);
  };

  for ( const HalHudIconPrimitive & p : iPrims )
  {
    const uint32_t col = pickCol(p._Role);
    switch ( p._Type )
    {
      case HalHudPrimType::RoundedRect:
        if ( p._PointCount >= 2u )
          ioDrawList->AddRectFilled(xf(p._Points[0]), xf(p._Points[1]), col, p._Radius * scale);
        break;

      case HalHudPrimType::ConvexPoly:
        if ( p._PointCount >= 3u )
        {
          ImVec2 pts[8];
          for ( uint32_t i = 0u; i < p._PointCount; ++i )
            pts[i] = xf(p._Points[i]);
          ioDrawList->AddConvexPolyFilled(pts, static_cast<int>(p._PointCount), col);
        }
        break;

      case HalHudPrimType::CircleFilled:
        if ( p._PointCount >= 1u )
          ioDrawList->AddCircleFilled(xf(p._Points[0]), std::max(0.75f, p._Radius * scale), col, 20);
        break;

      case HalHudPrimType::CircleStroke:
        if ( p._PointCount >= 1u )
          ioDrawList->AddCircle(xf(p._Points[0]), std::max(0.75f, p._Radius * scale), col, 20, std::max(1.0f, p._Thickness * scale));
        break;

      case HalHudPrimType::Line:
        if ( p._PointCount >= 2u )
          ioDrawList->AddLine(xf(p._Points[0]), xf(p._Points[1]), col, std::max(1.0f, p._Thickness * scale));
        break;
    }
  }
}

void DrawWeaponIcon( ImDrawList * ioDrawList,
                     HalWeaponId iWeapon,
                     bool iDualPistols,
                     Vec2 iMin,
                     Vec2 iMax,
                     uint32_t iPrimaryCol,
                     uint32_t iSecondaryCol,
                     uint32_t iCutoutCol )
{
  std::vector<HalHudIconPrimitive> prims;
  const float aspect = BuildWeaponIconPrimitives(iWeapon, iDualPistols, prims);
  DrawHudIconPrimitives(ioDrawList, aspect, prims, iMin, iMax, iPrimaryCol, iSecondaryCol, iCutoutCol);
}

void DrawAmmoPoolIcon( ImDrawList * ioDrawList,
                       HalAmmoPool iPool,
                       Vec2 iMin,
                       Vec2 iMax,
                       uint32_t iPrimaryCol,
                       uint32_t iSecondaryCol,
                       uint32_t iCutoutCol )
{
  std::vector<HalHudIconPrimitive> prims;
  const float aspect = BuildAmmoPoolIconPrimitives(iPool, prims);
  DrawHudIconPrimitives(ioDrawList, aspect, prims, iMin, iMax, iPrimaryCol, iSecondaryCol, iCutoutCol);
}

void DrawVitalityIcon( ImDrawList * ioDrawList,
                       HalVitalityIcon iKind,
                       Vec2 iMin,
                       Vec2 iMax,
                       uint32_t iPrimaryCol,
                       uint32_t iSecondaryCol,
                       uint32_t iCutoutCol )
{
  std::vector<HalHudIconPrimitive> prims;
  const float aspect = BuildVitalityIconPrimitives(iKind, prims);
  DrawHudIconPrimitives(ioDrawList, aspect, prims, iMin, iMax, iPrimaryCol, iSecondaryCol, iCutoutCol);
}

} // namespace Hal
