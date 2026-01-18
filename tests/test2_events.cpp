/*
 * Test 2: Receive and print toplevel window events
 * Verifies: Window discovery, title/app-id tracking, open/close events
 */

#include <iostream>
#include <cstring>
#include <algorithm>
#include <map>
#include <wayland-client.h>
#include "wlr-foreign-toplevel-management-unstable-v1-client.h"

// Window information
struct Window {
    zwlr_foreign_toplevel_handle_v1* handle = nullptr;
    std::string title;
    std::string app_id;
    bool closed = false;
};

// Global state
struct State {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zwlr_foreign_toplevel_manager_v1* toplevel_manager = nullptr;
    std::map<zwlr_foreign_toplevel_handle_v1*, Window> windows;
    int window_count = 0;
    bool running = true;
};

// Forward declarations
static void toplevel_handle_title(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                  const char* title);
static void toplevel_handle_app_id(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                   const char* app_id);
static void toplevel_handle_done(void* data, zwlr_foreign_toplevel_handle_v1* handle);
static void toplevel_handle_closed(void* data, zwlr_foreign_toplevel_handle_v1* handle);

// Toplevel handle listeners - called for events on individual windows
static void toplevel_handle_title(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                  const char* title) {
    State* state = static_cast<State*>(data);
    state->windows[handle].title = title ? title : "";
}

static void toplevel_handle_app_id(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                   const char* app_id) {
    State* state = static_cast<State*>(data);
    state->windows[handle].app_id = app_id ? app_id : "";
}

static void toplevel_handle_output_enter(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                        wl_output* output) {
    // Window entered an output (monitor)
}

static void toplevel_handle_output_leave(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                        wl_output* output) {
    // Window left an output (monitor)
}

static void toplevel_handle_state(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                 wl_array* state) {
    // Window state changed (we'll handle this in test3)
}

static void toplevel_handle_done(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    // All events for this window have been sent, print the info
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];

    if (!window.closed) {
        std::cout << "  [" << state->window_count << "] "
                  << "app_id=\"" << window.app_id << "\" "
                  << "title=\"" << window.title << "\"" << std::endl;
    }
}

static void toplevel_handle_closed(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];
    window.closed = true;

    std::cout << "✗ Window closed: app_id=\"" << window.app_id << "\" "
              << "title=\"" << window.title << "\"" << std::endl;

    zwlr_foreign_toplevel_handle_v1_destroy(handle);
    state->windows.erase(handle);
}

static void toplevel_handle_parent(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                  zwlr_foreign_toplevel_handle_v1* parent) {
    // Window has a parent (e.g., dialog)
}

static const zwlr_foreign_toplevel_handle_v1_listener toplevel_handle_listener = {
    .title = toplevel_handle_title,
    .app_id = toplevel_handle_app_id,
    .output_enter = toplevel_handle_output_enter,
    .output_leave = toplevel_handle_output_leave,
    .state = toplevel_handle_state,
    .done = toplevel_handle_done,
    .closed = toplevel_handle_closed,
    .parent = toplevel_handle_parent,
};

// Manager listener - called when new windows appear
static void toplevel_manager_handle_toplevel(void* data,
                                            zwlr_foreign_toplevel_manager_v1* manager,
                                            zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);

    // Create new window entry
    state->windows[handle] = Window{};
    state->windows[handle].handle = handle;
    state->window_count++;

    std::cout << "✓ New window detected!" << std::endl;

    // Add listener to receive events for this window
    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, state);
}

static void toplevel_manager_handle_finished(void* data,
                                            zwlr_foreign_toplevel_manager_v1* manager) {
    // Manager was destroyed (compositor shutting down)
    State* state = static_cast<State*>(data);
    std::cout << "Manager finished, exiting..." << std::endl;
    state->running = false;
}

static const zwlr_foreign_toplevel_manager_v1_listener toplevel_manager_listener = {
    .toplevel = toplevel_manager_handle_toplevel,
    .finished = toplevel_manager_handle_finished,
};

// Registry listener
static void registry_handle_global(void* data, wl_registry* registry,
                                   uint32_t name, const char* interface,
                                   uint32_t version) {
    State* state = static_cast<State*>(data);

    if (strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
        state->toplevel_manager = static_cast<zwlr_foreign_toplevel_manager_v1*>(
            wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface,
                           std::min(version, 3u))
        );

        // Add listener to receive new window events
        zwlr_foreign_toplevel_manager_v1_add_listener(state->toplevel_manager,
                                                     &toplevel_manager_listener, state);
    }
}

static void registry_handle_global_remove(void*, wl_registry*, uint32_t) {}

static const wl_registry_listener registry_listener = {
    .global = registry_handle_global,
    .global_remove = registry_handle_global_remove,
};

int main() {
    std::cout << "=== Test 2: Receive and print toplevel window events ===" << std::endl;
    std::cout << "This test will list all open windows and monitor for changes." << std::endl;
    std::cout << "Press Ctrl+C to exit." << std::endl << std::endl;

    State state;

    // Connect to Wayland
    state.display = wl_display_connect(nullptr);
    if (!state.display) {
        std::cerr << "✗ Failed to connect to Wayland display!" << std::endl;
        return 1;
    }

    // Get registry and bind to foreign-toplevel-manager
    state.registry = wl_display_get_registry(state.display);
    wl_registry_add_listener(state.registry, &registry_listener, &state);

    // Process initial events
    wl_display_roundtrip(state.display);

    if (!state.toplevel_manager) {
        std::cerr << "✗ foreign-toplevel-manager not available!" << std::endl;
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    std::cout << "✓ Listening for window events..." << std::endl << std::endl;
    std::cout << "Currently open windows:" << std::endl;

    // Process events from the compositor
    wl_display_roundtrip(state.display);

    std::cout << "\nTotal: " << state.window_count << " windows" << std::endl;
    std::cout << "\nMonitoring for new windows (open/close apps to test)..." << std::endl;

    // Main event loop
    while (state.running && wl_display_dispatch(state.display) != -1) {
        // Process events
    }

    // Cleanup
    for (auto& pair : state.windows) {
        zwlr_foreign_toplevel_handle_v1_destroy(pair.first);
    }
    if (state.toplevel_manager) {
        zwlr_foreign_toplevel_manager_v1_destroy(state.toplevel_manager);
    }
    wl_registry_destroy(state.registry);
    wl_display_disconnect(state.display);

    std::cout << "\n=== Test 2: PASSED ===" << std::endl;
    return 0;
}
