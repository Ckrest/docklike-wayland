/*
 * WindowCapture - Window screenshot capture using ext-image-copy-capture protocol
 */

#ifndef WINDOW_CAPTURE_HPP
#define WINDOW_CAPTURE_HPP

#include <string>
#include <functional>
#include <wayland-client.h>
#include <gtk/gtk.h>

// Callback for when capture completes
typedef std::function<void(GdkPixbuf* pixbuf)> CaptureCallback;

namespace WindowCapture
{
	// Initialize the capture protocols on the given display
	void init(wl_display* display, wl_registry* registry);

	// Cleanup
	void cleanup();

	// Capture a window thumbnail by app_id and title
	// Returns immediately, calls callback when capture completes
	// callback receives nullptr on failure, otherwise a new GdkPixbuf (caller owns)
	void captureWindow(const std::string& app_id, const std::string& title,
	                   int target_width, int target_height,
	                   CaptureCallback callback);

	// Check if capture protocol is available
	bool isAvailable();

	// Registry handler to be called from WaylandWnck
	void handleRegistryGlobal(wl_registry* registry, uint32_t name,
	                          const char* interface, uint32_t version);
}

#endif // WINDOW_CAPTURE_HPP
