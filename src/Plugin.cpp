/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "Plugin.hpp"

#include "Helpers.hpp"
#include "WayfireAlphaClient.hpp"
#include <wayland-client.h>
#include <glib-unix.h>
#include <cerrno>
#include <cstring>

/* the website url */
#define PLUGIN_WEBSITE "https://github.com/nsz32/docklike-plugin"

namespace Plugin
{
	XfcePanelPlugin* mXfPlugin;
	GdkDevice* mPointer;
	GdkDisplay* display;
	GdkSeat* seat;
	guint mWaylandSourceId = 0;
	int mWaylandDispatchCount = 0;

	void cleanupWayland(bool removeSource)
	{
		if (removeSource && mWaylandSourceId != 0) {
			g_source_remove(mWaylandSourceId);
			mWaylandSourceId = 0;
		}

		WaylandWnck::cleanup();
	}

	void init(XfcePanelPlugin* xfPlugin)
	{
		DL_INIT("starting");
		xfce_textdomain(GETTEXT_PACKAGE, PACKAGE_LOCALE_DIR, NULL);

		mXfPlugin = xfPlugin;

		display = gdk_display_get_default();
		seat = gdk_display_get_default_seat(display);
		mPointer = gdk_seat_get_pointer(seat);

		Settings::init();
		AppInfos::init();
		Dock::init();
		WaylandWnck::init();
		WayfireAlphaClient::instance().restoreTaggedViews();
		Theme::init();

		// Integrate Wayland fd into GLib event loop
		int wayland_fd = WaylandWnck::getDisplayFd();
		if (wayland_fd >= 0) {
			mWaylandSourceId = g_unix_fd_add_full(G_PRIORITY_DEFAULT, wayland_fd,
				static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL),
				+[](gint fd, GIOCondition condition, gpointer data) -> gboolean {
					wl_display* display = static_cast<wl_display*>(data);
					if (!display || (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL))) {
						DL_WARN("Wayland fd closed or failed: condition=0x%x", condition);
						Plugin::mWaylandSourceId = 0;
						Plugin::cleanupWayland(false);
						return FALSE;
					}

					if (condition & G_IO_IN) {
						int prepare_result = wl_display_prepare_read(display);
						int read_result = 0;
						int dispatch_result = 0;

						if (prepare_result == 0) {
							read_result = wl_display_read_events(display);
							if (read_result >= 0)
								dispatch_result = wl_display_dispatch_pending(display);
						} else {
							dispatch_result = wl_display_dispatch_pending(display);
						}

						++Plugin::mWaylandDispatchCount;
						if (read_result < 0 || dispatch_result < 0) {
							DL_WARN("Wayland dispatch failed: prepare=%d read=%d dispatch=%d errno=%d (%s)",
								prepare_result, read_result, dispatch_result, errno, strerror(errno));
							Plugin::mWaylandSourceId = 0;
							Plugin::cleanupWayland(false);
							return FALSE;
						}

						int flush_result = wl_display_flush(display);
						if (flush_result < 0 && errno != EAGAIN) {
							DL_WARN("Wayland flush failed: errno=%d (%s)", errno, strerror(errno));
							Plugin::mWaylandSourceId = 0;
							Plugin::cleanupWayland(false);
							return FALSE;
						}

						if (Plugin::mWaylandDispatchCount % 100 == 0) {
							DL_WAYLAND("dispatch #%d", Plugin::mWaylandDispatchCount);
						}
					}
					return TRUE;
				}, (void*)WaylandWnck::display, NULL);
		}

		//--------------------------------------------------

		gtk_container_add(GTK_CONTAINER(mXfPlugin), GTK_WIDGET(Dock::mBox));

		xfce_panel_plugin_menu_show_configure(mXfPlugin);
		xfce_panel_plugin_menu_show_about(mXfPlugin);

		//--------------------------------------------------

		g_signal_connect(G_OBJECT(GTK_WIDGET(mXfPlugin)), "size-changed",
			G_CALLBACK(+[](XfcePanelPlugin* plugin, gint size) {
				Dock::onPanelResize(size);
				return true;
			}),
			NULL);

		g_signal_connect(G_OBJECT(GTK_WIDGET(mXfPlugin)), "orientation-changed",
			G_CALLBACK(+[](XfcePanelPlugin* plugin, GtkOrientation orientation) {
				Dock::onPanelOrientationChange(orientation);
			}),
			NULL);

		g_signal_connect(G_OBJECT(mXfPlugin), "configure-plugin",
			G_CALLBACK(+[](XfcePanelPlugin* plugin) {
				SettingsDialog::popup();
			}),
			NULL);

		g_signal_connect(G_OBJECT(mXfPlugin), "about",
			G_CALLBACK(+[](XfcePanelPlugin* plugin) {
				Plugin::aboutDialog();
			}),
			NULL);

		g_signal_connect(G_OBJECT(mXfPlugin), "free-data",
			G_CALLBACK(+[](XfcePanelPlugin* plugin) {
				WayfireAlphaClient::instance().restoreAll();
				Plugin::cleanupWayland(true);
			}),
			NULL);

		DL_INIT("completed");
	}

	void getPointerPosition(gint* x, gint* y)
	{
		gdk_device_get_position(mPointer, NULL, x, y);
	}

	void aboutDialog()
	{
		const gchar* authors[] = {
			"Nicolas Szabo <nszabo@vivaldi.net> © 2019-2020",
			"David Keogh <davidtkeogh@gmail.com> © 2020-2021"
			"\n",
			NULL};

		const gchar* translators =
			"Yamada Hayao <hayao@fascode.net> : ja\n"
			"Dmitry K <dkabishchev@ya.ru> : ru\n"
			"Fábio Meneghetti <fabiom@riseup.net> : pt\n"
			"Mirko Brombin <send@mirko.pm> : it\n"
			"Adem Kürşat Uzun <ademkursatuzun@gmail.com> : tr\n"
			"Santiago Soler <santiago.r.soler@gmail.com> : es\n"
			"fredii: de\n"
			"Lucas Hadjilucas <puzzle@outlook.com> : el\n"
			"Jan Kazemier : nl\n";

		gtk_show_about_dialog(NULL,
			"program-name", "Docklike Taskbar",
			"logo-icon-name", "preferences-system-windows",
			"comments", _("A modern, minimalist taskbar for XFCE."),
			"version", PACKAGE_VERSION,
			"copyright", "Copyright © 2019-2021",
			"license", "This program is free software : you can redistribute it and / or modify it under\n"
					   "the terms of the GNU General Public License as published by the Free Software\n"
					   "Foundation, either version 3 of the License, or (at your option) any later version.\n\n"

					   "This program is distributed in the hope that it will be useful, but WITHOUT ANY\n"
					   "WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS\n"
					   "FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.\n\n"

					   "You should have received a copy of the GNU General Public License\n"
					   "along with this program.  If not, see <https://www.gnu.org/licenses/>.",
			"website", PLUGIN_WEBSITE,
			"website-label", "xfce4-docklike-plugin",
			"authors", authors,
			"translator-credits", translators,
			//"documenters", documenters,
			NULL);
	}

} // namespace Plugin

//----------------------------------------------------------------------------------------------------------------------

extern "C" void construct(XfcePanelPlugin* xfPlugin)
{
	DL_INIT("entry point");
	Plugin::init(xfPlugin);
}
