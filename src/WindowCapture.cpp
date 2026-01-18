/*
 * WindowCapture - Implementation using ext-image-copy-capture protocol
 */

#include "WindowCapture.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstring>
#include <map>
#include <iostream>

extern "C" {
	#include "ext-foreign-toplevel-list-v1-client-protocol.h"
	#include "ext-image-capture-source-v1-client-protocol.h"
	#include "ext-image-copy-capture-v1-client-protocol.h"
}

namespace WindowCapture
{
	// Protocol globals
	static wl_display* g_display = nullptr;
	static wl_shm* g_shm = nullptr;
	static ext_foreign_toplevel_list_v1* g_toplevel_list = nullptr;
	static ext_foreign_toplevel_image_capture_source_manager_v1* g_cap_mgr = nullptr;
	static ext_image_copy_capture_manager_v1* g_copy_mgr = nullptr;

	// Tracked toplevel handles
	struct ToplevelInfo {
		ext_foreign_toplevel_handle_v1* handle;
		std::string app_id;
		std::string title;
	};
	static std::map<ext_foreign_toplevel_handle_v1*, ToplevelInfo> g_toplevels;

	// Active capture state
	struct CaptureState {
		ext_image_capture_source_v1* source = nullptr;
		ext_image_copy_capture_session_v1* session = nullptr;
		ext_image_copy_capture_frame_v1* frame = nullptr;
		wl_buffer* buffer = nullptr;
		void* buffer_data = nullptr;
		int buffer_fd = -1;
		uint32_t width = 0;
		uint32_t height = 0;
		int target_width = 0;
		int target_height = 0;
		bool session_done = false;
		bool frame_ready = false;
		bool frame_failed = false;
		CaptureCallback callback;
	};
	static CaptureState* g_capture = nullptr;

	// Forward declarations
	static void cleanupCapture();

	// Toplevel handle listener
	static void handle_toplevel_closed(void* data, ext_foreign_toplevel_handle_v1* handle)
	{
		g_toplevels.erase(handle);
		ext_foreign_toplevel_handle_v1_destroy(handle);
	}

	static void handle_toplevel_done(void* data, ext_foreign_toplevel_handle_v1* handle)
	{
		// All info received for this toplevel
	}

	static void handle_toplevel_title(void* data, ext_foreign_toplevel_handle_v1* handle,
	                                  const char* title)
	{
		if (title) {
			g_toplevels[handle].title = title;
		}
	}

	static void handle_toplevel_app_id(void* data, ext_foreign_toplevel_handle_v1* handle,
	                                   const char* app_id)
	{
		if (app_id) {
			g_toplevels[handle].app_id = app_id;
		}
	}

	static void handle_toplevel_identifier(void* data, ext_foreign_toplevel_handle_v1* handle,
	                                       const char* identifier)
	{
		// Not needed
	}

	static const ext_foreign_toplevel_handle_v1_listener toplevel_handle_listener = {
		.closed = handle_toplevel_closed,
		.done = handle_toplevel_done,
		.title = handle_toplevel_title,
		.app_id = handle_toplevel_app_id,
		.identifier = handle_toplevel_identifier,
	};

	// Toplevel list listener
	static void list_toplevel(void* data, ext_foreign_toplevel_list_v1* list,
	                          ext_foreign_toplevel_handle_v1* handle)
	{
		g_toplevels[handle] = {handle, "", ""};
		ext_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, nullptr);
	}

	static void list_finished(void* data, ext_foreign_toplevel_list_v1* list)
	{
		// Compositor shutdown
	}

	static const ext_foreign_toplevel_list_v1_listener toplevel_list_listener = {
		.toplevel = list_toplevel,
		.finished = list_finished,
	};

	// Session listener
	static void session_buffer_size(void* data, ext_image_copy_capture_session_v1* session,
	                                uint32_t width, uint32_t height)
	{
		if (g_capture) {
			g_capture->width = width;
			g_capture->height = height;
		}
	}

	static void session_shm_format(void* data, ext_image_copy_capture_session_v1* session,
	                               uint32_t format)
	{
		// We'll use ARGB8888 (format 0)
	}

	static void session_dmabuf_device(void* data, ext_image_copy_capture_session_v1* session,
	                                  wl_array* device)
	{
		// Not using dmabuf
	}

	static void session_dmabuf_format(void* data, ext_image_copy_capture_session_v1* session,
	                                  uint32_t format, wl_array* modifiers)
	{
		// Not using dmabuf
	}

	static void session_done(void* data, ext_image_copy_capture_session_v1* session)
	{
		if (g_capture) {
			g_capture->session_done = true;
		}
	}

	static void session_stopped(void* data, ext_image_copy_capture_session_v1* session)
	{
		// Session ended
	}

	static const ext_image_copy_capture_session_v1_listener session_listener = {
		.buffer_size = session_buffer_size,
		.shm_format = session_shm_format,
		.dmabuf_device = session_dmabuf_device,
		.dmabuf_format = session_dmabuf_format,
		.done = session_done,
		.stopped = session_stopped,
	};

	// Frame listener
	static void frame_transform(void* data, ext_image_copy_capture_frame_v1* frame,
	                            uint32_t transform)
	{
	}

	static void frame_damage(void* data, ext_image_copy_capture_frame_v1* frame,
	                         int32_t x, int32_t y, int32_t width, int32_t height)
	{
	}

	static void frame_presentation_time(void* data, ext_image_copy_capture_frame_v1* frame,
	                                    uint32_t tv_sec_hi, uint32_t tv_sec_lo, uint32_t tv_nsec)
	{
	}

	static void frame_ready(void* data, ext_image_copy_capture_frame_v1* frame)
	{
		if (g_capture) {
			g_capture->frame_ready = true;
		}
	}

	static void frame_failed(void* data, ext_image_copy_capture_frame_v1* frame,
	                         uint32_t reason)
	{
		if (g_capture) {
			g_capture->frame_failed = true;
		}
	}

	static const ext_image_copy_capture_frame_v1_listener frame_listener = {
		.transform = frame_transform,
		.damage = frame_damage,
		.presentation_time = frame_presentation_time,
		.ready = frame_ready,
		.failed = frame_failed,
	};

	// Create buffer for capture
	static bool createBuffer(uint32_t width, uint32_t height)
	{
		if (!g_capture || !g_shm)
			return false;

		uint32_t stride = width * 4;
		uint32_t size = stride * height;

		char name[] = "/tmp/docklike-cap-XXXXXX";
		int fd = mkstemp(name);
		if (fd < 0)
			return false;
		unlink(name);

		if (ftruncate(fd, size) < 0) {
			close(fd);
			return false;
		}

		void* data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (data == MAP_FAILED) {
			close(fd);
			return false;
		}

		wl_shm_pool* pool = wl_shm_create_pool(g_shm, fd, size);
		wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
		wl_shm_pool_destroy(pool);

		g_capture->buffer = buffer;
		g_capture->buffer_data = data;
		g_capture->buffer_fd = fd;

		return true;
	}

	// Convert buffer to GdkPixbuf
	static GdkPixbuf* bufferToPixbuf()
	{
		if (!g_capture || !g_capture->buffer_data)
			return nullptr;

		uint32_t width = g_capture->width;
		uint32_t height = g_capture->height;
		uint32_t stride = width * 4;
		uint8_t* src = (uint8_t*)g_capture->buffer_data;

		// Create RGB pixbuf (GdkPixbuf doesn't handle BGRA well)
		GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, width, height);
		if (!pixbuf)
			return nullptr;

		uint8_t* dst = gdk_pixbuf_get_pixels(pixbuf);
		int dst_stride = gdk_pixbuf_get_rowstride(pixbuf);

		// Convert BGRA -> RGBA
		for (uint32_t y = 0; y < height; y++) {
			uint8_t* src_row = src + y * stride;
			uint8_t* dst_row = dst + y * dst_stride;
			for (uint32_t x = 0; x < width; x++) {
				dst_row[x * 4 + 0] = src_row[x * 4 + 2]; // R <- B
				dst_row[x * 4 + 1] = src_row[x * 4 + 1]; // G <- G
				dst_row[x * 4 + 2] = src_row[x * 4 + 0]; // B <- R
				dst_row[x * 4 + 3] = src_row[x * 4 + 3]; // A <- A
			}
		}

		// Scale if needed
		if (g_capture->target_width > 0 && g_capture->target_height > 0) {
			int tw = g_capture->target_width;
			int th = g_capture->target_height;
			// Preserve aspect ratio
			double scale = std::min((double)tw / width, (double)th / height);
			int nw = (int)(width * scale);
			int nh = (int)(height * scale);
			GdkPixbuf* scaled = gdk_pixbuf_scale_simple(pixbuf, nw, nh, GDK_INTERP_BILINEAR);
			g_object_unref(pixbuf);
			return scaled;
		}

		return pixbuf;
	}

	static void cleanupCapture()
	{
		if (!g_capture)
			return;

		if (g_capture->frame) {
			ext_image_copy_capture_frame_v1_destroy(g_capture->frame);
		}
		if (g_capture->session) {
			ext_image_copy_capture_session_v1_destroy(g_capture->session);
		}
		if (g_capture->source) {
			ext_image_capture_source_v1_destroy(g_capture->source);
		}
		if (g_capture->buffer) {
			wl_buffer_destroy(g_capture->buffer);
		}
		if (g_capture->buffer_data) {
			munmap(g_capture->buffer_data, g_capture->width * g_capture->height * 4);
		}
		if (g_capture->buffer_fd >= 0) {
			close(g_capture->buffer_fd);
		}

		delete g_capture;
		g_capture = nullptr;
	}

	// Find toplevel by app_id and title
	static ext_foreign_toplevel_handle_v1* findToplevel(const std::string& app_id,
	                                                     const std::string& title)
	{
		// First do a roundtrip to get latest state
		if (g_display) {
			wl_display_roundtrip(g_display);
		}

		for (auto& pair : g_toplevels) {
			// Case-insensitive app_id match
			std::string tid = pair.second.app_id;
			std::string search_id = app_id;
			std::transform(tid.begin(), tid.end(), tid.begin(), ::tolower);
			std::transform(search_id.begin(), search_id.end(), search_id.begin(), ::tolower);

			if (tid == search_id && pair.second.title == title) {
				return pair.first;
			}
		}

		// If exact title match fails, try matching by app_id only
		for (auto& pair : g_toplevels) {
			std::string tid = pair.second.app_id;
			std::string search_id = app_id;
			std::transform(tid.begin(), tid.end(), tid.begin(), ::tolower);
			std::transform(search_id.begin(), search_id.end(), search_id.begin(), ::tolower);

			if (tid == search_id) {
				return pair.first;
			}
		}

		return nullptr;
	}

	// Public API

	void init(wl_display* display, wl_registry* registry)
	{
		g_display = display;
		// Registry globals are handled via handleRegistryGlobal
	}

	void cleanup()
	{
		cleanupCapture();

		for (auto& pair : g_toplevels) {
			ext_foreign_toplevel_handle_v1_destroy(pair.first);
		}
		g_toplevels.clear();

		if (g_toplevel_list) {
			ext_foreign_toplevel_list_v1_destroy(g_toplevel_list);
			g_toplevel_list = nullptr;
		}
		if (g_cap_mgr) {
			ext_foreign_toplevel_image_capture_source_manager_v1_destroy(g_cap_mgr);
			g_cap_mgr = nullptr;
		}
		if (g_copy_mgr) {
			ext_image_copy_capture_manager_v1_destroy(g_copy_mgr);
			g_copy_mgr = nullptr;
		}
		// Note: g_shm is owned by main display, don't destroy

		g_display = nullptr;
	}

	void handleRegistryGlobal(wl_registry* registry, uint32_t name,
	                          const char* interface, uint32_t version)
	{
		if (strcmp(interface, wl_shm_interface.name) == 0) {
			g_shm = (wl_shm*)wl_registry_bind(registry, name, &wl_shm_interface, 1);
		}
		else if (strcmp(interface, ext_foreign_toplevel_list_v1_interface.name) == 0) {
			g_toplevel_list = (ext_foreign_toplevel_list_v1*)
				wl_registry_bind(registry, name, &ext_foreign_toplevel_list_v1_interface, 1);
			ext_foreign_toplevel_list_v1_add_listener(g_toplevel_list, &toplevel_list_listener, nullptr);
		}
		else if (strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) == 0) {
			g_cap_mgr = (ext_foreign_toplevel_image_capture_source_manager_v1*)
				wl_registry_bind(registry, name,
				                 &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
		}
		else if (strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
			g_copy_mgr = (ext_image_copy_capture_manager_v1*)
				wl_registry_bind(registry, name, &ext_image_copy_capture_manager_v1_interface, 1);
		}
	}

	bool isAvailable()
	{
		return g_toplevel_list && g_cap_mgr && g_copy_mgr && g_shm;
	}

	void captureWindow(const std::string& app_id, const std::string& title,
	                   int target_width, int target_height,
	                   CaptureCallback callback)
	{

		// Cancel any in-progress capture
		cleanupCapture();

		if (!isAvailable()) {
			if (callback) callback(nullptr);
			return;
		}

		// Find the toplevel
		ext_foreign_toplevel_handle_v1* handle = findToplevel(app_id, title);
		if (!handle) {
			if (callback) callback(nullptr);
			return;
		}

		// Set up capture state
		g_capture = new CaptureState();
		g_capture->callback = callback;
		g_capture->target_width = target_width;
		g_capture->target_height = target_height;

		// Create capture source
		g_capture->source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
			g_cap_mgr, handle);
		wl_display_roundtrip(g_display);

		// Create session
		g_capture->session = ext_image_copy_capture_manager_v1_create_session(
			g_copy_mgr, g_capture->source, 0);
		ext_image_copy_capture_session_v1_add_listener(g_capture->session, &session_listener, nullptr);

		// Wait for session info
		for (int i = 0; i < 50 && !g_capture->session_done; i++) {
			wl_display_roundtrip(g_display);
		}

		if (!g_capture->width || !g_capture->height) {
			cleanupCapture();
			if (callback) callback(nullptr);
			return;
		}

		// Create buffer
		if (!createBuffer(g_capture->width, g_capture->height)) {
			cleanupCapture();
			if (callback) callback(nullptr);
			return;
		}

		// Create frame and capture
		g_capture->frame = ext_image_copy_capture_session_v1_create_frame(g_capture->session);
		ext_image_copy_capture_frame_v1_add_listener(g_capture->frame, &frame_listener, nullptr);
		ext_image_copy_capture_frame_v1_attach_buffer(g_capture->frame, g_capture->buffer);
		ext_image_copy_capture_frame_v1_capture(g_capture->frame);
		wl_display_flush(g_display);

		// Wait for frame
		for (int i = 0; i < 100 && !g_capture->frame_ready && !g_capture->frame_failed; i++) {
			wl_display_roundtrip(g_display);
		}

		GdkPixbuf* result = nullptr;
		if (g_capture->frame_ready) {
			result = bufferToPixbuf();
		}

		CaptureCallback cb = g_capture->callback;
		cleanupCapture();

		if (cb) {
			cb(result);
		}
	}

} // namespace WindowCapture
