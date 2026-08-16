/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "GroupMenu.hpp"

#include "Group.hpp"
#include "GroupMenuItem.hpp"
#include "Helpers.hpp"
#include "HoverManager.hpp"
#include "Plugin.hpp"
#include "WayfireAlphaClient.hpp"

#include <gtk-layer-shell/gtk-layer-shell.h>

GroupMenu::GroupMenu(Group* dockButton)
{
	// Use regular GTK_WINDOW_TOPLEVEL for layer-shell
	mWindow = gtk_window_new(GTK_WINDOW_TOPLEVEL);

	// Initialize layer-shell for this window
	gtk_layer_init_for_window(GTK_WINDOW(mWindow));

	// Set layer to overlay (top layer, above windows)
	gtk_layer_set_layer(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_LAYER_OVERLAY);

	// Don't grab keyboard focus
	gtk_layer_set_keyboard_mode(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);

	// Anchoring will be set dynamically in popup() based on panel position
	// Always anchor LEFT for horizontal positioning
	gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
	gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_RIGHT, FALSE);

	// Allow clicking through to windows below when not hovering menu
	gtk_widget_set_can_focus(mWindow, FALSE);

	gtk_widget_add_events(mWindow, GDK_SCROLL_MASK);
	gtk_window_set_default_size(GTK_WINDOW(mWindow), 1, 1);
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(mWindow)), "stld");
	mGroup = dockButton;

	mVisible = mMouseHover = false;

	// Horizontal layout for side-by-side window previews with padding
	// Set spacing to 0 - we'll add margins to individual items instead
	mBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_margin_start(mBox, 10);
	gtk_widget_set_margin_end(mBox, 10);
	gtk_widget_set_margin_top(mBox, 10);
	gtk_widget_set_margin_bottom(mBox, 10);
	Help::Gtk::cssClassAdd(GTK_WIDGET(mBox), "menu");
	gtk_container_add(GTK_CONTAINER(mWindow), mBox);
	gtk_widget_show(mBox);

	//--------------------------------------------------

	g_signal_connect(G_OBJECT(mWindow), "enter-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEvent* event, GroupMenu* me) {
			// Delegate to HoverManager state machine
			me->mGroup->mHoverManager->onMenuEnter();
			me->mMouseHover = true;
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mWindow), "leave-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, GroupMenu* me) {
			if (event->detail == GDK_NOTIFY_INFERIOR)
				return false;

			// Delegate to HoverManager state machine
			me->mGroup->mHoverManager->onMenuLeave();
			WayfireAlphaClient::instance().endSession();
			me->mMouseHover = false;
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mWindow), "scroll-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventScroll* event, GroupMenu* me) {
			((Group*)me->mGroup)->scrollWindows(event->time, event->direction);
			return true;
		}),
		this);
}

void GroupMenu::add(GroupMenuItem* menuItem)
{
	gtk_box_pack_end(GTK_BOX(mBox), GTK_WIDGET(menuItem->mItem), false, true, 0);

	// Only re-popup if menu is already visible (user actively hovering)
	// Don't use mSHover - it can be stale after mouse leaves
	if (mVisible)
	{
		popup();
	}
}

void GroupMenu::remove(GroupMenuItem* menuItem)
{
	gtk_container_remove(GTK_CONTAINER(mBox), GTK_WIDGET(menuItem->mItem));
	gtk_window_resize(GTK_WINDOW(mWindow), 1, 1);

	if (mGroup->mWindowsCount < (Settings::noWindowsListIfSingle ? 2 : 1))
		gtk_widget_hide(mWindow);
}

void GroupMenu::popup()
{
	DL_MENU("showing windows=%d", (int)mGroup->mWindowsCount);

	// Defensive check: ensure widget is still valid
	if (mWindow == nullptr || !GTK_IS_WIDGET(mWindow))
	{
		DL_WARN("popup aborted - invalid window widget");
		return;
	}

	if (mGroup->mButton == nullptr || !GTK_IS_WIDGET(mGroup->mButton))
	{
		DL_WARN("popup aborted - invalid button widget");
		return;
	}

	if (mGroup->mWindowsCount >= (Settings::noWindowsListIfSingle ? 2 : 1))
	{
		WayfireAlphaClient::instance().beginSession();

		// Get button position and size
		GtkAllocation allocation;
		gtk_widget_get_allocation(mGroup->mButton, &allocation);

		// Get panel screen position (top, bottom, left, right)
		XfceScreenPosition screen_position = xfce_panel_plugin_get_screen_position(Plugin::mXfPlugin);

		// Position based on panel location (set anchors BEFORE showing)
		if (screen_position >= XFCE_SCREEN_POSITION_NW_H && screen_position <= XFCE_SCREEN_POSITION_N) {
			// Top panel - show below
			gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
			gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_BOTTOM, FALSE);
			gtk_layer_set_margin(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_TOP, 16);
		} else {
			// Bottom panel (or left/right) - show above
			gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_TOP, FALSE);
			gtk_layer_set_anchor(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
			gtk_layer_set_margin(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_BOTTOM, 16);
		}

		// Realize widgets first (creates surfaces) without showing
		gtk_widget_realize(mWindow);

		// Calculate size after realization
		GtkRequisition req;
		gtk_widget_get_preferred_size(mWindow, NULL, &req);
		gint window_width = req.width;

		// Calculate button center
		gint button_center_x = allocation.x + (allocation.width / 2);

		// Calculate left margin to center window over button
		gint left_margin = button_center_x - (window_width / 2);
		if (left_margin < 0) left_margin = 0;  // Don't go off screen

		gtk_layer_set_margin(GTK_WINDOW(mWindow), GTK_LAYER_SHELL_EDGE_LEFT, left_margin);

		gtk_widget_show_all(mWindow);

		mVisible = true;
	}
}

void GroupMenu::hide()
{
	DL_MENU("hiding");
	WayfireAlphaClient::instance().endSession();

	// Defensive check: ensure widget is still valid
	if (mWindow == nullptr || !GTK_IS_WIDGET(mWindow))
	{
		DL_WARN("hide aborted - invalid window widget");
		mVisible = false;
		return;
	}

	gtk_widget_hide(mWindow);
	mVisible = false;
}
