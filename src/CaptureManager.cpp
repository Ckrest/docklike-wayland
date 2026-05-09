/*
 * CaptureManager - non-blocking window thumbnail capture implementation
 */

#include "CaptureManager.hpp"

#include "Group.hpp"
#include "GroupWindow.hpp"
#include "Helpers.hpp"
#include "WaylandWnck.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

extern "C" {
#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
}

static void sessionBufferSize(void*, ext_image_copy_capture_session_v1* session, uint32_t width, uint32_t height)
{
	CaptureManager::instance().onSessionBufferSize(session, width, height);
}

static void sessionShmFormat(void*, ext_image_copy_capture_session_v1* session, uint32_t format)
{
	CaptureManager::instance().onSessionShmFormat(session, format);
}

static void sessionDmabufDevice(void*, ext_image_copy_capture_session_v1*, wl_array*) {}
static void sessionDmabufFormat(void*, ext_image_copy_capture_session_v1*, uint32_t, wl_array*) {}

static void sessionDone(void*, ext_image_copy_capture_session_v1* session)
{
	CaptureManager::instance().onSessionDone(session);
}

static void sessionStopped(void*, ext_image_copy_capture_session_v1* session)
{
	CaptureManager::instance().onSessionStopped(session);
}

static const ext_image_copy_capture_session_v1_listener SESSION_LISTENER = {
	.buffer_size = sessionBufferSize,
	.shm_format = sessionShmFormat,
	.dmabuf_device = sessionDmabufDevice,
	.dmabuf_format = sessionDmabufFormat,
	.done = sessionDone,
	.stopped = sessionStopped,
};

static void frameTransform(void*, ext_image_copy_capture_frame_v1*, uint32_t) {}
static void frameDamage(void*, ext_image_copy_capture_frame_v1*, int32_t, int32_t, int32_t, int32_t) {}
static void framePresentationTime(void*, ext_image_copy_capture_frame_v1*, uint32_t, uint32_t, uint32_t) {}

static void frameReady(void*, ext_image_copy_capture_frame_v1* frame)
{
	CaptureManager::instance().onFrameReady(frame);
}

static void frameFailed(void*, ext_image_copy_capture_frame_v1* frame, uint32_t reason)
{
	CaptureManager::instance().onFrameFailed(frame, reason);
}

static const ext_image_copy_capture_frame_v1_listener FRAME_LISTENER = {
	.transform = frameTransform,
	.damage = frameDamage,
	.presentation_time = framePresentationTime,
	.ready = frameReady,
	.failed = frameFailed,
};

static void toplevelAdded(void*, ext_foreign_toplevel_list_v1*, ext_foreign_toplevel_handle_v1* handle)
{
	CaptureManager::instance().onToplevelAdded(handle);
}

static void toplevelListFinished(void*, ext_foreign_toplevel_list_v1*)
{
	CaptureManager::instance().onToplevelListFinished();
}

static const ext_foreign_toplevel_list_v1_listener TOPLEVEL_LIST_LISTENER = {
	.toplevel = toplevelAdded,
	.finished = toplevelListFinished,
};

static void toplevelClosed(void*, ext_foreign_toplevel_handle_v1* handle)
{
	CaptureManager::instance().onToplevelClosed(handle);
}

static void toplevelDone(void*, ext_foreign_toplevel_handle_v1*) {}

static void toplevelTitle(void*, ext_foreign_toplevel_handle_v1* handle, const char* title)
{
	CaptureManager::instance().onToplevelTitle(handle, title);
}

static void toplevelAppId(void*, ext_foreign_toplevel_handle_v1* handle, const char* appId)
{
	CaptureManager::instance().onToplevelAppId(handle, appId);
}

static void toplevelIdentifier(void*, ext_foreign_toplevel_handle_v1* handle, const char* identifier)
{
	CaptureManager::instance().onToplevelIdentifier(handle, identifier);
}

static const ext_foreign_toplevel_handle_v1_listener TOPLEVEL_HANDLE_LISTENER = {
	.closed = toplevelClosed,
	.done = toplevelDone,
	.title = toplevelTitle,
	.app_id = toplevelAppId,
	.identifier = toplevelIdentifier,
};

static uint64_t nowMs()
{
	return static_cast<uint64_t>(g_get_monotonic_time() / 1000);
}

CaptureManager& CaptureManager::instance()
{
	static CaptureManager manager;
	return manager;
}

CaptureManager::CaptureManager()
{
	DL_CAPTURE("created");
}

CaptureManager::~CaptureManager()
{
	cleanup();
}

void CaptureManager::handleRegistryGlobal(wl_registry* registry, uint32_t name, const char* interface, uint32_t version)
{
	if (strcmp(interface, wl_shm_interface.name) == 0 && !mShm) {
		mShm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
		DL_CAPTURE("bound wl_shm");
	} else if (strcmp(interface, ext_foreign_toplevel_list_v1_interface.name) == 0 && !mToplevelList) {
		mToplevelList = static_cast<ext_foreign_toplevel_list_v1*>(
			wl_registry_bind(registry, name, &ext_foreign_toplevel_list_v1_interface, std::min(version, 1u)));
		ext_foreign_toplevel_list_v1_add_listener(mToplevelList, &TOPLEVEL_LIST_LISTENER, nullptr);
		DL_CAPTURE("bound ext_foreign_toplevel_list_v1");
	} else if (strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) == 0 && !mSourceManager) {
		mSourceManager = static_cast<ext_foreign_toplevel_image_capture_source_manager_v1*>(
			wl_registry_bind(registry, name,
			                 &ext_foreign_toplevel_image_capture_source_manager_v1_interface,
			                 std::min(version, 1u)));
		DL_CAPTURE("bound ext_foreign_toplevel_image_capture_source_manager_v1");
	} else if (strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0 && !mCopyManager) {
		mCopyManager = static_cast<ext_image_copy_capture_manager_v1*>(
			wl_registry_bind(registry, name, &ext_image_copy_capture_manager_v1_interface, std::min(version, 1u)));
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
	cancelTimeout();

	while (!mQueue.empty()) {
		dropRequest(mQueue.front());
		mQueue.pop_front();
	}

	if (mState != State::Idle && mCurrent.callback) {
		mCurrent.callback(nullptr);
	}

	cleanupCurrentCapture();
	cleanupWaylandGlobals();
	mDisplay = nullptr;
}

bool CaptureManager::isAvailable() const
{
	return mDisplay && mShm && mToplevelList && mSourceManager && mCopyManager;
}

bool CaptureManager::priorityAtLeast(Priority lhs, Priority rhs)
{
	return static_cast<int>(lhs) <= static_cast<int>(rhs);
}

void CaptureManager::requestCapture(GroupWindow* window,
                                    int targetWidth,
                                    int targetHeight,
                                    CaptureCallback callback,
                                    Priority priority)
{
	if (!isAvailable()) {
		if (callback) callback(nullptr);
		return;
	}

	if (!window || !window->isValid() || !window->mWaylandHandle) {
		if (callback) callback(nullptr);
		return;
	}

	Request request;
	request.window = window;
	request.targetWidth = targetWidth;
	request.targetHeight = targetHeight;
	request.callback = std::move(callback);
	request.priority = priority;
	request.requestTime = nowMs();
	request.windowIndex = windowIndex(window);
	request.captureId = ++mNextCaptureId;
	request.appId = WaylandWnck::getGroupName(window);
	request.title = WaylandWnck::getName(window);
	request.logName = request.appId + "[" + std::to_string(request.windowIndex) + "]";

	enqueue(std::move(request));
	processNext();
}

void CaptureManager::enqueue(Request&& request)
{
	if (request.priority == Priority::Low) {
		if (mState != State::Idle && mCurrent.window == request.window) {
			dropRequest(request);
			return;
		}

		auto queued = std::find_if(mQueue.begin(), mQueue.end(), [&request](const Request& pending) {
			return pending.window == request.window;
		});
		if (queued != mQueue.end()) {
			dropRequest(request);
			return;
		}

		if (mQueue.size() >= MAX_QUEUE_SIZE) {
			dropRequest(request);
			return;
		}
	} else {
		for (auto it = mQueue.begin(); it != mQueue.end();) {
			if (it->window == request.window && priorityAtLeast(request.priority, it->priority)) {
				dropRequest(*it);
				it = mQueue.erase(it);
			} else {
				++it;
			}
		}
	}

	CAP_LOG(request.captureId, "QUEUE", "%s \"%s\" pending=%zu",
	        request.logName.c_str(), request.title.c_str(), mQueue.size() + 1);
	mQueue.push_back(std::move(request));
}

void CaptureManager::dropRequest(Request& request)
{
	CAP_LOG(request.captureId, "DROP", "%s", request.logName.c_str());
	if (request.callback) {
		request.callback(nullptr);
	}
}

void CaptureManager::cancelRequests(GroupWindow* window)
{
	for (auto it = mQueue.begin(); it != mQueue.end();) {
		if (it->window == window) {
			dropRequest(*it);
			it = mQueue.erase(it);
		} else {
			++it;
		}
	}

	if (mState != State::Idle && mCurrent.window == window) {
		failCapture("window cancelled");
	}
}

void CaptureManager::cancelAllRequests()
{
	while (!mQueue.empty()) {
		dropRequest(mQueue.front());
		mQueue.pop_front();
	}

	if (mState != State::Idle) {
		failCapture("all requests cancelled");
	}
}

void CaptureManager::processNext()
{
	if (mState != State::Idle) {
		return;
	}

	while (!mQueue.empty()) {
		Request request = std::move(mQueue.front());
		mQueue.pop_front();

		if (!request.window || !request.window->isValid() || !request.window->mWaylandHandle) {
			dropRequest(request);
			continue;
		}

		startCapture(std::move(request));
		return;
	}
}

void CaptureManager::startCapture(Request&& request)
{
	mCurrent = std::move(request);
	CAP_LOG(mCurrent.captureId, "START", "%s", mCurrent.logName.c_str());

	ext_foreign_toplevel_handle_v1* toplevel = findToplevel(mCurrent);
	if (!toplevel) {
		failCapture("matching toplevel not found");
		return;
	}

	mSource = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(mSourceManager, toplevel);
	if (!mSource) {
		failCapture("source creation failed");
		return;
	}

	mSession = ext_image_copy_capture_manager_v1_create_session(
		mCopyManager,
		mSource,
		EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS);
	if (!mSession) {
		failCapture("session creation failed");
		return;
	}

	ext_image_copy_capture_session_v1_add_listener(mSession, &SESSION_LISTENER, nullptr);

	mSessionWidth = 0;
	mSessionHeight = 0;
	mSessionFormat = 0;
	mSessionHasFormat = false;
	mState = State::WaitingSession;
	startTimeout();
	flushDisplay();
}

void CaptureManager::onSessionBufferSize(ext_image_copy_capture_session_v1* session, uint32_t width, uint32_t height)
{
	if (mState != State::WaitingSession || session != mSession) return;
	mSessionWidth = width;
	mSessionHeight = height;
}

void CaptureManager::onSessionShmFormat(ext_image_copy_capture_session_v1* session, uint32_t format)
{
	if (mState != State::WaitingSession || session != mSession) return;

	if (!mSessionHasFormat || format == WL_SHM_FORMAT_ARGB8888) {
		mSessionFormat = format;
		mSessionHasFormat = true;
	}
}

void CaptureManager::onSessionDone(ext_image_copy_capture_session_v1* session)
{
	if (mState != State::WaitingSession || session != mSession) return;

	if (mSessionWidth == 0 || mSessionHeight == 0) {
		failCapture("session reported zero size");
		return;
	}

	if (!mSessionHasFormat) {
		failCapture("session reported no shm format");
		return;
	}

	if (mSessionFormat != WL_SHM_FORMAT_ARGB8888 && mSessionFormat != WL_SHM_FORMAT_XRGB8888) {
		failCapture("unsupported shm format");
		return;
	}

	if (!createBuffer(mSessionWidth, mSessionHeight)) {
		failCapture("buffer creation failed");
		return;
	}

	mFrame = ext_image_copy_capture_session_v1_create_frame(mSession);
	if (!mFrame) {
		failCapture("frame creation failed");
		return;
	}

	ext_image_copy_capture_frame_v1_add_listener(mFrame, &FRAME_LISTENER, nullptr);
	ext_image_copy_capture_frame_v1_attach_buffer(mFrame, mBuffer);
	ext_image_copy_capture_frame_v1_capture(mFrame);

	mState = State::Capturing;
	flushDisplay();
}

void CaptureManager::onSessionStopped(ext_image_copy_capture_session_v1* session)
{
	if (session == mSession && mState != State::Idle) {
		failCapture("session stopped");
	}
}

void CaptureManager::onFrameReady(ext_image_copy_capture_frame_v1* frame)
{
	if (mState != State::Capturing || frame != mFrame) return;
	completeCapture(bufferToPixbuf());
}

void CaptureManager::onFrameFailed(ext_image_copy_capture_frame_v1* frame, uint32_t reason)
{
	if (mState == State::Idle || frame != mFrame) return;

	const char* reasons[] = {"unknown", "buffer constraints", "stopped"};
	const char* reasonText = reason < 3 ? reasons[reason] : "unknown";
	failCapture(reasonText);
}

void CaptureManager::completeCapture(GdkPixbuf* pixbuf)
{
	cancelTimeout();

	const uint64_t elapsed = nowMs() - mCurrent.requestTime;
	CAP_LOG(mCurrent.captureId, "DONE", "%s %lums", mCurrent.logName.c_str(), elapsed);

	if (mCurrent.callback && mCurrent.window && mCurrent.window->isValid()) {
		mCurrent.callback(pixbuf);
	} else if (pixbuf) {
		g_object_unref(pixbuf);
	}

	cleanupCurrentCapture();
	processNext();
}

void CaptureManager::failCapture(const char* reason)
{
	cancelTimeout();

	const uint64_t elapsed = nowMs() - mCurrent.requestTime;
	CAP_LOG(mCurrent.captureId, "FAIL", "%s: %s %lums",
	        mCurrent.logName.c_str(), reason, elapsed);

	if (mCurrent.callback && mCurrent.window && mCurrent.window->isValid()) {
		mCurrent.callback(nullptr);
	}

	cleanupCurrentCapture();
	processNext();
}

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
	mBufferFormat = 0;
	mSessionWidth = 0;
	mSessionHeight = 0;
	mSessionFormat = 0;
	mSessionHasFormat = false;
	mCurrent = Request{};
	mState = State::Idle;
}

void CaptureManager::cleanupWaylandGlobals()
{
	for (auto& pair : mToplevels) {
		ext_foreign_toplevel_handle_v1_destroy(pair.first);
	}
	mToplevels.clear();

	if (mToplevelList) {
		ext_foreign_toplevel_list_v1_destroy(mToplevelList);
		mToplevelList = nullptr;
	}
	if (mSourceManager) {
		ext_foreign_toplevel_image_capture_source_manager_v1_destroy(mSourceManager);
		mSourceManager = nullptr;
	}
	if (mCopyManager) {
		ext_image_copy_capture_manager_v1_destroy(mCopyManager);
		mCopyManager = nullptr;
	}
	if (mShm) {
		wl_shm_destroy(mShm);
		mShm = nullptr;
	}
}

void CaptureManager::flushDisplay()
{
	if (mDisplay) {
		wl_display_flush(mDisplay);
	}
}

bool CaptureManager::createBuffer(uint32_t width, uint32_t height)
{
	if (!mShm || width == 0 || height == 0) {
		return false;
	}

	mBufferWidth = width;
	mBufferHeight = height;
	mBufferStride = width * 4;
	mBufferSize = static_cast<size_t>(mBufferStride) * height;
	mBufferFormat = mSessionFormat;

	char name[] = "/tmp/docklike-cap-XXXXXX";
	mBufferFd = mkstemp(name);
	if (mBufferFd < 0) {
		DL_WARN("mkstemp failed: %s", strerror(errno));
		return false;
	}
	unlink(name);

	if (ftruncate(mBufferFd, mBufferSize) < 0) {
		DL_WARN("ftruncate failed: %s", strerror(errno));
		close(mBufferFd);
		mBufferFd = -1;
		return false;
	}

	mBufferData = mmap(nullptr, mBufferSize, PROT_READ | PROT_WRITE, MAP_SHARED, mBufferFd, 0);
	if (mBufferData == MAP_FAILED) {
		DL_WARN("mmap failed: %s", strerror(errno));
		close(mBufferFd);
		mBufferFd = -1;
		mBufferData = nullptr;
		return false;
	}

	wl_shm_pool* pool = wl_shm_create_pool(mShm, mBufferFd, mBufferSize);
	if (!pool) {
		return false;
	}

	mBuffer = wl_shm_pool_create_buffer(pool, 0, width, height, mBufferStride, mBufferFormat);
	wl_shm_pool_destroy(pool);
	return mBuffer != nullptr;
}

GdkPixbuf* CaptureManager::bufferToPixbuf()
{
	if (!mBufferData || mBufferWidth == 0 || mBufferHeight == 0) {
		return nullptr;
	}

	GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, mBufferWidth, mBufferHeight);
	if (!pixbuf) {
		return nullptr;
	}

	const uint8_t* src = static_cast<const uint8_t*>(mBufferData);
	uint8_t* dst = gdk_pixbuf_get_pixels(pixbuf);
	const int dstStride = gdk_pixbuf_get_rowstride(pixbuf);

	for (uint32_t y = 0; y < mBufferHeight; ++y) {
		const uint8_t* srcRow = src + y * mBufferStride;
		uint8_t* dstRow = dst + y * dstStride;
		for (uint32_t x = 0; x < mBufferWidth; ++x) {
			dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
			dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
			dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
			dstRow[x * 4 + 3] = mBufferFormat == WL_SHM_FORMAT_XRGB8888 ? 255 : srcRow[x * 4 + 3];
		}
	}

	if (mCurrent.targetWidth <= 0 || mCurrent.targetHeight <= 0) {
		return pixbuf;
	}

	const double scale = std::min(
		static_cast<double>(mCurrent.targetWidth) / mBufferWidth,
		static_cast<double>(mCurrent.targetHeight) / mBufferHeight);
	const int scaledWidth = std::max(1, static_cast<int>(mBufferWidth * scale));
	const int scaledHeight = std::max(1, static_cast<int>(mBufferHeight * scale));

	GdkPixbuf* scaled = gdk_pixbuf_scale_simple(pixbuf, scaledWidth, scaledHeight, GDK_INTERP_BILINEAR);
	g_object_unref(pixbuf);
	return scaled;
}

ext_foreign_toplevel_handle_v1* CaptureManager::findToplevel(const Request& request)
{
	std::string searchId = Help::String::toLowercase(request.appId);
	std::vector<ext_foreign_toplevel_handle_v1*> matches;

	for (auto& pair : mToplevels) {
		if (Help::String::toLowercase(pair.second.appId) == searchId) {
			matches.push_back(pair.first);
		}
	}

	if (matches.empty()) {
		return nullptr;
	}

	std::sort(matches.begin(), matches.end(), [this](auto* lhs, auto* rhs) {
		return mToplevels[lhs].creationOrder < mToplevels[rhs].creationOrder;
	});

	if (request.windowIndex >= 0 && request.windowIndex < static_cast<int>(matches.size())) {
		return matches[request.windowIndex];
	}

	return matches.front();
}

int CaptureManager::windowIndex(GroupWindow* window) const
{
	if (!window || !window->mGroup) {
		return 0;
	}

	int index = 0;
	bool found = false;
	window->mGroup->mWindows.forEach([window, &index, &found](GroupWindow* candidate) {
		if (found) return;
		if (candidate == window) {
			found = true;
			return;
		}
		++index;
	});
	return index;
}

void CaptureManager::startTimeout()
{
	cancelTimeout();
	mTimeoutSource = g_timeout_add(CAPTURE_TIMEOUT_MS, onTimeout, this);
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
	if (self->mState != State::Idle) {
		self->failCapture("timeout");
	}
	return G_SOURCE_REMOVE;
}

void CaptureManager::onToplevelAdded(ext_foreign_toplevel_handle_v1* handle)
{
	if (!handle) return;

	mToplevels[handle] = ToplevelInfo{
		.handle = handle,
		.creationOrder = mNextToplevelOrder++,
	};
	ext_foreign_toplevel_handle_v1_add_listener(handle, &TOPLEVEL_HANDLE_LISTENER, nullptr);
}

void CaptureManager::onToplevelClosed(ext_foreign_toplevel_handle_v1* handle)
{
	if (!handle) return;

	mToplevels.erase(handle);
	ext_foreign_toplevel_handle_v1_destroy(handle);

	if (mState != State::Idle && findToplevel(mCurrent) == nullptr) {
		failCapture("toplevel closed");
	}
}

void CaptureManager::onToplevelTitle(ext_foreign_toplevel_handle_v1* handle, const char* title)
{
	auto it = mToplevels.find(handle);
	if (it != mToplevels.end()) {
		it->second.title = title ? title : "";
	}
}

void CaptureManager::onToplevelAppId(ext_foreign_toplevel_handle_v1* handle, const char* appId)
{
	auto it = mToplevels.find(handle);
	if (it != mToplevels.end()) {
		it->second.appId = appId ? appId : "";
	}
}

void CaptureManager::onToplevelIdentifier(ext_foreign_toplevel_handle_v1* handle, const char* identifier)
{
	auto it = mToplevels.find(handle);
	if (it != mToplevels.end()) {
		it->second.identifier = identifier ? identifier : "";
	}
}

void CaptureManager::onToplevelListFinished()
{
	DL_CAPTURE("toplevel list finished");
	cancelAllRequests();
}
