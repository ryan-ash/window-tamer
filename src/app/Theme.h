// Dark-mode palette for everything we draw. ARGB.
#pragma once

namespace theme {
using Gdiplus::Color;
inline const Color Dim           {175,  10,  10,  14};  // screen tint
inline const Color Guide         {150, 120, 120, 130};  // zone edges
inline const Color Ruler         {230, 190, 190, 200};  // draggable lines in edit mode
inline const Color Accent        {255,  57, 255,  20};  // #39ff14: active line / zone / rhombus
inline const Color ZoneHighlight { 60,  57, 255,  20};
inline const Color TargetFrame   {255,   0, 170, 190};  // dark cyan: the window being placed
inline const Color ZoneHover     { 35,  57, 255,  20};
inline const Color IconFill      {220,  28,  28,  34};
inline const Color IconFillHover {240,  40,  48,  40};
inline const Color IconBorder    {255, 200, 200, 210};
inline const Color IconGlyph     {255, 170, 170, 180};
inline const Color Text          {255, 220, 220, 225};
inline const Color LabelBg       {200,  13,  13,  15};
inline const Color Background    {255,  13,  13,  15};
inline const Color CloseBg       {110,  30,  30,  34};
inline const Color CloseBgHover  {190, 200,  40,  60};
inline const Color CloseX        {150, 230, 230, 235};

// Tray diamond menu
inline const Color MenuButton    {245,  30,  30,  36};
inline const Color MenuButtonHot {255,  48,  52,  48};
inline const Color MenuBorder    {255, 110, 110, 120};
inline const Color MenuGlyph     {255, 220, 220, 225};
inline const Color MenuShadow    { 90,   0,   0,   0};
}
