# xfce4-docklike-plugin Wayland Port

This document describes the Wayland-specific implementation in this fork. See
[`README.md`](README.md) for general project, dependency, build, and installation
information.

## Current Status

### Implemented

1. **Native Wayland window management**
   - Tracks window lifecycle, application identity, title, state, parent, and
     output membership through `wlr-foreign-toplevel-management-unstable-v1`.
   - Supports activation, minimization, maximization, unmaximization, and close
     requests without the former X11/Wnck path.
   - Groups windows by normalized application identity and keeps a
     most-recently-used window order for group actions.

2. **Native window preview capture**
   - Captures live toplevel thumbnails through `ext-foreign-toplevel-list-v1`,
     `ext-image-capture-source-v1`, and `ext-image-copy-capture-v1`.
   - Matches management and capture handles with compositor-backed identities
     and bounded fallbacks for compositors that expose less identity data.
   - Uses an asynchronous, bounded capture queue so preview refreshes do not
     block the panel event loop.

3. **Wayland-compatible preview menus**
   - Uses GTK Layer Shell to place preview menus relative to horizontal and
     vertical panel edges.
   - Uses a dedicated hover state machine with opening delay, close grace
     period, capture cancellation, and live refresh handling.
   - Keeps a single group menu active and preserves the menu while the pointer
     moves between the panel button and its preview items.

4. **Output and compositor integration**
   - Tracks output enter and leave events so windows that are not present on an
     output can be excluded from the taskbar.
   - Provides best-effort Wayfire alpha IPC integration for highlighting the
     selected preview while restoring affected views when the preview session
     ends.

## Known Limitations

- The management protocol does not expose workspace or task-list membership.
  Windows on an observed output are therefore treated as being on the current
  workspace and eligible for the taskbar.
- Live previews require compositor support for the three `ext-*` capture
  protocols listed above. Window management remains separate from capture
  availability.
- View dimming is a best-effort Wayfire enhancement. It is not required for
  ordinary grouping, window control, or preview capture.

## Key Components

- `src/WaylandWnck.cpp` and `src/WaylandWnck.hpp` manage the Wayland connection,
  toplevel lifecycle, and window actions.
- `src/WaylandWindowModel.hpp` owns normalized window identity, output
  membership, activation order, and capture-handle matching.
- `src/CaptureManager.cpp` and `src/CaptureManager.hpp` implement asynchronous
  preview capture and buffer conversion.
- `src/HoverManager.cpp` and `src/HoverManager.hpp` implement preview-menu state
  and refresh timing.
- `src/GroupMenu.cpp` and `src/GroupMenuItem.cpp` render the preview container
  and individual window items.
- `src/WayfireAlphaClient.cpp` and `src/WayfireAlphaClient.hpp` contain the
  optional Wayfire highlighting integration.

## Building

For a normal source build, follow [`README.md`](README.md). The package also
contains a staged build helper used by its local integration:

```bash
./build.sh realize
```

The helper writes its build and staged-install output to a cache directory; it
does not install into the live system.

## Manual Validation Checklist

- [ ] Opening and closing applications updates the taskbar promptly.
- [ ] Multiple windows with the same application identity remain grouped.
- [ ] Clicking a group activates or minimizes its most recently used window.
- [ ] Scrolling a group moves predictably between its windows.
- [ ] Hovering a group opens one preview menu with live thumbnails.
- [ ] Moving between the panel button and preview items keeps the menu open.
- [ ] Leaving the group and preview closes the menu after the grace period.
- [ ] Preview thumbnails correspond to the selected window when titles or
      application IDs are shared.
- [ ] Windows entering or leaving outputs update their taskbar visibility.
- [ ] Wayfire highlighting restores every affected view when the menu closes.
