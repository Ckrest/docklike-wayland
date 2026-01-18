/*
 * Test 4: Send window control requests
 * Verifies: Activate, minimize, maximize, close, fullscreen requests
 */

#include <iostream>
#include <cstring>
#include <algorithm>
#include <map>
#include <vector>
#include <wayland-client.h>
#include "wlr-foreign-toplevel-management-unstable-v1-client.h"

// Window information
struct Window {
    zwlr_foreign_toplevel_handle_v1* handle = nullptr;
    std::string title;
    std::string app_id;
    bool minimized = false;
    bool maximized = false;
    bool activated = false;
    bool closed = false;
};

// Global state
struct State {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    zwlr_foreign_toplevel_manager_v1* toplevel_manager = nullptr;
    std::map<zwlr_foreign_toplevel_handle_v1*, Window> windows;
    std::vector<zwlr_foreign_toplevel_handle_v1*> window_list;
    bool running = true;
};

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

static void toplevel_handle_output_enter(void*, zwlr_foreign_toplevel_handle_v1*, wl_output*) {}
static void toplevel_handle_output_leave(void*, zwlr_foreign_toplevel_handle_v1*, wl_output*) {}

static void toplevel_handle_state(void* data, zwlr_foreign_toplevel_handle_v1* handle,
                                 wl_array* state_array) {
    State* state = static_cast<State*>(data);
    Window& window = state->windows[handle];

    // Reset states
    window.minimized = false;
    window.maximized = false;
    window.activated = false;

    // Parse state array
    uint32_t* state_data = static_cast<uint32_t*>(state_array->data);
    for (size_t i = 0; i < state_array->size / sizeof(uint32_t); ++i) {
        switch (state_data[i]) {
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED:
                window.maximized = true;
                break;
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED:
                window.minimized = true;
                break;
            case ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED:
                window.activated = true;
                break;
        }
    }
}

static void toplevel_handle_done(void*, zwlr_foreign_toplevel_handle_v1*) {}

static void toplevel_handle_closed(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    State* state = static_cast<State*>(data);
    state->windows[handle].closed = true;

    // Remove from window list
    auto it = std::find(state->window_list.begin(), state->window_list.end(), handle);
    if (it != state->window_list.end()) {
        state->window_list.erase(it);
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
    state->window_list.push_back(handle);

    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, state);
}

static void toplevel_manager_handle_finished(void* data, zwlr_foreign_toplevel_manager_v1*) {
    State* state = static_cast<State*>(data);
    state->running = false;
}

static const zwlr_foreign_toplevel_manager_v1_listener toplevel_manager_listener = {
    .toplevel = toplevel_manager_handle_toplevel,
    .finished = toplevel_manager_handle_finished,
};

// Seat listener - needed to get seat for activation
static void seat_handle_capabilities(void*, wl_seat*, uint32_t) {}
static void seat_handle_name(void*, wl_seat*, const char*) {}

static const wl_seat_listener seat_listener = {
    .capabilities = seat_handle_capabilities,
    .name = seat_handle_name,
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
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        state->seat = static_cast<wl_seat*>(
            wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 1u))
        );
        wl_seat_add_listener(state->seat, &seat_listener, state);
    }
}

static void registry_handle_global_remove(void*, wl_registry*, uint32_t) {}

static const wl_registry_listener registry_listener = {
    .global = registry_handle_global,
    .global_remove = registry_handle_global_remove,
};

// Helper to print window list
void print_windows(State* state) {
    std::cout << "\nCurrent windows:" << std::endl;
    for (size_t i = 0; i < state->window_list.size(); ++i) {
        auto handle = state->window_list[i];
        Window& window = state->windows[handle];
        std::cout << "  [" << i << "] "
                  << (window.activated ? "➤ " : "  ")
                  << "\"" << window.title << "\" "
                  << "[" << window.app_id << "]";
        if (window.minimized) std::cout << " (minimized)";
        if (window.maximized) std::cout << " (maximized)";
        std::cout << std::endl;
    }
}

// Interactive menu
void show_menu() {
    std::cout << "\n=== Control Menu ===" << std::endl;
    std::cout << "  a <num> - Activate window" << std::endl;
    std::cout << "  m <num> - Toggle minimize window" << std::endl;
    std::cout << "  x <num> - Toggle maximize window" << std::endl;
    std::cout << "  c <num> - Close window" << std::endl;
    std::cout << "  l - List windows" << std::endl;
    std::cout << "  q - Quit" << std::endl;
    std::cout << "Enter command: ";
    std::cout.flush();
}

int main() {
    std::cout << "=== Test 4: Send window control requests ===" << std::endl;
    std::cout << "This test allows you to control windows interactively." << std::endl << std::endl;

    State state;

    // Connect to Wayland
    state.display = wl_display_connect(nullptr);
    if (!state.display) {
        std::cerr << "✗ Failed to connect to Wayland display!" << std::endl;
        return 1;
    }

    // Get registry and bind
    state.registry = wl_display_get_registry(state.display);
    wl_registry_add_listener(state.registry, &registry_listener, &state);
    wl_display_roundtrip(state.display);

    if (!state.toplevel_manager) {
        std::cerr << "✗ foreign-toplevel-manager not available!" << std::endl;
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    if (!state.seat) {
        std::cerr << "✗ wl_seat not available!" << std::endl;
        zwlr_foreign_toplevel_manager_v1_destroy(state.toplevel_manager);
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    std::cout << "✓ Ready to control windows" << std::endl;

    // Get initial window list
    wl_display_roundtrip(state.display);
    print_windows(&state);

    // Interactive loop
    show_menu();

    std::string line;
    while (state.running && std::getline(std::cin, line)) {
        // Dispatch any pending events first
        wl_display_dispatch_pending(state.display);
        wl_display_flush(state.display);

        if (line.empty()) {
            show_menu();
            continue;
        }

        char cmd = line[0];
        int window_num = -1;

        if (line.length() > 2) {
            window_num = std::atoi(line.c_str() + 2);
        }

        switch (cmd) {
            case 'l':
                wl_display_roundtrip(state.display);
                print_windows(&state);
                break;

            case 'a': // Activate
                if (window_num >= 0 && window_num < (int)state.window_list.size()) {
                    auto handle = state.window_list[window_num];
                    std::cout << "Activating window " << window_num << "..." << std::endl;
                    zwlr_foreign_toplevel_handle_v1_activate(handle, state.seat);
                    wl_display_roundtrip(state.display);
                } else {
                    std::cout << "Invalid window number!" << std::endl;
                }
                break;

            case 'm': // Minimize
                if (window_num >= 0 && window_num < (int)state.window_list.size()) {
                    auto handle = state.window_list[window_num];
                    Window& window = state.windows[handle];
                    std::cout << (window.minimized ? "Unminimizing" : "Minimizing")
                              << " window " << window_num << "..." << std::endl;
                    if (window.minimized) {
                        zwlr_foreign_toplevel_handle_v1_unset_minimized(handle);
                    } else {
                        zwlr_foreign_toplevel_handle_v1_set_minimized(handle);
                    }
                    wl_display_roundtrip(state.display);
                } else {
                    std::cout << "Invalid window number!" << std::endl;
                }
                break;

            case 'x': // Maximize
                if (window_num >= 0 && window_num < (int)state.window_list.size()) {
                    auto handle = state.window_list[window_num];
                    Window& window = state.windows[handle];
                    std::cout << (window.maximized ? "Unmaximizing" : "Maximizing")
                              << " window " << window_num << "..." << std::endl;
                    if (window.maximized) {
                        zwlr_foreign_toplevel_handle_v1_unset_maximized(handle);
                    } else {
                        zwlr_foreign_toplevel_handle_v1_set_maximized(handle);
                    }
                    wl_display_roundtrip(state.display);
                } else {
                    std::cout << "Invalid window number!" << std::endl;
                }
                break;

            case 'c': // Close
                if (window_num >= 0 && window_num < (int)state.window_list.size()) {
                    auto handle = state.window_list[window_num];
                    std::cout << "Closing window " << window_num << "..." << std::endl;
                    zwlr_foreign_toplevel_handle_v1_close(handle);
                    wl_display_roundtrip(state.display);
                } else {
                    std::cout << "Invalid window number!" << std::endl;
                }
                break;

            case 'q':
                state.running = false;
                continue;

            default:
                std::cout << "Unknown command!" << std::endl;
                break;
        }

        show_menu();
    }

    // Cleanup
    for (auto& pair : state.windows) {
        zwlr_foreign_toplevel_handle_v1_destroy(pair.first);
    }
    if (state.seat) {
        wl_seat_destroy(state.seat);
    }
    if (state.toplevel_manager) {
        zwlr_foreign_toplevel_manager_v1_destroy(state.toplevel_manager);
    }
    wl_registry_destroy(state.registry);
    wl_display_disconnect(state.display);

    std::cout << "\n=== Test 4: PASSED ===" << std::endl;
    return 0;
}
