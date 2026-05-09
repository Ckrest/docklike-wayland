/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "AppInfos.hpp"

void AppInfo::launch()
{
	GDesktopAppInfo* info = g_desktop_app_info_new_from_filename(this->path.c_str());
	if (info == NULL)
		return;

	const gchar* command = g_app_info_get_commandline(G_APP_INFO(info));
	if (command == NULL)
	{
		g_object_unref(info);
		return;
	}

	// Expand field codes (remove %u, %U, %f, %F, etc.)
	gchar* icon_string = g_app_info_get_icon(G_APP_INFO(info))
		? g_icon_to_string(g_app_info_get_icon(G_APP_INFO(info)))
		: NULL;
	gchar* expanded = xfce_expand_desktop_entry_field_codes(command, NULL,
		icon_string,
		g_app_info_get_name(G_APP_INFO(info)),
		NULL,
		g_desktop_app_info_get_boolean(info, "Terminal"));

	gchar** argv = NULL;
	GError* error = NULL;

	// Respect the Path= key from the .desktop file for working directory
	gchar* desktop_path = g_desktop_app_info_get_string(info, "Path");
	gchar* fallback_dir = NULL;
	const gchar* working_dir = (desktop_path != NULL && desktop_path[0] != '\0')
		? desktop_path
		: (g_app_info_get_id(G_APP_INFO(info)) ? (fallback_dir = g_path_get_dirname(this->path.c_str())) : NULL);

	if (g_shell_parse_argv(expanded, NULL, &argv, &error))
	{
		// Use xfce_spawn to launch detached from panel (child_process=FALSE reparents to init)
		xfce_spawn(gdk_screen_get_default(),
			working_dir,
			argv, NULL, G_SPAWN_SEARCH_PATH,
			g_desktop_app_info_get_boolean(info, "StartupNotify"),
			gtk_get_current_event_time(),
			this->icon.c_str(),
			FALSE,  // child_process=FALSE means detach/reparent to init
			&error);

		g_strfreev(argv);
	}

	if (error != NULL)
	{
		DL_ERR("launch failed app=%s: %s", this->name.c_str(), error->message);
		g_error_free(error);
	}

	g_free(desktop_path);
	g_free(fallback_dir);
	g_free(icon_string);
	g_free(expanded);
	g_object_unref(info);
}

void AppInfo::launch_action(const gchar* action)
{
	GDesktopAppInfo* info = g_desktop_app_info_new_from_filename(this->path.c_str());
	if (info == NULL)
		return;

	// Get the action's Exec line from the desktop file
	gchar* action_group = g_strdup_printf("Desktop Action %s", action);
	GKeyFile* keyfile = g_key_file_new();

	if (g_key_file_load_from_file(keyfile, this->path.c_str(), G_KEY_FILE_NONE, NULL))
	{
		gchar* exec = g_key_file_get_string(keyfile, action_group, "Exec", NULL);
		if (exec != NULL)
		{
			// Expand field codes
			gchar* expanded = xfce_expand_desktop_entry_field_codes(exec, NULL,
				this->icon.c_str(), this->name.c_str(), NULL, FALSE);

			gchar** argv = NULL;
			GError* error = NULL;

			// Respect the Path= key from the .desktop file for working directory
			gchar* action_desktop_path = g_desktop_app_info_get_string(info, "Path");
			const gchar* action_working_dir = (action_desktop_path != NULL && action_desktop_path[0] != '\0')
				? action_desktop_path : NULL;

			if (g_shell_parse_argv(expanded, NULL, &argv, &error))
			{
				xfce_spawn(gdk_screen_get_default(),
					action_working_dir, argv, NULL, G_SPAWN_SEARCH_PATH,
					FALSE, gtk_get_current_event_time(),
					this->icon.c_str(), FALSE, &error);
				g_strfreev(argv);
			}

			g_free(action_desktop_path);

			if (error != NULL)
			{
				DL_ERR("launch action failed action=%s: %s", action, error->message);
				g_error_free(error);
			}

			g_free(expanded);
			g_free(exec);
		}
	}

	g_key_file_free(keyfile);
	g_free(action_group);
	g_object_unref(info);
}

void AppInfo::edit()
{
	gchar* quoted = g_shell_quote(this->path.c_str());
	gchar* command = g_strconcat("exo-desktop-item-edit ", quoted, NULL);
	g_free(quoted);

	gchar** argv = NULL;
	GError* error = NULL;

	if (g_shell_parse_argv(command, NULL, &argv, &error))
	{
		xfce_spawn(gdk_screen_get_default(),
			NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
			FALSE, gtk_get_current_event_time(),
			"preferences-desktop", FALSE, &error);
		g_strfreev(argv);
	}

	if (error != NULL)
	{
		DL_ERR("edit launcher failed: %s", error->message);
		g_error_free(error);
	}

	g_free(command);
}

namespace AppInfos
{
	std::list<std::string> mXdgDataDirs;
	Store::Map<const std::string, AppInfo*> mAppInfoWMClasses;
	Store::Map<const std::string, AppInfo*> mAppInfoIds;
	Store::Map<const std::string, AppInfo*> mAppInfoNames;

	pthread_mutex_t AppInfosLock;

	std::string parseId(const std::string id)
	{
		return id.substr(0, id.size() - 8);
	}

	void findXDGDirectories()
	{
		char* var = getenv("XDG_DATA_DIRS");
		if (var != NULL && var[0] != '\0')
		{
			Help::String::split(var, mXdgDataDirs, ':');
		}

		mXdgDataDirs.push_back("/usr/local/share");
		mXdgDataDirs.push_back("/usr/share");

		for (std::string& dirs : mXdgDataDirs)
		{
			dirs += "/applications/";
		}

		mXdgDataDirs.sort();
		mXdgDataDirs.unique();

		mXdgDataDirs.push_back(std::string(getenv("HOME")) + "/.local/share/applications/");
	}

	void loadDesktopEntry(const std::string& xdgDir, std::string filename)
	{
		if (filename.size() < 9 || filename.substr(filename.size() - 8, std::string::npos) != ".desktop")
			return;

		std::string id = filename.substr(0, filename.size() - 8);
		std::string path = xdgDir + id + ".desktop";

		GDesktopAppInfo* gAppInfo = g_desktop_app_info_new_from_filename(path.c_str());

		if (gAppInfo == NULL)
			return;

		pthread_mutex_lock(&AppInfosLock);

		std::string icon;
		char* icon_ = g_desktop_app_info_get_string(gAppInfo, "Icon");
		if (icon_ == NULL)
		{
			pthread_mutex_unlock(&AppInfosLock);
			g_object_unref(gAppInfo);
			return;
		}

		icon = Help::String::trim(icon_);

		std::string name;
		char* name_ = g_desktop_app_info_get_string(gAppInfo, "Name");
		if (name_ != NULL)
			name = name_;

		AppInfo* info = new AppInfo({path, icon, name});

		id = Help::String::toLowercase(id);
		mAppInfoIds.set(id, info);
		mAppInfoIds.set(path, info); // for saved pinned groups

		if (!name.empty())
		{
			name = Help::String::toLowercase(Help::String::trim(name));
			if (name.find(' ') == std::string::npos)
			{
				if (name != id)
					mAppInfoNames.set(name, info);
			}
		}

		std::string exec;
		char* exec_ = g_desktop_app_info_get_string(gAppInfo, "Exec");
		if (exec_ != NULL && exec_[0] != '\0')
		{
			std::string execLine = Help::String::toLowercase(Help::String::pathBasename(Help::String::trim(exec_)));

			exec = Help::String::getWord(execLine, 0);
			if (exec != "env" && exec != "exo-open")
			{
				if (exec != id && exec != name)
					mAppInfoNames.set(Help::String::toLowercase(exec), info);
			}
		}

		std::string wmclass;
		char* wmclass_ = g_desktop_app_info_get_string(gAppInfo, "StartupWMClass");
		if (wmclass_ != NULL && wmclass_[0] != '\0')
		{
			wmclass = Help::String::toLowercase(Help::String::trim(wmclass_));

			if (wmclass != id && wmclass != name && wmclass != exec)
				mAppInfoWMClasses.set(wmclass, info);
		}

		pthread_mutex_unlock(&AppInfosLock);
		g_free(icon_);
		g_free(name_);
		g_free(exec_);
		g_free(wmclass_);
		g_object_unref(gAppInfo);
	}

	void* threadedXDGDirectoryWatcher(void* dirPath)
	{
		DL_APPINFO("watching %s", ((std::string*)dirPath)->c_str());

		int fd = inotify_init();
		int wd = inotify_add_watch(fd, ((std::string*)dirPath)->c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);

		int i = 0, len = 0;
		char buf[1024];
		struct inotify_event* event;

		while (true)
		{
			i = 0;
			len = read(fd, buf, 1024);

			while (i < len)
			{
				event = (struct inotify_event*)&buf[i];
				DL_APPINFO("new file detected: %s", event->name);

				loadDesktopEntry(*(std::string*)dirPath, event->name);

				i += sizeof(struct inotify_event) + event->len;
			}
		}
	}

	void watchXDGDirectory(std::string xdgDir)
	{
		pthread_t thread_store;
		std::string* arg = new std::string(xdgDir);

		pthread_create(&thread_store, NULL, threadedXDGDirectoryWatcher, arg);
	}

	void loadXDGDirectories()
	{
		for (std::string xdgDir : mXdgDataDirs)
		{
			DL_APPINFO("scanning %s", xdgDir.c_str());

			DIR* directory = opendir(xdgDir.c_str());
			if (directory == NULL)
				continue;

			struct dirent* entry;
			std::list<std::string> matches;
			while ((entry = readdir(directory)) != NULL)
			{
				std::string filename = entry->d_name;

				loadDesktopEntry(xdgDir, filename);
			}

			watchXDGDirectory(xdgDir);
		}
	}

	void init()
	{
		pthread_mutex_init(&AppInfosLock, NULL);

		findXDGDirectories();
		loadXDGDirectories();
	}

	// ADDIT GroupName aliases
	std::map<std::string, std::string> mGroupNameRename = {
		{"soffice", "libreoffice-startcenter"},
		{"libreoffice", "libreoffice-startcenter"},
		{"radium_linux.bin", "radium"},
	};

	void groupNameTransform(std::string& groupName)
	{
		// Rename from table
		std::map<std::string, std::string>::iterator itRenamed;
		if ((itRenamed = mGroupNameRename.find(groupName)) != mGroupNameRename.end())
			groupName = itRenamed->second;
	}

	AppInfo* search(std::string id)
	{
		std::string originalId = id;
		groupNameTransform(id);

		DL_APPINFO("searching for '%s'%s", originalId.c_str(),
			(id != originalId) ? (" (transformed to '" + id + "')").c_str() : "");

		// Strategy 1: WMClass lookup
		AppInfo* ai = mAppInfoWMClasses.get(id);
		if (ai != NULL)
		{
			DL_APPINFO("'%s' → MATCH via WMClass → '%s'", id.c_str(), ai->path.c_str());
			return ai;
		}

		// Strategy 2: Desktop ID lookup
		ai = mAppInfoIds.get(id);
		if (ai != NULL)
		{
			DL_APPINFO("'%s' → MATCH via desktop_id → '%s'", id.c_str(), ai->path.c_str());
			return ai;
		}

		// Strategy 3: Desktop ID with first word only
		uint pos = id.find(' ');
		if (pos != std::string::npos)
		{
			std::string firstWord = id.substr(0, pos);

			ai = mAppInfoIds.get(firstWord);
			if (ai != NULL)
			{
				DL_APPINFO("'%s' → MATCH via desktop_id (first word '%s') → '%s'",
					id.c_str(), firstWord.c_str(), ai->path.c_str());
				return ai;
			}
		}

		// Strategy 4: Name lookup
		ai = mAppInfoNames.get(id);
		if (ai != NULL)
		{
			DL_APPINFO("'%s' → MATCH via name → '%s'", id.c_str(), ai->path.c_str());
			return ai;
		}

		// Strategy 5: Name lookup with first word
		pos = id.find(' ');
		if (pos != std::string::npos)
		{
			std::string firstWord = id.substr(0, pos);

			ai = mAppInfoNames.get(firstWord);
			if (ai != NULL)
			{
				DL_APPINFO("'%s' → MATCH via name (first word '%s') → '%s'",
					id.c_str(), firstWord.c_str(), ai->path.c_str());
				return ai;
			}
		}

		// Strategy 6: GIO desktop app search
		gchar*** gioPath = g_desktop_app_info_search(id.c_str());

		if (gioPath != NULL && gioPath[0] != NULL && gioPath[0][0] != NULL && gioPath[0][0][0] != '\0')
		{
			std::string gioId = gioPath[0][0];
			gioId = Help::String::toLowercase(gioId.substr(0, gioId.size() - 8));

			ai = mAppInfoIds.get(gioId);

			for (int i = 0; gioPath[i] != NULL; ++i)
				g_strfreev(gioPath[i]);
			g_free(gioPath);

			if (ai != NULL)
			{
				DL_APPINFO("'%s' → MATCH via GIO search (found '%s') → '%s'",
					id.c_str(), gioId.c_str(), ai->path.c_str());
				return ai;
			}
		}

		// No match found - create empty AppInfo
		DL_APPINFO("'%s' → NO MATCH, creating empty AppInfo", id.c_str());
		return new AppInfo({"", "", id});
	}

} // namespace AppInfos
