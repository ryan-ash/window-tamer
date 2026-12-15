# WindowTamer

Tray app for Windows 10/11 that adds custom snap zones. Drag or resize any window and a dark overlay shows the zones:

- drop the window on a zone's rhombus to fill that zone (the middle one maximizes)
- bring an edge near a zone line to snap to it; when resizing only the dragged edge snaps
- press a zone's hotkey mid-drag (default numpad 1-9) to fill it
- **Ctrl+Win+X** opens the zone picker for the focused window, no dragging needed
- **Edit zones** (tray menu): drag lines to resize zones, hover a zone and press keys to bind a hotkey

Single exe (~2.7 MB), static MFC + CRT, nothing to install.

## Build

Needs Visual Studio 2026 with the C++ desktop workload and the **C++ MFC** component.

```
build.cmd          :: -> build\Release\WindowTamer.exe
tests\build.cmd    :: core snap/layout tests (no MFC needed)
```

Layout is saved to `%APPDATA%\WindowTamer\layout.txt`; the picker shortcut to `HKCU\Software\WindowTamer`.

## Layout

- `src/core` – plain C++ zone model + snap logic (no Win32), covered by `tests/`
- `src/app` – MFC tray app: hooks, overlay, tray menu, edit mode, picker
- `tools/make_icon.py` – generates `res/WindowTamer.ico`
- `docs/plan.html` – the original plan
