/*
 * Test 1: Connect to Wayland and bind to foreign-toplevel-manager
 * Verifies: Basic Wayland connection and protocol availability
 */

#include <iostream>
#include <cstring>
#include <algorithm>
#include <wayland-client.h>
#include "wlr-foreign-toplevel-management-unstable-v1-client.h"

// Global state
struct State {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zwlr_foreign_toplevel_manager_v1* toplevel_manager = nullptr;
    bool manager_found = false;
};

// Registry listener - called when compositor advertises available interfaces
static void registry_handle_global(void* data, wl_registry* registry,
                                   uint32_t name, const char* interface,
                                   uint32_t version) {
    State* state = static_cast<State*>(data);

    std::cout << "Registry: interface=" << interface << " version=" << version << std::endl;

    // Check if this is the foreign-toplevel-manager interface
    if (strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
        std::cout << "✓ Found foreign-toplevel-manager interface!" << std::endl;
        state->toplevel_manager = static_cast<zwlr_foreign_toplevel_manager_v1*>(
            wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface,
                           std::min(version, 3u))
        );
        state->manager_found = true;
    }
}

static void registry_handle_global_remove(void* data, wl_registry* registry,
                                         uint32_t name) {
    // Interface was removed
}

static const wl_registry_listener registry_listener = {
    .global = registry_handle_global,
    .global_remove = registry_handle_global_remove,
};

int main() {
    std::cout << "=== Test 1: Connect to Wayland and bind to foreign-toplevel-manager ===" << std::endl;

    State state;

    // Step 1: Connect to Wayland display
    std::cout << "\n1. Connecting to Wayland display..." << std::endl;
    state.display = wl_display_connect(nullptr);
    if (!state.display) {
        std::cerr << "✗ Failed to connect to Wayland display!" << std::endl;
        return 1;
    }
    std::cout << "✓ Connected to Wayland display" << std::endl;

    // Step 2: Get registry
    std::cout << "\n2. Getting registry..." << std::endl;
    state.registry = wl_display_get_registry(state.display);
    if (!state.registry) {
        std::cerr << "✗ Failed to get registry!" << std::endl;
        wl_display_disconnect(state.display);
        return 1;
    }
    std::cout << "✓ Got registry" << std::endl;

    // Step 3: Add registry listener and process events
    std::cout << "\n3. Scanning for available interfaces..." << std::endl;
    wl_registry_add_listener(state.registry, &registry_listener, &state);

    // Roundtrip to process all registry events
    wl_display_roundtrip(state.display);

    // Step 4: Check if we found the manager
    std::cout << "\n4. Verification..." << std::endl;
    if (!state.manager_found) {
        std::cerr << "✗ foreign-toplevel-manager interface NOT available!" << std::endl;
        std::cerr << "  Your compositor may not support this protocol." << std::endl;
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    std::cout << "✓ Successfully bound to foreign-toplevel-manager" << std::endl;

    // Cleanup
    if (state.toplevel_manager) {
        zwlr_foreign_toplevel_manager_v1_destroy(state.toplevel_manager);
    }
    wl_registry_destroy(state.registry);
    wl_display_disconnect(state.display);

    std::cout << "\n=== Test 1: PASSED ===" << std::endl;
    return 0;
}
