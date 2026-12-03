#pragma once

#include <Windows.h>
#include <cstdint>

struct SDL_Renderer;

namespace cg::platform {

// 窗口外框包含标题；输入、呈现和截图使用同一客户区内游戏矩形。
void AdjustSessionWindowRect(RECT& rectangle, UINT dpi) noexcept;
RECT SessionGameRect(HWND window) noexcept;
// 游戏区按窗口 DPI 等比放大，放不进屏幕工作区时取能放下的最大比例，最小为原尺寸。
// Update 计算并记下目标尺寸；窗口尺寸限制与尺寸纠正只读取记下的值，不各自重算。
SIZE UpdateSessionGameSize(HMONITOR monitor, UINT dpi) noexcept;
SIZE SessionGameSize() noexcept;
// 只在标题缓存失效时调用；目标纹理由呈现器持有，坐标为外框像素。
std::uint64_t SessionCaptionRevision() noexcept;
struct SessionCaptionAssets; // 呈现器独占的可见标签和图标纹理；仅在平台实现中展开。
bool DrawSessionCaption(HWND window, SDL_Renderer* renderer, SessionCaptionAssets*& assets);
void ReleaseSessionCaptionAssets(SessionCaptionAssets* assets) noexcept;
bool HandleSessionWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result);

// 窗口回调只排队；主循环消息泵后、遍历会话前处理，最后一项关闭返回false。
bool ProcessSessionWindowCommands();
void RefreshSessionWindow();
void ShutdownSessionWindow() noexcept;

} // namespace cg::platform
