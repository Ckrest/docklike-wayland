/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

/*
 * CLICK HANDLER LOCATIONS:
 *
 * Icon click events are handled through GTK signal callbacks:
 * - Signal connections: Lines ~79-104 (button-press-event, button-release-event)
 * - onButtonPress():   Lines ~763+ (handles right-click context menus)
 * - onButtonRelease(): Lines ~787+ (handles left/middle clicks - THIS IS THE MAIN HANDLER)
 *
 * When you click a pinned icon:
 * - Line ~795: Launches app if pinned with no windows open
 * - Line ~803: Activates window if one exists but inactive
 * - Line ~799: Minimizes window if already active
 */

#include "Group.hpp"

#include "CaptureManager.hpp"
#include "Dock.hpp"
#include "GroupMenu.hpp"
#include "HoverManager.hpp"

#include <cstring>

static GtkTargetEntry entries[1] = {{(gchar*)"application/docklike_group", 0, 0}};
static GtkTargetList* targetList = gtk_target_list_new(entries, 1);

Group::Group(AppInfo* appInfo, bool pinned) : mGroupMenu(this)
{
	DL_GROUP("creating app=%s pinned=%d", appInfo ? appInfo->name.c_str() : "(null)", pinned);
	mButton = gtk_button_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(mButton), "group");
	gtk_style_context_add_class(gtk_widget_get_style_context(mButton), "flat");

	// Prevent button from accepting keyboard focus (fixes dotted line visual bug after drag)
	gtk_widget_set_can_focus(mButton, FALSE);

	mIconPixbuf = NULL;

	mAppInfo = appInfo;
	mPinned = pinned;
	mActive = false;

	mTopWindowIndex = 0;

	mSFocus = mSOpened = mSMany = mSHover = mSSuper = false;

	// Create hover state machine
	mHoverManager = new HoverManager(this);

	//--------------------------------------------------

	mWindowsCount.setup(
		0, [this]() -> uint {
			uint count = 0;
			mWindows.findIf([&count](GroupWindow* e) -> bool {
				if (!e->getState(WaylandWnck::WNCK_WINDOW_STATE_SKIP_TASKLIST))
				{
				++count;
				if (count == 2) return true;
				}
			return false;
		});

		return count; },
		[this](uint windowsCount) -> void { updateStyle(); });

	//--------------------------------------------------

	g_signal_connect(
		G_OBJECT(mButton), "button-press-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* event, Group* me) {
			if (event->button != 3 && event->state & GDK_CONTROL_MASK)
				gtk_drag_begin_with_coordinates(widget, targetList, GDK_ACTION_MOVE, event->button, (GdkEvent*)event, -1, -1);

			if (event->state & GDK_CONTROL_MASK)
			{
				me->mGroupMenu.hide();
				return false;
			}

			me->onButtonPress(event);
			return true;
		}),
		this);

	g_signal_connect(
		G_OBJECT(mButton), "button-release-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventButton* event, Group* me) {
			if (event->button != 1 && event->button != 2)
				return false;

			// Only trigger click if mouse is still over the button
			int width = gtk_widget_get_allocated_width(widget);
			int height = gtk_widget_get_allocated_height(widget);
			if (event->x >= 0 && event->x < width && event->y >= 0 && event->y < height) {
				me->onButtonRelease(event);
			}
			return true;
		}),
		this);

	g_signal_connect(
		G_OBJECT(mButton), "scroll-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventScroll* event, Group* me) {
			me->scrollWindows(event->time, event->direction);
			return true;
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-begin",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, Group* me) {
			me->onDragBegin(context);
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-motion",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, guint time, Group* me) {
			return me->onDragMotion(widget, context, x, y, time);
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-leave",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, guint time, Group* me) {
			me->onDragLeave(context, time);
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-data-get",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, GtkSelectionData* data, guint info, guint time, Group* me) {
			me->onDragDataGet(context, data, info, time);
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-data-received",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, GtkSelectionData* data, guint info, guint time, Group* me) {
			me->onDragDataReceived(context, x, y, data, info, time);
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-end",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, Group* me) {
			// Always clean up the drop class when drag ends, regardless of success/failure
			GtkStyleContext* ctx = gtk_widget_get_style_context(me->mButton);
			gtk_style_context_remove_class(ctx, "drop");
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "drag-failed",
		G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, GtkDragResult result, Group* me) -> gboolean {
			// Clean up drop class on failed drags too
			GtkStyleContext* ctx = gtk_widget_get_style_context(me->mButton);
			gtk_style_context_remove_class(ctx, "drop");
			return false;
		}),
		this);

	g_signal_connect(G_OBJECT(mButton), "enter-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, Group* me) {
			// Delegate to HoverManager state machine
			me->mHoverManager->onButtonEnter();
			return false;
		}),
		this);

	g_signal_connect(
		G_OBJECT(mButton), "leave-notify-event",
		G_CALLBACK(+[](GtkWidget* widget, GdkEventCrossing* event, Group* me) {
			// Delegate to HoverManager state machine
			me->mHoverManager->onButtonLeave();
			return true;
		}),
		this);

	g_signal_connect(
		G_OBJECT(mButton), "draw", G_CALLBACK(+[](GtkWidget* widget, cairo_t* cr, Group* me) {
			me->onDraw(cr);
			return false;
		}),
		this);

	//--------------------------------------------------

	gtk_drag_dest_set(mButton, GTK_DEST_DEFAULT_DROP, entries, 1, GDK_ACTION_MOVE);

	if (mPinned)
		gtk_widget_show(mButton);

	g_object_set_data(G_OBJECT(mButton), "group", this);

	gtk_button_set_relief(GTK_BUTTON(mButton), GTK_RELIEF_NONE);

	gtk_widget_add_events(mButton, GDK_SCROLL_MASK);
	gtk_button_set_always_show_image(GTK_BUTTON(mButton), true);

	if (mAppInfo != NULL && !mAppInfo->icon.empty())
	{
		GtkWidget* icon;

		if (mAppInfo->icon[0] == '/')
			mIconPixbuf = gdk_pixbuf_new_from_file(mAppInfo->icon.c_str(), NULL);
		else
		{
			icon = gtk_image_new_from_icon_name(mAppInfo->icon.c_str(), GTK_ICON_SIZE_BUTTON);
			gtk_button_set_image(GTK_BUTTON(mButton), icon);
		}
	}
	else
	{
		GtkWidget* icon = gtk_image_new_from_icon_name("application-x-executable", GTK_ICON_SIZE_BUTTON);
		gtk_button_set_image(GTK_BUTTON(mButton), icon);
	}

	// Guard against Dock::mIconSize == 0 during early init, which causes
	// gdk_pixbuf_scale_simple(pixbuf, 0, 0) assertion failure for pinned
	// apps with absolute-path icons. The first onPanelResize signal will
	// call resize() on all groups once the size is known.
	if (Dock::mIconSize > 0)
		resize();
	updateStyle();
}

Group::~Group()
{
	markDestroying();
	DL_GROUP("destroying app=%s", mAppInfo ? mAppInfo->name.c_str() : "(null)");

	// Clean up HoverManager (stops all its timers)
	if (mHoverManager) {
		delete mHoverManager;
		mHoverManager = nullptr;
	}

	// Clean up GTK widget
	if (mButton != nullptr && GTK_IS_WIDGET(mButton))
	{
		gtk_widget_destroy(mButton);
		mButton = nullptr;
	}

	// Clean up pixbuf
	if (mIconPixbuf != nullptr)
	{
		g_object_unref(mIconPixbuf);
		mIconPixbuf = nullptr;
	}
	markDestroyed();
}

void Group::add(GroupWindow* window)
{
	DL_GROUP("window joining '%s'", mAppInfo ? mAppInfo->name.c_str() : "(null)");

	mWindows.push(window);
	rememberWindow(window);
	mWindowsCount.updateState();

	DL_GROUP("window joined '%s', count=%d",
		mAppInfo ? mAppInfo->name.c_str() : "(null)", (int)mWindowsCount);

	mGroupMenu.add(window->mGroupMenuItem);

	// Stop pending panel show and hide current panel when window is added
	// This handles the case where user clicks to launch while already hovering
	if (mHoverManager) {
		mHoverManager->forceClose();
	}

	if (mWindowsCount == 1 && !mPinned)
	{
		gtk_box_reorder_child(GTK_BOX(Dock::mBox), GTK_WIDGET(mButton), -1);
	}
}

void Group::remove(GroupWindow* window)
{
	mWindows.pop(window);
	mWindowMru.remove(window);
	mWindowsCount.updateState();

	DL_GROUP("window left '%s', count=%d",
		mAppInfo ? mAppInfo->name.c_str() : "(null)", (int)mWindowsCount);

	mGroupMenu.remove(window->mGroupMenuItem);

	if (mWindows.size() == 0)
	{
		mTopWindowIndex = 0;
		mWindowMru.clear();
		mActive = false;
		setStyle(Style::Focus, false);
	}
	else
		electNewTopWindow();
}

void Group::activate(guint32 timestamp)
{
	if (mWindowsCount == 0)
		return;

	GroupWindow* groupWindow = topWindow();
	if (!groupWindow)
		return;
	setTopWindow(groupWindow);
	groupWindow->activate(timestamp);
}

void Group::scrollWindows(guint32 timestamp, GdkScrollDirection direction)
{
	if (mPinned && mWindowsCount == 0)
		return;

	if (!mActive)
	{
		GroupWindow* groupWindow = topWindow();
		if (groupWindow)
		{
			setTopWindow(groupWindow);
			groupWindow->activate(timestamp);
		}
	}
	else
	{
		GroupWindow* current = topWindow();
		mTopWindowIndex = current ? mWindows.getIndex(current) : mTopWindowIndex;

		int windowCount = mWindows.size();
		if (windowCount <= 0)
			return;

		if (direction == GDK_SCROLL_UP)
			mTopWindowIndex = (mTopWindowIndex + 1) % windowCount;
		else if (direction == GDK_SCROLL_DOWN)
		{
			mTopWindowIndex = (mTopWindowIndex + windowCount - 1) % windowCount;
		}
		GroupWindow* groupWindow = mWindows.get(mTopWindowIndex);
		if (groupWindow)
		{
			setTopWindow(groupWindow);
			groupWindow->activate(timestamp);
		}
	}
}

void Group::closeAll()
{
	mWindows.forEach([](GroupWindow* w) -> void {
		if (!w->getState(WaylandWnck::WNCK_WINDOW_STATE_SKIP_TASKLIST))
			WaylandWnck::close(w, 0);
	});
}

void Group::resize()
{
	gtk_widget_set_size_request(mButton, (round((Dock::mPanelSize * 1.2) / 2) * 2), Dock::mPanelSize);

	GtkWidget* img;

	if (mIconPixbuf != NULL)
	{
		GdkPixbuf* pixbuf = gdk_pixbuf_scale_simple(mIconPixbuf, Dock::mIconSize, Dock::mIconSize, GDK_INTERP_HYPER);
		GtkWidget* icon = gtk_image_new_from_pixbuf(pixbuf);
		gtk_button_set_image(GTK_BUTTON(mButton), icon);
		img = gtk_button_get_image(GTK_BUTTON(mButton));
	}
	else
	{
		img = gtk_button_get_image(GTK_BUTTON(mButton));
		gtk_image_set_pixel_size(GTK_IMAGE(img), Dock::mIconSize);
	}

	gtk_widget_set_valign(img, GTK_ALIGN_CENTER);
}

void Group::setStyle(Style style, bool val)
{
	switch (style)
	{
	case Style::Focus:
	{
		if (mSFocus != val)
		{
			mSFocus = val;
			gtk_widget_queue_draw(mButton);
		}
		break;
	}
	case Style::Opened:
	{
		if (mSOpened != val)
		{
			mSOpened = val;
			gtk_widget_queue_draw(mButton);
		}
		break;
	}
	case Style::Many:
	{
		if (mSMany != val)
		{
			mSMany = val;
			gtk_widget_queue_draw(mButton);
		}
		break;
	}
	case Style::Hover:
	{
		if (mSHover != val)
		{
			mSHover = val;
			gtk_widget_queue_draw(mButton);
		}
		break;
	}
	case Style::Super:
	{
		if (mSSuper != val)
		{
			mSSuper = val;
			gtk_widget_queue_draw(mButton);
		}
		break;
	}
	}
}

void Group::onDraw(cairo_t* cr)
{

	int w = gtk_widget_get_allocated_width(GTK_WIDGET(mButton));
	int h = gtk_widget_get_allocated_height(GTK_WIDGET(mButton));

	double aBack = 0;

	//hovers ===================================================================

	if (mSHover || mSOpened)
		gtk_widget_set_opacity(mButton, 1);
	else
		gtk_widget_set_opacity(mButton, 0.92);

	if (mSSuper)
		aBack += 0.25;
	if (mSHover && mSFocus)
		aBack = 0.8;
	else if (mSHover || mSFocus)
		aBack += 0.5;

	if (aBack > 0)
	{
		cairo_set_source_rgba(cr, 0.5, 0.5, 0.5, aBack);
		cairo_rectangle(cr, 0, 0, w, h);
		cairo_fill(cr);
	}

	// indicators ==============================================================

	double rgb[3];

	if (mSFocus)
	{
		rgb[0] = (*Settings::indicatorColor).red;
		rgb[1] = (*Settings::indicatorColor).green;
		rgb[2] = (*Settings::indicatorColor).blue;
	}
	else
	{
		rgb[0] = 0.7;
		rgb[1] = 0.7;
		rgb[2] = 0.7;
	}

	switch (Settings::indicatorStyle)
	{
	case 0: //Bars -------------------------------------------------------------
	{
		const float BAR_WEIGHT = 0.9231;

		if (mSOpened)
		{
			cairo_set_source_rgba(cr, rgb[0], rgb[1], rgb[2], 1);

			if (Settings::indicatorOrientation == 0) // Bottom
				cairo_rectangle(cr, 0, round(h * BAR_WEIGHT), w, h - round(h * BAR_WEIGHT));
			else if (Settings::indicatorOrientation == 1) // Right
				cairo_rectangle(cr, round(w * BAR_WEIGHT), 0, w - round(w * BAR_WEIGHT), h);
			else if (Settings::indicatorOrientation == 2) // Top
				cairo_rectangle(cr, 0, 0, w, round(h * (1 - BAR_WEIGHT)));
			else // Left
				cairo_rectangle(cr, 0, 0, round(w * (1 - BAR_WEIGHT)), h);

			cairo_fill(cr);
		}

		if (mSMany && (mSOpened || mSHover))
		{
			int pat0;
			cairo_pattern_t* pat;
			if (Settings::indicatorOrientation == 0 || Settings::indicatorOrientation == 2)
			{
				pat0 = (int)w * 0.88;
				pat = cairo_pattern_create_linear(pat0, 0, w, 0);
			}
			else
			{
				pat0 = (int)h * 0.90;
				pat = cairo_pattern_create_linear(0, pat0, 0, h);
			}

			cairo_pattern_add_color_stop_rgba(pat, 0.0, 0, 0, 0, 0.45);
			cairo_pattern_add_color_stop_rgba(pat, 0.1, 0, 0, 0, 0.35);
			cairo_pattern_add_color_stop_rgba(pat, 0.3, 0, 0, 0, 0.15);

			if (aBack > 0) // Hovered
			{
				if (Settings::indicatorOrientation == 0 || Settings::indicatorOrientation == 2) // Bottom & Top
					cairo_rectangle(cr, pat0, 0, w - pat0, h);
				else // Right & Left
					cairo_rectangle(cr, 0, pat0, w, h - pat0);
			}
			else
			{
				if (Settings::indicatorOrientation == 0) // Bottom
					cairo_rectangle(cr, pat0, round(h * BAR_WEIGHT), w - pat0, round(h * (1 - BAR_WEIGHT)));
				else if (Settings::indicatorOrientation == 1) // Right
					cairo_rectangle(cr, round(w * BAR_WEIGHT), pat0, round(w * (1 - BAR_WEIGHT)), h - pat0);
				else if (Settings::indicatorOrientation == 2) // Top
					cairo_rectangle(cr, pat0, 0, w - pat0, round(h * (1 - BAR_WEIGHT)));
				else // Left
					cairo_rectangle(cr, 0, pat0, round(w * (1 - BAR_WEIGHT)), h - pat0);
			}

			cairo_set_source(cr, pat);
			cairo_fill(cr);

			cairo_pattern_destroy(pat);
		}

		break;
	}
	case 1: //Dots -------------------------------------------------------------
	{
		if (mSOpened)
		{
			const double dotRadius = std::max(h * (0.093), 2.);

			if (mSMany)
			{
				double x0, y0, x1, y1;

				if (Settings::indicatorOrientation == 0) // Bottom
				{
					x0 = (w / 2.) - dotRadius * 1.3;
					x1 = (w / 2.) + dotRadius * 1.3;
					y0 = y1 = h * 0.99;
				}
				else if (Settings::indicatorOrientation == 1) // Right
				{
					y0 = (h / 2.) - dotRadius * 1.3;
					y1 = (h / 2.) + dotRadius * 1.3;
					x0 = x1 = w * 0.99;
				}
				else if (Settings::indicatorOrientation == 2) // Top
				{
					x0 = (w / 2.) - dotRadius * 1.3;
					x1 = (w / 2.) + dotRadius * 1.3;
					y0 = y1 = h * 0.01;
				}
				else // Left
				{
					y0 = (h / 2.) - dotRadius * 1.3;
					y1 = (h / 2.) + dotRadius * 1.3;
					x0 = x1 = w * 0.01;
				}

				cairo_pattern_t* pat = cairo_pattern_create_radial(x0, y0, 0, x0, y0, dotRadius);
				cairo_pattern_add_color_stop_rgba(pat, 0.4, rgb[0], rgb[1], rgb[2], 1);
				cairo_pattern_add_color_stop_rgba(pat, 1, rgb[0], rgb[1], rgb[2], 0.10);
				cairo_set_source(cr, pat);

				cairo_arc(cr, x0, y0, dotRadius, 0.0, 2.0 * M_PI);
				cairo_fill(cr);

				cairo_pattern_destroy(pat);

				pat = cairo_pattern_create_radial(x1, y1, 0, x1, y1, dotRadius);
				cairo_pattern_add_color_stop_rgba(pat, 0.4, rgb[0], rgb[1], rgb[2], 1);
				cairo_pattern_add_color_stop_rgba(pat, 1, rgb[0], rgb[1], rgb[2], 0.10);
				cairo_set_source(cr, pat);

				cairo_arc(cr, x1, y1, dotRadius, 0.0, 2.0 * M_PI);
				cairo_fill(cr);

				cairo_pattern_destroy(pat);
			}
			else
			{
				double x, y;

				if (Settings::indicatorOrientation == 0) // Bottom
				{
					x = (w / 2.);
					y = h * 0.99;
				}
				else if (Settings::indicatorOrientation == 1) // Right
				{
					x = w * 0.99;
					y = (h / 2.);
				}
				else if (Settings::indicatorOrientation == 2) // Top
				{
					x = (w / 2.);
					y = h * 0.01;
				}
				else // Left
				{
					x = w * 0.01;
					y = (h / 2.);
				}

				cairo_pattern_t* pat = cairo_pattern_create_radial(x, y, 0, x, y, dotRadius);
				cairo_pattern_add_color_stop_rgba(pat, 0.4, rgb[0], rgb[1], rgb[2], 1);
				cairo_pattern_add_color_stop_rgba(pat, 1, rgb[0], rgb[1], rgb[2], 0.10);
				cairo_set_source(cr, pat);

				cairo_arc(cr, x, y, dotRadius, 0.0, 2.0 * M_PI);
				cairo_fill(cr);

				cairo_pattern_destroy(pat);
			}
		}

		break;
	}
	case 2: //Rectangles
	{
		const float BAR_WEIGHT = 0.9231;

		if (mSOpened)
		{
			int vw;
			if (Settings::indicatorOrientation == 0 || Settings::indicatorOrientation == 2) // Bottom & Top
				vw = w;
			else // Right & Left
				vw = h;

			if (mSMany)
			{
				int space = floor(vw / 4.5);
				int sep = vw / 11.;
				sep = std::max(sep - (sep % 2) + (vw % 2), 2);

				cairo_set_source_rgba(cr, rgb[0], rgb[1], rgb[2], 1);

				if (Settings::indicatorOrientation == 0) // Bottom
				{
					cairo_rectangle(cr, w / 2. - sep / 2. - space, round(h * BAR_WEIGHT), space, round(h * (1 - BAR_WEIGHT)));
					cairo_rectangle(cr, w / 2. + sep / 2., round(h * BAR_WEIGHT), space, round(h * (1 - BAR_WEIGHT)));
				}
				else if (Settings::indicatorOrientation == 1) // Right
				{
					cairo_rectangle(cr, round(w * BAR_WEIGHT), h / 2. - sep / 2. - space, round(w * (1 - BAR_WEIGHT)), space);
					cairo_rectangle(cr, round(w * BAR_WEIGHT), h / 2. + sep / 2., round(w * (1 - BAR_WEIGHT)), space);
				}
				else if (Settings::indicatorOrientation == 2) // Top
				{
					cairo_rectangle(cr, w / 2. - sep / 2. - space, 0, space, round(h * (1 - BAR_WEIGHT)));
					cairo_rectangle(cr, w / 2. + sep / 2., 0, space, round(h * (1 - BAR_WEIGHT)));
				}
				else // Left
				{
					cairo_rectangle(cr, 0, h / 2. - sep / 2. - space, round(w * (1 - BAR_WEIGHT)), space);
					cairo_rectangle(cr, 0, h / 2. + sep / 2., round(w * (1 - BAR_WEIGHT)), space);
				}

				cairo_fill(cr);
			}
			else
			{
				int space = floor(vw / 4.5);
				space = space + (space % 2) + (vw % 2);
				int start = (vw - space) / 2;

				cairo_set_source_rgba(cr, rgb[0], rgb[1], rgb[2], 1);

				if (Settings::indicatorOrientation == 0) // Bottom
					cairo_rectangle(cr, start, round(h * BAR_WEIGHT), space, round(h * (1 - BAR_WEIGHT)));
				else if (Settings::indicatorOrientation == 1) // Right
					cairo_rectangle(cr, round(w * BAR_WEIGHT), start, round(w * (1 - BAR_WEIGHT)), space);
				else if (Settings::indicatorOrientation == 2) // Top
					cairo_rectangle(cr, start, 0, space, round(h * (1 - BAR_WEIGHT)));
				else // Left
					cairo_rectangle(cr, 0, start, round(w * (1 - BAR_WEIGHT)), space);

				cairo_fill(cr);
			}
		}

		break;
	}
	}
}

void Group::updateStyle()
{
	int wCount = mWindowsCount;

	if (mPinned || wCount)
		gtk_widget_show(mButton);
	else
		gtk_widget_hide(mButton);

	if (wCount)
	{
		if (wCount == 1 && Settings::noWindowsListIfSingle)
			gtk_widget_set_tooltip_text(mButton, mAppInfo->name.c_str());
		else
			gtk_widget_set_tooltip_text(mButton, NULL);
		setStyle(Style::Opened, true);
	}
	else
	{
		gtk_widget_set_tooltip_text(mButton, mAppInfo->name.c_str());
		setStyle(Style::Opened, false);
		setStyle(Style::Focus, false);
	}

	if (wCount > 1)
		setStyle(Style::Many, true);
	else
		setStyle(Style::Many, false);
}

void Group::electNewTopWindow()
{
	if (mWindows.size() > 0)
	{
		GroupWindow* newTopWindow = nullptr;

		for (GroupWindow* candidate : mWindowMru) {
			if (candidate && candidate->isValid() && candidate->mGroup == this && candidate->mGroupAssociated) {
				newTopWindow = candidate;
				break;
			}
		}

		if (!newTopWindow) {
			newTopWindow = mWindows.findIf([](GroupWindow* candidate) -> bool {
				return candidate && candidate->getState(WaylandWnck::STATE_ACTIVATED);
			});
		}

		if (!newTopWindow)
			newTopWindow = mWindows.get(0);

		setTopWindow(newTopWindow);
	}
}

void Group::onWindowActivate(GroupWindow* groupWindow)
{
	if (!groupWindow->getState(WaylandWnck::WNCK_WINDOW_STATE_SKIP_TASKLIST))
	{
		mActive = true;
		setStyle(Style::Focus, true);
		setTopWindow(groupWindow);
	}
}

void Group::onWindowUnactivate()
{
	setStyle(Style::Focus, false);
	mActive = false;
}

void Group::setTopWindow(GroupWindow* groupWindow)
{
	if (!groupWindow)
		return;

	rememberWindow(groupWindow);
	mTopWindowIndex = mWindows.getIndex(groupWindow);
}

void Group::rememberWindow(GroupWindow* groupWindow)
{
	if (!groupWindow)
		return;

	mWindowMru.remove(groupWindow);
	mWindowMru.push_front(groupWindow);
}

GroupWindow* Group::topWindow()
{
	for (GroupWindow* candidate : mWindowMru) {
		if (candidate && candidate->isValid() && candidate->mGroup == this && candidate->mGroupAssociated)
			return candidate;
	}

	GroupWindow* indexed = mWindows.get(mTopWindowIndex);
	if (indexed)
		return indexed;

	return mWindows.get(0);
}

void Group::onButtonPress(GdkEventButton* event)
{
	if (event->button == 3)
	{
		GroupWindow* win = NULL;
		if (mWindowsCount > 0)
			win = topWindow();

		if (win == NULL && !mPinned)
			return;

		if (mHoverManager)
			mHoverManager->forceClose();

		GtkWidget* menu = WaylandWnck::buildActionMenu(win, this);

		xfce_panel_plugin_register_menu(Plugin::mXfPlugin, GTK_MENU(menu));
		gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(mButton), NULL);
		gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(mButton), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, (GdkEvent*)event);
	}
}

void Group::onButtonRelease(GdkEventButton* event)
{
	if (event->button == 2)
	{
		mAppInfo->launch();
	}
	else if (event->state & GDK_SHIFT_MASK || (mPinned && mWindowsCount == 0))
	{
		mAppInfo->launch();
	}
	else if (mActive)
	{
		GroupWindow* groupWindow = topWindow();
		if (groupWindow)
		{
			setTopWindow(groupWindow);
			groupWindow->minimize();
		}
	}
	else if (!mActive)
	{
		activate(event->time);
	}
}

bool Group::onDragMotion(GtkWidget* widget, GdkDragContext* context, int x, int y, guint time)
{
	// Note: Don't check for GDK_CONTROL_MASK here! Users naturally keep holding Ctrl while dragging.
	// The Ctrl key is only needed to INITIATE the drag (see button-press-event handler).

	// CSS "drop" class cleanup is handled by:
	// - onDragLeave(): When mouse leaves this icon
	// - onDragDataReceived(): When drop completes on this icon
	// - drag-end signal: When drag operation ends (catches cancellations/failures)
	// - drag-failed signal: Backup for explicit failures

	GList* tmp_list = gdk_drag_context_list_targets(context);
	if (tmp_list != NULL)
	{
		// Search for our custom target in the list (it might not be first!)
		bool found_docklike_target = false;
		for (GList* l = tmp_list; l != NULL; l = l->next) {
			char* name = gdk_atom_name(GDK_POINTER_TO_ATOM(l->data));
			if (strcmp(name, "application/docklike_group") == 0) {
				found_docklike_target = true;
				g_free(name);
				break;
			}
			g_free(name);
		}

		if (!found_docklike_target)
		{
			// Not a docklike icon being dragged, might be a file or something else
			if (mWindowsCount > 0)
			{
				GroupWindow* groupWindow = topWindow();
				if (groupWindow)
				{
					setTopWindow(groupWindow);
					groupWindow->activate(time);
				}

				// Show popup menu if not already visible
				if (!mGroupMenu.mVisible && mHoverManager) {
					mHoverManager->onButtonEnter();
				}
			}

			gdk_drag_status(context, GDK_ACTION_DEFAULT, time);
			return true;
		}
	}

	gtk_style_context_add_class(gtk_widget_get_style_context(mButton), "drop");

	gdk_drag_status(context, GDK_ACTION_MOVE, time);
	return true;
}

void Group::onDragLeave(const GdkDragContext* context, guint time)
{
	gtk_style_context_remove_class(gtk_widget_get_style_context(mButton), "drop");
}

void Group::onDragDataGet(const GdkDragContext* context, GtkSelectionData* selectionData, guint info, guint time)
{
	Group* me = this;

	gtk_selection_data_set(selectionData,
		gdk_atom_intern_static_string("application/docklike_group"),
		8,
		reinterpret_cast<const guchar*>(&me),
		sizeof(me));
}

void Group::onDragDataReceived(const GdkDragContext* context, int x, int y, const GtkSelectionData* selectionData,
	guint info, guint time)
{
	if (gtk_selection_data_get_length(selectionData) != sizeof(Group*))
	{
		gtk_style_context_remove_class(gtk_widget_get_style_context(mButton), "drop");
		return;
	}

	const guchar* raw = gtk_selection_data_get_data(selectionData);
	if (!raw)
	{
		gtk_style_context_remove_class(gtk_widget_get_style_context(mButton), "drop");
		return;
	}

	Group* source = nullptr;
	std::memcpy(&source, raw, sizeof(source));
	if (source && source != this)
		Dock::moveButton(source, this);

	// Clean up the drop class after the drop completes
	gtk_style_context_remove_class(gtk_widget_get_style_context(mButton), "drop");
}

void Group::onDragBegin(GdkDragContext* context)
{
	gtk_drag_set_icon_name(context, mAppInfo->icon.c_str(), 0, 0);
}
