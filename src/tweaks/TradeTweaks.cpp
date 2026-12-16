#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/audio/LegacyAudio.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"
#include "../ui/WindowRuntimeInternal.hpp"
#include "../ui/controls/CanvasControl.hpp"
#include "../world/PlayerState.hpp"
#include "../world/WorldObjectState.hpp"
#include "../world/WorldUpdateDependencies.hpp"

#include <bit>
#include <format>
#include <string>
#include <unordered_map>

// Trade window "trade everything" button (personal-tweaks branch only).
//
// Adds two buttons to the bottom-left of the trade window (window 43). The first, depending
// on the trade state:
//   not yet offered  -> "交易所有物品": selects every tradeable bag item (like double-clicking
//                       each one), sends the offer like 取出物件, and turns on auto-confirm.
//   offered          -> "自动确认": turns on auto-confirm for an offer made by hand.
//   auto-confirm on  -> "自动确认中": click to turn it off.
// The second, "接受交易", is shown only before offering: it sends the offer with nothing
// added from the bag (only what was selected by hand, normally nothing) and turns on
// auto-confirm, so whatever the other side offers is accepted.
// With auto-confirm on, the client sends 确认交易 as soon as the other side has offered
// (same conditions and 500 ms gate as the confirm button). It stays on until our offer is
// withdrawn or the window closes, so it confirms again if the other side changes its offer.
//
// Trade state fields (see WindowTrade.cpp): valueD2E2B0 = own state (0 none, 1 offered,
// 2 confirmed), valueCC4224 = other side (0 none, 1 offered, 2 confirmed), phase 0 = item
// selection, 3 = offers shown (confirm button visible).
namespace cg::tweaks {

namespace {

constexpr ui::ElementId kButtonTextId = 0x7EA0;
constexpr ui::ElementId kButtonBackId = 0x7EA1;
constexpr ui::ElementId kAcceptTextId = 0x7EA2;
constexpr ui::ElementId kAcceptBackId = 0x7EA3;
constexpr ui::ElementId kOfferScrollId = 14; // WindowTradeElementId::HandleVerticalScroll_14
constexpr int kButtonX = 18;
constexpr int kButtonY = 309;
constexpr int kButtonW = 100;
constexpr int kAcceptX = kButtonX + kButtonW + 6;
constexpr int kAcceptW = 70;
constexpr int kButtonH = 17;
constexpr int kBagFirst = 8;
constexpr int kBagSize = 20;
constexpr int kTradeItemSlots = 20;
constexpr int kTradePetSlots = 5;

std::unordered_map<const session::ClientSession*, bool> gAutoConfirm;

enum class ButtonMode { Hidden, TradeAll, Arm, Armed };

ButtonMode CurrentMode(session::ClientSession& session)
{
    const auto& trade = session.UiFrame().native.trade;
    const bool armed = gAutoConfirm[&session];
    if (trade.valueD2E2B0 == 0) {
        return trade.phase == 0 ? ButtonMode::TradeAll : ButtonMode::Hidden;
    }
    if (trade.valueD2E2B0 == 1) {
        return armed ? ButtonMode::Armed : ButtonMode::Arm;
    }
    return armed ? ButtonMode::Armed : ButtonMode::Hidden;
}

// Mirrors WindowTrade_AddItem for every tradeable bag item not yet in the offer.
void SelectAllItems(session::ClientSession& session)
{
    auto& trade = session.UiFrame().native.trade;
    auto* const occupancy = reinterpret_cast<unsigned char*>(session.UiFrame().native.inventory.slotUseCounts.data());
    int slot = 0;
    for (int position = 0; position < kBagSize; ++position) {
        const int itemIndex = position + kBagFirst;
        const auto& item = session.WorldScene().playerItems[itemIndex];
        if (item.used == 0 || (item.flags & 1u) == 0 || trade.itemMarks[itemIndex] != 0 || occupancy[itemIndex] != 0) {
            continue;
        }
        while (slot < kTradeItemSlots && std::bit_cast<std::int8_t>(trade.itemSlots[slot]) >= 0) {
            ++slot;
        }
        if (slot >= kTradeItemSlots) {
            return;
        }
        trade.itemSlots[slot] = static_cast<std::uint8_t>(itemIndex);
        trade.itemMarks[itemIndex] = 1;
        occupancy[itemIndex] = static_cast<unsigned char>(occupancy[itemIndex] + 1);
    }
}

// Mirrors WindowTrade_ButtonPublish (original 0x004B0A50).
void PublishOffer(ui::WindowInstance& window)
{
    auto& session = *window.ownerSession;
    auto& trade = session.UiFrame().native.trade;
    std::wstring items;
    for (int position = 0; position < kTradeItemSlots; ++position) {
        const int slot = std::bit_cast<std::int8_t>(trade.itemSlots[position]);
        if (slot >= 0) {
            if (!items.empty()) items += L"|";
            items += std::format(L"{}|{}", slot, position);
        }
    }
    std::wstring pets;
    for (int position = 0; position < kTradePetSlots; ++position) {
        const int slot = std::bit_cast<std::int8_t>(trade.petSlots[position]);
        if (slot >= 0) {
            if (!pets.empty()) pets += L"|";
            pets += std::format(L"{}|{}", slot, position);
        }
    }
    static_cast<void>(session.Connection().SendTradeOffer(items, pets, trade.valueD046D0));
    trade.valueD2E2B0 = 1;
    trade.scrollD67430 = 0;
    if (auto* const scroll = window.FindElementById(kOfferScrollId)) {
        static_cast<void>(ui::detail::WindowScroll_SetPosition(scroll, 2, 0));
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

std::int32_t AcceptCallback(ui::WindowInstance& window, ui::ElementId, const std::int32_t state)
{
    auto& session = *window.ownerSession;
    if (CurrentMode(session) != ButtonMode::TradeAll) {
        return 0;
    }
    if ((state & ui::MouseFlag_Hover) != 0) {
        session.UiFrame().hoverText = L"不放入物品直接公开，对方公开后自动确认交易。";
    }
    if ((state & ui::MouseFlag_LDownEvent) == 0) {
        return 0;
    }
    PublishOffer(window);
    gAutoConfirm[&session] = true;
    return 1;
}

std::int32_t ButtonCallback(ui::WindowInstance& window, ui::ElementId, const std::int32_t state)
{
    auto& session = *window.ownerSession;
    const ButtonMode mode = CurrentMode(session);
    if (mode == ButtonMode::Hidden) {
        return 0;
    }
    if ((state & ui::MouseFlag_Hover) != 0) {
        switch (mode) {
        case ButtonMode::TradeAll:
            session.UiFrame().hoverText = L"放入背包中所有可交易的物品并公开，对方公开后自动确认交易。";
            break;
        case ButtonMode::Arm:
            session.UiFrame().hoverText = L"对方公开交易内容后自动确认交易。";
            break;
        default:
            session.UiFrame().hoverText = L"对方公开后将自动确认交易，点击取消。";
            break;
        }
    }
    if ((state & ui::MouseFlag_LDownEvent) == 0) {
        return 0;
    }
    switch (mode) {
    case ButtonMode::TradeAll:
        SelectAllItems(session);
        PublishOffer(window);
        gAutoConfirm[&session] = true;
        break;
    case ButtonMode::Arm:
        gAutoConfirm[&session] = true;
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
        break;
    default:
        gAutoConfirm[&session] = false;
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
        break;
    }
    return 1;
}

void AddButton(ui::WindowInstance& window, const ui::ElementId textId, const ui::ElementId backId, const int x,
    const int width, const ui::WindowElementCallback callback)
{
    if (window.FindElementById(textId) != nullptr || window.FindElementById(backId) != nullptr) {
        return;
    }
    std::int32_t minSeq = 0;
    for (const auto& entry : window.sortedMap) {
        minSeq = std::min(minSeq, entry.second->seqNo);
    }
    // Smaller seqNo is drawn in front: label in front of its background, both in front of the window.
    auto* const back = new ui::WindowCanvasData;
    auto& backElement = ui::WindowRuntime_AddElement(window, backId);
    backElement.type = ui::WindowElementType_Canvas;
    backElement.x = x;
    backElement.y = kButtonY;
    backElement.width = width;
    backElement.height = kButtonH;
    backElement.visible = 0;
    backElement.seqNo = minSeq - 1;
    backElement.hitable = false;
    backElement.data.canvas = back;

    auto* const text = new ui::WindowTextData {};
    text->style.color = 0;
    text->style.font = 1;
    text->layout = ui::WindowTextLayout::Box;
    text->align = ui::WindowTextAlign::Center;
    auto& textElement = ui::WindowRuntime_AddElement(window, textId);
    textElement.type = ui::WindowElementType_Text;
    textElement.x = x;
    textElement.y = kButtonY + 3;
    textElement.width = width;
    textElement.height = kButtonH - 3;
    textElement.visible = 0;
    textElement.seqNo = minSeq - 2;
    textElement.data.text = text;
    textElement.mouseCallback = callback;
}

// Shows or hides a button; when shown, sets its label and draws its background.
void DrawButton(ui::WindowInstance& window, const ui::ElementId textId, const ui::ElementId backId, const bool visible,
    const wchar_t* const label, std::uint32_t fill, const int width)
{
    auto* const textElement = window.FindElementById(textId);
    auto* const backElement = window.FindElementById(backId);
    if (textElement == nullptr || backElement == nullptr) {
        return;
    }
    textElement->visible = visible ? 1 : 0;
    backElement->visible = visible ? 1 : 0;
    if (!visible) {
        return;
    }
    if (textElement->mouseState != ui::WindowMouseState_None) {
        fill += 0x00202020u;
    }
    textElement->data.text->text = label;
    std::vector<ui::CanvasShape> shapes(2);
    shapes[0].type = render::CanvasShapeType::Rect;
    shapes[0].color = fill;
    shapes[0].w = static_cast<float>(width);
    shapes[0].h = static_cast<float>(kButtonH);
    shapes[1].type = render::CanvasShapeType::RectBorder;
    shapes[1].color = 0xFF3A2A12u;
    shapes[1].w = static_cast<float>(width);
    shapes[1].h = static_cast<float>(kButtonH);
    backElement->data.canvas->SetShapes(std::move(shapes));
}

void RefreshButtons(ui::WindowInstance& window, const ButtonMode mode)
{
    DrawButton(window, kAcceptTextId, kAcceptBackId, mode == ButtonMode::TradeAll, L"接受交易", 0xFF7A5A30u, kAcceptW);
    const wchar_t* label = L"交易所有物品";
    std::uint32_t fill = 0xFF7A5A30u;
    if (mode == ButtonMode::Arm) {
        label = L"自动确认";
    } else if (mode == ButtonMode::Armed) {
        label = L"自动确认中…";
        fill = 0xFF2F7A3Au;
    }
    DrawButton(window, kButtonTextId, kButtonBackId, mode != ButtonMode::Hidden, label, fill, kButtonW);
}

void AutoConfirm(ui::WindowInstance& window)
{
    auto& session = *window.ownerSession;
    auto& trade = session.UiFrame().native.trade;
    auto& interaction = session.UiFrame().native.interaction;
    if (trade.valueD2E2B0 == 0) {
        gAutoConfirm[&session] = false; // offer withdrawn
        return;
    }
    if (!gAutoConfirm[&session] || trade.valueD2E2B0 != 1 || trade.valueCC4224 < 1 || trade.phase != 3
        || (window.state & 0x8000u) != 0) {
        return;
    }
    const std::uint64_t tick = platform::ReadTickCount64();
    if (interaction.actionTick + 500u >= tick) {
        return;
    }
    // Mirrors the confirm branch of WindowTrade_ButtonConfirm (original 0x004B0DB0).
    static_cast<void>(session.Connection().SendTradeDecision(1));
    trade.valueD2E2B0 = 2;
    trade.valueD67CB8 = 1;
    trade.valueD67CBC = 1;
    interaction.actionTick = platform::ReadTickCount64();
    static_cast<void>(audio::PlaySe_52C450(session, 78, 320));
}

} // namespace

bool StartTrade(session::ClientSession& session, const int x, const int y)
{
    if (ui::WindowRuntime_FindInstance(session, ui::WindowId_Trade) != nullptr) {
        return false;
    }
    auto& interaction = session.UiFrame().native.interaction;
    if (interaction.actionTick + 500u >= platform::ReadTickCount64()) {
        return false; // RequestNearbyPlayerTrade_4704A0 would drop it silently
    }
    if (world::detail::HasWorldObjectAt_4450D0(session, x, y, 8) != 1 || !FaceTile(session, x, y)) {
        return false;
    }
    world::RequestNearbyPlayerTrade_4704A0(session);
    return true;
}

bool ReadTrade(session::ClientSession& session, TradeInfo& info)
{
    if (ui::WindowRuntime_FindInstance(session, ui::WindowId_Trade) == nullptr) {
        return false;
    }
    const auto& trade = session.UiFrame().native.trade;
    info.partner = text::ToGbk(trade.name);
    info.own = trade.valueD2E2B0;
    info.other = trade.valueCC4224;
    info.phase = trade.phase;
    return true;
}

int OfferTrade(session::ClientSession& session, const std::vector<int>& positions, const int gold)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Trade);
    if (window == nullptr || window->ownerSession != &session || CurrentMode(session) != ButtonMode::TradeAll) {
        return -1;
    }
    auto& trade = session.UiFrame().native.trade;
    auto* const occupancy = reinterpret_cast<unsigned char*>(session.UiFrame().native.inventory.slotUseCounts.data());
    int slot = 0;
    int offered = 0;
    // Same checks and state changes as SelectAllItems, for the listed positions only.
    for (const int position : positions) {
        if (position < 0 || position >= kBagSize) {
            continue;
        }
        const int itemIndex = position + kBagFirst;
        const auto& item = session.WorldScene().playerItems[itemIndex];
        if (item.used == 0 || (item.flags & 1u) == 0 || trade.itemMarks[itemIndex] != 0 || occupancy[itemIndex] != 0) {
            continue;
        }
        while (slot < kTradeItemSlots && std::bit_cast<std::int8_t>(trade.itemSlots[slot]) >= 0) {
            ++slot;
        }
        if (slot >= kTradeItemSlots) {
            break;
        }
        trade.itemSlots[slot] = static_cast<std::uint8_t>(itemIndex);
        trade.itemMarks[itemIndex] = 1;
        occupancy[itemIndex] = static_cast<unsigned char>(occupancy[itemIndex] + 1);
        ++offered;
    }
    // gold offered with the items, as the native gold input sets it before 公开 (the server checks it)
    trade.valueD046D0 = gold > 0 ? gold : 0;
    PublishOffer(*window);
    gAutoConfirm[&session] = true;
    return offered;
}

bool CancelTrade(session::ClientSession& session)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Trade);
    if (window == nullptr) {
        return false;
    }
    window->state |= 0x8000u; // closes it; WindowTrade_Release sends the cancel
    return true;
}

bool TradeAllowed(session::ClientSession& session)
{
    return (world::ReadPlayerOptions194LowByte(session) & 0x20u) != 0;
}

bool SetTradeAllowed(session::ClientSession& session, const bool allowed)
{
    if (TradeAllowed(session) == allowed) {
        return true;
    }
    return world::ToggleTradePermission_473000(session) == network::SendResult::Queued;
}

bool ReadTradeTargets(session::ClientSession& session, std::vector<std::string>& names)
{
    names.clear();
    if (ui::WindowRuntime_FindInstance(session, ui::WindowId_TradeTarget) == nullptr) {
        return false;
    }
    const auto& targets = session.UiFrame().native.tradeTarget;
    for (int i = 0; i < targets.count && i < static_cast<int>(targets.names.size()); ++i) {
        names.push_back(text::ToGbk(targets.names[i]));
    }
    return true;
}

// Mirrors WindowTradeTarget_SelectRow (original 0x0049EF60) for the row with that name.
bool SelectTradeTarget(session::ClientSession& session, const std::string& gbkName)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_TradeTarget);
    if (window == nullptr) {
        return false;
    }
    auto& targets = session.UiFrame().native.tradeTarget;
    for (int i = 0; i < targets.count && i < static_cast<int>(targets.names.size()); ++i) {
        if (text::ToGbk(targets.names[i]) != gbkName) {
            continue;
        }
        if (targets.callback != nullptr) {
            targets.callback(session, i, targets.names[i].data());
        }
        window->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(session, 57, 320));
        return true;
    }
    return false;
}

void OnTradeWindowUpdate(ui::WindowInstance& window, const std::int32_t value)
{
    if (window.ownerSession == nullptr) {
        return;
    }
    if (value == -1) {
        gAutoConfirm[window.ownerSession] = false;
        AddButton(window, kButtonTextId, kButtonBackId, kButtonX, kButtonW, &ButtonCallback);
        AddButton(window, kAcceptTextId, kAcceptBackId, kAcceptX, kAcceptW, &AcceptCallback);
    }
    AutoConfirm(window);
    RefreshButtons(window, CurrentMode(*window.ownerSession));
}

} // namespace cg::tweaks
