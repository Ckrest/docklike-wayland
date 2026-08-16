/*
 * WayfireAlphaClient - best-effort Wayfire alpha IPC integration
 */

#include "WayfireAlphaClient.hpp"

#include "GroupWindow.hpp"
#include "Helpers.hpp"
#include "WaylandWnck.hpp"

#include <json-glib/json-glib.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace
{
	constexpr const char* DOCKLIKE_ALPHA_ACTIVE_PROPERTY = "docklike-alpha-active";
	constexpr const char* DOCKLIKE_ALPHA_ORIGINAL_PROPERTY = "docklike-alpha-original";

	bool writeExact(int fd, const void* data, size_t len)
	{
		const char* cursor = static_cast<const char*>(data);
		while (len > 0) {
			ssize_t written = send(fd, cursor, len, MSG_NOSIGNAL);
			if (written < 0 && errno == EINTR)
				continue;
			if (written <= 0)
				return false;

			cursor += written;
			len -= static_cast<size_t>(written);
		}

		return true;
	}

	bool readExact(int fd, void* data, size_t len)
	{
		char* cursor = static_cast<char*>(data);
		while (len > 0) {
			ssize_t bytes = read(fd, cursor, len);
			if (bytes < 0 && errno == EINTR)
				continue;
			if (bytes <= 0)
				return false;

			cursor += bytes;
			len -= static_cast<size_t>(bytes);
		}

		return true;
	}

	JsonObject* nodeObject(JsonNode* node)
	{
		if (!node || !JSON_NODE_HOLDS_OBJECT(node))
			return nullptr;

		return json_node_get_object(node);
	}

	JsonArray* nodeArray(JsonNode* node)
	{
		if (!node || !JSON_NODE_HOLDS_ARRAY(node))
			return nullptr;

		return json_node_get_array(node);
	}

	std::string stringMember(JsonObject* object, const char* key)
	{
		if (!object || !json_object_has_member(object, key))
			return "";

		JsonNode* node = json_object_get_member(object, key);
		if (!node || !JSON_NODE_HOLDS_VALUE(node))
			return "";

		GType valueType = json_node_get_value_type(node);
		if (valueType != G_TYPE_STRING)
			return "";

		const char* value = json_node_get_string(node);
		return value ? value : "";
	}

	bool boolMember(JsonObject* object, const char* key)
	{
		if (!object || !json_object_has_member(object, key))
			return false;

		JsonNode* node = json_object_get_member(object, key);
		if (!node || !JSON_NODE_HOLDS_VALUE(node))
			return false;

		GType valueType = json_node_get_value_type(node);
		if (valueType != G_TYPE_BOOLEAN)
			return false;

		return json_node_get_boolean(node);
	}

	uint32_t uintMember(JsonObject* object, const char* key)
	{
		if (!object || !json_object_has_member(object, key))
			return 0;

		JsonNode* node = json_object_get_member(object, key);
		if (!node || !JSON_NODE_HOLDS_VALUE(node))
			return 0;

		return static_cast<uint32_t>(json_node_get_int(node));
	}

	std::optional<double> doubleMember(JsonObject* object, const char* key)
	{
		if (!object || !json_object_has_member(object, key))
			return std::nullopt;

		JsonNode* node = json_object_get_member(object, key);
		if (!node || !JSON_NODE_HOLDS_VALUE(node))
			return std::nullopt;

		return json_node_get_double(node);
	}

	std::optional<bool> boolOptionalMember(JsonObject* object, const char* key)
	{
		if (!object || !json_object_has_member(object, key))
			return std::nullopt;

		JsonNode* node = json_object_get_member(object, key);
		if (!node || !JSON_NODE_HOLDS_VALUE(node))
			return std::nullopt;

		GType valueType = json_node_get_value_type(node);
		if (valueType != G_TYPE_BOOLEAN)
			return std::nullopt;

		return json_node_get_boolean(node);
	}
}

WayfireAlphaClient& WayfireAlphaClient::instance()
{
	static WayfireAlphaClient client;
	return client;
}

WayfireAlphaClient::~WayfireAlphaClient()
{
	restoreAll();
	closeSocket();
}

void WayfireAlphaClient::beginSession()
{
	if (mSessionActive)
		return;

	mSessionActive = true;
}

void WayfireAlphaClient::endSession()
{
	restoreAll();
	mSessionActive = false;
}

void WayfireAlphaClient::highlight(GroupWindow* window)
{
	if (!window || !window->isValid()) {
		endSession();
		return;
	}

	if (!mSessionActive)
		beginSession();

	if (mHoveredWindow == window) {
		if (!mOriginalAlpha.empty())
			scheduleFailsafe();
		return;
	}

	std::vector<ViewInfo> views = listViews();
	if (views.empty()) {
		endSession();
		return;
	}

	std::optional<uint32_t> targetId = findTargetView(window, views);
	if (!targetId.has_value()) {
		endSession();
		return;
	}

	mHoveredWindow = window;

	std::set<uint32_t> dimTargets;
	for (const ViewInfo& view : views) {
		if (view.id == targetId.value() || !isDimmable(view))
			continue;
		dimTargets.insert(view.id);
	}

	for (auto it = mOriginalAlpha.begin(); it != mOriginalAlpha.end();) {
		if (dimTargets.count(it->first) == 0) {
			restoreView(it->first, it->second);
			it = mOriginalAlpha.erase(it);
		} else {
			++it;
		}
	}

	for (const ViewInfo& view : views) {
		if (dimTargets.count(view.id) == 0)
			continue;

		if (mOriginalAlpha.count(view.id) != 0) {
			continue;
		}

		std::optional<double> currentAlpha = getViewAlpha(view.id);
		if (!currentAlpha.has_value() || currentAlpha.value() <= DIM_ALPHA)
			continue;

		if (!setViewPropertyDouble(view.id, DOCKLIKE_ALPHA_ORIGINAL_PROPERTY, currentAlpha.value()) ||
		    !setViewPropertyBool(view.id, DOCKLIKE_ALPHA_ACTIVE_PROPERTY, true))
			continue;

		mOriginalAlpha[view.id] = currentAlpha.value();
		setViewAlpha(view.id, DIM_ALPHA, DIM_DURATION_MS);
	}

	if (mOriginalAlpha.empty())
		stopFailsafe();
	else
		scheduleFailsafe();
}

void WayfireAlphaClient::clear(GroupWindow* window)
{
	if (mHoveredWindow == window)
		mHoveredWindow = nullptr;
}

void WayfireAlphaClient::restoreAll()
{
	stopFailsafe();
	for (const auto& pair : mOriginalAlpha) {
		restoreView(pair.first, pair.second);
	}

	mOriginalAlpha.clear();
	mHoveredWindow = nullptr;
}

void WayfireAlphaClient::restoreTaggedViews()
{
	std::vector<ViewInfo> views = listViews();
	for (const ViewInfo& view : views) {
		std::optional<bool> active = getViewPropertyBool(view.id, DOCKLIKE_ALPHA_ACTIVE_PROPERTY);
		if (!active.value_or(false))
			continue;

		std::optional<double> originalAlpha =
			getViewPropertyDouble(view.id, DOCKLIKE_ALPHA_ORIGINAL_PROPERTY);
		if (originalAlpha.has_value())
			restoreView(view.id, originalAlpha.value());
		else
			resetView(view.id, RESTORE_DURATION_MS);

		setViewPropertyBool(view.id, DOCKLIKE_ALPHA_ACTIVE_PROPERTY, false);
	}
}

void WayfireAlphaClient::closeSocket()
{
	if (mSocketFd >= 0) {
		close(mSocketFd);
		mSocketFd = -1;
	}

	mSocketPath.clear();
}

bool WayfireAlphaClient::ensureConnected()
{
	const char* socketPath = g_getenv("WAYFIRE_SOCKET");
	if (!socketPath || !*socketPath)
		return false;

	if (mSocketFd >= 0) {
		if (mSocketPath == socketPath)
			return true;

		closeSocket();
	}

	int socketFd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (socketFd < 0)
		return false;

	timeval timeout;
	timeout.tv_sec = 0;
	timeout.tv_usec = 120000;
	setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	setsockopt(socketFd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

	sockaddr_un address;
	memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	if (strlen(socketPath) >= sizeof(address.sun_path)) {
		close(socketFd);
		return false;
	}
	strncpy(address.sun_path, socketPath, sizeof(address.sun_path) - 1);

	if (connect(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
		close(socketFd);
		return false;
	}

	mSocketFd = socketFd;
	mSocketPath = socketPath;
	return true;
}

bool WayfireAlphaClient::call(const char* method, const std::string& data, std::string& response)
{
	std::string request = "{\"method\":\"";
	request += method;
	request += "\",\"data\":";
	request += data;
	request += "}";

	if (request.size() > UINT32_MAX)
		return false;

	uint32_t requestLen = static_cast<uint32_t>(request.size());
	for (int attempt = 0; attempt < 2; ++attempt) {
		if (!ensureConnected())
			return false;

		if (!writeExact(mSocketFd, &requestLen, sizeof(requestLen)) ||
		    !writeExact(mSocketFd, request.data(), request.size())) {
			closeSocket();
			continue;
		}

		uint32_t responseLen = 0;
		if (!readExact(mSocketFd, &responseLen, sizeof(responseLen)) || responseLen == 0 ||
		    responseLen > (1u << 20)) {
			closeSocket();
			return false;
		}

		response.assign(responseLen, '\0');
		if (!readExact(mSocketFd, response.data(), response.size())) {
			closeSocket();
			return false;
		}

		return true;
	}

	return false;
}

std::vector<WayfireAlphaClient::ViewInfo> WayfireAlphaClient::listViews()
{
	std::vector<ViewInfo> views;
	std::string response;
	if (!call("window-rules/list-views", "{}", response))
		return views;

	JsonParser* parser = json_parser_new();
	GError* error = nullptr;
	if (!json_parser_load_from_data(parser, response.c_str(), response.size(), &error)) {
		g_clear_error(&error);
		g_object_unref(parser);
		return views;
	}

	JsonArray* array = nodeArray(json_parser_get_root(parser));
	if (!array) {
		g_object_unref(parser);
		return views;
	}

	const guint count = json_array_get_length(array);
	views.reserve(count);
	for (guint i = 0; i < count; ++i) {
		JsonObject* object = nodeObject(json_array_get_element(array, i));
		if (!object)
			continue;

		ViewInfo view;
		view.id = uintMember(object, "id");
		view.title = stringMember(object, "title");
		view.appId = stringMember(object, "app-id");
		view.role = stringMember(object, "role");
		view.type = stringMember(object, "type");
		view.mapped = boolMember(object, "mapped");
		view.minimized = boolMember(object, "minimized");
		views.push_back(view);
	}

	g_object_unref(parser);
	return views;
}

std::optional<double> WayfireAlphaClient::getViewAlpha(uint32_t viewId)
{
	std::string response;
	if (!call("wf/alpha/status", "{\"view-id\":" + std::to_string(viewId) + "}", response))
		return std::nullopt;

	JsonParser* parser = json_parser_new();
	GError* error = nullptr;
	if (!json_parser_load_from_data(parser, response.c_str(), response.size(), &error)) {
		g_clear_error(&error);
		g_object_unref(parser);
		return std::nullopt;
	}

	JsonObject* root = nodeObject(json_parser_get_root(parser));
	JsonObject* view = root && json_object_has_member(root, "view") ?
		nodeObject(json_object_get_member(root, "view")) : nullptr;
	std::optional<double> alpha = doubleMember(view, "alpha");
	g_object_unref(parser);
	return alpha;
}

bool WayfireAlphaClient::setViewAlpha(uint32_t viewId, double alpha, uint32_t durationMs)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"alpha\":" + std::to_string(alpha) +
		",\"duration\":" + std::to_string(durationMs) + "}";
	return call("wf/alpha/set-view-alpha", data, response);
}

bool WayfireAlphaClient::resetView(uint32_t viewId, uint32_t durationMs)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"duration\":" + std::to_string(durationMs) + "}";
	return call("wf/alpha/reset-view", data, response);
}

std::optional<bool> WayfireAlphaClient::getViewPropertyBool(uint32_t viewId, const char* property)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"property\":\"" + property + "\"}";
	if (!call("window-rules/get-view-property", data, response))
		return std::nullopt;

	JsonParser* parser = json_parser_new();
	GError* error = nullptr;
	if (!json_parser_load_from_data(parser, response.c_str(), response.size(), &error)) {
		g_clear_error(&error);
		g_object_unref(parser);
		return std::nullopt;
	}

	std::optional<bool> value = boolOptionalMember(nodeObject(json_parser_get_root(parser)), "value");
	g_object_unref(parser);
	return value;
}

std::optional<double> WayfireAlphaClient::getViewPropertyDouble(uint32_t viewId, const char* property)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"property\":\"" + property + "\"}";
	if (!call("window-rules/get-view-property", data, response))
		return std::nullopt;

	JsonParser* parser = json_parser_new();
	GError* error = nullptr;
	if (!json_parser_load_from_data(parser, response.c_str(), response.size(), &error)) {
		g_clear_error(&error);
		g_object_unref(parser);
		return std::nullopt;
	}

	std::optional<double> value = doubleMember(nodeObject(json_parser_get_root(parser)), "value");
	g_object_unref(parser);
	return value;
}

bool WayfireAlphaClient::setViewPropertyBool(uint32_t viewId, const char* property, bool value)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"property\":\"" + property + "\",\"value\":" +
		(value ? "true" : "false") + "}";
	return call("window-rules/set-view-property", data, response);
}

bool WayfireAlphaClient::setViewPropertyDouble(uint32_t viewId, const char* property, double value)
{
	std::string response;
	std::string data = "{\"view-id\":" + std::to_string(viewId) +
		",\"property\":\"" + property + "\",\"value\":" +
		std::to_string(value) + "}";
	return call("window-rules/set-view-property", data, response);
}

void WayfireAlphaClient::restoreView(uint32_t viewId, double originalAlpha)
{
	bool restored = false;
	if (originalAlpha >= 0.999)
		restored = resetView(viewId, RESTORE_DURATION_MS);
	else
		restored = setViewAlpha(viewId, originalAlpha, RESTORE_DURATION_MS);

	if (restored)
		setViewPropertyBool(viewId, DOCKLIKE_ALPHA_ACTIVE_PROPERTY, false);
}

std::optional<uint32_t> WayfireAlphaClient::findTargetView(
	GroupWindow* window, const std::vector<ViewInfo>& views)
{
	std::optional<uint32_t> wayfireViewId = WaylandWnck::getWayfireViewId(window);
	if (wayfireViewId.has_value()) {
		for (const ViewInfo& view : views) {
			if (view.id == wayfireViewId.value() && isDimmable(view))
				return wayfireViewId;
		}
	}

	std::string appId = WaylandWnck::getAppId(window);
	std::string title = WaylandWnck::getName(window);
	std::string normalizedAppId = normalized(appId);
	std::string normalizedTitle = normalized(title);

	std::vector<const ViewInfo*> titleMatches;
	for (const ViewInfo& view : views) {
		if (!isDimmable(view))
			continue;
		if (!normalizedTitle.empty() && normalized(view.title) == normalizedTitle &&
		    (normalizedAppId.empty() || normalized(view.appId) == normalizedAppId))
			titleMatches.push_back(&view);
	}

	if (titleMatches.size() == 1)
		return titleMatches.front()->id;

	if (titleMatches.size() > 1) {
		size_t ordinal = WaylandWnck::getWindowOrdinal(window, true);
		if (ordinal < titleMatches.size())
			return titleMatches[ordinal]->id;
		return std::nullopt;
	}

	std::vector<const ViewInfo*> appMatches;
	for (const ViewInfo& view : views) {
		if (!isDimmable(view))
			continue;
		if (!normalizedAppId.empty() && normalized(view.appId) == normalizedAppId)
			appMatches.push_back(&view);
	}

	if (appMatches.size() == 1)
		return appMatches.front()->id;

	if (appMatches.size() > 1) {
		size_t ordinal = WaylandWnck::getWindowOrdinal(window, false);
		if (ordinal < appMatches.size())
			return appMatches[ordinal]->id;
	}

	return std::nullopt;
}

void WayfireAlphaClient::scheduleFailsafe()
{
	stopFailsafe();
	mFailsafeTimeoutId = g_timeout_add(FAILSAFE_RESTORE_MS, +[](gpointer data) -> gboolean {
		static_cast<WayfireAlphaClient*>(data)->restoreAll();
		return G_SOURCE_REMOVE;
	}, this);
}

void WayfireAlphaClient::stopFailsafe()
{
	if (mFailsafeTimeoutId) {
		g_source_remove(mFailsafeTimeoutId);
		mFailsafeTimeoutId = 0;
	}
}

bool WayfireAlphaClient::isDimmable(const ViewInfo& view)
{
	return view.id != 0 && view.mapped && !view.minimized &&
		(view.role == "toplevel" || view.type == "toplevel");
}

std::string WayfireAlphaClient::normalized(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(),
		[](unsigned char c) { return std::tolower(c); });
	return value;
}
