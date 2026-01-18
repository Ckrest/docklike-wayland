icondir = $(datadir)/icons/hicolor

icon16_DATA = xfce4-docklike-plugin-16.png
icon16dir = $(icondir)/16x16/apps

icon22_DATA = xfce4-docklike-plugin-22.png
icon22dir = $(icondir)/22x22/apps

icon24_DATA = xfce4-docklike-plugin-24.png
icon24dir = $(icondir)/24x24/apps

icon32_DATA = xfce4-docklike-plugin-32.png
icon32dir = $(icondir)/32x32/apps

icon48_DATA = xfce4-docklike-plugin-48.png
icon48dir = $(icondir)/48x48/apps

icon64_DATA = xfce4-docklike-plugin-64.png
icon64dir = $(icondir)/64x64/apps

icon128_DATA = xfce4-docklike-plugin-128.png
icon128dir = $(icondir)/128x128/apps

iconscalable_DATA = xfce4-docklike-plugin.svg
iconscalabledir = $(icondir)/scalable/apps

EXTRA_DIST = \
	$(icon16_DATA) \
	$(icon22_DATA) \
	$(icon24_DATA) \
	$(icon32_DATA) \
	$(icon48_DATA) \
	$(icon64_DATA) \
	$(icon128_DATA) \
	$(iconscalable_DATA)

gtk_update_icon_cache = gtk-update-icon-cache -f -t $(icondir)

install-data-hook:
	@-if test -z "$(DESTDIR)"; then \
		echo "Updating Gtk icon cache."; \
		$(gtk_update_icon_cache); \
	else \
		echo "*** Icon cache not updated. After install, run:"; \
		echo "***   $(gtk_update_icon_cache)"; \
	fi

uninstall-hook:
	@-if test -z "$(DESTDIR)"; then \
		echo "Updating Gtk icon cache."; \
		$(gtk_update_icon_cache); \
	fi
