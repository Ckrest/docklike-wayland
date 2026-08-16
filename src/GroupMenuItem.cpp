/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "GroupMenuItem.hpp"
#include "Group.hpp"
#include "CaptureManager.hpp"
#include "HoverManager.hpp"
#include "WaylandWnck.hpp"
#include "WayfireAlphaClient.hpp"

static GtkTargetEntry entries[1] = {{(gchar*)"any", 0, 0}};

GroupMenuItem::GroupMenuItem(GroupWindow* groupWindow)
{
	mGroupWindow = groupWindow;
	mCaptureInProgress = false;

	mItem = (GtkEventBox*)gtk_event_box_new();
	Help::Gtk::cssClassAdd(GTK_WIDGET(mItem), "menu_item");
	gtk_widget_show(GTK_WIDGET(mItem));

	mGrid = (GtkGrid*)gtk_grid_new();
	// Remove any default grid spacing that might cause alignment issues
	gtk_grid_set_column_spacing(mGrid, 0);
	gtk_grid_set_row_spacing(mGrid, 0);
	gtk_widget_show(GTK_WIDGET(mGrid));
	gtk_container_add(GTK_CONTAINER(mItem), GTK_WIDGET(mGrid));

	// Row 0: Icon, label, and close button at TOP
	mIcon = (GtkImage*)gtk_image_new();
	gtk_widget_show(GTK_WIDGET(mIcon));
	gtk_grid_attach(mGrid, GTK_WIDGET(mIcon), 0, 0, 1, 1);

	mLabel = (GtkLabel*)gtk_label_new("");
	gtk_label_set_xalign(mLabel, 0);
	gtk_label_set_ellipsize(mLabel, PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(mLabel, 26);
	gtk_widget_show(GTK_WIDGET(mLabel));
	gtk_grid_attach(mGrid, GTK_WIDGET(mLabel), 1, 0, 1, 1);

	mCloseButton = (GtkButton*)gtk_button_new_with_label("⨯");
	gtk_widget_show(GTK_WIDGET(mCloseButton));
	gtk_grid_attach(mGrid, GTK_WIDGET(mCloseButton), 2, 0, 1, 1);

	// Row 1: Preview image at bottom (spans all 3 columns)
	mPreviewImage = (GtkImage*)gtk_image_new();
	// Screenshot will be captured when the popup is shown (on hover)
	// Add 5px margin to the right and bottom of each picture
	gtk_widget_set_margin_start(GTK_WIDGET(mPreviewImage), 0);
	gtk_widget_set_margin_end(GTK_WIDGET(mPreviewImage), 5);
	gtk_widget_set_margin_top(GTK_WIDGET(mPreviewImage), 5);
	gtk_widget_set_margin_bottom(GTK_WIDGET(mPreviewImage), 5);
	gtk_widget_set_halign(GTK_WIDGET(mPreviewImage), GTK_ALIGN_FILL);
	gtk_widget_set_hexpand(GTK_WIDGET(mPreviewImage), TRUE);
	gtk_widget_show(GTK_WIDGET(mPreviewImage));
	gtk_grid_attach(mGrid, GTK_WIDGET(mPreviewImage), 0, 1, 3, 1);

	g_object_ref(mItem);

	mDragSwitchTimeout.setup(250, [this]() {
		mGroupWindow->activate(0);
		return false;
	});

	//--------------------------------------------------

	g_signal_connect(G_OBJECT(mItem), "button-press-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* event, GroupMenuItem* me) {
			if (event->button == 1) {
				me->mGroupWindow->activate((event)->time);
				// Close the popup menu after activating the window
				me->mGroupWindow->mGroup->mGroupMenu.hide();
			}
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mItem), "enter-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, GroupMenuItem* me) {
			if (event->state & GDK_BUTTON1_MASK)
				me->mGroupWindow->activate(event->time);
			Help::Gtk::cssClassAdd(GTK_WIDGET(me->mItem), "hover");

			// Notify HoverManager that we're still hovering
			me->mGroupWindow->mGroup->mHoverManager->onMenuItemEnter();
			WayfireAlphaClient::instance().highlight(me->mGroupWindow);
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mItem), "leave-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, GroupMenuItem* me) {
			// Don't remove hover or start countdown if leaving to a child widget (like the close button)
			if (event->detail == GDK_NOTIFY_INFERIOR)
				return false;

			Help::Gtk::cssClassRemove(GTK_WIDGET(me->mItem), "hover");

			// Notify HoverManager that menu item was left
			me->mGroupWindow->mGroup->mHoverManager->onMenuItemLeave();
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mItem), "drag-leave",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, guint time, GroupMenuItem* me) {
			me->mGroupWindow->mGroup->mHoverManager->onMenuItemLeave();
			me->mDragSwitchTimeout.stop();
		}),
		this);

	g_signal_connect(G_OBJECT(mItem), "drag-motion",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, guint time, GroupMenuItem* me) {
			if (!me->mDragSwitchTimeout.mTimeoutId)
				me->mDragSwitchTimeout.start();

			me->mGroupWindow->mGroup->mHoverManager->onMenuItemEnter();
			gdk_drag_status(context, GDK_ACTION_DEFAULT, time);
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mCloseButton), "clicked",
		G_CALLBACK(+[](GtkButton* button, GroupMenuItem* me) {
			WaylandWnck::close(me->mGroupWindow, 0);
		}),
		this);

	g_signal_connect(G_OBJECT(mCloseButton), "enter-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, GroupMenuItem* me) {
			// Still hovering close button = still in menu
			me->mGroupWindow->mGroup->mHoverManager->onMenuItemEnter();
			return false;
		}),
		this);

	// Note: No leave event handler for close button - let the parent mItem handle it
	// since moving from button to item doesn't actually leave the menu item area

	gtk_drag_dest_set(GTK_WIDGET(mItem), GTK_DEST_DEFAULT_DROP, entries, 1, GDK_ACTION_MOVE);
}

GroupMenuItem::~GroupMenuItem()
{
	WayfireAlphaClient::instance().clear(mGroupWindow);
	mDragSwitchTimeout.stop();
	gtk_widget_destroy(GTK_WIDGET(mItem));
	g_object_unref(mItem);
}

void GroupMenuItem::updateLabel()
{
	gtk_label_set_text(mLabel, WaylandWnck::getName(mGroupWindow).c_str());
}

void GroupMenuItem::updateIcon()
{
	GdkPixbuf* iconPixbuf = WaylandWnck::getMiniIcon(mGroupWindow);
	if (iconPixbuf != NULL)
		gtk_image_set_from_pixbuf(GTK_IMAGE(mIcon), iconPixbuf);
}

void GroupMenuItem::captureWindowThumbnail()
{
	// Skip if capture already in progress
	if (mCaptureInProgress) {
		return;
	}

	// Check if capture protocol is available
	if (!CaptureManager::instance().isAvailable()) {
		return;
	}

	// Validate window
	if (!mGroupWindow || !mGroupWindow->isValid()) {
		return;
	}

	mCaptureInProgress = true;

	// Store references for the callback
	GroupMenuItem* self = this;
	GtkImage* targetImage = mPreviewImage;
	GroupWindow* groupWindow = mGroupWindow;
	Group* group = groupWindow->mGroup;

	// Request capture through the CaptureManager
	CaptureManager::instance().requestCapture(
		groupWindow, 320, 180,
		[self, targetImage, groupWindow, group](GdkPixbuf* pixbuf) {
			// Validate all objects before use
			if (!groupWindow || !groupWindow->isValid()) {
				if (pixbuf)
					g_object_unref(pixbuf);
				return;
			}

			self->mCaptureInProgress = false;

			if (pixbuf) {
				gtk_image_set_from_pixbuf(targetImage, pixbuf);
				g_object_unref(pixbuf);
			}

			// Notify HoverManager that capture is complete
			if (group && group->isValid() && group->mHoverManager)
				group->mHoverManager->onCaptureComplete();
		},
		CaptureManager::Priority::Normal
	);
}
