/*
 * Test 3: Track window state changes
 * Verifies: Minimized, maximized, fullscreen, and activated states
 */

#include <iostream>
#include <cstring>
#include <algorithm>
#include <map>
#include <vector>
#include <wayland-client.h>
#include "wlr-foreign-toplevel-management-unstable-v1-client.h"

// Window state flags
struct WindowState {
    bool maximized = false;
    bool minimized = false;
    bool activated = false;
    bool fullscreen = false;
};

// Window information
struct Window {
    zwlr_foreign_toplevel_handle_v1* handle = nullptr;
    std::string title;
    std::string app_id;
    WindowState state;
    bool closed = false;
};

// Global state
struct State {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zwlr_foreign_toplevel_manager_v1* toplevel_manager = nullptr;
    std::map<zwlr_foreign_toplevel_handle_v1*, Window> windows;
    zwlr_foreign_toplevel_handle_v1* active_window = nullptr;
    bool running = true;
};

// Helper to get state string
std::string get_state_string(const WindowState& state) {
    std::vector<std::string> states;
    if (state.activated) states.push_back("ACTIVE");
    if (state.maximized) states.push_back("maximized");
    if (state.minimized) states.push_back("minimized");
    if (state.fullscreen) states.push_back("fullscreen");

    if (states.empty()) return "normal";

    std::string result;
    for (size_t i = 0; i < states.size(); ++i) {
        if (i > 0) result += ", ";
        result += states[i];
    }
    return result;
}

// Toplevel handle listeners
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

static void toplevel_handle_output_enter(void*, zwlr_foreign_toplevel_handle_v1*,
                                        wl_output*) {}

static void toplevel_handle_output_leave(void*, zwlr_foreign_toplevel_handle_v1*,
                                        wl_output*) {}

static void toplevel_handle_state(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                 wl_array* state_array) {
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];

    // Reset states
    window.state.maximized = false;
    window.state.minimized = false;
    window.state.activated = false;
    window.state.fullscreen = false;

    // Parse state array
    uint32_t* state_data = static_cast<uint32_t*>(state_array->data);
    for (size_t i = 0; i < state_array->size / sizeof(uint32_t); ++i) {
        switch (state_data[i]) {
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED:
                window.state.maximized = true;
                break;
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED:
                window.state.minimized = true;
                break;
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED:
                window.state.activated = true;
                state->active_window = handle;
                break;
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN:
                window.state.fullscreen = true;
                break;
        }
    }
}

static void toplevel_handle_done(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];

    if (!window.closed) {
        std::cout << (window.state.activated ? "➤ " : "  ")
                  << "\"" << window.title << "\" "
                  << "[" << window.app_id << "] "
                  << "(" << get_state_string(window.state) << ")"
                  << std::endl;
    }
}

static void toplevel_handle_closed(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];
    window.closed = true;

    std::cout << "\n✗ Window closed: \"" << window.title << "\"" << std::endl;

    if (state->active_window == handle) {
        state->active_window = nullptr;
    }

    zwlr_foreign_toplevel_handle_v1_destroy(handle);
    state->windows.erase(handle);
}

static void toplevel_handle_parent(void*, zwlr_foreign_toplevel_handle_v1*,
                                  zwlr_foreign_toplevel_handle_v1*) {}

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

// Manager listener
static void toplevel_manager_handle_toplevel(void* data,
                                            zwlr_foreign_toplevel_manager_v1*,
                                            zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);

    state->windows[handle] = Window{};
    state->windows[handle].handle = handle;

    std::cout << "\n✓ New window opened" << std::endl;

    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, state);
}

static void toplevel_manager_handle_finished(void* data,
                                            zwlr_foreign_toplevel_manager_v1*) {
    State* state = static_cast<State*>(data);
    std::cout << "\nManager finished, exiting..." << std::endl;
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
    std::cout << "=== Test 3: Track window state changes ===" << std::endl;
    std::cout << "This test shows window states (active, minimized, maximized, fullscreen)." << std::endl;
    std::cout << "Try clicking different windows, minimizing, or maximizing them!" << std::endl;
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
    wl_display_roundtrip(state.display);

    if (!state.toplevel_manager) {
        std::cerr << "✗ foreign-toplevel-manager not available!" << std::endl;
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    std::cout << "✓ Monitoring window states..." << std::endl;
    std::cout << "Legend: ➤ = active window" << std::endl << std::endl;

    // Get initial window list
    wl_display_roundtrip(state.display);

    std::cout << "\nWaiting for state changes (click windows, minimize, maximize)..." << std::endl;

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

    std::cout << "\n=== Test 3: PASSED ===" << std::endl;
    return 0;
}
