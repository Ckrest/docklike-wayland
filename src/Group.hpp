/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#ifndef DOCK_BUTTON_HPP
#define DOCK_BUTTON_HPP

#include <gtk/gtk.h>

#include <algorithm>
#include <iostream>
#include <math.h>

#include "AppInfos.hpp"
#include "GroupMenu.hpp"
#include "GroupWindow.hpp"
#include "Helpers.hpp"
#include "HoverManager.hpp"
#include "LifecycleGuard.hpp"
#include "State.tpp"

class GroupWindow;
class HoverManager;

class Group : public LifecycleGuard
{
  public:
	enum Style
	{
		Focus,
		Opened,
		Many,
		Hover,
		Super
	};

	Group(AppInfo* appInfo, bool pinned);
	~Group();

	void add(GroupWindow* window);
	void remove(GroupWindow* window);

	void activate(guint32 timestamp);
	void scrollWindows(guint32 timestamp, GdkScrollDirection direction);
	void closeAll();

	void resize();
	void setStyle(Style style, bool val);
	void updateStyle();
	void electNewTopWindow();

	void onDraw(cairo_t* cr);

	void onWindowActivate(GroupWindow* groupWindow);
	void onWindowUnactivate();

	void onButtonPress(GdkEventButton* event);
	void onButtonRelease(GdkEventButton* event);

	bool onDragMotion(GtkWidget* widget, GdkDragContext* context, int x, int y, guint time);
	void onDragLeave(const GdkDragContext* context, guint time);
	void onDragDataGet(const GdkDragContext* context, GtkSelectionData* selectionData, guint info, guint time);
	void onDragDataReceived(const GdkDragContext* context, int x, int y, const GtkSelectionData* selectionData, guint info, guint time);
	void onDragBegin(GdkDragContext* context);

	bool mHover;
	bool mPinned;
	GtkWidget* mButton;
	GdkPixbuf* mIconPixbuf;

	GroupMenu mGroupMenu;
	HoverManager* mHoverManager;  // State machine for hover/popup behavior
	bool mSFocus;
	bool mSOpened;
	bool mSMany;
	bool mSHover;
	bool mSSuper;

	LogicalState<uint> mWindowsCount;

	AppInfo* mAppInfo;
	Store::List<GroupWindow*> mWindows;

	// TODO: Window selection tracking needs review
	// Index into mWindows pointing to "most recent" window, but tracking is incomplete.
	// Only updated on Wayland ACTIVATED events (see onWindowActivate), which may not
	// capture all user interactions. May result in wrong window being selected for
	// activation, context menus, and other operations on multi-window groups.
	uint mTopWindowIndex;

	void setTopWindow(GroupWindow* groupWindow);

	bool mActive;
};

#endif