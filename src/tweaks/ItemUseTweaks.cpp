#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "../world/PlayerState.hpp"

// Use a bag item on the player without the target windows (personal-tweaks branch only).
//
// The normal flow is: double-click (Ak) -> server lists targets (LY) -> pick one (mjCv n,
// 0 = the player) -> server sends that target's rows (nFV) -> pick a row (iVfo x y item row,
// row 0 = the target itself, 1.. = its pets). The server remembers the last mjCv choice, so
// iVfo alone goes to whoever was chosen last. UseItemOnSelf sends mjCv 0 + iVfo and drops the
// nFV reply to that mjCv: handling it would open the attribute-target window, which also bumps
// the use count of the inventory's selected item, and that is -1 outside the normal flow.
namespace cg::tweaks {

namespace {

constexpr int kBagFirst = 8;
constexpr int kBagSize = 20;
// Replies not seen within this time are given up, so a later manual item use is not affected.
constexpr std::uint64_t kReplyTimeoutMs = 5000;

struct PendingTargetReplies {
    const session::ClientSession* session = nullptr;
    int count = 0;
    std::uint64_t deadline = 0;
};

PendingTargetReplies gPendingReplies;

} // namespace

bool UseItemOnSelf(session::ClientSession& session, const int position)
{
    if (position < 0 || position >= kBagSize) {
        return false;
    }
    auto& scene = session.WorldScene();
    if (scene.player == nullptr) {
        return false;
    }
    const auto& item = scene.playerItems[kBagFirst + position];
    // Same conditions as the bag double-click: an item usable outside battle, and the
    // player not in an action that blocks item use.
    if (item.used == 0 || (item.canUseInField & 1u) == 0
        || (world::ReadPlayerActionFlags(session) & 0x80u) != 0) {
        return false;
    }

    auto& connection = session.Connection();
    if (connection.SelectItemTextTarget(0) != network::SendResult::Queued) {
        return false;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (gPendingReplies.session != &session || now > gPendingReplies.deadline) {
        gPendingReplies.count = 0;
    }
    gPendingReplies.session = &session;
    ++gPendingReplies.count;
    gPendingReplies.deadline = now + kReplyTimeoutMs;

    const auto x = static_cast<std::int32_t>(scene.map.crypt->playerX);
    const auto y = static_cast<std::int32_t>(scene.map.crypt->playerY);
    return connection.SendItemUseRequest(x, y, kBagFirst + position, 0) == network::SendResult::Queued;
}

bool ConsumeItemTargetReply(session::ClientSession& session)
{
    if (gPendingReplies.session != &session || gPendingReplies.count <= 0) {
        return false;
    }
    if (platform::ReadTickCount64() > gPendingReplies.deadline) {
        gPendingReplies.count = 0;
        return false;
    }
    --gPendingReplies.count;
    return true;
}

} // namespace cg::tweaks
