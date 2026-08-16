/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#ifndef HOVER_MANAGER_HPP
#define HOVER_MANAGER_HPP

#include <functional>
#include <string>

#include "Helpers.hpp"

class Group;

/**
 * HoverManager - Finite State Machine for hover popup behavior
 *
 * This class encapsulates all hover-related state management for a Group,
 * replacing the previous distributed timer/countdown logic with a single
 * predictable state machine.
 *
 * State Diagram:
 *
 *   ┌────────┐  hover   ┌─────────┐  delay   ┌────────┐
 *   │ CLOSED │ ───────► │ OPENING │ ───────► │  OPEN  │
 *   └────────┘  entered └─────────┘  90ms    └────────┘
 *       ▲                    │                    │
 *       │                    │ leave             │ leave
 *       │                    ▼ (cancel)          ▼
 *       │               ┌─────────┐        ┌───────────┐
 *       │               │ CLOSED  │        │ PRE_CLOSE │
 *       │               └─────────┘        └───────────┘
 *       │                                       │
 *       │         enter (→OPEN)                 │ 420ms timeout
 *       │◄──────────────────────────────────────┤
 *       │                                       ▼
 *       └──────────────────────────────────── CLOSED
 *
 * Key Behaviors:
 * - Only one timer active at a time (the state's timer)
 * - Captures continue during PRE_CLOSE grace period
 * - Captures only cancelled when entering CLOSED state
 * - Clear logging at every state transition
 */

enum class HoverState
{
    CLOSED,     // Menu hidden, no hover activity
    OPENING,    // Hover detected, delay before showing (prevents flicker)
    OPEN,       // Menu visible, captures running
    PRE_CLOSE   // Mouse left, grace period before closing
};

class HoverManager
{
public:
    explicit HoverManager(Group* group);
    ~HoverManager();

    // Event handlers - call these from GTK signal handlers
    void onButtonEnter();     // Mouse entered the panel button
    void onButtonLeave();     // Mouse left the panel button
    void onMenuEnter();       // Mouse entered the popup menu
    void onMenuLeave();       // Mouse left the popup menu
    void onMenuItemEnter();   // Mouse entered a menu item
    void onMenuItemLeave();   // Mouse left a menu item

    // Force close (e.g., when switching to another group)
    void forceClose();

    // Query state
    HoverState state() const { return mState; }
    const char* stateName() const;
    bool isOpen() const { return mState == HoverState::OPEN; }
    bool isMenuVisible() const;

    // Stop all timers (for cleanup)
    void stopAllTimers();

private:
    // State transitions
    void transitionTo(HoverState newState, const char* reason);

    // State entry/exit handlers
    void enterState(HoverState state);
    void exitState(HoverState state);

    // Actions
    void startCaptures();
    void showMenu();
    void hideMenu();
    void cancelCaptures();
    void startLiveRefresh();
    void stopLiveRefresh();

    // Timing configuration (milliseconds)
    static constexpr uint SHOW_DELAY_MS = 90;       // Delay before showing menu
    static constexpr uint CLOSE_GRACE_MS = 420;     // Grace period before closing
    static constexpr uint CAPTURE_TIMEOUT_MS = 600; // Max wait for initial captures
    static constexpr uint LIVE_REFRESH_MS = 33;     // ~30 FPS refresh rate

    Group* mGroup;
    HoverState mState;

    // Single timer - meaning depends on current state
    Help::Gtk::Timeout mStateTimer;

    // Live refresh timer (runs continuously while OPEN)
    Help::Gtk::Timeout mLiveRefreshTimer;

    // Capture coordination
    uint mPendingCaptures;
    uint mTotalCaptures;  // For batch summary logging
    bool mWaitingForInitialCaptures;
    Help::Gtk::Timeout mCaptureTimeout;

    // Track hover over any component (button, menu, or items)
    bool mButtonHovered;
    bool mMenuHovered;

    // Callbacks
    void onShowDelayExpired();
    void onGracePeriodExpired();
    void onCaptureTimeout();
    void onLiveRefreshTick();

public:
    // Called by GroupMenuItem when a capture completes
    void onCaptureComplete();
};

#endif // HOVER_MANAGER_HPP
