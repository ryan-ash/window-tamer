# WindowTamer — plan

## Stack (honest take)

**C# / .NET 10 + WinForms, published self-contained single-file exe.**

- "Cross-platform" doesn't really buy anything here: the core of the app (catching *other apps'* window drags and moving them) is pure Win32. macOS/Linux would be a rewrite of the hooking layer regardless of UI toolkit. So I kept what *can* be portable (zone model + snap math) in `WindowTamer.Core`, a plain `net10.0` lib with zero Win32.
- WinForms: readable, has a visual designer (closest to the MFC resource-editor feel), easy layered/transparent overlay windows.
- No prereqs: `dotnet publish -c Release` → one `WindowTamer.exe` with the runtime baked in. Cost: ~40-60 MB exe (compressed). If size matters later, alternative is NativeAOT + raw Win32 overlay (~5 MB) but no WinForms then.
- Rejected: Qt (licensing/deploy hassle for a single static exe, C++), MFC (fine but less readable, more boilerplate), Avalonia (cross-platform UI we don't need; bigger exe).

## Architecture

```
 ┌──────────────────────────── WindowTamer.exe (tray, no main window) ────────────────────────────┐
 │                                                                                                │
 │  TrayContext ── menu: Enabled / Edit zones / Settings / Exit                                   │
 │      │                                                                                         │
 │      ├─ MoveSizeHook  (SetWinEventHook MOVESIZESTART/END, out-of-context, any process)        │
 │      │       │ start(hwnd)                                   end(hwnd)                         │
 │      │       ▼                                                  ▼                              │
 │      ├─ DragSession ──► poll cursor + GetWindowRect (timer ~60Hz, or WH_MOUSE_LL)              │
 │      │       │                     │                                                           │
 │      │       │       ┌─────────────▼───────────┐                                               │
 │      │       │       │ SnapEngine (Core, pure) │◄── Layout (zones, guidelines, hotkeys; JSON) │
 │      │       │       └─────────────┬───────────┘                                               │
 │      │       │         SnapResult  │ (None | Edges(x,y) | FillZone(zone))                      │
 │      │       ▼                     ▼                                                           │
 │      ├─ OverlayForm  (topmost, layered, click-through, per monitor) draws zones/lines/highlight│
 │      │                                                                                         │
 │      ├─ WindowMover  on END: SetWindowPos(hwnd, target)  (DWM frame-bounds compensated)       │
 │      │                                                                                         │
 │      ├─ HotkeyManager RegisterHotKey(Win+NumPadN …) → WindowMover(foreground, zone)           │
 │      │                                                                                         │
 │      └─ EditorForm   (edit mode: full-screen overlay, drag lines, split/merge zones, assign key)│
 └────────────────────────────────────────────────────────────────────────────────────────────────┘
```

### Feasibility / gotchas
- **We can't change what Windows does *during* the drag** in another process (that'd need `WM_MOVING` interception = DLL injection, which AV hates). So: overlay shows the *preview* during drag, and we apply the snap on **drop** (MOVESIZEEND). Same approach as PowerToys FancyZones. Optionally a ghost rectangle shows where it'll land.
- **Elevated windows** (admin apps, Task Manager): a non-elevated app gets no hooks/can't move them (UIPI). Option: "run as admin" setting. Default: skip them silently.
- **Resize**: which edge is being dragged = compare window rect at START vs now; only that edge snaps.
- **Invisible borders**: Win10/11 windows have ~7px invisible resize borders → use `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)` to align the *visible* edge.
- **Windows' own Snap / Snap Layouts** will fight us when dragging to screen edges. Setting to suggest disabling, or just coexist.
- **Multi-monitor + mixed DPI**: per-monitor layouts, PerMonitorV2 awareness (already on).
- **Numpad hotkeys**: plain NumPad keys would break typing → use a modifier (Win+Num / Ctrl+Alt+Num), configurable.

## Screens

### 1. Idle — tray only
```
                                             ┌──────────────────┐
                                             │ ✓ Enabled        │
                                             │   Edit zones…    │
                                             │   Settings…      │
                                             │ ──────────────── │
                                             │   Exit           │
 taskbar ────────────────────────────────── ▲└──────────────────┘ [🪟] 17:51
```

### 2. Dragging a window — overlay appears (semi-transparent dim, zone outlines, icon+key in each)
```
┌───────────────────┬───────────────────┬───────────────────┐
│                   │                   │                   │
│       [ 7 ]       │       [ 8 ]       │       [ 9 ]       │
│        ◻          │        ◻          │        ◻          │
│                   │  ┌──────────┐     │                   │
├───────────────────┼──┤ dragged  ├─────┼───────────────────┤
│                   │  │ window   │     │                   │
│       [ 1 ]       │  └──────────┘     │       [ 3 ]       │
│        ◻          │       [ 2 ]       │        ◻          │
│                   │        ◻          │                   │
└───────────────────┴───────────────────┴───────────────────┘
```

### 3a. Edge snap — window's edge near a line: that line lights up (═══), window will align on drop
```
┌───────────────────┬───────────────────┬───────────────────┐
│       [ 7 ]       │       [ 8 ]       │       [ 9 ]       │
│                   ║┌──────────┐       │                   │
│                   ║│ dragged  │       │                   │
│                   ║└──────────┘       │                   │
├───────────────────╫───────────────────┼───────────────────┤
```

### 3b. Cursor over a zone's center icon → whole zone highlights, window will fill it on drop
```
┌───────────────────┬───────────────────┐
│░░░░░░░░░░░░░░░░░░░│                   │
│░░░░░ [ 7 ] ░░░░░░░│       [ 8 ]       │
│░░░░░░ ◼ ←cursor ░░│        ◻          │
│░░░░░░░░░░░░░░░░░░░│                   │
└───────────────────┴───────────────────┘
```

### 4. Edit mode (tray → Edit zones)
```
┌──────────────────────────────────────────────── toolbar ──┐
│ [+ V line] [+ H line] [Merge] [Delete] [Monitor ▾]  [Save] [Cancel] │
├───────────────────┬───────────────────┬───────────────────┤
│                   ↔ drag lines         │                   │
│   zone 7  key:[Win+Num7 ▾] icon:[◻ ▾]  │   click zone =    │
│                   │                   │   select & edit   │
└───────────────────┴───────────────────┴───────────────────┘
```

### 5. Settings (WinForms dialog)
```
┌ WindowTamer settings ─────────────────────────────┐
│ General   [x] Start with Windows                  │
│           [x] Show overlay only while Shift held  │
│ Snapping  Edge threshold   [16] px                │
│           Icon hit radius  [32] px                │
│           Overlay opacity  [====|----] 40%        │
│ Hotkeys   Modifier [Win ▾]  (+ NumPad 1-9)        │
│ Zones     Layout per monitor  [Monitor 1 ▾] [Edit]│
│                                      [OK] [Cancel]│
└───────────────────────────────────────────────────┘
```

## Milestones
1. ✅ Skeleton: tray, single instance, MoveSizeHook wired, Core (Layout + SnapEngine stub), builds.
2. Overlay window (layered, click-through, multi-monitor) shown between START/END.
3. DragSession: cursor/rect tracking → SnapEngine → highlight; apply on drop (FillZone first, then edges).
4. Resize: detect dragged edge, snap that edge only.
5. Layout persistence (JSON in %AppData%\WindowTamer) + hotkeys.
6. Edit mode overlay.
7. Settings dialog, autostart, single-file publish + icon.

## Build / ship
```
dotnet build WindowTamer.slnx
dotnet publish src/WindowTamer -c Release   # → bin/Release/net10.0-windows/win-x64/publish/WindowTamer.exe
```
