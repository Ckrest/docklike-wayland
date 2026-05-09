/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "Settings.hpp"

namespace Settings
{
	std::string mPath;
	GKeyFile* mFile;

	State<bool> forceIconSize;
	State<int> iconSize;

	State<bool> noWindowsListIfSingle;

	State<int> indicatorOrientation;
	State<int> indicatorStyle;
	State<GdkRGBA*> indicatorColor;

	State<std::list<std::string>> pinnedAppList;

	void init()
	{

		mPath = xfce_panel_plugin_save_location(Plugin::mXfPlugin, true);
		mFile = g_key_file_new();

		if (g_file_test(mPath.c_str(), G_FILE_TEST_IS_REGULAR))
			g_key_file_load_from_file(mFile, mPath.c_str(), G_KEY_FILE_NONE, NULL);
		
		// Look for a default config file in XDG_CONFIG_DIRS/xfce4/panel/docklike.rc
		else {
			gchar* default_config = xfce_resource_lookup(XFCE_RESOURCE_CONFIG, "xfce4/panel/docklike.rc");

			if (default_config != NULL && g_file_test(default_config, G_FILE_TEST_IS_REGULAR))
				g_key_file_load_from_file(mFile, default_config, G_KEY_FILE_NONE, NULL);

			g_free(default_config);
		}

		indicatorOrientation.setup(g_key_file_get_integer(mFile, "user", "indicatorOrientation", NULL),
			[](int indicatorOrientation) -> void {
				g_key_file_set_integer(mFile, "user", "indicatorOrientation", indicatorOrientation);
				saveFile();

				Dock::redraw();
			});

		forceIconSize.setup(g_key_file_get_boolean(mFile, "user", "forceIconSize", NULL),
			[](bool forceIconSize) -> void {
				g_key_file_set_boolean(mFile, "user", "forceIconSize", forceIconSize);
				saveFile();

				Dock::onPanelResize();
			});

		iconSize.setup(g_key_file_get_integer(mFile, "user", "iconSize", NULL),
			[](int iconSize) -> void {
				g_key_file_set_integer(mFile, "user", "iconSize", iconSize);
				saveFile();

				Dock::onPanelResize();
			});

		indicatorStyle.setup(g_key_file_get_integer(mFile, "user", "indicatorStyle", NULL),
			[](int indicatorStyle) -> void {
				g_key_file_set_integer(mFile, "user", "indicatorStyle", indicatorStyle);
				saveFile();

				Dock::redraw();
			});

		gchar* colorString = g_key_file_get_string(mFile, "user", "indicatorColor", NULL);
		GdkRGBA color;
		if (colorString == NULL || !gdk_rgba_parse(&color, colorString))
			gdk_rgba_parse(&color, "rgb(76,166,230)");
		g_free(colorString);

		indicatorColor.setup(gdk_rgba_copy(&color),
			[](GdkRGBA* indicatorColor) -> void {
				gchar* colorString = gdk_rgba_to_string(indicatorColor);
				g_key_file_set_string(mFile, "user", "indicatorColor", colorString);
				g_free(colorString);
				saveFile();

				Dock::redraw();
			});

		noWindowsListIfSingle.setup(g_key_file_get_boolean(mFile, "user", "noWindowsListIfSingle", NULL),
			[](bool noWindowsListIfSingle) -> void {
				g_key_file_set_boolean(mFile, "user", "noWindowsListIfSingle", noWindowsListIfSingle);
				saveFile();
			});

		gchar** pinnedListBuffer = g_key_file_get_string_list(mFile, "user", "pinned", NULL, NULL);
		pinnedAppList.setup(Help::Gtk::bufferToStdStringList(pinnedListBuffer),
			[](std::list<std::string> list) -> void {
				std::vector<char*> buf = Help::Gtk::stdToBufferStringList(list);
				g_key_file_set_string_list(mFile, "user", "pinned", buf.data(), buf.size());
				saveFile();
			});
		g_strfreev(pinnedListBuffer);
	}

	void saveFile()
	{
		g_key_file_save_to_file(mFile, mPath.c_str(), NULL);
	}
} // namespace Settings
