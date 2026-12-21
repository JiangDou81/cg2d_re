#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "../world/PlayerState.hpp"
#include "../world/WorldUpdateDependencies.hpp"

// Use a bag item on the player without the target windows (personal-tweaks branch only).
//
// The normal flow is: double-click (Ak) -> server lists targets (LY) -> pick one (mjCv n,
// 0 = the player) -> server sends that target's rows (nFV) -> pick a row (iVfo x y item row,
// row 0 = the target itself, 1.. = its pets). The server remembers the last mjCv choice, so
// iVfo alone goes to whoever was chosen last; mjCv 0 + iVfo without a preceding Ak did
// nothing in game, so the server seems to need the full sequence.
// UseItemOnSelf sends Ak + mjCv 0 + iVfo back to back and drops the LY and nFV replies to them:
// handling those would open the two target windows, and the attribute-target window also bumps
// the use count of the inventory's selected item, which is -1 outside the normal flow.
namespace cg::tweaks {

namespace {

constexpr int kBagFirst = 8;
constexpr int kBagSize = 20;
// Replies not seen within this time are given up, so a later manual item use is not affected.
constexpr std::uint64_t kReplyTimeoutMs = 5000;

struct PendingReplies {
    const session::ClientSession* session = nullptr;
    int count = 0;
    std::uint64_t deadline = 0;

    void Expect(const session::ClientSession& owner, const std::uint64_t now)
    {
        if (session != &owner || now > deadline) {
            count = 0;
        }
        session = &owner;
        ++count;
        deadline = now + kReplyTimeoutMs;
    }

    bool Consume(const session::ClientSession& owner)
    {
        if (session != &owner || count <= 0) {
            return false;
        }
        if (platform::ReadTickCount64() > deadline) {
            count = 0;
            return false;
        }
        --count;
        return true;
    }
};

PendingReplies gTextTargetReplies;      // LY, answer to Ak
PendingReplies gAttributeTargetReplies; // nFV, answer to mjCv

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
    const auto x = static_cast<std::int32_t>(scene.map.crypt->playerX);
    const auto y = static_cast<std::int32_t>(scene.map.crypt->playerY);
    const int slot = kBagFirst + position;
    if (connection.BeginItemUseRequest(x, y, slot, 0) != network::SendResult::Queued) {
        return false;
    }
    gTextTargetReplies.Expect(session, platform::ReadTickCount64());
    if (connection.SelectItemTextTarget(0) != network::SendResult::Queued) {
        return false;
    }
    gAttributeTargetReplies.Expect(session, platform::ReadTickCount64());
    return connection.SendItemUseRequest(x, y, slot, 0) == network::SendResult::Queued;
}

bool UseItem(session::ClientSession& session, const int position)
{
    if (position < 0 || position >= kBagSize) {
        return false;
    }
    auto& scene = session.WorldScene();
    if (scene.player == nullptr) {
        return false;
    }
    const auto& item = scene.playerItems[kBagFirst + position];
    if (item.used == 0 || (item.canUseInField & 1u) == 0
        || (world::ReadPlayerActionFlags(session) & 0x80u) != 0) {
        return false;
    }
    const auto x = static_cast<std::int32_t>(scene.map.crypt->playerX);
    const auto y = static_cast<std::int32_t>(scene.map.crypt->playerY);
    return session.Connection().BeginItemUseRequest(x, y, kBagFirst + position, 0) == network::SendResult::Queued;
}

bool DropItem(session::ClientSession& session, const int position)
{
    if (position < 0 || position >= kBagSize) {
        return false;
    }
    auto& scene = session.WorldScene();
    if (scene.player == nullptr) {
        return false;
    }
    // Same conditions as dropping a dragged bag item (WindowItemDrag_Handle).
    if (scene.playerItems[kBagFirst + position].used == 0
        || (world::ReadPlayerActionFlags(session) & 0x80u) != 0
        || world::IsObservationSceneTransitionActive_440B50(session) != 0) {
        return false;
    }
    const auto x = static_cast<std::int32_t>(scene.map.crypt->playerX);
    const auto y = static_cast<std::int32_t>(scene.map.crypt->playerY);
    return session.Connection().DropItemRequest(x, y, 0, kBagFirst + position) == network::SendResult::Queued;
}

bool ConsumeItemTextTargetReply(session::ClientSession& session)
{
    return gTextTargetReplies.Consume(session);
}

bool ConsumeItemAttributeTargetReply(session::ClientSession& session)
{
    return gAttributeTargetReplies.Consume(session);
}

} // namespace cg::tweaks
