/*
 * WayfireAlphaClient - best-effort Wayfire alpha IPC integration
 */

#ifndef WAYFIRE_ALPHA_CLIENT_HPP
#define WAYFIRE_ALPHA_CLIENT_HPP

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class GroupWindow;

class WayfireAlphaClient
{
  public:
	static WayfireAlphaClient& instance();

	void beginSession();
	void endSession();
	void highlight(GroupWindow* window);
	void clear(GroupWindow* window);
	void restoreAll();
	void restoreTaggedViews();

  private:
	struct ViewInfo
	{
		uint32_t id = 0;
		std::string title;
		std::string appId;
		std::string role;
		std::string type;
		bool mapped = false;
		bool minimized = false;
	};

		static constexpr double DIM_ALPHA = 0.25;
		static constexpr uint32_t DIM_DURATION_MS = 90;
		static constexpr uint32_t RESTORE_DURATION_MS = 0;
		static constexpr uint32_t FAILSAFE_RESTORE_MS = 10000;

	WayfireAlphaClient() = default;
	~WayfireAlphaClient();

	bool ensureConnected();
	void closeSocket();
	bool call(const char* method, const std::string& data, std::string& response);
	std::vector<ViewInfo> listViews();
	std::optional<double> getViewAlpha(uint32_t viewId);
	bool setViewAlpha(uint32_t viewId, double alpha, uint32_t durationMs);
	bool resetView(uint32_t viewId, uint32_t durationMs);
	std::optional<bool> getViewPropertyBool(uint32_t viewId, const char* property);
	std::optional<double> getViewPropertyDouble(uint32_t viewId, const char* property);
	bool setViewPropertyBool(uint32_t viewId, const char* property, bool value);
	bool setViewPropertyDouble(uint32_t viewId, const char* property, double value);
		void restoreView(uint32_t viewId, double originalAlpha);
		std::optional<uint32_t> findTargetView(GroupWindow* window, const std::vector<ViewInfo>& views);
		void scheduleFailsafe();
		void stopFailsafe();

	static bool isDimmable(const ViewInfo& view);
	static std::string normalized(std::string value);

	GroupWindow* mHoveredWindow = nullptr;
	std::map<uint32_t, double> mOriginalAlpha;
	int mSocketFd = -1;
	std::string mSocketPath;
	unsigned int mFailsafeTimeoutId = 0;
	bool mSessionActive = false;
};

#endif
