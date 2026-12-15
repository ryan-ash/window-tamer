// Dark-mode palette for everything we draw. ARGB.
#pragma once

namespace theme {
using Gdiplus::Color;
inline const Color Dim           {140,  10,  10,  14};  // screen tint
inline const Color Guide         {150, 120, 120, 130};  // zone edges
inline const Color Accent        {255,  57, 255,  20};  // #39ff14: active line / zone / rhombus
inline const Color ZoneHighlight { 60,  57, 255,  20};
inline const Color IconFill      {220,  28,  28,  34};
inline const Color IconBorder    {255, 200, 200, 210};
inline const Color IconGlyph     {255, 170, 170, 180};
inline const Color Text          {255, 220, 220, 225};
inline const Color Background    {255,  13,  13,  15};
}
