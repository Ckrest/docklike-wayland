/*
 * Wayland window tracking facade using wlr-foreign-toplevel protocol
 * Provides the window-management API used by the dock UI
 */

#ifndef WAYLAND_WNCK_HPP
#define WAYLAND_WNCK_HPP

#include <optional>
#include <string>
#include <map>
#include <wayland-client.h>
#include <gtk/gtk.h>
#include "Store.tpp"

// Forward declarations
class GroupWindow;
class Group;

// Wayland protocol structures
struct zwlr_foreign_toplevel_manager_v1;
struct zwlr_foreign_toplevel_handle_v1;
struct ext_foreign_toplevel_handle_v1;

namespace WaylandWnck
{
	// Initialize the Wayland connection and foreign-toplevel manager
	void init();

	// Cleanup
	void cleanup();

	// Get the currently active window handle (replaces getActiveWindowXID)
	zwlr_foreign_toplevel_handle_v1* getActiveWindow();

	// Window information getters
	std::string getName(GroupWindow* groupWindow);
	std::string getAppId(GroupWindow* groupWindow);
	std::string getGroupName(GroupWindow* groupWindow);
	uint32_t getState(GroupWindow* groupWindow); // Returns bitmask of window states
	uint32_t getWindowId(GroupWindow* groupWindow);
	std::optional<uint32_t> getWayfireViewId(GroupWindow* groupWindow);
	size_t getWindowOrdinal(GroupWindow* groupWindow, bool matchTitle);
	bool isWindowOnAnyOutput(GroupWindow* groupWindow);
	GdkPixbuf* getMiniIcon(GroupWindow* groupWindow);

	// Build action menu for window/group
	GtkWidget* buildActionMenu(GroupWindow* groupWindow, Group* group);

	// Window control actions
	void close(GroupWindow* groupWindow, guint32 timestamp);
	void activate(GroupWindow* groupWindow, guint32 timestamp);
	void minimize(GroupWindow* groupWindow);
	void maximize(GroupWindow* groupWindow);
	void unmaximize(GroupWindow* groupWindow);
	void recordInteraction(GroupWindow* groupWindow);

	// Capture source identity bridge. CaptureManager owns the ext handles but
	// matching lives in the shared window model.
	void registerCaptureToplevel(ext_foreign_toplevel_handle_v1* handle);
	void unregisterCaptureToplevel(ext_foreign_toplevel_handle_v1* handle);
	void clearCaptureToplevels();
	void setCaptureToplevelTitle(ext_foreign_toplevel_handle_v1* handle, const char* title);
	void setCaptureToplevelAppId(ext_foreign_toplevel_handle_v1* handle, const char* appId);
	void setCaptureToplevelIdentifier(ext_foreign_toplevel_handle_v1* handle, const char* identifier);
	ext_foreign_toplevel_handle_v1* findCaptureToplevel(GroupWindow* groupWindow, std::string* reason = nullptr);

	// Process Wayland events (should be called regularly)
	void dispatch();

	// Get Wayland display file descriptor for event loop integration
	int getDisplayFd();

	// State flags (matching WnckWindowState values where possible)
	enum WindowState {
		STATE_NORMAL = 0,
		STATE_MINIMIZED = 1 << 0,
		STATE_MAXIMIZED = 1 << 1,
		STATE_FULLSCREEN = 1 << 2,
		STATE_ACTIVATED = 1 << 3,
	};

	// Compatibility defines for old Wnck state flags
	// Note: Wayland protocol doesn't expose SKIP_TASKLIST, so we define it as 0
	// This makes all SKIP_TASKLIST checks always return false (showing all windows)
	constexpr uint32_t WNCK_WINDOW_STATE_SKIP_TASKLIST = 0;

	// Global data accessible to other modules
	extern wl_display* display;
	extern wl_registry* registry;
	extern wl_seat* seat;
	extern zwlr_foreign_toplevel_manager_v1* toplevel_manager;

	// Window tracking (using Store for compatibility with existing code)
	extern Store::KeyStore<void*, GroupWindow*> mGroupWindows;
}

#endif // WAYLAND_WNCK_HPP
