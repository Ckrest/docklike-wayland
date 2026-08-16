AM_CXXFLAGS = -DPACKAGE_LOCALE_DIR=\"$(localedir)\" $(GTK_CFLAGS) $(CAIRO_CFLAGS) $(WAYLAND_CFLAGS) $(GTK_LAYER_SHELL_CFLAGS) $(JSON_GLIB_CFLAGS) $(SENSORS_CFLAGS) --std=c++17
AM_CFLAGS = $(WAYLAND_CFLAGS)

plugindir = $(libdir)/xfce4/panel/plugins
plugin_LTLIBRARIES = libdocklike.la

libdocklike_la_SOURCES =							\
		Theme.cpp Theme.hpp							\
		AppInfos.cpp AppInfos.hpp					\
		Settings.cpp Settings.hpp					\
		Group.cpp Group.hpp							\
		GroupMenu.cpp GroupMenu.hpp					\
		GroupMenuItem.cpp GroupMenuItem.hpp			\
		GroupWindow.cpp GroupWindow.hpp				\
		Helpers.cpp Helpers.hpp						\
		HoverManager.cpp HoverManager.hpp			\
		Plugin.cpp Plugin.hpp						\
		Dock.cpp Dock.hpp							\
		WaylandWnck.cpp WaylandWnck.hpp				\
		WaylandWindowModel.hpp						\
		WayfireAlphaClient.cpp WayfireAlphaClient.hpp \
		CaptureManager.cpp CaptureManager.hpp		\
		wlr-foreign-toplevel-management-unstable-v1-protocol.c \
		wlr-foreign-toplevel-management-unstable-v1-client.h \
		ext-foreign-toplevel-list-v1-protocol.c \
		ext-foreign-toplevel-list-v1-client-protocol.h \
		ext-image-capture-source-v1-protocol.c \
		ext-image-capture-source-v1-client-protocol.h \
		ext-image-copy-capture-v1-protocol.c \
		ext-image-copy-capture-v1-client-protocol.h \
		SettingsDialog.cpp SettingsDialog.hpp		\
		State.tpp 									\
		Store.tpp									\
		register.c									\
		_gresources.xml _dialogs.xml				\
		_gresources.c

_gresources.c: _gresources.xml _dialogs.xml
	glib-compile-resources --generate-source --target _gresources.c _gresources.xml

libdocklike_la_CPPFLAGS = @LIBXFCE4PANEL_CFLAGS@ @LIBXFCE4UI_CFLAGS@ $(WAYLAND_CFLAGS) $(GTK_LAYER_SHELL_CFLAGS) $(JSON_GLIB_CFLAGS)

libdocklike_la_LDFLAGS = -avoid-version -module -no-undefined -export-symbols-regex '^xfce_panel_module_(preinit|init|construct)'

libdocklike_la_LIBADD = @LIBXFCE4PANEL_LIBS@ @LIBXFCE4UI_LIBS@ $(GTK_LIBS) $(CAIRO_LIBS) $(WAYLAND_LIBS) $(GTK_LAYER_SHELL_LIBS) $(JSON_GLIB_LIBS)

pluginsdir = $(datadir)/xfce4/panel/plugins
plugins_in_files = docklike.desktop.in
plugins_DATA = $(plugins_in_files:.desktop.in=.desktop)
@INTLTOOL_DESKTOP_RULE@

EXTRA_DIST = $(plugins_in_files)

CLEANFILES = $(NULL)
DISTCLEANFILES = docklike.desktop
