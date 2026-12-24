# WindowTamer

**What it is:** a small Windows 10/11 tray app for arranging windows into zones on your screen.

**What it's for:** Windows' own snapping only does halves and quarters at the screen edges. WindowTamer lets you split each monitor however you like and drop any window into a zone, using the mouse or a key.

## How to use it

Run `WindowTamer.exe`. Nothing needs installing. It lives in the tray.

- **Drag a window.** A dark overlay shows your zones. Drop the window on a zone's diamond icon and it fills that zone. The middle one maximizes it.
- **Snap to edges.** Bring a window edge near a zone line and it lines up. When you resize, only the edge you're dragging snaps.
- **Use keys while dragging.** Press a zone's key and the window fills that zone when you let go. By default the keys are laid out like the keyboard: Q W E / A S D / Z X C, where S is the bottom half and X is fullscreen.
- **No dragging needed.** Press **Ctrl+Win+X** (any key, or 2+ modifiers alone) and pick a zone for the active window, with a click or its key. Esc cancels.
- **Change the zones.** Click the tray icon, then the pencil. Each monitor is split by rulers: drag a ruler to move it, pull a new one out of any screen edge, drop one back on the edge to remove it. Hover a zone and press a key to give it a shortcut. Esc closes edit mode, and changes save as you go.
- **Layouts.** The numbered triangles top-left are layouts, shared by every monitor. Switch with a click, the 1..9 keys while the overlay is up, or by hovering a tab while you drag a window. In edit mode **+** adds a layout and the bin under a tab deletes it. Each layout keeps its own rulers and shortcuts.
- **Auto-align new windows.** An app's first window opens where it was when you last closed it, and new windows that almost fill a zone snap into it. Turn it off in Settings; apps to leave alone go in `%APPDATA%\WindowTamer\autoalign-exclude.txt`.
- **Settings** (the gear): turn snapping and auto-align on or off, start with Windows, change any shortcut, and pick colours and overlay opacity.

Your layout is saved in `%APPDATA%\WindowTamer\layout.txt` and your settings in `HKCU\Software\WindowTamer`.

## Download

Grab `WindowTamer.exe` from the [Releases](../../releases) page. It's a single 2.7 MB file.

## Build from source

You need Visual Studio 2026 with the C++ desktop workload and the **C++ MFC** component.

```
build.cmd          :: -> build\Release\WindowTamer.exe
tests\build.cmd    :: zone / snapping tests
```

- `src/core`: zone model and snapping logic in plain C++, covered by `tests/`
- `src/app`: the tray app (Win32/MFC): window hooks, overlay, menus, settings
- `docs/plan.html`: design notes and roadmap, all versions (v1 → v5) in one page
