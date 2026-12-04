#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/platform/Startup.hpp"
#include "cg/session/ClientSession.hpp"
#include "../ui/WindowRuntimeInternal.hpp"

#include <cstdint>

// Windows always open at their default position (personal-tweaks branch only).
//
// The original client reopens a window where it was last closed, and adds a random +-15 px
// offset for the skill, craft, gather, inventory and battle item windows. Here every window
// opened by the player starts at the same place Ctrl+F12 moves it to.
namespace cg::tweaks {

void ResetWindowOpenPosition(session::ClientSession& session, const std::int32_t id)
{
    using namespace ui::detail;
    if (id < 0 || static_cast<std::size_t>(id) >= kWindowCount) {
        return;
    }
    auto& state = WindowRuntime_States(session)[static_cast<std::size_t>(id)];
    if (state.window != nullptr) {
        return; // already open: the original code animates from where it is now
    }
    const auto& prototype = WindowRuntime_Prototype(session, static_cast<std::size_t>(id));
    state.x = prototype.defaultX;
    state.y = prototype.defaultY;
    if (id == ui::WindowId_Chat) {
        // Same rule as Ctrl+F12 (WindowRuntime_RestorePositions).
        state.x = platform::gWindowWidth - (WindowRuntime_Settings(session).chatWidthUnits * 12 + 123) - 9;
    }
}

} // namespace cg::tweaks
