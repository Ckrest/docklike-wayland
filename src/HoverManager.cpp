/*
 * Docklike Taskbar - A modern, minimalist taskbar for XFCE
 * Copyright (c) 2019-2020 Nicolas Szabo <nszabo@vivaldi.net>
 * gnu.org/licenses/gpl-3.0
 */

#include "HoverManager.hpp"

#include "CaptureManager.hpp"
#include "Dock.hpp"
#include "Group.hpp"
#include "GroupMenu.hpp"
#include "GroupWindow.hpp"

// =============================================================================
// Logging macros for hover state machine
// =============================================================================

// Log state transitions (gated by DL_LOG_HSM)
#define HSM_LOG(fmt, ...) \
    do { if (DL_LOG_HSM) g_message("[docklike] HSM %s [%s]: " fmt, \
              mGroup->mAppInfo ? mGroup->mAppInfo->name.c_str() : "?", \
              stateName(), ##__VA_ARGS__); } while(0)

#define HSM_TRANSITION(from, to, reason) \
    do { if (DL_LOG_HSM) g_message("[docklike] HSM %s: %s -> %s (%s)", \
              mGroup->mAppInfo ? mGroup->mAppInfo->name.c_str() : "?", \
              stateNameFor(from), stateNameFor(to), reason); } while(0)

// =============================================================================
// Helper functions
// =============================================================================

static const char* stateNameFor(HoverState state)
{
    switch (state)
    {
        case HoverState::CLOSED:    return "CLOSED";
        case HoverState::OPENING:   return "OPENING";
        case HoverState::OPEN:      return "OPEN";
        case HoverState::PRE_CLOSE: return "PRE_CLOSE";
        default:                    return "UNKNOWN";
    }
}

// =============================================================================
// Construction / Destruction
// =============================================================================

HoverManager::HoverManager(Group* group)
    : mGroup(group)
    , mState(HoverState::CLOSED)
    , mPendingCaptures(0)
    , mWaitingForInitialCaptures(false)
    , mButtonHovered(false)
    , mMenuHovered(false)
{
    HSM_LOG("created");

    // Setup state timer (callback set when entering states that use it)
    mStateTimer.setup(100, [this]() {
        // This should never fire - we reset the callback on each state entry
        HSM_LOG("ERROR: state timer fired with default callback!");
        return false;
    });

    // Setup capture timeout
    mCaptureTimeout.setup(CAPTURE_TIMEOUT_MS, [this]() {
        if (!mGroup->isValid()) {
            HSM_LOG("capture timeout on invalid Group");
            return false;
        }
        onCaptureTimeout();
        return false;
    });

    // Setup live refresh timer
    mLiveRefreshTimer.setup(LIVE_REFRESH_MS, [this]() {
        if (!mGroup->isValid()) {
            HSM_LOG("live refresh on invalid Group");
            return false;
        }
        onLiveRefreshTick();
        return true; // Keep running
    });
}

HoverManager::~HoverManager()
{
    HSM_LOG("destroying");
    stopAllTimers();
}

void HoverManager::stopAllTimers()
{
    mStateTimer.stop();
    mCaptureTimeout.stop();
    mLiveRefreshTimer.stop();
}

// =============================================================================
// State Queries
// =============================================================================

const char* HoverManager::stateName() const
{
    return stateNameFor(mState);
}

bool HoverManager::isMenuVisible() const
{
    return mGroup->mGroupMenu.mVisible;
}

// =============================================================================
// Event Handlers
// =============================================================================

void HoverManager::onButtonEnter()
{
    mButtonHovered = true;
    HSM_LOG("button ENTER (buttonHovered=%d menuHovered=%d)",
            mButtonHovered, mMenuHovered);

    switch (mState)
    {
        case HoverState::CLOSED:
            // Start the show delay
            transitionTo(HoverState::OPENING, "button enter");
            break;

        case HoverState::OPENING:
            // Already opening, nothing to do
            break;

        case HoverState::OPEN:
            // Already open, nothing to do
            break;

        case HoverState::PRE_CLOSE:
            // Cancel the close, go back to open
            transitionTo(HoverState::OPEN, "button re-enter during grace");
            break;
    }
}

void HoverManager::onButtonLeave()
{
    mButtonHovered = false;
    HSM_LOG("button LEAVE (buttonHovered=%d menuHovered=%d)",
            mButtonHovered, mMenuHovered);

    switch (mState)
    {
        case HoverState::CLOSED:
            // Already closed, nothing to do
            break;

        case HoverState::OPENING:
            // Cancel the show
            transitionTo(HoverState::CLOSED, "button leave during opening");
            break;

        case HoverState::OPEN:
            // Start grace period (menu might still be hovered)
            if (!mMenuHovered) {
                transitionTo(HoverState::PRE_CLOSE, "button leave");
            } else {
                HSM_LOG("button left but menu still hovered, staying OPEN");
            }
            break;

        case HoverState::PRE_CLOSE:
            // Already in grace period
            break;
    }
}

void HoverManager::onMenuEnter()
{
    mMenuHovered = true;
    HSM_LOG("menu ENTER (buttonHovered=%d menuHovered=%d)",
            mButtonHovered, mMenuHovered);

    switch (mState)
    {
        case HoverState::CLOSED:
            // Shouldn't happen, but transition to OPEN if menu somehow visible
            if (isMenuVisible()) {
                HSM_LOG("WARN: menu entered while CLOSED but visible");
                transitionTo(HoverState::OPEN, "menu enter while visible");
            }
            break;

        case HoverState::OPENING:
            // Menu appeared before delay expired (shouldn't happen normally)
            HSM_LOG("WARN: menu entered during OPENING");
            break;

        case HoverState::OPEN:
            // Normal - mouse moved from button to menu
            break;

        case HoverState::PRE_CLOSE:
            // Cancel the close
            transitionTo(HoverState::OPEN, "menu enter during grace");
            break;
    }
}

void HoverManager::onMenuLeave()
{
    mMenuHovered = false;
    HSM_LOG("menu LEAVE (buttonHovered=%d menuHovered=%d)",
            mButtonHovered, mMenuHovered);

    switch (mState)
    {
        case HoverState::CLOSED:
            // Already closed
            break;

        case HoverState::OPENING:
            // Shouldn't happen - menu isn't shown yet
            break;

        case HoverState::OPEN:
            // Start grace period if button also not hovered
            if (!mButtonHovered) {
                transitionTo(HoverState::PRE_CLOSE, "menu leave");
            } else {
                HSM_LOG("menu left but button still hovered, staying OPEN");
            }
            break;

        case HoverState::PRE_CLOSE:
            // Already in grace period
            break;
    }
}

void HoverManager::onMenuItemEnter()
{
    // Menu item enter counts as menu hover
    mMenuHovered = true;
    HSM_LOG("menu item ENTER");

    if (mState == HoverState::PRE_CLOSE) {
        transitionTo(HoverState::OPEN, "menu item enter during grace");
    }
}

void HoverManager::onMenuItemLeave()
{
    // Don't clear mMenuHovered here - GTK fires leave when moving between items
    // The menu leave event will clear it when truly leaving
    HSM_LOG("menu item LEAVE (not clearing menuHovered)");
}

void HoverManager::forceClose()
{
    HSM_LOG("FORCE CLOSE requested");
    if (mState != HoverState::CLOSED) {
        transitionTo(HoverState::CLOSED, "forced");
    }
}

// =============================================================================
// State Transitions
// =============================================================================

void HoverManager::transitionTo(HoverState newState, const char* reason)
{
    if (newState == mState) {
        HSM_LOG("ignoring transition to same state: %s", reason);
        return;
    }

    HoverState oldState = mState;
    HSM_TRANSITION(oldState, newState, reason);

    // Exit old state
    exitState(oldState);

    // Update state
    mState = newState;

    // Enter new state
    enterState(newState);
}

void HoverManager::exitState(HoverState state)
{
    switch (state)
    {
        case HoverState::CLOSED:
            // Nothing to clean up
            break;

        case HoverState::OPENING:
            // Cancel show delay timer
            mStateTimer.stop();
            break;

        case HoverState::OPEN:
            // Stop live refresh (we'll restart if entering PRE_CLOSE then back to OPEN)
            stopLiveRefresh();
            break;

        case HoverState::PRE_CLOSE:
            // Cancel grace period timer
            mStateTimer.stop();
            break;
    }
}

void HoverManager::enterState(HoverState state)
{
    switch (state)
    {
        case HoverState::CLOSED:
            // Cancel all captures and hide menu
            cancelCaptures();
            hideMenu();
            // Reset hover tracking
            mButtonHovered = false;
            mMenuHovered = false;
            // Clear visual hover state
            mGroup->setStyle(Group::Style::Hover, false);
            break;

        case HoverState::OPENING:
            // Check for right-click menu blocking
            {
                GList* attachedMenus = gtk_menu_get_for_attach_widget(mGroup->mButton);
                if (attachedMenus != NULL) {
                    for (GList* l = attachedMenus; l != NULL; l = l->next) {
                        if (gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                            HSM_LOG("right-click menu active, aborting show");
                            transitionTo(HoverState::CLOSED, "right-click menu active");
                            return;
                        }
                    }
                }
            }

            // Force close other group menus
            Dock::mGroups.forEach([this](std::pair<AppInfo*, Group*> g) -> void {
                if (g.second != mGroup && g.second->mHoverManager) {
                    g.second->mHoverManager->forceClose();
                }
            });

            // Start show delay timer
            mStateTimer.setup(SHOW_DELAY_MS, [this]() {
                if (!mGroup->isValid()) {
                    HSM_LOG("show delay expired on invalid Group");
                    return false;
                }
                onShowDelayExpired();
                return false;
            });
            mStateTimer.start();
            mGroup->setStyle(Group::Style::Hover, true);
            break;

        case HoverState::OPEN:
            // Start captures if not already done, show menu
            if (!isMenuVisible()) {
                startCaptures();
            } else {
                // Already visible (re-entering from PRE_CLOSE)
                HSM_LOG("menu already visible, restarting live refresh");
                startLiveRefresh();
            }
            mGroup->setStyle(Group::Style::Hover, true);
            break;

        case HoverState::PRE_CLOSE:
            // Start grace period timer
            // NOTE: Captures continue during grace period!
            HSM_LOG("starting %dms grace period (captures continue)", CLOSE_GRACE_MS);
            mStateTimer.setup(CLOSE_GRACE_MS, [this]() {
                if (!mGroup->isValid()) {
                    HSM_LOG("grace period expired on invalid Group");
                    return false;
                }
                onGracePeriodExpired();
                return false;
            });
            mStateTimer.start();
            // Keep live refresh running during grace period
            startLiveRefresh();
            break;
    }
}

// =============================================================================
// Timer Callbacks
// =============================================================================

void HoverManager::onShowDelayExpired()
{
    HSM_LOG("show delay expired");

    if (mState != HoverState::OPENING) {
        HSM_LOG("WARN: show delay expired but state is %s", stateName());
        return;
    }

    transitionTo(HoverState::OPEN, "show delay expired");
}

void HoverManager::onGracePeriodExpired()
{
    HSM_LOG("grace period expired");

    if (mState != HoverState::PRE_CLOSE) {
        HSM_LOG("WARN: grace period expired but state is %s", stateName());
        return;
    }

    // Check if user has re-hovered
    if (mButtonHovered || mMenuHovered) {
        HSM_LOG("user re-hovered during grace, staying open");
        transitionTo(HoverState::OPEN, "re-hovered during grace");
        return;
    }

    transitionTo(HoverState::CLOSED, "grace period expired");
}

void HoverManager::onCaptureTimeout()
{
    if (mWaitingForInitialCaptures) {
        // Show menu even if captures aren't ready
        uint completed = mTotalCaptures - mPendingCaptures;
        const char* appName = mGroup->mAppInfo ? mGroup->mAppInfo->name.c_str() : "?";
        BATCH_LOG("%s: TIMEOUT (%d/%d completed, %d pending)",
                  appName, completed, mTotalCaptures, mPendingCaptures);
        mWaitingForInitialCaptures = false;
        showMenu();
    }
}

void HoverManager::onLiveRefreshTick()
{
    if (mState != HoverState::OPEN && mState != HoverState::PRE_CLOSE) {
        HSM_LOG("stopping live refresh (state=%s)", stateName());
        mLiveRefreshTimer.stop();
        return;
    }

    if (!isMenuVisible()) {
        return;
    }

    // Trigger fresh capture for all windows with Low priority
    mGroup->mWindows.forEach([](GroupWindow* window) -> void {
        if (window && window->isValid() && window->mGroupMenuItem) {
            CaptureManager::instance().requestCapture(
                window, 320, 180,
                [window](GdkPixbuf* pixbuf) {
                    if (window->isValid() && pixbuf && window->mGroupMenuItem) {
                        gtk_image_set_from_pixbuf(window->mGroupMenuItem->mPreviewImage, pixbuf);
                        g_object_unref(pixbuf);
                    } else if (pixbuf) {
                        g_object_unref(pixbuf);
                    }
                },
                CaptureManager::Priority::Low
            );
        }
    });
}

void HoverManager::onCaptureComplete()
{
    if (!mWaitingForInitialCaptures) {
        return;
    }

    if (mPendingCaptures > 0) {
        mPendingCaptures--;
    }

    if (mPendingCaptures == 0) {
        mCaptureTimeout.stop();
        mWaitingForInitialCaptures = false;
        const char* appName = mGroup->mAppInfo ? mGroup->mAppInfo->name.c_str() : "?";
        BATCH_LOG("%s: complete (%d/%d)", appName, mTotalCaptures, mTotalCaptures);
        showMenu();
    }
}

// =============================================================================
// Actions
// =============================================================================

void HoverManager::startCaptures()
{
    // Count windows that need screenshots
    mPendingCaptures = 0;
    mGroup->mWindows.forEach([this](GroupWindow* window) -> void {
        if (window && window->mGroupMenuItem) {
            mPendingCaptures++;
        }
    });

    mTotalCaptures = mPendingCaptures;
    const char* appName = mGroup->mAppInfo ? mGroup->mAppInfo->name.c_str() : "?";

    if (mPendingCaptures == 0) {
        showMenu();
        return;
    }

    BATCH_LOG("%s: requesting %d captures", appName, mTotalCaptures);
    mWaitingForInitialCaptures = true;
    mCaptureTimeout.start();

    // Start async captures
    mGroup->mWindows.forEach([](GroupWindow* window) -> void {
        if (window && window->mGroupMenuItem) {
            window->mGroupMenuItem->captureWindowThumbnail();
        }
    });
}

void HoverManager::showMenu()
{
    HSM_LOG("showing menu");
    mGroup->mGroupMenu.popup();
    startLiveRefresh();
}

void HoverManager::hideMenu()
{
    HSM_LOG("hiding menu");
    mGroup->mGroupMenu.hide();
}

void HoverManager::cancelCaptures()
{
    HSM_LOG("cancelling captures (pending=%d)", mPendingCaptures);
    mWaitingForInitialCaptures = false;
    mPendingCaptures = 0;
    mCaptureTimeout.stop();

    // Cancel pending captures for all windows
    mGroup->mWindows.forEach([](GroupWindow* window) -> void {
        if (window && window->isValid()) {
            CaptureManager::instance().cancelRequests(window);
        }
    });
}

void HoverManager::startLiveRefresh()
{
    mLiveRefreshTimer.start();
}

void HoverManager::stopLiveRefresh()
{
    mLiveRefreshTimer.stop();
}
