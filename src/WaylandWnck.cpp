/*
 * Wayland Wnck - Implementation using wlr-foreign-toplevel protocol
 * Based on successful test implementations
 */

#include "WaylandWnck.hpp"
#include "CaptureManager.hpp"
#include "GroupWindow.hpp"
#include "Group.hpp"
#include "Helpers.hpp"
#include "AppInfos.hpp"
#include "Dock.hpp"
#include "Store.tpp"
#include "WaylandWindowModel.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <algorithm>
#include <vector>

// Include generated protocol headers (will be generated during build)
extern "C" {
	#include "wlr-foreign-toplevel-management-unstable-v1-client.h"
}

namespace WaylandWnck
{
	// Global Wayland objects
	wl_display* display = nullptr;
	wl_registry* registry = nullptr;
	wl_seat* seat = nullptr;
	zwlr_foreign_toplevel_manager_v1* toplevel_manager = nullptr;

	// Window tracking
	Store::KeyStore<void*, GroupWindow*> mGroupWindows;
	static WaylandWindowModel::ToplevelModel mModel;

	// Forward declarations of internal functions
	static std::string getGroupNameSys(zwlr_foreign_toplevel_handle_v1* handle);

	// ============================================================================
	// Protocol Event Handlers
	// ============================================================================

	// Toplevel handle events (for individual windows)
	static void handle_toplevel_title(void* data, zwlr_foreign_toplevel_handle_v1* handle,
	                                  const char* title)
	{
		mModel.setTitle(handle, title);

		// Update GroupWindow if it exists and is valid
		GroupWindow* gw = mGroupWindows.get(handle);
		if (gw && gw->isValid()) {
			gw->updateState();
			if (gw->mGroupMenuItem)
				gw->mGroupMenuItem->updateLabel();
		}
	}

	static void handle_toplevel_app_id(void* data, zwlr_foreign_toplevel_handle_v1* handle,
	                                   const char* app_id)
	{
		mModel.setAppId(handle, app_id);
	}

	static void handle_toplevel_output_enter(void*, zwlr_foreign_toplevel_handle_v1* handle,
	                                         wl_output* output)
	{
		mModel.outputEnter(handle, output);
		GroupWindow* gw = mGroupWindows.get(handle);
		if (gw && gw->isValid())
			gw->updateState();
	}

	static void handle_toplevel_output_leave(void*, zwlr_foreign_toplevel_handle_v1* handle,
	                                        wl_output* output)
	{
		mModel.outputLeave(handle, output);
		GroupWindow* gw = mGroupWindows.get(handle);
		if (gw && gw->isValid())
			gw->updateState();
	}

	static void handle_toplevel_state(void* data, zwlr_foreign_toplevel_handle_v1* handle,
	                                 wl_array* state_array)
	{
		uint32_t new_state = STATE_NORMAL;

		// Parse state array
		uint32_t* state_data = static_cast<uint32_t*>(state_array->data);
		for (size_t i = 0; i < state_array->size / sizeof(uint32_t); ++i) {
			switch (state_data[i]) {
				case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED:
					new_state |= STATE_MAXIMIZED;
					break;
				case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED:
					new_state |= STATE_MINIMIZED;
					break;
				case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED:
					new_state |= STATE_ACTIVATED;
					break;
				case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN:
					new_state |= STATE_FULLSCREEN;
					break;
			}
		}

		uint32_t old_state = mModel.setState(handle, new_state, STATE_ACTIVATED);

		// Notify GroupWindow of activation state changes
		GroupWindow* gw = mGroupWindows.get(handle);
		if (!gw || !gw->isValid()) {
			if (gw) DL_WARN("state event on invalid GroupWindow");
			return;
		}

		bool was_active = (old_state & STATE_ACTIVATED) != 0;
		bool is_active = (new_state & STATE_ACTIVATED) != 0;

		if (is_active && !was_active) {
			// Window became active
			const WaylandWindowModel::WindowRecord* record = mModel.window(handle);
			DL_WINDOW("activated app=%s", record ? record->appId.c_str() : "");
			gw->onActivate();
		} else if (!is_active && was_active) {
			// Window became inactive
			const WaylandWindowModel::WindowRecord* record = mModel.window(handle);
			DL_WINDOW("deactivated app=%s", record ? record->appId.c_str() : "");
			gw->onUnactivate();
		}
	}

	static void handle_toplevel_done(void* data, zwlr_foreign_toplevel_handle_v1* handle)
	{
		// All events for this update have been sent
		GroupWindow* gw = mGroupWindows.get(handle);
		if (!gw) {
			// First "done" event - now we have app_id and title, create the GroupWindow
			mModel.markInitialDone(handle);
			const WaylandWindowModel::WindowRecord* record = mModel.window(handle);
			DL_WINDOW("new: app=%s title=%s",
			        record ? record->appId.c_str() : "",
			        record ? record->title.c_str() : "");
			GroupWindow* groupWindow = new GroupWindow(handle);
			mGroupWindows.push(handle, groupWindow);

			// If window is already active when created, manually trigger activation
			// This handles the case where Wayland sends the ACTIVATED state before we finish
			// creating the window, preventing the minimize-on-second-click bug
			uint32_t initial_state = record ? record->state : STATE_NORMAL;
			bool is_initially_active = (initial_state & STATE_ACTIVATED) != 0;
			if (is_initially_active) {
				groupWindow->onActivate();
			}
		} else if (gw->isValid()) {
			// Subsequent "done" events - just update state
			gw->updateState();
		}
	}

	static void handle_toplevel_closed(void* data, zwlr_foreign_toplevel_handle_v1* handle)
	{
		const WaylandWindowModel::WindowRecord* record = mModel.window(handle);
		DL_WINDOW("closed: app=%s",
		        record ? record->appId.c_str() : "(unknown)");

		GroupWindow* groupWindow = mGroupWindows.pop(handle);
		mModel.eraseWindow(handle);

		if (groupWindow) {
			delete groupWindow;
		}

		zwlr_foreign_toplevel_handle_v1_destroy(handle);
	}

	static void handle_toplevel_parent(void*, zwlr_foreign_toplevel_handle_v1* handle,
	                                   zwlr_foreign_toplevel_handle_v1* parent)
	{
		mModel.setParent(handle, parent);
	}

	static const zwlr_foreign_toplevel_handle_v1_listener toplevel_listener = {
		.title = handle_toplevel_title,
		.app_id = handle_toplevel_app_id,
		.output_enter = handle_toplevel_output_enter,
		.output_leave = handle_toplevel_output_leave,
		.state = handle_toplevel_state,
		.done = handle_toplevel_done,
		.closed = handle_toplevel_closed,
		.parent = handle_toplevel_parent,
	};

	// Manager events (for new windows)
	static void handle_manager_toplevel(void* data,
	                                    zwlr_foreign_toplevel_manager_v1* manager,
	                                    zwlr_foreign_toplevel_handle_v1* handle)
	{
		// Initialize window data
		mModel.ensureWindow(handle);

		// Add listener to receive title, app_id, state events
		zwlr_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_listener, nullptr);

		// Don't create GroupWindow yet - wait for "done" event after app_id is received
	}

	static void handle_manager_finished(void* data,
	                                   zwlr_foreign_toplevel_manager_v1* manager)
	{
		// Compositor is shutting down
		DL_WAYLAND("manager finished - compositor shutting down");
	}

	static const zwlr_foreign_toplevel_manager_v1_listener manager_listener = {
		.toplevel = handle_manager_toplevel,
		.finished = handle_manager_finished,
	};

	// Seat events (needed for activation)
	static void handle_seat_capabilities(void*, wl_seat*, uint32_t) {}
	static void handle_seat_name(void*, wl_seat*, const char*) {}

	static const wl_seat_listener seat_listener = {
		.capabilities = handle_seat_capabilities,
		.name = handle_seat_name,
	};

	// Registry events (for discovering protocol interfaces)
	static void handle_registry_global(void* data, wl_registry* registry,
	                                   uint32_t name, const char* interface,
	                                   uint32_t version)
	{
		if (strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
			toplevel_manager = static_cast<zwlr_foreign_toplevel_manager_v1*>(
				wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface,
				               std::min(version, 3u))
			);
			zwlr_foreign_toplevel_manager_v1_add_listener(toplevel_manager, &manager_listener, nullptr);
		}
		else if (strcmp(interface, wl_seat_interface.name) == 0) {
			seat = static_cast<wl_seat*>(
				wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 1u))
			);
			wl_seat_add_listener(seat, &seat_listener, nullptr);
		}

		// Also register with CaptureManager for ext-* protocols
		CaptureManager::instance().handleRegistryGlobal(registry, name, interface, version);
	}

	static void handle_registry_global_remove(void*, wl_registry*, uint32_t) {}

	static const wl_registry_listener registry_listener = {
		.global = handle_registry_global,
		.global_remove = handle_registry_global_remove,
	};

	// ============================================================================
	// Public API Implementation
	// ============================================================================

	void init()
	{
		DL_INIT("connecting to Wayland");

		// Connect to Wayland display
		display = wl_display_connect(nullptr);
		if (!display) {
			DL_ERR("failed to connect to Wayland display");
			return;
		}

		// Get registry
		registry = wl_display_get_registry(display);
		if (!registry) {
			DL_ERR("failed to get registry");
			wl_display_disconnect(display);
			display = nullptr;
			return;
		}

		// Add listener and discover interfaces
		wl_registry_add_listener(registry, &registry_listener, nullptr);
		wl_display_roundtrip(display);

		if (!toplevel_manager) {
			DL_ERR("foreign-toplevel-manager not available - compositor may not support this protocol");
			wl_registry_destroy(registry);
			wl_display_disconnect(display);
			display = nullptr;
			registry = nullptr;
			return;
		}

		if (!seat) {
			DL_WARN("wl_seat not available");
		}

		// Get initial window list
		wl_display_roundtrip(display);

		// Initialize CaptureManager
		CaptureManager::instance().init(display);
	}

	void cleanup()
	{
		// Cleanup CaptureManager first
		CaptureManager::instance().cleanup();

		std::vector<std::pair<void*, GroupWindow*>> windows;
		mGroupWindows.forEach([&windows](std::pair<const void*, GroupWindow*> pair) {
			windows.push_back(std::make_pair(const_cast<void*>(pair.first), pair.second));
		});
		mGroupWindows.mList.clear();
		mModel.clearWindows();

		for (std::pair<void*, GroupWindow*>& pair : windows) {
			delete pair.second;
			if (pair.first)
				zwlr_foreign_toplevel_handle_v1_destroy(
					static_cast<zwlr_foreign_toplevel_handle_v1*>(pair.first));
		}

		// Cleanup Wayland objects
		if (seat) {
			wl_seat_destroy(seat);
			seat = nullptr;
		}
		if (toplevel_manager) {
			zwlr_foreign_toplevel_manager_v1_destroy(toplevel_manager);
			toplevel_manager = nullptr;
		}
		if (registry) {
			wl_registry_destroy(registry);
			registry = nullptr;
		}
		if (display) {
			wl_display_disconnect(display);
			display = nullptr;
		}
	}

	void dispatch()
	{
		if (display) {
			// Dispatch pending events (non-blocking)
			wl_display_dispatch_pending(display);
			wl_display_flush(display);
		}
	}

	int getDisplayFd()
	{
		return display ? wl_display_get_fd(display) : -1;
	}

	zwlr_foreign_toplevel_handle_v1* getActiveWindow()
	{
		return static_cast<zwlr_foreign_toplevel_handle_v1*>(mModel.activeHandle());
	}

	std::string getName(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return "";

		const WaylandWindowModel::WindowRecord* record = mModel.window(groupWindow->mWaylandHandle);
		if (record)
			return record->title;

		return "";
	}

	std::string getAppId(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return "";

		const WaylandWindowModel::WindowRecord* record = mModel.window(groupWindow->mWaylandHandle);
		if (record)
			return record->appId;

		return "";
	}

	std::string getGroupName(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return "";

		std::string groupName = Help::String::toLowercase(
			getGroupNameSys(static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle))
		);

		return groupName;
	}

	static std::string getGroupNameSys(zwlr_foreign_toplevel_handle_v1* handle)
	{
		const WaylandWindowModel::WindowRecord* record = mModel.window(handle);
		if (record && !record->appId.empty())
		{
			DL_WINDOW("getGroupName: using app_id='%s'", record->appId.c_str());
			return record->appId;
		}

		// Fallback to title if app_id is not available
		if (record && !record->title.empty())
		{
			DL_WARN("getGroupName: no app_id, falling back to title='%s'", record->title.c_str());
			return record->title;
		}

		DL_WARN("getGroupName: no app_id or title, using 'unknown'");
		return "unknown";
	}

	uint32_t getState(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return STATE_NORMAL;

		const WaylandWindowModel::WindowRecord* record = mModel.window(groupWindow->mWaylandHandle);
		if (record)
			return record->state;

		return STATE_NORMAL;
	}

	uint32_t getWindowId(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return 0;

		const WaylandWindowModel::WindowRecord* record = mModel.window(groupWindow->mWaylandHandle);
		return record ? record->id : 0;
	}

	std::optional<uint32_t> getWayfireViewId(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return std::nullopt;

		const WaylandWindowModel::WindowRecord* record = mModel.window(groupWindow->mWaylandHandle);
		if (!record)
			return std::nullopt;

		return record->wayfireViewId;
	}

	size_t getWindowOrdinal(GroupWindow* groupWindow, bool matchTitle)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return 0;

		return mModel.ordinalFor(groupWindow->mWaylandHandle, matchTitle);
	}

	bool isWindowOnAnyOutput(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return true;

		return mModel.isOnAnyOutput(groupWindow->mWaylandHandle);
	}

	GdkPixbuf* getMiniIcon(GroupWindow* groupWindow)
	{
		// Wayland protocol doesn't provide window icons.
		// Icons are loaded via AppInfo from .desktop files.
		return nullptr;
	}

	void recordInteraction(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return;

		mModel.recordInteraction(groupWindow->mWaylandHandle);
		if (groupWindow->mGroup)
			groupWindow->mGroup->setTopWindow(groupWindow);
	}

	void registerCaptureToplevel(ext_foreign_toplevel_handle_v1* handle)
	{
		mModel.ensureCapture(handle);
	}

	void unregisterCaptureToplevel(ext_foreign_toplevel_handle_v1* handle)
	{
		mModel.eraseCapture(handle);
	}

	void clearCaptureToplevels()
	{
		mModel.clearCaptures();
	}

	void setCaptureToplevelTitle(ext_foreign_toplevel_handle_v1* handle, const char* title)
	{
		mModel.setCaptureTitle(handle, title);
	}

	void setCaptureToplevelAppId(ext_foreign_toplevel_handle_v1* handle, const char* appId)
	{
		mModel.setCaptureAppId(handle, appId);
	}

	void setCaptureToplevelIdentifier(ext_foreign_toplevel_handle_v1* handle, const char* identifier)
	{
		mModel.setCaptureIdentifier(handle, identifier);
	}

	ext_foreign_toplevel_handle_v1* findCaptureToplevel(GroupWindow* groupWindow, std::string* reason)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle) {
			if (reason)
				*reason = "window missing";
			return nullptr;
		}

		WaylandWindowModel::CaptureMatch match = mModel.matchCapture(groupWindow->mWaylandHandle);
		if (reason)
			*reason = match.reason;

		return static_cast<ext_foreign_toplevel_handle_v1*>(match.handle);
	}

	GtkWidget* buildActionMenu(GroupWindow* groupWindow, Group* group)
	{
		// Build menu similar to original
		GtkWidget* menu = gtk_menu_new();

		AppInfo* appInfo = (groupWindow != NULL) ? groupWindow->mGroup->mAppInfo : group->mAppInfo;

		// Window actions for single window
		if (groupWindow != NULL)
		{
			uint32_t state = getState(groupWindow);

			// Minimize
			GtkWidget* minimizeItem = gtk_menu_item_new_with_label(_("Minimize"));
			gtk_widget_show(minimizeItem);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), minimizeItem);
			g_signal_connect(G_OBJECT(minimizeItem), "activate",
				G_CALLBACK(+[](GtkMenuItem* menuitem, GroupWindow* gw) {
					WaylandWnck::minimize(gw);
				}),
				groupWindow);

			// Maximize / Unmaximize
			if (state & STATE_MAXIMIZED)
			{
				GtkWidget* unmaximizeItem = gtk_menu_item_new_with_label(_("Unmaximize"));
				gtk_widget_show(unmaximizeItem);
				gtk_menu_shell_append(GTK_MENU_SHELL(menu), unmaximizeItem);
				g_signal_connect(G_OBJECT(unmaximizeItem), "activate",
					G_CALLBACK(+[](GtkMenuItem* menuitem, GroupWindow* gw) {
						WaylandWnck::unmaximize(gw);
					}),
					groupWindow);
			}
			else
			{
				GtkWidget* maximizeItem = gtk_menu_item_new_with_label(_("Maximize"));
				gtk_widget_show(maximizeItem);
				gtk_menu_shell_append(GTK_MENU_SHELL(menu), maximizeItem);
				g_signal_connect(G_OBJECT(maximizeItem), "activate",
					G_CALLBACK(+[](GtkMenuItem* menuitem, GroupWindow* gw) {
						WaylandWnck::maximize(gw);
					}),
					groupWindow);
			}

			// Close
			GtkWidget* closeWindow = gtk_menu_item_new_with_label(_("Close"));
			gtk_widget_show(closeWindow);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), closeWindow);
			g_signal_connect(G_OBJECT(closeWindow), "activate",
				G_CALLBACK(+[](GtkMenuItem* menuitem, GroupWindow* gw) {
					WaylandWnck::close(gw, 0);
				}),
				groupWindow);

			// Separator before app actions
			GtkWidget* separator = gtk_separator_menu_item_new();
			gtk_widget_show(separator);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), separator);
		}

		if (!appInfo->path.empty())
		{
			GtkWidget* launchAnother = gtk_menu_item_new_with_label(
				(groupWindow != NULL) ? _("Launch another") : _("Launch")
			);

			gtk_widget_show(launchAnother);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), launchAnother);

			g_signal_connect(G_OBJECT(launchAnother), "activate",
				G_CALLBACK(+[](GtkMenuItem* menuitem, AppInfo* appInfo) {
					appInfo->launch();
				}),
				appInfo);

			if (group != NULL)
			{
				GtkWidget* separator = gtk_separator_menu_item_new();
				GtkWidget* pinToggle = gtk_menu_item_new_with_label(group->mPinned ? _("Unpin") : _("Pin"));

				gtk_widget_show(separator);
				gtk_widget_show(pinToggle);

				gtk_menu_shell_append(GTK_MENU_SHELL(menu), separator);
				gtk_menu_shell_append(GTK_MENU_SHELL(menu), pinToggle);

				g_signal_connect(G_OBJECT(pinToggle), "activate",
					G_CALLBACK(+[](GtkMenuItem* menuitem, Group* group) {
						group->mPinned = !group->mPinned;
						if (!group->mPinned)
							group->updateStyle();
						Dock::savePinned();
					}),
					group);
			}

			if (group != NULL && group->mWindowsCount > 1)
			{
				GtkWidget* separator = gtk_separator_menu_item_new();
				gtk_widget_show(separator);

				GtkWidget* closeAll = gtk_menu_item_new_with_label(_("Close All"));
				gtk_widget_show(closeAll);

				gtk_menu_shell_append(GTK_MENU_SHELL(menu), separator);
				gtk_menu_shell_append(GTK_MENU_SHELL(menu), closeAll);

				g_signal_connect(G_OBJECT(closeAll), "activate",
					G_CALLBACK(+[](GtkMenuItem* menuitem, Group* group) {
						group->closeAll();
					}),
					group);
			}
		}

		return menu;
	}

	void close(GroupWindow* groupWindow, guint32 timestamp)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return;

		zwlr_foreign_toplevel_handle_v1_close(
			static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle)
		);
		dispatch();
	}

	void activate(GroupWindow* groupWindow, guint32 timestamp)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle || !seat)
			return;

		recordInteraction(groupWindow);
		zwlr_foreign_toplevel_handle_v1_activate(
			static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle),
			seat
		);
		dispatch();
	}

	void minimize(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return;

		recordInteraction(groupWindow);
		zwlr_foreign_toplevel_handle_v1_set_minimized(
			static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle)
		);
		dispatch();
	}

	void maximize(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle || !seat)
			return;

		recordInteraction(groupWindow);
		auto handle = static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle);

		// Maximize and activate (as requested by user)
		zwlr_foreign_toplevel_handle_v1_set_maximized(handle);
		zwlr_foreign_toplevel_handle_v1_activate(handle, seat);
		dispatch();
	}

	void unmaximize(GroupWindow* groupWindow)
	{
		if (!groupWindow || !groupWindow->mWaylandHandle)
			return;

		recordInteraction(groupWindow);
		zwlr_foreign_toplevel_handle_v1_unset_maximized(
			static_cast<zwlr_foreign_toplevel_handle_v1*>(groupWindow->mWaylandHandle)
		);
		dispatch();
	}

} // namespace WaylandWnck
