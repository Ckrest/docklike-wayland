/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 *
 * Modified for Wayland support using wlr-foreign-toplevel protocol
 */

#ifndef GROUPWINDOW_HPP
#define GROUPWINDOW_HPP

#include <gtk/gtk.h>

#include <iostream>

#include "AppInfos.hpp"
#include "Dock.hpp"
#include "Group.hpp"
#include "GroupMenuItem.hpp"
#include "Helpers.hpp"
#include "LifecycleGuard.hpp"
#include "Plugin.hpp"
#include "WaylandWnck.hpp"

class GroupMenuItem;
class Group;

class GroupWindow : public LifecycleGuard
{
  public:
	GroupWindow(void* waylandHandle); // zwlr_foreign_toplevel_handle_v1*
	~GroupWindow();

	void getInGroup();
	void leaveGroup();

	void onActivate();
	void onUnactivate();

	bool getState(uint32_t flagMask);

	void activate(guint32 timestamp);
	void minimize();
	void showMenu();

	Group* mGroup;
	bool mGroupAssociated = false;

	void* mWaylandHandle; // zwlr_foreign_toplevel_handle_v1*
	GroupMenuItem* mGroupMenuItem;

	GdkMonitor* mMonitor = NULL;

	void updateState();
	unsigned short mState;
};

#endif