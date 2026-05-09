/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 *
 * Modified for Wayland support using wlr-foreign-toplevel protocol
 */

#include "GroupWindow.hpp"

#include "CaptureManager.hpp"

GroupWindow::GroupWindow(void* waylandHandle)
{
	mWaylandHandle = waylandHandle;
	mGroupMenuItem = new GroupMenuItem(this);

	std::string groupName = WaylandWnck::getGroupName(this);
	DL_WINDOW("groupName='%s'", groupName.c_str());

	AppInfo* appInfo = AppInfos::search(groupName);
	DL_WINDOW("appInfo: path='%s' name='%s'",
		appInfo->path.empty() ? "(empty)" : appInfo->path.c_str(),
		appInfo->name.empty() ? "(empty)" : appInfo->name.c_str());

	mGroup = Dock::prepareGroup(appInfo);

	// Note: In Wayland, events are handled by WaylandWnck.cpp
	// No signal connections needed here - the protocol automatically
	// sends us title, app_id, and state updates

	// Join the group
	getInGroup();

	// Initial state
	updateState();

	mGroupMenuItem->updateIcon();
	mGroupMenuItem->updateLabel();
}

GroupWindow::~GroupWindow()
{
	markDestroying();
	DL_WINDOW("destroying handle=%p", mWaylandHandle);
	CaptureManager::instance().cancelRequests(this);
	leaveGroup();
	delete mGroupMenuItem;
	markDestroyed();
}

void GroupWindow::getInGroup()
{
	if (mGroupAssociated)
		return;

	mGroup->add(this);
	mGroupAssociated = true;
}

void GroupWindow::leaveGroup()
{
	if (!mGroupAssociated)
		return;

	bool wasActive = getState(WaylandWnck::STATE_ACTIVATED);
	mGroup->remove(this);
	if (wasActive)
		mGroup->onWindowUnactivate();
	mGroupAssociated = false;
}

void GroupWindow::onActivate()
{
	Help::Gtk::cssClassAdd(GTK_WIDGET(mGroupMenuItem->mItem), "active");
	gtk_widget_queue_draw(GTK_WIDGET(mGroupMenuItem->mItem));

	if (mGroupAssociated)
		mGroup->onWindowActivate(this);
}

void GroupWindow::onUnactivate()
{
	Help::Gtk::cssClassRemove(GTK_WIDGET(mGroupMenuItem->mItem), "active");
	gtk_widget_queue_draw(GTK_WIDGET(mGroupMenuItem->mItem));

	if (mGroupAssociated)
		mGroup->onWindowUnactivate();
}

bool GroupWindow::getState(uint32_t flagMask)
{
	return (mState & flagMask) != 0;
}

void GroupWindow::activate(guint32 timestamp)
{
	WaylandWnck::activate(this, timestamp);
}

void GroupWindow::minimize()
{
	WaylandWnck::minimize(this);
}

void GroupWindow::showMenu() {}

void GroupWindow::updateState()
{
	mState = WaylandWnck::getState(this);

	// Simplified state checking for Wayland
	// The protocol doesn't expose workspace/geometry information directly
	// For now, we show all windows that aren't marked to skip the tasklist

	bool onWorkspace = true; // Always true for now
	bool onScreen = true;    // Always true for now

	// TODO: Re-implement workspace filtering using ext_workspace protocol if needed
	// TODO: Re-implement monitor filtering using wl_output events if needed

	// Check if window should be on tasklist
	// In Wayland, we don't have SKIP_TASKLIST flag exposed through the protocol
	// For now, assume all windows should be shown
	bool onTasklist = true;

	if (onWorkspace && onTasklist && onScreen)
	{
		getInGroup();
	}
	else
		leaveGroup();

	gtk_widget_show(GTK_WIDGET(mGroupMenuItem->mItem));
}
