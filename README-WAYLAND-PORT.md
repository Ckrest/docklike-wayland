# xfce4-docklike-plugin Wayland Port

Port of xfce4-docklike-plugin to support Wayland with window previews.

## Current Status

### ✅ Completed

1. **Basic Wayland Window Tracking**
   - Implemented WaylandWnck wrapper using `wlr-foreign-toplevel-management-unstable-v1` protocol
   - Successfully tracks windows by app_id and matches them to desktop files
   - Window grouping by application works correctly

2. **Preview Window Layout**
   - GtkGrid-based layout for each preview item (GroupMenuItem.cpp)
   - Structure: Icon + Label + Close button on top row, preview image on bottom row
   - Multiple preview items displayed in vertical list (GroupMenu.cpp)

3. **Preview Window Positioning**
   - Using gtk-layer-shell for Wayland-compatible overlay positioning
   - Dynamic panel position detection (top/bottom/left/right)
   - Previews appear above panel for bottom panels, below for top panels
   - Centered over each icon with 16px gap from panel
   - X positioning varies correctly per icon

### 🐛 Known Issues - NEEDS FIXING

1. **Hover Exit Logic Still Broken**
   - Preview menus sometimes stay visible when moving mouse away completely
   - Overlapping windows can still occur when switching between icons
   - The layer-shell windows don't generate enter-notify/leave-notify events reliably
   - Current approach uses pointer distance checking, but still has edge cases

   **Files involved:**
   - `src/Group.cpp` - onMouseEnter(), onMouseLeave(), setMouseLeaveTimeout()
   - `src/GroupMenu.cpp` - enter-notify/leave-notify event handlers

   **What's been tried:**
   - Checking mMouseHover flag (doesn't work - events never fire)
   - Checking pointer distance with getPointerDistance()
   - Forcefully hiding other menus in onMouseEnter()
   - Still has issues with menus staying open

2. **Preview Images Are Placeholders**
   - Currently showing static test image: `/home/nick/Systems/programs/docklike-wayland/test-preview.png`
   - Need actual window screenshot/thumbnail capture

   **Files involved:**
   - `src/GroupMenuItem.cpp` lines 19-60 - mPreviewImage setup
   - `src/GroupMenuItem.hpp` - mPreviewImage member variable

## TODO - Priority Order

### High Priority
1. **Fix hover exit logic completely**
   - Need reliable way to detect when mouse leaves both icon and preview window
   - May need to use GDK device tracking or different approach entirely
   - Consider using gtk_window_set_transient_for() or other parent-child relationship
   - Possibly track mouse position globally instead of relying on GTK events

2. **Implement real window preview capture**
   - Research Wayland screenshot methods for individual windows
   - Options to investigate:
     - `wlr-screencopy-unstable-v1` protocol
     - PipeWire screen capture
     - grim/slurp approach for window regions
   - Capture window thumbnails and update mPreviewImage dynamically
   - Handle window updates (re-capture when window content changes)

### Medium Priority
3. **Preview window styling**
   - Add proper borders/shadows to preview windows
   - Match XFCE panel theme
   - Improve visual feedback for hover states

4. **Performance optimization**
   - Lazy-load preview images (only capture when hovering)
   - Cache thumbnails with reasonable refresh rate
   - Optimize menu popup/hide transitions

### Low Priority
5. **Edge cases**
   - Handle multi-monitor setups
   - Handle panel on left/right edges (vertical panels)
   - Handle very wide windows (thumbnail scaling)

## Technical Notes

### gtk-layer-shell Integration
Preview windows use gtk-layer-shell instead of traditional GTK positioning:
- `gtk_layer_set_anchor()` - Controls which screen edges to anchor to
- `gtk_layer_set_margin()` - Sets pixel distance from anchored edges
- Traditional `gtk_window_move()` doesn't work with layer-shell windows

### Panel Position Detection
Using `xfce_panel_plugin_get_screen_position()` to detect panel location:
- `XFCE_SCREEN_POSITION_NW_H` through `XFCE_SCREEN_POSITION_N` = top panel
- Others = bottom/side panels
- Dynamically sets TOP or BOTTOM anchor based on detection

### Event Handling Limitations
Layer-shell overlay windows have event handling quirks:
- enter-notify and leave-notify events are unreliable
- Can't depend on mMouseHover flag
- Need alternative approach for tracking mouse position

### Key Files
- `src/WaylandWnck.cpp/hpp` - Wayland window tracking wrapper
- `src/Group.cpp` - Group behavior, hover logic (lines 48-60, 622-656)
- `src/GroupMenu.cpp` - Preview window container (lines 29-152)
- `src/GroupMenuItem.cpp` - Individual preview item layout (lines 19-60)
- `src/GroupWindow.cpp` - Individual window tracking

## Building

**IMPORTANT:** The plugin MUST be installed to `/usr/lib/x86_64-linux-gnu/xfce4/panel/plugins/`
because that's where xfce4-panel loads plugins from on x86_64 systems.

### Initial Setup (first time only)
```bash
./configure --libdir=/usr/lib/x86_64-linux-gnu
```

### Build and Install
```bash
make -j$(nproc) && \
sudo -A make install && \
xfce4-panel --restart
```

**Note:** If `./configure` hasn't been run with `--libdir=/usr/lib/x86_64-linux-gnu`, the plugin
will install to `/usr/lib/xfce4/panel/plugins/` which is the WRONG location and the panel won't
load it. Always verify the install location by checking the output of `make install`.

## Testing Checklist

When testing hover behavior, verify:
- [ ] Hovering over an icon shows preview window
- [ ] Preview is centered over the icon
- [ ] Preview appears at correct distance from panel (16px)
- [ ] Only ONE preview menu visible at a time
- [ ] Moving mouse between icons switches previews (no overlapping)
- [ ] Moving mouse completely away hides preview
- [ ] Hovering over preview window itself keeps it visible
- [ ] Close button works for each window
- [ ] Multiple windows of same app show multiple previews

## Original X11 Behavior Reference

The X11 version handles hover differently:
- Uses traditional GTK window positioning
- Reliable enter-notify/leave-notify events
- No layer-shell complications
- Reference implementation in original codebase

## Notes for Future Work

- Consider whether gtk-layer-shell is the right approach, or if transient popups would work better
- May need to investigate compositor-specific protocols for better event handling
- Window preview capture will likely be the most complex part remaining
- Consider adding configuration options for preview size, gap distance, etc.
