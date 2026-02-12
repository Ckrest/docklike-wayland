# Notes - docklike-wayland

Docklike taskbar plugin with Wayland support for xfce4-panel.

## Quick Reference

Build: `.system/build.sh`

## Hardcoded Paths

None - uses standard system paths.

## Dependencies

**Systems packages:**
- `desktop/xfce4-panel` - Requires Wayland-enabled panel

**OS packages:**
- `libxfce4panel-2.0-dev`
- `libgtk-3-dev`
- `make`, `gcc`

## Patches Applied

### 1. Wayland window tracking

- **Files:** Various window tracking and management code
- **Reason:** Wayland window tracking support
- **Upstream:** Not suitable (upstream is X11-focused)

### 2. Wayland-enabled panel integration

- **Files:** Panel integration code
- **Reason:** Integration with Wayland-enabled xfce4-panel
- **Upstream:** local-only

## Build Process

```bash
# Dependencies
sudo -A apt install libxfce4panel-2.0-dev libgtk-3-dev make gcc

# Build
.system/build.sh
```

**Installation paths:**
- `/usr/lib/x86_64-linux-gnu/xfce4/panel/plugins/`

## Upstream Sync

```bash
git fetch upstream
git log HEAD..upstream/main --oneline
git merge upstream/main
# Resolve conflicts in Wayland support code
# Test on Wayfire with Wayland-enabled xfce4-panel
```

## Testing

After installation:
1. Restart xfce4-panel: `systemctl --user restart xfce4-panel`
2. Add "Docklike" plugin to panel via Panel Preferences
3. Verify taskbar shows running applications
4. Test window activation by clicking taskbar items

## Known Issues

None currently. Plugin works on Wayland (Wayfire) with Wayland-enabled xfce4-panel.
