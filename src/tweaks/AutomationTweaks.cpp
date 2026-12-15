#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"
#include "../Yobi/base.hpp"
#include "../ui/WindowRuntimeInternal.hpp"
#include "../world/PlayerState.hpp"
#include "../world/WorldMapState.hpp"
#include "../world/WorldObjectState.hpp"
#include "../world/WorldUpdateDependencies.hpp"

#include "cg/input/Input.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <cstdlib>

// Helpers for scripted crafting runs (/batchCraft, personal-tweaks branch only). The policy lives
// in Lua (luaUI/modules/batchcraft.lua); C++ only opens windows and presses what a player would.
namespace cg::tweaks {

namespace {

int PlayerX(session::ClientSession& session)
{
    return static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
}

int PlayerY(session::ClientSession& session)
{
    return static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
}

} // namespace

// Mirrors the recipe-row click of the skill window (WindowSkill, original 0x0047BA00 area):
// same action/scene checks, same rebirth gate, then WindowCraft_OpenRecipe. The technique is the
// highest one the skill has; the recipe's MP cost does not depend on it.
CraftOpenResult OpenCraftRecipe(session::ClientSession& session, const int itemId)
{
    if (itemId < 0) {
        return CraftOpenResult::NoRecipe;
    }
    if ((world::ReadPlayerActionFlags(session) & 0x80u) != 0
        || world::IsObservationSceneTransitionActive_440B50(session) != 0) {
        return CraftOpenResult::Busy;
    }
    auto& craft = session.UiFrame().native.craft;
    auto& operations = session.UiFrame().native.operations;
    const bool rebirthMode = session.UiFrame().native.skillOperation.rebirthEnabled != 0;
    auto& skills = session.WorldScene().playerSkills.skills;
    for (int skill = 0; skill < static_cast<int>(skills.size()); ++skill) {
        const auto& record = skills[skill];
        if ((record.rebirthState4C48 != 0) != rebirthMode) {
            continue;
        }
        for (int recipe = 0; recipe < static_cast<int>(record.recipes8E8.size()); ++recipe) {
            const auto& row = record.recipes8E8[recipe];
            if (row.itemId < 0) {
                break;
            }
            // row.itemId is the recipe number (itemrecipe.txt column 2); value10 is the item it makes.
            if (row.value10 != itemId || row.value0C == 0) {
                continue;
            }
            int technique = -1;
            for (int index = 0; index < static_cast<int>(record.techniques3C.size()); ++index) {
                if (record.techniques3C[index].used88 != 0) {
                    technique = index;
                }
            }
            if (technique < 0) {
                technique = 0;
            }
            const bool windowOpen = ui::detail::WindowRuntime_States(session)[ui::WindowId_Craft].window != nullptr;
            if (windowOpen) {
                if (craft.skillIndex == skill && craft.recipeIndex == recipe) {
                    return CraftOpenResult::Opened; // already open for this recipe
                }
            } else if (operations.craftOpening != nullptr) {
                return CraftOpenResult::Busy; // a craft window is still opening
            }
            operations.craftOpening = ui::detail::WindowCraft_OpenRecipe(session, skill, recipe, technique);
            return CraftOpenResult::Opened;
        }
    }
    return CraftOpenResult::NoRecipe;
}

int ReadCraftRecipeCost(session::ClientSession& session)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Craft);
    const auto& craft = session.UiFrame().native.craft;
    if (window == nullptr || (window->state & 0x8000u) != 0 || craft.selectionMode != 0) {
        return -1;
    }
    const auto& record = session.WorldScene().playerSkills.skills[craft.skillIndex];
    return record.recipes8E8[craft.recipeIndex].value04 * record.fpReduce / 100;
}

namespace {

ui::WindowInstance* OpenNpcDialogWindow(session::ClientSession& session)
{
    const int type = session.WorldScene().npcDialog.type;
    if (type != 0 && type != 1 && type != 2) {
        return nullptr; // only the plain text/selection dialogs (WindowDialog_OpenText)
    }
    // WindowDialog_Open creates the dialog as window 37 (36 and 37 share its prototype).
    auto* window = ui::WindowRuntime_FindInstance(session, ui::WindowId_DialogCreate);
    if (window == nullptr || (window->state & 0x8000u) != 0) {
        window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Dialog);
    }
    if (window == nullptr || (window->state & 0x8000u) != 0) {
        return nullptr;
    }
    const auto& message = session.UiFrame().native.dialog.message;
    if (message.reply == nullptr || message.lines == nullptr) {
        return nullptr;
    }
    return window;
}

} // namespace

bool ReadNpcDialog(session::ClientSession& session, NpcDialogInfo& info)
{
    if (OpenNpcDialogWindow(session) == nullptr) {
        return false;
    }
    const auto& message = session.UiFrame().native.dialog.message;
    info.type = session.WorldScene().npcDialog.type;
    info.buttons = message.buttons;
    info.firstSelectable = message.firstSelectableLine;
    info.lines.clear();
    for (int row = 0; row < message.lineCount; ++row) {
        info.lines.push_back(text::ToGbk(message.lines[row].text));
    }
    return true;
}

// Same call the dialog window makes for a button click (WindowDialog_HandleButtons) or a
// selectable line click (WindowDialog_HandleTextSelection), then marks the window closed the same
// way. Dialogs with input fields are not supported.
bool ReplyNpcDialog(session::ClientSession& session, const int button, const int row)
{
    auto* const window = OpenNpcDialogWindow(session);
    if (window == nullptr) {
        return false;
    }
    auto& message = session.UiFrame().native.dialog.message;
    if (message.inputCount != 0) {
        return false;
    }
    int replyRow = -1;
    int replyButton = 0;
    if (button != 0) {
        if ((button & (button - 1)) != 0 || (message.buttons & button) == 0) {
            return false; // exactly one button, and one the dialog shows
        }
        replyButton = button;
    } else {
        const int first = message.firstSelectableLine;
        if (first <= 0 || row < first || row >= message.lineCount || message.lines[row].text.empty()) {
            return false;
        }
        replyRow = row - first;
    }
    if (message.reply(session, replyButton, replyRow, message.inputTexts.data(), message.inputCount) == 0) {
        return false;
    }
    window->state |= 0x8000u;
    message.closeCallbackPending = 0;
    return true;
}

bool ReadNpcWindow(session::ClientSession& session, NpcWindowInfo& info)
{
    const auto& npcDialog = session.WorldScene().npcDialog;
    info = {};
    if (npcDialog.type < 0) {
        return false;
    }
    info.type = npcDialog.type;
    info.request = npcDialog.request;
    info.target = npcDialog.target;
    const auto& shop = session.UiFrame().native.shop;
    if ((npcDialog.type == 6 || npcDialog.type == 28) // 6: buy list
        && ui::WindowRuntime_FindInstance(session, ui::WindowId_Shop) != nullptr) {
        info.currencyItemId = shop.currencyItemId;
        for (std::int32_t index = 0; index < shop.itemCount && index < ui::detail::kShopCatalogCapacity; ++index) {
            info.items.push_back(text::ToGbk(shop.items[index].name));
            info.prices.push_back(shop.items[index].price);
        }
    }
    if (npcDialog.type == 7 // 7: sell list (WindowShop_OpenSell fills the first 20 rows)
        && ui::WindowRuntime_FindInstance(session, ui::WindowId_Shop) != nullptr) {
        for (std::int32_t index = 0; index < 20; ++index) {
            const auto& item = shop.items[index];
            if (item.used == 0) {
                continue;
            }
            info.sell.push_back({item.inventoryIndex, item.count, item.maximum, item.price, item.allowed != 0,
                text::ToGbk(item.name)});
        }
    }
    return true;
}

// Same reply the shop choice / shop windows send (WindowShopChoice_SendReply, WindowShop 确定):
// SendDialogResponse to npcDialog's request and target, then the window is marked closed.
bool ReplyNpcWindow(session::ClientSession& session, const int button, const std::string& gbkText)
{
    const auto& npcDialog = session.WorldScene().npcDialog;
    if (npcDialog.type < 0) {
        return false;
    }
    std::wstring buffer = text::FromGbkWide(gbkText.c_str());
    const std::wstring reply = input::EscapeTextAndNotify(buffer, 1024);
    if (session.Connection().SendDialogResponse(PlayerX(session), PlayerY(session), npcDialog.request,
            npcDialog.target, button, reply) != network::SendResult::Queued) {
        return false;
    }
    for (const auto id : {ui::WindowId_ShopChoice, ui::WindowId_Shop}) {
        if (auto* const window = ui::WindowRuntime_FindInstance(session, id)) {
            window->state |= 0x8000u;
        }
    }
    return true;
}

void ListNearbyObjects(session::ClientSession& session, const int range, std::vector<NearbyObject>& out)
{
    out.clear();
    const int px = PlayerX(session);
    const int py = PlayerY(session);
    const int upperBound = session.WorldScene().objectUpperBound;
    auto& objects = *session.WorldScene().objects;
    for (int index = 0; index < upperBound && index < static_cast<int>(objects.size()); ++index) {
        const auto& record = objects[static_cast<std::size_t>(index)];
        if (record.used == 0 || record.action == nullptr) {
            continue;
        }
        const int x = static_cast<std::int32_t>(record.action->mapX1E0);
        const int y = static_cast<std::int32_t>(record.action->mapY1F0);
        if (std::max(std::abs(x - px), std::abs(y - py)) > range) {
            continue;
        }
        out.push_back({x, y, static_cast<int>(record.category), record.objectIndex, text::ToGbk(record.name54)});
    }
}

// Same packets as clicking an adjacent object: the turn of TurnPlayerTowardCursorTarget_46B370, then
// the talk request of RequestAdjacentWorldInteraction_51B3E0 (player position plus the direction
// towards the target tile). The request names no target, only a direction, so an object 2 tiles away
// in one of the 8 directions (an NPC behind a shop counter) is allowed too: the server decides what
// that direction reaches. The native click only talks to adjacent objects.
namespace {

bool InFacingReach(session::ClientSession& session, const int x, const int y)
{
    const int dx = x - PlayerX(session);
    const int dy = y - PlayerY(session);
    const int adx = std::abs(dx);
    const int ady = std::abs(dy);
    if ((dx == 0 && dy == 0) || adx > 2 || ady > 2) {
        return false;
    }
    // 2 tiles away only in a straight line or an exact diagonal
    return !((adx == 2 || ady == 2) && !(dx == 0 || dy == 0 || adx == ady));
}

// Face the target, as a click does (TurnPlayerTowardCursorTarget_46B370); returns the direction.
std::int32_t TurnToward(session::ClientSession& session, const int x, const int y)
{
    const int px = PlayerX(session);
    const int py = PlayerY(session);
    const auto direction = static_cast<std::int32_t>(
        world::GetEightWayMapDirection_46CDF0(static_cast<float>(x - px), static_cast<float>(y - py)));
    static_cast<void>(world::detail::SetPlayerFacingDirection_51A040(session, direction));
    const char turn[2] {
        std::bit_cast<char>(static_cast<std::uint8_t>(world::detail::EncodeMovementDirectionByte_46BD20(direction, 1))),
        '\0',
    };
    static_cast<void>(world::detail::SendCurrentPlayerMovementPath_50C8D0(session, px, py, turn));
    session.WorldScene().lastCursorFacingRequestTick = platform::ReadTickCount64();
    return direction;
}

} // namespace

bool FaceTile(session::ClientSession& session, const int x, const int y)
{
    if (!InFacingReach(session, x, y)) {
        return false;
    }
    static_cast<void>(TurnToward(session, x, y));
    return true;
}

bool TalkTo(session::ClientSession& session, const int x, const int y)
{
    const int px = PlayerX(session);
    const int py = PlayerY(session);
    if (!InFacingReach(session, x, y)) {
        return false;
    }
    if (world::detail::HasWorldObjectAt_4450D0(session, x, y, 7) == 0) {
        return false;
    }
    // The server talks to whatever the character faces, so without the turn it answers nothing.
    const std::int32_t direction = TurnToward(session, x, y);
    const auto result = session.Connection().SendPositionDirectionInteraction(px, py, direction);
    session.WorldScene().lastAdjacentInteractionTick = platform::ReadTickCount64();
    return result == network::SendResult::Queued;
}

// Sends a chat line as if typed (same packet as the chat box: "P|" + escaped text), without going
// through the Lua chat hooks. Used to send server chat commands such as /bank.
bool SendChatLine(session::ClientSession& session, const std::string& gbkText)
{
    const std::wstring text = text::FromGbkWide(gbkText);
    if (text.empty()) {
        return false;
    }
    const std::wstring packet = L"P|" + input::EscapeTextAndNotify(text, 1022);
    const auto result = session.Connection().SendChatMessage(PlayerX(session), PlayerY(session), packet, 0,
        session.WorldScene().chatDisplay.range, 0);
    return result == network::SendResult::Queued;
}

namespace {

ui::WindowInstance* OpenBankWindow(session::ClientSession& session)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Bank);
    if (window == nullptr || (window->state & 0x8000u) != 0) {
        return nullptr;
    }
    return window;
}

} // namespace

bool ReadBank(session::ClientSession& session, std::vector<BankItem>& items)
{
    items.clear();
    if (OpenBankWindow(session) == nullptr) {
        return false;
    }
    const auto& group = session.UiFrame().native.storage.groups[0];
    for (const auto& record : group.items) {
        BankItem item;
        item.used = record.used != 0;
        if (item.used) {
            item.imageNo = record.imageNo;
            item.count = record.count;
            item.name = text::ToGbk(record.name);
            item.memo = text::ToGbk(record.memo);
            std::wstring description;
            for (const auto& line : record.description) {
                if (!line.empty()) {
                    if (!description.empty()) {
                        description += L'\n';
                    }
                    description += line;
                }
            }
            item.description = text::ToGbk(description);
        }
        items.push_back(std::move(item));
    }
    return true;
}

// Page buttons of the bank window (WindowBank_ButtonFirstPage/SecondPage send rh 1 / rh 2).
bool SelectBankPage(session::ClientSession& session, const int page)
{
    if (page < 1 || OpenBankWindow(session) == nullptr) {
        return false;
    }
    return session.Connection().SelectBankPageRequest(page) == network::SendResult::Queued;
}

// Same reply the bank window sends for a drag or a quantity choice (WindowItem_RequestTransferQuantity):
// "I|source|target|amount" with bag slots 8..27 and bank slots 100..119 (current page), amount -1 for the
// whole stack. Bank to bank on the page shown is a drop inside the bank grid (WindowBank_HandleStoredItems).
bool MoveBankItem(session::ClientSession& session, const int source, const int target, const int amount)
{
    const bool sourceBag = source >= 8 && source < 28;
    const bool sourceBank = source >= 100 && source < 120;
    const bool targetBag = target >= 8 && target < 28;
    const bool targetBank = target >= 100 && target < 120;
    if (!((sourceBag && targetBank) || (sourceBank && targetBag) || (sourceBank && targetBank && source != target))
        || amount == 0 || amount < -1) {
        return false;
    }
    if (OpenBankWindow(session) == nullptr) {
        return false;
    }
    const auto& state = ui::detail::WindowRuntime_States(session)[ui::WindowId_Bank];
    std::wstring buffer = std::format(L"I|{}|{}|{}", source, target, amount);
    const std::wstring reply = input::EscapeTextAndNotify(buffer, 255);
    const auto userState = std::bit_cast<std::int32_t>(state.userState.value);
    const auto value14 = std::bit_cast<std::int32_t>(state.value14);
    return session.Connection().SendDialogResponse(PlayerX(session), PlayerY(session), value14, userState, 0, reply)
        == network::SendResult::Queued;
}

} // namespace cg::tweaks
