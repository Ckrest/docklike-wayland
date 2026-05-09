/*
 * CaptureManager - non-blocking window thumbnail capture service
 *
 * The panel can ask for previews at a 33ms cadence. This class keeps that
 * request path cheap by coalescing duplicate work, bounding queued captures,
 * and progressing only through Wayland callbacks.
 */

#ifndef CAPTURE_MANAGER_HPP
#define CAPTURE_MANAGER_HPP

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <wayland-client.h>
#include <gtk/gtk.h>

class GroupWindow;
struct ext_foreign_toplevel_handle_v1;
struct ext_foreign_toplevel_image_capture_source_manager_v1;
struct ext_foreign_toplevel_list_v1;
struct ext_image_capture_source_v1;
struct ext_image_copy_capture_frame_v1;
struct ext_image_copy_capture_manager_v1;
struct ext_image_copy_capture_session_v1;

using CaptureCallback = std::function<void(GdkPixbuf*)>;

class CaptureManager {
public:
	enum class Priority {
		High,
		Normal,
		Low
	};

	enum class State {
		Idle,
		WaitingSession,
		Capturing
	};

	struct ToplevelInfo {
		ext_foreign_toplevel_handle_v1* handle = nullptr;
		std::string appId;
		std::string title;
		std::string identifier;
		uint32_t creationOrder = 0;
	};

	static CaptureManager& instance();

	void handleRegistryGlobal(wl_registry* registry, uint32_t name, const char* interface, uint32_t version);
	void init(wl_display* display);
	void cleanup();

	bool isAvailable() const;
	size_t pendingCount() const { return mQueue.size(); }

	void requestCapture(GroupWindow* window,
	                    int targetWidth,
	                    int targetHeight,
	                    CaptureCallback callback,
	                    Priority priority = Priority::Normal);

	void cancelRequests(GroupWindow* window);
	void cancelAllRequests();

	uint32_t currentCaptureId() const { return mCurrent.captureId; }

	// Protocol callback entry points. These are public only so C callbacks in
	// CaptureManager.cpp can forward into the singleton without exposing state.
	void onSessionBufferSize(ext_image_copy_capture_session_v1* session, uint32_t width, uint32_t height);
	void onSessionShmFormat(ext_image_copy_capture_session_v1* session, uint32_t format);
	void onSessionDone(ext_image_copy_capture_session_v1* session);
	void onSessionStopped(ext_image_copy_capture_session_v1* session);
	void onFrameReady(ext_image_copy_capture_frame_v1* frame);
	void onFrameFailed(ext_image_copy_capture_frame_v1* frame, uint32_t reason);
	void onToplevelAdded(ext_foreign_toplevel_handle_v1* handle);
	void onToplevelClosed(ext_foreign_toplevel_handle_v1* handle);
	void onToplevelTitle(ext_foreign_toplevel_handle_v1* handle, const char* title);
	void onToplevelAppId(ext_foreign_toplevel_handle_v1* handle, const char* appId);
	void onToplevelIdentifier(ext_foreign_toplevel_handle_v1* handle, const char* identifier);
	void onToplevelListFinished();

private:
	CaptureManager();
	~CaptureManager();
	CaptureManager(const CaptureManager&) = delete;
	CaptureManager& operator=(const CaptureManager&) = delete;

	struct Request {
		GroupWindow* window = nullptr;
		int targetWidth = 0;
		int targetHeight = 0;
		CaptureCallback callback;
		Priority priority = Priority::Normal;
		uint64_t requestTime = 0;
		int windowIndex = 0;
		uint32_t captureId = 0;
		std::string appId;
		std::string title;
		std::string logName;
	};

	static constexpr size_t MAX_QUEUE_SIZE = 24;
	static constexpr uint32_t CAPTURE_TIMEOUT_MS = 500;

	void enqueue(Request&& request);
	void dropRequest(Request& request);
	void processNext();
	void startCapture(Request&& request);
	void completeCapture(GdkPixbuf* pixbuf);
	void failCapture(const char* reason);

	void cleanupCurrentCapture();
	void cleanupWaylandGlobals();
	void flushDisplay();

	bool createBuffer(uint32_t width, uint32_t height);
	GdkPixbuf* bufferToPixbuf();
	ext_foreign_toplevel_handle_v1* findToplevel(const Request& request);
	int windowIndex(GroupWindow* window) const;

	void startTimeout();
	void cancelTimeout();
	static gboolean onTimeout(gpointer data);

	static bool priorityAtLeast(Priority lhs, Priority rhs);

	wl_display* mDisplay = nullptr;
	wl_shm* mShm = nullptr;
	ext_foreign_toplevel_list_v1* mToplevelList = nullptr;
	ext_foreign_toplevel_image_capture_source_manager_v1* mSourceManager = nullptr;
	ext_image_copy_capture_manager_v1* mCopyManager = nullptr;

	std::map<ext_foreign_toplevel_handle_v1*, ToplevelInfo> mToplevels;
	uint32_t mNextToplevelOrder = 0;
	uint32_t mNextCaptureId = 0;

	State mState = State::Idle;
	Request mCurrent;
	std::deque<Request> mQueue;

	ext_image_capture_source_v1* mSource = nullptr;
	ext_image_copy_capture_session_v1* mSession = nullptr;
	ext_image_copy_capture_frame_v1* mFrame = nullptr;

	uint32_t mSessionWidth = 0;
	uint32_t mSessionHeight = 0;
	uint32_t mSessionFormat = 0;
	bool mSessionHasFormat = false;

	wl_buffer* mBuffer = nullptr;
	void* mBufferData = nullptr;
	int mBufferFd = -1;
	uint32_t mBufferWidth = 0;
	uint32_t mBufferHeight = 0;
	uint32_t mBufferStride = 0;
	size_t mBufferSize = 0;
	uint32_t mBufferFormat = 0;

	guint mTimeoutSource = 0;
};

#endif // CAPTURE_MANAGER_HPP
