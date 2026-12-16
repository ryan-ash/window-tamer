// Dark-mode palette for everything we draw. ARGB.
#pragma once

namespace theme {
using Gdiplus::Color;
inline const Color Dim           {175,  10,  10,  14};  // screen tint
inline const Color Guide         {150, 120, 120, 130};  // zone edges
inline const Color Ruler         {230, 190, 190, 200};  // draggable lines in edit mode
// User-customizable (Settings > colours). Accent = hover / selection colour.
inline const Gdiplus::ARGB DefaultAccent = 0xFF9EDDB0;   // soft pastel mint
inline const Gdiplus::ARGB DefaultFrame  = 0xFF5FA8B3;   // muted cyan: the window being placed
inline Color Accent        {DefaultAccent};
inline Color ZoneHighlight { 60, 158, 221, 176};
inline Color TargetFrame   {DefaultFrame};
inline Color ZoneHover     { 35, 158, 221, 176};
inline void SetAccent(Gdiplus::ARGB c) {
    Accent = Color(c);
    ZoneHighlight = Color(60, Accent.GetR(), Accent.GetG(), Accent.GetB());
    ZoneHover = Color(35, Accent.GetR(), Accent.GetG(), Accent.GetB());
}
inline void SetFrame(Gdiplus::ARGB c) { TargetFrame = Color(c); }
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
inline const Color MenuShadow    {170,   0,   0,   0};  // centre of the soft glow behind buttons
inline const Color MenuSlot      { 90,  30,  30,  36};  // empty lattice slot
inline const Color MenuContainer {120, 110, 110, 120};  // big diamond around a page
}
