/*
 * CaptureManager - Event-driven window thumbnail capture
 *
 * This replaces the blocking WindowCapture implementation with a proper
 * event-driven state machine. Key improvements:
 *
 * 1. Non-blocking: Uses protocol callbacks instead of roundtrip polling
 * 2. Request queue: Processes captures one at a time, prevents conflicts
 * 3. Lifecycle safety: Validates objects before callback invocation
 * 4. Graceful degradation: Falls back to icon if capture fails
 *
 * NOTE: This uses ext-foreign-toplevel-list protocol for tracking windows
 * for capture. This is separate from zwlr-foreign-toplevel used by WaylandWnck.
 * Windows are matched by app_id/title.
 */

#ifndef CAPTURE_MANAGER_HPP
#define CAPTURE_MANAGER_HPP

#include <functional>
#include <map>
#include <queue>
#include <string>
#include <wayland-client.h>
#include <gtk/gtk.h>

// Forward declarations
class GroupWindow;
struct ext_foreign_toplevel_list_v1;
struct ext_foreign_toplevel_handle_v1;
struct ext_foreign_toplevel_image_capture_source_manager_v1;
struct ext_image_copy_capture_manager_v1;
struct ext_image_capture_source_v1;
struct ext_image_copy_capture_session_v1;
struct ext_image_copy_capture_frame_v1;

// Callback type: receives pixbuf (caller owns) or nullptr on failure
using CaptureCallback = std::function<void(GdkPixbuf*)>;

class CaptureManager {
public:
	// Priority levels for capture requests
	enum class Priority {
		High,    // Initial hover - user is waiting
		Normal,  // Standard request
		Low      // Live refresh - can be dropped if busy
	};

	// State machine states (public for callback access)
	enum class State {
		IDLE,              // No capture in progress
		CREATING_SOURCE,   // Creating capture source from toplevel handle
		CREATING_SESSION,  // Waiting for session info (buffer size)
		CAPTURING,         // Frame capture in progress
	};

	// Get singleton instance
	static CaptureManager& instance();

	// Protocol initialization (called from WaylandWnck during registry)
	void handleRegistryGlobal(wl_registry* registry, uint32_t name,
	                          const char* interface, uint32_t version);

	// Initialize after all protocols are bound
	void init(wl_display* display);

	// Cleanup on shutdown
	void cleanup();

	// Check if capture protocols are available
	bool isAvailable() const;

	// Queue a capture request for a window
	// Callback receives GdkPixbuf* (caller owns) or nullptr on failure
	void requestCapture(GroupWindow* window,
	                    int targetWidth, int targetHeight,
	                    CaptureCallback callback,
	                    Priority priority = Priority::Normal);

	// Cancel all pending requests for a window (e.g., when window closes)
	void cancelRequests(GroupWindow* window);

	// Cancel all pending requests (e.g., when popup closes)
	void cancelAllRequests();

	// Get number of pending requests (for debugging)
	size_t pendingCount() const { return mQueue.size(); }

	// =========================================================================
	// Internal state - exposed for protocol callback access
	// These should be treated as private by external code
	// =========================================================================

	// ext-foreign-toplevel tracking (separate from WaylandWnck's zwlr tracking)
	struct ToplevelInfo {
		ext_foreign_toplevel_handle_v1* handle;
		std::string app_id;
		std::string title;
		uint32_t creationOrder;  // Order in which handle was received
	};
	std::map<ext_foreign_toplevel_handle_v1*, ToplevelInfo> mToplevels;
	uint32_t mToplevelCounter = 0;  // Counter for creation order

	// State machine
	State mState = State::IDLE;
	void transitionTo(State newState);

	// Session info received from protocol
	bool mSessionDone = false;
	uint32_t mSessionWidth = 0;
	uint32_t mSessionHeight = 0;

	// Current capture session objects (recreated per capture)
	ext_image_capture_source_v1* mSource = nullptr;
	ext_image_copy_capture_session_v1* mSession = nullptr;
	ext_image_copy_capture_frame_v1* mFrame = nullptr;

	// Buffer
	wl_buffer* mBuffer = nullptr;

	// Methods used by callbacks
	void completeCapture(GdkPixbuf* result);
	void failCapture(const char* reason);
	bool createBuffer(uint32_t width, uint32_t height);
	GdkPixbuf* bufferToPixbuf();
	uint32_t currentCaptureId() const { return mCurrentRequest.captureId; }

private:
	CaptureManager();
	~CaptureManager();

	// Non-copyable
	CaptureManager(const CaptureManager&) = delete;
	CaptureManager& operator=(const CaptureManager&) = delete;

	// Capture request
	struct Request {
		GroupWindow* window;     // Weak reference - check isValid() before use
		int targetWidth;
		int targetHeight;
		CaptureCallback callback;
		Priority priority;
		uint64_t requestTime;    // For timeout detection (ms since epoch)
		int windowIndex;         // Index in group for handling duplicate titles
		uint32_t captureId;      // Unique ID for narrative logging
		std::string appName;     // Cached for logging after window might be invalid
	};

	// Current capture ID (for logging correlation)
	uint32_t mCurrentCaptureId = 0;

	// Queue management
	std::queue<Request> mQueue;
	void processNextRequest();

	// Adaptive throttling: round-robin index for overload mode
	static constexpr size_t QUEUE_OVERLOAD_THRESHOLD = 8;
	int mRoundRobinIndex = 0;  // Which window index to accept next when overloaded

	// State machine
	void advanceStateMachine();

	// Current capture context
	Request mCurrentRequest;

	// Protocol objects (global, bound once)
	wl_display* mDisplay = nullptr;
	wl_shm* mShm = nullptr;
	ext_foreign_toplevel_list_v1* mToplevelList = nullptr;
	ext_foreign_toplevel_image_capture_source_manager_v1* mSourceManager = nullptr;
	ext_image_copy_capture_manager_v1* mCopyManager = nullptr;

	// Find a toplevel by app_id, using window index to handle duplicates
	ext_foreign_toplevel_handle_v1* findToplevel(const std::string& app_id, const std::string& title,
	                                              int windowIndex);

	// Buffer management (internal details)
	void* mBufferData = nullptr;
	int mBufferFd = -1;
	uint32_t mBufferWidth = 0;
	uint32_t mBufferHeight = 0;
	uint32_t mBufferStride = 0;
	size_t mBufferSize = 0;

	void cleanupCurrentCapture();

	// Timeout handling
	guint mTimeoutSource = 0;
	static gboolean onTimeout(gpointer data);
	void startTimeout(uint32_t ms);
	void cancelTimeout();

};

#endif // CAPTURE_MANAGER_HPP
