/*
 * WaylandWindowModel - compositor-backed window identity model
 */

#ifndef WAYLAND_WINDOW_MODEL_HPP
#define WAYLAND_WINDOW_MODEL_HPP

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace WaylandWindowModel
{
	using ManagementHandle = void*;
	using CaptureHandle = void*;
	using OutputHandle = void*;

		static inline std::string normalized(std::string value)
		{
			std::transform(value.begin(), value.end(), value.begin(),
			               [](unsigned char c) { return std::tolower(c); });
			return value;
		}

		static inline std::string trimmed(const std::string& value)
		{
			size_t start = 0;
			while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])))
				++start;

			size_t end = value.size();
			while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])))
				--end;

			return value.substr(start, end - start);
		}

		static inline std::string firstUsefulToken(const std::string& value)
		{
			std::string firstToken;
			size_t cursor = 0;
			while (cursor < value.size()) {
				while (cursor < value.size() && std::isspace(static_cast<unsigned char>(value[cursor])))
					++cursor;

				size_t start = cursor;
				while (cursor < value.size() && !std::isspace(static_cast<unsigned char>(value[cursor])))
					++cursor;

				if (start == cursor)
					continue;

				std::string token = value.substr(start, cursor - start);
				if (firstToken.empty())
					firstToken = token;

				if (normalized(token) != "unknown")
					return token;
			}

			return firstToken;
		}

		struct ParsedAppId
		{
			std::string rawAppId;
			std::string canonicalAppId;
			std::optional<uint32_t> wayfireViewId;
		};

		static inline ParsedAppId parseAppIdIdentity(const char* appId)
		{
			ParsedAppId parsed;
			parsed.rawAppId = appId ? appId : "";
			parsed.canonicalAppId = parsed.rawAppId;

			const std::string marker = "wf-ipc-";
			size_t pos = parsed.rawAppId.find(marker);
			if (pos == std::string::npos)
				return parsed;

			size_t digitStart = pos + marker.size();
			size_t digitEnd = digitStart;
			while (digitEnd < parsed.rawAppId.size() &&
			       std::isdigit(static_cast<unsigned char>(parsed.rawAppId[digitEnd])))
				++digitEnd;

			if (digitEnd > digitStart) {
				uint64_t value = 0;
				for (size_t i = digitStart; i < digitEnd; ++i) {
					value = (value * 10) + static_cast<uint64_t>(parsed.rawAppId[i] - '0');
					if (value > std::numeric_limits<uint32_t>::max()) {
						value = 0;
						break;
					}
				}

				if (value > 0)
					parsed.wayfireViewId = static_cast<uint32_t>(value);
			}

			std::string appPrefix = trimmed(parsed.rawAppId.substr(0, pos));
			parsed.canonicalAppId = firstUsefulToken(appPrefix);
			return parsed;
		}

		struct WindowRecord
		{
			ManagementHandle handle = nullptr;
			ManagementHandle parent = nullptr;
			std::string title;
			std::string rawAppId;
			std::string appId;
			std::optional<uint32_t> wayfireViewId;
			uint32_t state = 0;
			uint32_t id = 0;
			uint32_t creationOrder = 0;
		uint32_t lastActivatedOrder = 0;
		bool initialDone = false;
		bool everHadOutput = false;
		std::set<OutputHandle> outputs;
	};

	struct CaptureRecord
		{
			CaptureHandle handle = nullptr;
			std::string title;
			std::string rawAppId;
			std::string appId;
			std::optional<uint32_t> wayfireViewId;
			std::string identifier;
			uint32_t creationOrder = 0;
		};

	struct CaptureMatch
	{
		CaptureHandle handle = nullptr;
		std::string reason;
	};

	class ToplevelModel
	{
	  public:
		WindowRecord& ensureWindow(ManagementHandle handle)
		{
			auto it = mWindows.find(handle);
			if (it != mWindows.end())
				return it->second;

			WindowRecord record;
			record.handle = handle;
			record.id = ++mNextWindowId;
			record.creationOrder = mNextCreationOrder++;
			auto inserted = mWindows.emplace(handle, record);
			return inserted.first->second;
		}

		WindowRecord* window(ManagementHandle handle)
		{
			auto it = mWindows.find(handle);
			return it == mWindows.end() ? nullptr : &it->second;
		}

		const WindowRecord* window(ManagementHandle handle) const
		{
			auto it = mWindows.find(handle);
			return it == mWindows.end() ? nullptr : &it->second;
		}

		void eraseWindow(ManagementHandle handle)
		{
			mWindows.erase(handle);
			if (mActiveHandle == handle)
				mActiveHandle = nullptr;

			for (auto& pair : mWindows) {
				if (pair.second.parent == handle)
					pair.second.parent = nullptr;
			}
		}

		void clearWindows()
		{
			mWindows.clear();
			mActiveHandle = nullptr;
		}

		void setTitle(ManagementHandle handle, const char* title)
		{
			ensureWindow(handle).title = title ? title : "";
		}

			void setAppId(ManagementHandle handle, const char* appId)
			{
				ParsedAppId identity = parseAppIdIdentity(appId);
				WindowRecord& record = ensureWindow(handle);
				record.rawAppId = identity.rawAppId;
				record.appId = identity.canonicalAppId;
				record.wayfireViewId = identity.wayfireViewId;
			}

		uint32_t setState(ManagementHandle handle, uint32_t state, uint32_t activeMask)
		{
			WindowRecord& record = ensureWindow(handle);
			const uint32_t oldState = record.state;
			record.state = state;

			if (state & activeMask) {
				record.lastActivatedOrder = ++mNextActivatedOrder;
				mActiveHandle = handle;
			} else if (mActiveHandle == handle) {
				mActiveHandle = nullptr;
			}

			return oldState;
		}

		void markInitialDone(ManagementHandle handle)
		{
			ensureWindow(handle).initialDone = true;
		}

		void setParent(ManagementHandle handle, ManagementHandle parent)
		{
			ensureWindow(handle).parent = parent;
		}

		void outputEnter(ManagementHandle handle, OutputHandle output)
		{
			WindowRecord& record = ensureWindow(handle);
			record.everHadOutput = true;
			record.outputs.insert(output);
		}

		void outputLeave(ManagementHandle handle, OutputHandle output)
		{
			WindowRecord& record = ensureWindow(handle);
			record.everHadOutput = true;
			record.outputs.erase(output);
		}

		bool isOnAnyOutput(ManagementHandle handle) const
		{
			const WindowRecord* record = window(handle);
			if (!record)
				return true;

			return !record->everHadOutput || !record->outputs.empty();
		}

		ManagementHandle activeHandle() const
		{
			return mActiveHandle;
		}

		void recordInteraction(ManagementHandle handle)
		{
			WindowRecord* record = window(handle);
			if (!record)
				return;

			record->lastActivatedOrder = ++mNextActivatedOrder;
		}

		CaptureRecord& ensureCapture(CaptureHandle handle)
		{
			auto it = mCaptures.find(handle);
			if (it != mCaptures.end())
				return it->second;

			CaptureRecord record;
			record.handle = handle;
			record.creationOrder = mNextCaptureOrder++;
			auto inserted = mCaptures.emplace(handle, record);
			return inserted.first->second;
		}

		void eraseCapture(CaptureHandle handle)
		{
			mCaptures.erase(handle);
		}

		void clearCaptures()
		{
			mCaptures.clear();
		}

		void setCaptureTitle(CaptureHandle handle, const char* title)
		{
			ensureCapture(handle).title = title ? title : "";
		}

			void setCaptureAppId(CaptureHandle handle, const char* appId)
			{
				ParsedAppId identity = parseAppIdIdentity(appId);
				CaptureRecord& record = ensureCapture(handle);
				record.rawAppId = identity.rawAppId;
				record.appId = identity.canonicalAppId;
				record.wayfireViewId = identity.wayfireViewId;
			}

		void setCaptureIdentifier(CaptureHandle handle, const char* identifier)
		{
			ensureCapture(handle).identifier = identifier ? identifier : "";
		}

		CaptureMatch matchCapture(ManagementHandle handle) const
		{
			CaptureMatch match;
			const WindowRecord* windowRecord = window(handle);
				if (!windowRecord) {
					match.reason = "window record missing";
					return match;
				}

				if (windowRecord->wayfireViewId.has_value()) {
					uint32_t viewId = windowRecord->wayfireViewId.value();
					std::vector<const CaptureRecord*> idMatches = captureMatches(
						[viewId](const CaptureRecord& capture) {
							return capture.wayfireViewId.has_value()
								&& capture.wayfireViewId.value() == viewId;
						});

					if (idMatches.size() == 1) {
						match.handle = idMatches.front()->handle;
						match.reason = "Wayfire view-id match";
						return match;
					}

					if (idMatches.size() > 1) {
						match.reason = "ambiguous Wayfire view-id capture match";
						return match;
					}
				}

				std::vector<const CaptureRecord*> appMatches = captureMatches(
				[windowRecord](const CaptureRecord& capture) {
					return !windowRecord->appId.empty()
						&& normalized(capture.appId) == normalized(windowRecord->appId);
				});

			if (!windowRecord->title.empty()) {
				std::vector<const CaptureRecord*> titleMatches = captureMatches(
					[windowRecord](const CaptureRecord& capture) {
						return !capture.title.empty()
							&& normalized(capture.title) == normalized(windowRecord->title)
							&& (windowRecord->appId.empty()
								|| normalized(capture.appId) == normalized(windowRecord->appId));
					});

				if (titleMatches.size() == 1) {
					match.handle = titleMatches.front()->handle;
					match.reason = "app/title match";
					return match;
				}

				if (titleMatches.size() > 1) {
					size_t ordinal = windowOrdinal(handle, windowRecord->appId, windowRecord->title);
					sortCaptures(titleMatches);
					if (ordinal < titleMatches.size()) {
						match.handle = titleMatches[ordinal]->handle;
						match.reason = "app/title ordinal match";
						return match;
					}

					match.reason = "ambiguous app/title capture match";
					return match;
				}
			}

			if (appMatches.empty()) {
				match.reason = "no app-id capture match";
				return match;
			}

			if (appMatches.size() == 1) {
				match.handle = appMatches.front()->handle;
				match.reason = "app-id match";
				return match;
			}

			size_t ordinal = windowOrdinal(handle, windowRecord->appId, "");
			sortCaptures(appMatches);
			if (ordinal < appMatches.size()) {
				match.handle = appMatches[ordinal]->handle;
				match.reason = "app-id ordinal match";
				return match;
			}

			match.reason = "ambiguous app-id capture match";
			return match;
		}

		size_t ordinalFor(ManagementHandle handle, bool matchTitle) const
		{
			const WindowRecord* record = window(handle);
			if (!record)
				return 0;

			return windowOrdinal(handle, record->appId, matchTitle ? record->title : "");
		}

	  private:
		template <typename Predicate>
		std::vector<const CaptureRecord*> captureMatches(Predicate predicate) const
		{
			std::vector<const CaptureRecord*> matches;
			for (const auto& pair : mCaptures) {
				if (predicate(pair.second))
					matches.push_back(&pair.second);
			}
			return matches;
		}

		size_t windowOrdinal(ManagementHandle handle, const std::string& appId, const std::string& title) const
		{
			std::vector<const WindowRecord*> matches;
			for (const auto& pair : mWindows) {
				const WindowRecord& record = pair.second;
				if (!appId.empty() && normalized(record.appId) != normalized(appId))
					continue;
				if (!title.empty() && normalized(record.title) != normalized(title))
					continue;
				matches.push_back(&record);
			}

			std::sort(matches.begin(), matches.end(), [](const WindowRecord* lhs, const WindowRecord* rhs) {
				return lhs->creationOrder < rhs->creationOrder;
			});

			for (size_t i = 0; i < matches.size(); ++i) {
				if (matches[i]->handle == handle)
					return i;
			}

			return 0;
		}

		static void sortCaptures(std::vector<const CaptureRecord*>& captures)
		{
			std::sort(captures.begin(), captures.end(), [](const CaptureRecord* lhs, const CaptureRecord* rhs) {
				return lhs->creationOrder < rhs->creationOrder;
			});
		}

		std::map<ManagementHandle, WindowRecord> mWindows;
		std::map<CaptureHandle, CaptureRecord> mCaptures;
		ManagementHandle mActiveHandle = nullptr;
		uint32_t mNextWindowId = 0;
		uint32_t mNextCreationOrder = 0;
		uint32_t mNextActivatedOrder = 0;
		uint32_t mNextCaptureOrder = 0;
	};
}

#endif // WAYLAND_WINDOW_MODEL_HPP
