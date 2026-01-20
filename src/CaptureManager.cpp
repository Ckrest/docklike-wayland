/*
 * CaptureManager - Event-driven window thumbnail capture implementation
 */

#include "CaptureManager.hpp"
#include "GroupWindow.hpp"
#include "Group.hpp"
#include "Helpers.hpp"
#include "WaylandWnck.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstring>
#include <algorithm>
#include <vector>

extern "C" {
	#include "ext-foreign-toplevel-list-v1-client-protocol.h"
	#include "ext-image-capture-source-v1-client-protocol.h"
	#include "ext-image-copy-capture-v1-client-protocol.h"
}

// Timeout for capture operations (milliseconds)
static constexpr uint32_t CAPTURE_TIMEOUT_MS = 500;

// Thumbnail dimensions
static constexpr int THUMBNAIL_WIDTH = 320;
static constexpr int THUMBNAIL_HEIGHT = 180;

// =============================================================================
// Protocol Callbacks - declared here, defined after class methods
// =============================================================================

// Session callbacks
static void onSessionBufferSize(void* data, ext_image_copy_capture_session_v1* session,
                                uint32_t width, uint32_t height);
static void onSessionShmFormat(void* data, ext_image_copy_capture_session_v1* session,
                               uint32_t format);
static void onSessionDmabufDevice(void* data, ext_image_copy_capture_session_v1* session,
                                  wl_array* device);
static void onSessionDmabufFormat(void* data, ext_image_copy_capture_session_v1* session,
                                  uint32_t format, wl_array* modifiers);
static void onSessionDone(void* data, ext_image_copy_capture_session_v1* session);
static void onSessionStopped(void* data, ext_image_copy_capture_session_v1* session);

// Frame callbacks
static void onFrameTransform(void* data, ext_image_copy_capture_frame_v1* frame, uint32_t transform);
static void onFrameDamage(void* data, ext_image_copy_capture_frame_v1* frame,
                          int32_t x, int32_t y, int32_t width, int32_t height);
static void onFramePresentationTime(void* data, ext_image_copy_capture_frame_v1* frame,
                                    uint32_t tv_sec_hi, uint32_t tv_sec_lo, uint32_t tv_nsec);
static void onFrameReady(void* data, ext_image_copy_capture_frame_v1* frame);
static void onFrameFailed(void* data, ext_image_copy_capture_frame_v1* frame, uint32_t reason);

// Toplevel list callbacks
static void onToplevelListToplevel(void* data, ext_foreign_toplevel_list_v1* list,
                                   ext_foreign_toplevel_handle_v1* toplevel);
static void onToplevelListFinished(void* data, ext_foreign_toplevel_list_v1* list);

// Toplevel handle callbacks
static void onToplevelClosed(void* data, ext_foreign_toplevel_handle_v1* handle);
static void onToplevelDone(void* data, ext_foreign_toplevel_handle_v1* handle);
static void onToplevelTitle(void* data, ext_foreign_toplevel_handle_v1* handle, const char* title);
static void onToplevelAppId(void* data, ext_foreign_toplevel_handle_v1* handle, const char* app_id);
static void onToplevelIdentifier(void* data, ext_foreign_toplevel_handle_v1* handle, const char* identifier);

// Listener struct definitions
static const ext_foreign_toplevel_list_v1_listener sToplevelListListener = {
	.toplevel = onToplevelListToplevel,
	.finished = onToplevelListFinished,
};

static const ext_foreign_toplevel_handle_v1_listener sToplevelHandleListener = {
	.closed = onToplevelClosed,
	.done = onToplevelDone,
	.title = onToplevelTitle,
	.app_id = onToplevelAppId,
	.identifier = onToplevelIdentifier,
};

static const ext_image_copy_capture_session_v1_listener sSessionListener = {
	.buffer_size = onSessionBufferSize,
	.shm_format = onSessionShmFormat,
	.dmabuf_device = onSessionDmabufDevice,
	.dmabuf_format = onSessionDmabufFormat,
	.done = onSessionDone,
	.stopped = onSessionStopped,
};

static const ext_image_copy_capture_frame_v1_listener sFrameListener = {
	.transform = onFrameTransform,
	.damage = onFrameDamage,
	.presentation_time = onFramePresentationTime,
	.ready = onFrameReady,
	.failed = onFrameFailed,
};

// =============================================================================
// Singleton
// =============================================================================

CaptureManager& CaptureManager::instance()
{
	static CaptureManager instance;
	return instance;
}

CaptureManager::CaptureManager()
{
	DL_CAPTURE("CaptureManager created");
}

CaptureManager::~CaptureManager()
{
	cleanup();
}

// =============================================================================
// Protocol Initialization
// =============================================================================

void CaptureManager::handleRegistryGlobal(wl_registry* registry, uint32_t name,
                                          const char* interface, uint32_t version)
{
	if (strcmp(interface, wl_shm_interface.name) == 0) {
		mShm = static_cast<wl_shm*>(
			wl_registry_bind(registry, name, &wl_shm_interface, 1)
		);
		DL_CAPTURE("bound wl_shm");
	}
	else if (strcmp(interface, ext_foreign_toplevel_list_v1_interface.name) == 0) {
		mToplevelList = static_cast<ext_foreign_toplevel_list_v1*>(
			wl_registry_bind(registry, name,
			                 &ext_foreign_toplevel_list_v1_interface, 1)
		);
		ext_foreign_toplevel_list_v1_add_listener(mToplevelList, &sToplevelListListener, this);
		DL_CAPTURE("bound ext_foreign_toplevel_list_v1");
	}
	else if (strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) == 0) {
		mSourceManager = static_cast<ext_foreign_toplevel_image_capture_source_manager_v1*>(
			wl_registry_bind(registry, name,
			                 &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1)
		);
		DL_CAPTURE("bound ext_foreign_toplevel_image_capture_source_manager_v1");
	}
	else if (strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
		mCopyManager = static_cast<ext_image_copy_capture_manager_v1*>(
			wl_registry_bind(registry, name,
			                 &ext_image_copy_capture_manager_v1_interface, 1)
		);
		DL_CAPTURE("bound ext_image_copy_capture_manager_v1");
	}
}

void CaptureManager::init(wl_display* display)
{
	mDisplay = display;
	DL_INIT("CaptureManager: available=%d (shm=%p tl=%p src=%p copy=%p)",
	        isAvailable(), mShm, mToplevelList, mSourceManager, mCopyManager);
}

void CaptureManager::cleanup()
{
	DL_CAPTURE("cleanup");

	cancelTimeout();
	cleanupCurrentCapture();

	// Clear the queue
	while (!mQueue.empty()) {
		auto& req = mQueue.front();
		if (req.callback) {
			req.callback(nullptr);
		}
		mQueue.pop();
	}

	// Clean up tracked toplevels
	for (auto& pair : mToplevels) {
		ext_foreign_toplevel_handle_v1_destroy(pair.first);
	}
	mToplevels.clear();

	if (mToplevelList) {
		ext_foreign_toplevel_list_v1_destroy(mToplevelList);
		mToplevelList = nullptr;
	}

	// Don't destroy other protocol objects - they're owned by the display
	mSourceManager = nullptr;
	mCopyManager = nullptr;
	mShm = nullptr;
	mDisplay = nullptr;
}

bool CaptureManager::isAvailable() const
{
	return mDisplay && mShm && mToplevelList && mSourceManager && mCopyManager;
}

// =============================================================================
// Request Queue Management
// =============================================================================

void CaptureManager::requestCapture(GroupWindow* window,
                                    int targetWidth, int targetHeight,
                                    CaptureCallback callback,
                                    Priority priority)
{
	static const char* stateNames[] = {"IDLE", "CREATING_SOURCE", "CREATING_SESSION", "CAPTURING"};

	if (!isAvailable()) {
		DL_WARN("requestCapture: unavailable (shm=%p tl=%p src=%p copy=%p)",
		        mShm, mToplevelList, mSourceManager, mCopyManager);
		if (callback) callback(nullptr);
		return;
	}

	if (!window || !window->isValid()) {
		DL_WARN("requestCapture: invalid window (window=%p valid=%d)",
		        (void*)window, window ? window->isValid() : 0);
		if (callback) callback(nullptr);
		return;
	}

	// Compute window index in its group (needed for throttling and toplevel matching)
	int windowIndex = 0;
	int totalWindows = 0;
	bool found = false;
	if (window->mGroup) {
		window->mGroup->mWindows.forEach([&windowIndex, &totalWindows, &found, window](GroupWindow* w) {
			totalWindows++;
			if (found) return;  // Already found, just counting
			if (w == window) {
				found = true;
				return;
			}
			windowIndex++;
		});
	}

	// Adaptive throttling for low priority (live refresh) requests
	if (priority == Priority::Low && mQueue.size() >= QUEUE_OVERLOAD_THRESHOLD) {
		// Overload mode: round-robin - only accept one window per tick
		if (windowIndex != mRoundRobinIndex) {
			// Not this window's turn, skip it
			if (callback) callback(nullptr);
			return;
		}
		// This window's turn - advance round-robin for next tick
		mRoundRobinIndex = (mRoundRobinIndex + 1) % std::max(1, totalWindows);
		DL_CAPTURE("overload mode: accepting window[%d] (queue=%zu, next=%d)",
		           windowIndex, mQueue.size(), mRoundRobinIndex);
	}

	// Create request with unique ID
	uint32_t captureId = ++mCurrentCaptureId;
	std::string appId = WaylandWnck::getGroupName(window);
	std::string title = WaylandWnck::getName(window);

	Request req;
	req.window = window;
	req.targetWidth = targetWidth;
	req.targetHeight = targetHeight;
	req.callback = callback;
	req.priority = priority;
	req.requestTime = g_get_monotonic_time() / 1000; // Convert to ms
	req.windowIndex = windowIndex;
	req.captureId = captureId;
	req.appName = appId + "[" + std::to_string(windowIndex) + "]";

	CAP_LOG(captureId, "QUEUED", "%s \"%s\" (queue=%zu)",
	        req.appName.c_str(), title.c_str(), mQueue.size() + 1);

	mQueue.push(std::move(req));

	// Start processing if idle
	if (mState == State::IDLE) {
		processNextRequest();
	}
}

void CaptureManager::cancelRequests(GroupWindow* window)
{
	// Can't easily remove from std::queue, so we'll just mark them
	// The callback will check isValid() anyway
	DL_CAPTURE("cancelRequests for window=%p", window);

	// If the current capture is for this window, fail it
	if (mState != State::IDLE && mCurrentRequest.window == window) {
		failCapture("window closed during capture");
	}
}

void CaptureManager::cancelAllRequests()
{
	DL_CAPTURE("cancelAllRequests, queueSize=%zu", mQueue.size());

	// Fail current capture
	if (mState != State::IDLE) {
		failCapture("all requests cancelled");
	}

	// Clear queue
	while (!mQueue.empty()) {
		auto& req = mQueue.front();
		if (req.callback && req.window && req.window->isValid()) {
			req.callback(nullptr);
		}
		mQueue.pop();
	}
}

void CaptureManager::processNextRequest()
{
	if (mQueue.empty()) {
		mState = State::IDLE;
		return;
	}

	// Get next request
	mCurrentRequest = std::move(mQueue.front());
	mQueue.pop();

	uint32_t id = mCurrentRequest.captureId;

	// Validate window is still alive
	if (!mCurrentRequest.window || !mCurrentRequest.window->isValid()) {
		CAP_LOG(id, "SKIP", "%s - window became invalid", mCurrentRequest.appName.c_str());
		if (mCurrentRequest.callback) {
			mCurrentRequest.callback(nullptr);
		}
		processNextRequest();
		return;
	}

	// Get the Wayland handle from the GroupWindow
	void* waylandHandle = mCurrentRequest.window->mWaylandHandle;
	if (!waylandHandle) {
		CAP_LOG(id, "SKIP", "%s - no Wayland handle", mCurrentRequest.appName.c_str());
		if (mCurrentRequest.callback) {
			mCurrentRequest.callback(nullptr);
		}
		processNextRequest();
		return;
	}

	CAP_LOG(id, "START", "%s", mCurrentRequest.appName.c_str());

	// Create capture source from the toplevel handle
	// Note: We need to use the ext-foreign-toplevel protocol's handle
	// The current WindowCapture uses a separate tracking system, but we
	// should use WaylandWnck's handle directly. However, there's a protocol
	// mismatch: WaylandWnck uses zwlr_foreign_toplevel_handle_v1, but
	// the capture source needs ext_foreign_toplevel_handle_v1.
	//
	// For now, we'll keep the approach of finding by app_id/title, but
	// through the CaptureManager's cleaner interface.

	// Reset session state
	mSessionDone = false;
	mSessionWidth = 0;
	mSessionHeight = 0;

	// Create capture source
	// NOTE: ext_foreign_toplevel_image_capture_source_manager uses a DIFFERENT
	// handle type than zwlr_foreign_toplevel. We need ext_foreign_toplevel_handle_v1.
	// This is a limitation - we need to track the ext protocol handles separately.
	//
	// For this refactor, we'll use the blocking findToplevel approach from the
	// original code, but wrapped in our event-driven structure. A future improvement
	// would be to also track ext_foreign_toplevel handles.

	transitionTo(State::CREATING_SOURCE);
}

// =============================================================================
// State Machine
// =============================================================================

void CaptureManager::transitionTo(State newState)
{
	mState = newState;
	advanceStateMachine();
}

void CaptureManager::advanceStateMachine()
{
	switch (mState) {
	case State::IDLE:
		// Nothing to do
		break;

	case State::CREATING_SOURCE:
		{
			uint32_t id = mCurrentRequest.captureId;

			// Get window info for matching against ext-foreign-toplevel handles
			std::string appId = WaylandWnck::getGroupName(mCurrentRequest.window);
			std::string title = WaylandWnck::getName(mCurrentRequest.window);

			// Do a roundtrip to ensure we have the latest toplevel list
			wl_display_roundtrip(mDisplay);

			// Find the ext_foreign_toplevel_handle by app_id using window index
			ext_foreign_toplevel_handle_v1* handle = findToplevel(appId, title,
			                                                       mCurrentRequest.windowIndex);
			if (!handle) {
				failCapture("toplevel not found in compositor");
				return;
			}

			// Create capture source from the ext handle
			mSource = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
				mSourceManager, handle);

			if (!mSource) {
				failCapture("failed to create capture source");
				return;
			}

			wl_display_roundtrip(mDisplay);

			// Create session
			mSession = ext_image_copy_capture_manager_v1_create_session(
				mCopyManager, mSource,
				EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS
			);

			if (!mSession) {
				failCapture("failed to create capture session");
				return;
			}

			ext_image_copy_capture_session_v1_add_listener(mSession, &sSessionListener, this);

			// Start timeout
			startTimeout(CAPTURE_TIMEOUT_MS);

			CAP_LOG(id, "WAITING", "session created, waiting for compositor...");
			transitionTo(State::CREATING_SESSION);
		}
		break;

	case State::CREATING_SESSION:
		// Wait for session events via callbacks
		// The session_done callback will advance to CAPTURING
		wl_display_flush(mDisplay);
		break;

	case State::CAPTURING:
		// Wait for frame events via callbacks
		// The frame_ready callback will complete the capture
		wl_display_flush(mDisplay);
		break;
	}
}

// =============================================================================
// Completion Handlers
// =============================================================================

// Shared failure tracking (file-scope for access from both complete and fail)
static int sConsecutiveFailures = 0;
static uint64_t sLastFailureTime = 0;

void CaptureManager::completeCapture(GdkPixbuf* result)
{
	cancelTimeout();

	uint32_t id = mCurrentRequest.captureId;
	uint64_t now = g_get_monotonic_time() / 1000;
	uint64_t elapsed = now - mCurrentRequest.requestTime;

	if (result) {
		int w = gdk_pixbuf_get_width(result);
		int h = gdk_pixbuf_get_height(result);
		CAP_LOG(id, "SUCCESS", "%s (%lums, %dx%d)",
		        mCurrentRequest.appName.c_str(), elapsed, w, h);
		sConsecutiveFailures = 0;
	} else {
		CAP_LOG(id, "SUCCESS", "%s (%lums, no pixbuf)", mCurrentRequest.appName.c_str(), elapsed);
	}

	// Validate window before callback
	if (mCurrentRequest.callback) {
		if (mCurrentRequest.window && mCurrentRequest.window->isValid()) {
			mCurrentRequest.callback(result);
		} else {
			CAP_LOG(id, "DISCARD", "window closed before callback");
			if (result) {
				g_object_unref(result);
			}
		}
	} else if (result) {
		g_object_unref(result);
	}

	cleanupCurrentCapture();
	processNextRequest();
}

void CaptureManager::failCapture(const char* reason)
{
	sConsecutiveFailures++;
	uint32_t id = mCurrentRequest.captureId;
	uint64_t now = g_get_monotonic_time() / 1000;
	uint64_t elapsed = now - mCurrentRequest.requestTime;

	CAP_LOG(id, "FAILED", "%s - %s (%lums)",
	        mCurrentRequest.appName.c_str(), reason, elapsed);

	sLastFailureTime = now;
	cancelTimeout();

	if (mCurrentRequest.callback) {
		if (mCurrentRequest.window && mCurrentRequest.window->isValid()) {
			mCurrentRequest.callback(nullptr);
		}
	}

	cleanupCurrentCapture();
	processNextRequest();
}

// =============================================================================
// Resource Cleanup
// =============================================================================

void CaptureManager::cleanupCurrentCapture()
{
	if (mFrame) {
		ext_image_copy_capture_frame_v1_destroy(mFrame);
		mFrame = nullptr;
	}
	if (mSession) {
		ext_image_copy_capture_session_v1_destroy(mSession);
		mSession = nullptr;
	}
	if (mSource) {
		ext_image_capture_source_v1_destroy(mSource);
		mSource = nullptr;
	}
	if (mBuffer) {
		wl_buffer_destroy(mBuffer);
		mBuffer = nullptr;
	}
	if (mBufferData) {
		munmap(mBufferData, mBufferSize);
		mBufferData = nullptr;
	}
	if (mBufferFd >= 0) {
		close(mBufferFd);
		mBufferFd = -1;
	}

	mBufferWidth = 0;
	mBufferHeight = 0;
	mBufferStride = 0;
	mBufferSize = 0;
	mSessionDone = false;
	mSessionWidth = 0;
	mSessionHeight = 0;

	mState = State::IDLE;
}

// =============================================================================
// Buffer Management
// =============================================================================

bool CaptureManager::createBuffer(uint32_t width, uint32_t height)
{
	if (!mShm) return false;

	mBufferWidth = width;
	mBufferHeight = height;
	mBufferStride = width * 4;
	mBufferSize = mBufferStride * height;

	// Create temporary file for shared memory
	char name[] = "/tmp/docklike-cap-XXXXXX";
	mBufferFd = mkstemp(name);
	if (mBufferFd < 0) {
		DL_ERR("createBuffer: mkstemp failed: %s", strerror(errno));
		return false;
	}
	unlink(name);

	if (ftruncate(mBufferFd, mBufferSize) < 0) {
		DL_ERR("createBuffer: ftruncate failed: %s", strerror(errno));
		close(mBufferFd);
		mBufferFd = -1;
		return false;
	}

	mBufferData = mmap(nullptr, mBufferSize, PROT_READ | PROT_WRITE, MAP_SHARED, mBufferFd, 0);
	if (mBufferData == MAP_FAILED) {
		DL_ERR("createBuffer: mmap failed: %s", strerror(errno));
		close(mBufferFd);
		mBufferFd = -1;
		mBufferData = nullptr;
		return false;
	}

	wl_shm_pool* pool = wl_shm_create_pool(mShm, mBufferFd, mBufferSize);
	mBuffer = wl_shm_pool_create_buffer(pool, 0, width, height, mBufferStride, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);

	DL_CAPTURE("buffer created: %ux%u (%zu bytes)", width, height, mBufferSize);
	return true;
}

GdkPixbuf* CaptureManager::bufferToPixbuf()
{
	if (!mBufferData || mBufferWidth == 0 || mBufferHeight == 0)
		return nullptr;

	// Create RGB pixbuf with alpha
	GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, mBufferWidth, mBufferHeight);
	if (!pixbuf) {
		DL_ERR("bufferToPixbuf: failed to create pixbuf");
		return nullptr;
	}

	uint8_t* src = static_cast<uint8_t*>(mBufferData);
	uint8_t* dst = gdk_pixbuf_get_pixels(pixbuf);
	int dstStride = gdk_pixbuf_get_rowstride(pixbuf);

	// Convert BGRA (Wayland) -> RGBA (GdkPixbuf)
	for (uint32_t y = 0; y < mBufferHeight; y++) {
		uint8_t* srcRow = src + y * mBufferStride;
		uint8_t* dstRow = dst + y * dstStride;
		for (uint32_t x = 0; x < mBufferWidth; x++) {
			dstRow[x * 4 + 0] = srcRow[x * 4 + 2]; // R <- B
			dstRow[x * 4 + 1] = srcRow[x * 4 + 1]; // G <- G
			dstRow[x * 4 + 2] = srcRow[x * 4 + 0]; // B <- R
			dstRow[x * 4 + 3] = srcRow[x * 4 + 3]; // A <- A
		}
	}

	// Scale to target dimensions if needed
	int targetW = mCurrentRequest.targetWidth;
	int targetH = mCurrentRequest.targetHeight;
	if (targetW > 0 && targetH > 0) {
		// Preserve aspect ratio
		double scale = std::min(
			static_cast<double>(targetW) / mBufferWidth,
			static_cast<double>(targetH) / mBufferHeight
		);
		int newW = static_cast<int>(mBufferWidth * scale);
		int newH = static_cast<int>(mBufferHeight * scale);

		GdkPixbuf* scaled = gdk_pixbuf_scale_simple(pixbuf, newW, newH, GDK_INTERP_BILINEAR);
		g_object_unref(pixbuf);
		return scaled;
	}

	return pixbuf;
}

// =============================================================================
// Timeout Handling
// =============================================================================

void CaptureManager::startTimeout(uint32_t ms)
{
	cancelTimeout();
	mTimeoutSource = g_timeout_add(ms, onTimeout, this);
}

void CaptureManager::cancelTimeout()
{
	if (mTimeoutSource) {
		g_source_remove(mTimeoutSource);
		mTimeoutSource = 0;
	}
}

gboolean CaptureManager::onTimeout(gpointer data)
{
	auto* self = static_cast<CaptureManager*>(data);
	self->mTimeoutSource = 0;
	uint32_t id = self->currentCaptureId();
	CAP_LOG(id, "TIMEOUT", "no compositor response after %ums (state=%d)",
	        CAPTURE_TIMEOUT_MS, static_cast<int>(self->mState));
	self->failCapture("timeout");
	return G_SOURCE_REMOVE;
}

// =============================================================================
// Protocol Callbacks - Session (file-local static functions)
// =============================================================================

static void onSessionBufferSize(void* data, ext_image_copy_capture_session_v1* session,
                                uint32_t width, uint32_t height)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:buffer_size", "compositor says buffer size: %ux%u", width, height);
	mgr.mSessionWidth = width;
	mgr.mSessionHeight = height;
}

static void onSessionShmFormat(void* data, ext_image_copy_capture_session_v1* session,
                               uint32_t format)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:shm_format", "compositor says shm format: 0x%x", format);
}

static void onSessionDmabufDevice(void* data, ext_image_copy_capture_session_v1* session,
                                  wl_array* device)
{
	// Not using dmabuf - no logging needed
}

static void onSessionDmabufFormat(void* data, ext_image_copy_capture_session_v1* session,
                                  uint32_t format, wl_array* modifiers)
{
	// Not using dmabuf - no logging needed
}

static void onSessionDone(void* data, ext_image_copy_capture_session_v1* session)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();

	CAP_LOG(id, "CB:session_done", "compositor finished session setup");
	mgr.mSessionDone = true;

	if (mgr.mState != CaptureManager::State::CREATING_SESSION) {
		CAP_LOG(id, "CB:session_done", "STALE - state is %d, ignoring", static_cast<int>(mgr.mState));
		return;
	}

	if (mgr.mSessionWidth == 0 || mgr.mSessionHeight == 0) {
		CAP_LOG(id, "CB:session_done", "ERROR: zero dimensions (%ux%u)", mgr.mSessionWidth, mgr.mSessionHeight);
		mgr.failCapture("session returned zero dimensions");
		return;
	}

	// Create buffer for capture
	if (!mgr.createBuffer(mgr.mSessionWidth, mgr.mSessionHeight)) {
		CAP_LOG(id, "CB:session_done", "ERROR: buffer creation failed");
		mgr.failCapture("failed to create buffer");
		return;
	}

	// Create frame and start capture
	mgr.mFrame = ext_image_copy_capture_session_v1_create_frame(mgr.mSession);
	if (!mgr.mFrame) {
		CAP_LOG(id, "CB:session_done", "ERROR: frame creation failed");
		mgr.failCapture("failed to create frame");
		return;
	}

	ext_image_copy_capture_frame_v1_add_listener(mgr.mFrame, &sFrameListener, &mgr);
	ext_image_copy_capture_frame_v1_attach_buffer(mgr.mFrame, mgr.mBuffer);
	ext_image_copy_capture_frame_v1_capture(mgr.mFrame);

	CAP_LOG(id, "CAPTURING", "frame request sent to compositor (%ux%u)",
	        mgr.mSessionWidth, mgr.mSessionHeight);

	mgr.transitionTo(CaptureManager::State::CAPTURING);
}

static void onSessionStopped(void* data, ext_image_copy_capture_session_v1* session)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:stopped", "compositor stopped the session");
	mgr.failCapture("session stopped by compositor");
}

// =============================================================================
// Protocol Callbacks - Frame (file-local static functions)
// =============================================================================

static void onFrameTransform(void* data, ext_image_copy_capture_frame_v1* frame,
                             uint32_t transform)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:transform", "transform=%u", transform);
}

static void onFrameDamage(void* data, ext_image_copy_capture_frame_v1* frame,
                          int32_t x, int32_t y, int32_t width, int32_t height)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:damage", "region=(%d,%d %dx%d)", x, y, width, height);
}

static void onFramePresentationTime(void* data, ext_image_copy_capture_frame_v1* frame,
                                    uint32_t tv_sec_hi, uint32_t tv_sec_lo, uint32_t tv_nsec)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:presentation", "time=%u:%u.%u", tv_sec_hi, tv_sec_lo, tv_nsec);
}

static void onFrameReady(void* data, ext_image_copy_capture_frame_v1* frame)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	CAP_LOG(id, "CB:ready", "compositor says frame is ready");

	if (mgr.mState != CaptureManager::State::CAPTURING) {
		CAP_LOG(id, "CB:ready", "STALE - state is %d, ignoring", static_cast<int>(mgr.mState));
		return;
	}

	GdkPixbuf* pixbuf = mgr.bufferToPixbuf();
	mgr.completeCapture(pixbuf);
}

static void onFrameFailed(void* data, ext_image_copy_capture_frame_v1* frame,
                          uint32_t reason)
{
	auto& mgr = CaptureManager::instance();
	uint32_t id = mgr.currentCaptureId();
	const char* reasons[] = {"unknown", "buffer_constraints", "stopped"};
	const char* reasonStr = reason < 3 ? reasons[reason] : "unknown";
	CAP_LOG(id, "CB:failed", "compositor says FAILED: %s (reason=%u)", reasonStr, reason);
	mgr.failCapture(reasonStr);
}

// =============================================================================
// Toplevel Matching
// =============================================================================

ext_foreign_toplevel_handle_v1* CaptureManager::findToplevel(const std::string& app_id,
                                                              const std::string& title,
                                                              int windowIndex)
{
	uint32_t id = mCurrentRequest.captureId;

	// Convert search app_id to lowercase for case-insensitive matching
	std::string searchId = app_id;
	std::transform(searchId.begin(), searchId.end(), searchId.begin(), ::tolower);

	// Collect all matching handles (by app_id) to handle duplicate titles
	std::vector<ext_foreign_toplevel_handle_v1*> matches;

	for (auto& pair : mToplevels) {
		std::string tid = pair.second.app_id;
		std::transform(tid.begin(), tid.end(), tid.begin(), ::tolower);

		if (tid == searchId) {
			matches.push_back(pair.first);
		}
	}

	CAP_LOG(id, "FIND", "searching for app_id='%s' index=%d, found %zu matches in toplevel list",
	        app_id.c_str(), windowIndex, matches.size());

	if (matches.empty()) {
		CAP_LOG(id, "FIND", "NO MATCHES - toplevel list has %zu entries:", mToplevels.size());
		for (auto& pair : mToplevels) {
			CAP_LOG(id, "FIND", "  - handle=%p app_id='%s' title='%s' order=%u",
			        (void*)pair.first, pair.second.app_id.c_str(),
			        pair.second.title.c_str(), pair.second.creationOrder);
		}
		return nullptr;
	}

	// Sort matches by creation order for consistent ordering between protocols
	// std::map iterates by pointer address which is unpredictable
	std::sort(matches.begin(), matches.end(), [this](auto* a, auto* b) {
		return mToplevels[a].creationOrder < mToplevels[b].creationOrder;
	});

	// Log all matches with their order
	for (size_t i = 0; i < matches.size(); i++) {
		auto& info = mToplevels[matches[i]];
		CAP_LOG(id, "FIND", "  match[%zu]: handle=%p order=%u title='%s'%s",
		        i, (void*)matches[i], info.creationOrder, info.title.c_str(),
		        (static_cast<int>(i) == windowIndex) ? " ← SELECTED" : "");
	}

	// Use window index to select among matches
	// This handles cases where multiple windows have the same title
	if (windowIndex >= 0 && windowIndex < static_cast<int>(matches.size())) {
		auto* selected = matches[windowIndex];
		CAP_LOG(id, "FIND", "selected handle=%p (index %d of %zu)",
		        (void*)selected, windowIndex, matches.size());
		return selected;
	}

	// Fall back to first match if index out of range
	CAP_LOG(id, "FIND", "WARNING: index %d out of range, falling back to first match", windowIndex);
	return matches[0];
}

// =============================================================================
// ext-foreign-toplevel-list Callbacks (file-local static functions)
// =============================================================================

static void onToplevelListToplevel(void* data, ext_foreign_toplevel_list_v1* list,
                                   ext_foreign_toplevel_handle_v1* toplevel)
{
	auto& mgr = CaptureManager::instance();

	// Initialize tracking for this toplevel (creationOrder ensures consistent ordering)
	mgr.mToplevels[toplevel] = {toplevel, "", "", mgr.mToplevelCounter++};

	// Add listener to receive app_id, title events
	ext_foreign_toplevel_handle_v1_add_listener(toplevel, &sToplevelHandleListener, &mgr);
}

static void onToplevelListFinished(void* data, ext_foreign_toplevel_list_v1* list)
{
	DL_CAPTURE("toplevel list finished (compositor shutdown)");
}

static void onToplevelClosed(void* data, ext_foreign_toplevel_handle_v1* handle)
{
	auto& mgr = CaptureManager::instance();

	auto it = mgr.mToplevels.find(handle);
	if (it != mgr.mToplevels.end()) {
		mgr.mToplevels.erase(it);
	}

	ext_foreign_toplevel_handle_v1_destroy(handle);
}

static void onToplevelDone(void* data, ext_foreign_toplevel_handle_v1* handle)
{
	// Called on every title/app_id change - too noisy to log
	// This fires constantly for terminals with animated prompts
}

static void onToplevelTitle(void* data, ext_foreign_toplevel_handle_v1* handle,
                            const char* title)
{
	auto& mgr = CaptureManager::instance();

	auto it = mgr.mToplevels.find(handle);
	if (it != mgr.mToplevels.end()) {
		it->second.title = title ? title : "";
	}
}

static void onToplevelAppId(void* data, ext_foreign_toplevel_handle_v1* handle,
                            const char* app_id)
{
	auto& mgr = CaptureManager::instance();

	auto it = mgr.mToplevels.find(handle);
	if (it != mgr.mToplevels.end()) {
		it->second.app_id = app_id ? app_id : "";
	}
}

static void onToplevelIdentifier(void* data, ext_foreign_toplevel_handle_v1* handle,
                                 const char* identifier)
{
	// We don't use the identifier
}
