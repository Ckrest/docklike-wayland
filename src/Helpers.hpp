/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#ifndef G_LOG_DOMAIN
#define G_LOG_DOMAIN "docklike"
#endif

#ifndef HELPERS_HPP
#define HELPERS_HPP

#include <gtk/gtk.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <list>
#include <sstream>
#include <string>
#include <vector>

// =============================================================================
// Build-time logging configuration
// Edit these flags to enable/disable logging categories at compile time
// =============================================================================
#define DL_LOG_INIT      1   // Plugin/Dock/Wayland initialization
#define DL_LOG_WINDOW    0   // Window create/close/activate
#define DL_LOG_GROUP     0   // Group create/destroy/state
#define DL_LOG_MENU      0   // Menu popup/hide (spam-prone)
#define DL_LOG_HOVER     0   // Mouse enter/leave (spam-prone)
#define DL_LOG_HSM       0   // HoverManager state machine transitions
#define DL_LOG_CAPTURE   0   // Screenshot capture operations
#define DL_LOG_WAYLAND   0   // Protocol events
#define DL_LOG_APPINFO   0   // XDG directory scanning
#define DL_LOG_SETTINGS  0   // Settings load/save
#define DL_LOG_DRAG      0   // Drag and drop operations
#define DL_LOG_TRACE     0   // Function entry/exit (very verbose)

// =============================================================================
// Core logging macros - always active
// =============================================================================

// ERROR: Always logged (crashes, critical failures)
#define DL_ERR(fmt, ...) \
	g_warning("[docklike] ERROR %s:%d: " fmt, __func__, __LINE__, ##__VA_ARGS__)

// WARN: Always logged (unexpected but recoverable)
#define DL_WARN(fmt, ...) \
	g_warning("[docklike] WARN %s:%d: " fmt, __func__, __LINE__, ##__VA_ARGS__)

// =============================================================================
// Category-gated info logging
// =============================================================================
#define DL_INFO_IF(cond, fmt, ...) \
	do { if (cond) g_message("[docklike] %s: " fmt, __func__, ##__VA_ARGS__); } while(0)

// Category shortcuts
#define DL_INIT(fmt, ...)     DL_INFO_IF(DL_LOG_INIT, fmt, ##__VA_ARGS__)
#define DL_WINDOW(fmt, ...)   DL_INFO_IF(DL_LOG_WINDOW, fmt, ##__VA_ARGS__)
#define DL_GROUP(fmt, ...)    DL_INFO_IF(DL_LOG_GROUP, fmt, ##__VA_ARGS__)
#define DL_MENU(fmt, ...)     DL_INFO_IF(DL_LOG_MENU, fmt, ##__VA_ARGS__)
#define DL_HOVER(fmt, ...)    DL_INFO_IF(DL_LOG_HOVER, fmt, ##__VA_ARGS__)
#define DL_CAPTURE(fmt, ...)  DL_INFO_IF(DL_LOG_CAPTURE, fmt, ##__VA_ARGS__)
#define DL_WAYLAND(fmt, ...)  DL_INFO_IF(DL_LOG_WAYLAND, fmt, ##__VA_ARGS__)
#define DL_APPINFO(fmt, ...)  DL_INFO_IF(DL_LOG_APPINFO, fmt, ##__VA_ARGS__)
#define DL_SETTINGS(fmt, ...) DL_INFO_IF(DL_LOG_SETTINGS, fmt, ##__VA_ARGS__)
#define DL_DRAG(fmt, ...)     DL_INFO_IF(DL_LOG_DRAG, fmt, ##__VA_ARGS__)

// Function tracing (very verbose)
#define DL_TRACE() \
	do { if (DL_LOG_TRACE) g_message("[docklike] TRACE %s", __func__); } while(0)

// =============================================================================
// Narrative capture logging - tells the story of each capture
// =============================================================================
// Format: [CAP #id] STAGE: message
// This makes it easy to follow a single capture through its lifecycle
#define CAP_LOG(id, stage, fmt, ...) \
	do { if (DL_LOG_CAPTURE) g_message("[docklike] [CAP #%u] %s: " fmt, (id), (stage), ##__VA_ARGS__); } while(0)

// Batch logging for HoverManager
#define BATCH_LOG(fmt, ...) \
	do { if (DL_LOG_CAPTURE) g_message("[docklike] [BATCH] " fmt, ##__VA_ARGS__); } while(0)

namespace Help
{
	namespace String
	{
		void split(const std::string& str, std::list<std::string>& list, char delim);
		std::string toLowercase(std::string str);
		std::string numericOnly(std::string str);
		std::string getWord(std::string str, int index, char separator = ' ');
		std::string pathBasename(const std::string str);
		std::string trim(const std::string str);
	} // namespace String

	namespace Gtk
	{
		std::list<std::string> bufferToStdStringList(gchar** stringList);
		std::vector<char*> stdToBufferStringList(std::list<std::string>& stringList);

		int getChildPosition(GtkContainer* container, GtkWidget* child);

		void cssClassAdd(GtkWidget* widget, const char* className);
		void cssClassRemove(GtkWidget* widget, const char* className);

		class Timeout
		{
		  public:
			Timeout();

			void setup(uint ms, std::function<bool()> function);

			void start();
			void stop();

			uint mDuration;
			std::function<bool()> mFunction;

			uint mTimeoutId;
		};
	} // namespace Gtk
} // namespace Help

#endif