#ifndef _Hal_HudIcons_
#define _Hal_HudIcons_

#include "Core/HalTypes.h"

#include <cstdint>
#include <vector>

struct ImDrawList;

namespace Hal
{

// ----------------------------------------------------------------------------
// HUD Vector Icon Types
// All icon primitives live in isotropic icon space [0, aspect] x [0, 1.0]
// with +X right and +Y down.
// ----------------------------------------------------------------------------
enum class HalVitalityIcon : uint8_t
{
  Health = 0,
  Armor  = 1
};

enum class HalHudColorRole : uint8_t
{
  Primary   = 0,
  Secondary = 1,
  Cutout    = 2
};

enum class HalHudPrimType : uint8_t
{
  RoundedRect  = 0,
  ConvexPoly   = 1,
  CircleFilled = 2,
  CircleStroke = 3,
  Line         = 4
};

struct HalHudIconPrimitive
{
  HalHudPrimType  _Type       = HalHudPrimType::RoundedRect;
  HalHudColorRole _Role       = HalHudColorRole::Primary;
  Vec2            _Points[8]  = {};
  uint32_t        _PointCount = 0u;
  float           _Radius     = 0.0f;
  float           _Thickness  = 0.0f;
};

// ----------------------------------------------------------------------------
// ImGui-Independent Primitive Builders (returns intrinsic width/height aspect)
// ----------------------------------------------------------------------------
float BuildWeaponIconPrimitives( HalWeaponId iWeapon, bool iDualPistols, std::vector<HalHudIconPrimitive> & oPrims );
float BuildAmmoPoolIconPrimitives( HalAmmoPool iPool, std::vector<HalHudIconPrimitive> & oPrims );
float BuildVitalityIconPrimitives( HalVitalityIcon iKind, std::vector<HalHudIconPrimitive> & oPrims );

// ----------------------------------------------------------------------------
// ImDrawList Rendering Helpers (isotropic centered fit inside iMin..iMax)
// Pass 0u for iSecondaryCol to derive a 75% brightness tint from iPrimaryCol.
// Pass 0u for iCutoutCol to use the default dark HUD card cutout color.
// ----------------------------------------------------------------------------
void DrawHudIconPrimitives( ImDrawList * ioDrawList,
                            float iAspect,
                            const std::vector<HalHudIconPrimitive> & iPrims,
                            Vec2 iMin,
                            Vec2 iMax,
                            uint32_t iPrimaryCol,
                            uint32_t iSecondaryCol,
                            uint32_t iCutoutCol );

void DrawWeaponIcon( ImDrawList * ioDrawList,
                     HalWeaponId iWeapon,
                     bool iDualPistols,
                     Vec2 iMin,
                     Vec2 iMax,
                     uint32_t iPrimaryCol,
                     uint32_t iSecondaryCol = 0u,
                     uint32_t iCutoutCol = 0u );

void DrawAmmoPoolIcon( ImDrawList * ioDrawList,
                       HalAmmoPool iPool,
                       Vec2 iMin,
                       Vec2 iMax,
                       uint32_t iPrimaryCol,
                       uint32_t iSecondaryCol = 0u,
                       uint32_t iCutoutCol = 0u );

void DrawVitalityIcon( ImDrawList * ioDrawList,
                       HalVitalityIcon iKind,
                       Vec2 iMin,
                       Vec2 iMax,
                       uint32_t iPrimaryCol,
                       uint32_t iSecondaryCol = 0u,
                       uint32_t iCutoutCol = 0u );

} // namespace Hal

#endif /* _Hal_HudIcons_ */
