# core

Portable protocol code, built by both VS2008 (device) and VS2019 (desktop). No CE-only or Pi-only
calls. See the toolchain limits in `AGENTS.md`.

- `raster`: list of items to draw, and the software renderer. `scene`: makes that list from Media Center's data.
- `ui`: makes the same list for the program's own setup screens. A page (`UiPage`) is tabs with a
  scrolling column, a wizard step or a dialog, with items, buttons, check boxes, radio buttons, text, fields
  and a keyboard on the screen; `Ui` places them, moves the focus and animates. `uiart` computes the artwork, so there are no image files. Text comes from the platform (`platform/shared/gditext`: GDI, Segoe UI).
  See the pages with `platform/win32/uipreview`.
- `netpages`: network settings on those pages: IP settings, and the way to a Wi-Fi network. The work is done
  behind `NetworkDevice`; the only one so far is the simulated one in `platform/shared/uiexample`.
