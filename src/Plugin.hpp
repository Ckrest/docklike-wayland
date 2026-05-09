/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 *
 * Modified for Wayland support using wlr-foreign-toplevel protocol
 */

#ifndef PLUGIN_HPP
#define PLUGIN_HPP

#include <gtk/gtk.h>

#include <iostream>
#include <string>
#include <vector>

#include "AppInfos.hpp"
#include "Settings.hpp"
#include "SettingsDialog.hpp"
#include "Theme.hpp"
#include "WaylandWnck.hpp"

extern "C"
{
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4ui/libxfce4ui.h>
#include <libxfce4util/libxfce4util.h>
}

#include "Dock.hpp"

namespace Plugin
{
	extern XfcePanelPlugin* mXfPlugin;
	extern GdkDevice* mPointer;
	extern GdkDisplay* display;
	extern GdkSeat* seat;

	void getPointerPosition(gint* x, gint* y);
	void aboutDialog();
	void cleanupWayland(bool removeSource = true);
} // namespace Plugin

#endif
