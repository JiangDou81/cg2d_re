#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/audio/LegacyAudio.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "../ui/WindowRuntimeInternal.hpp"
#include "../ui/controls/CanvasControl.hpp"

#include <bit>
#include <format>
#include <string>
#include <unordered_map>

// Trade window "trade everything" button (personal-tweaks branch only).
//
// Adds a button to the bottom-left of the trade window (window 43). Depending on the trade
// state it:
//   not yet offered  -> "交易所有物品": selects every tradeable bag item (like double-clicking
//                       each one), sends the offer like 取出物件, and turns on auto-confirm.
//   offered          -> "自动确认": turns on auto-confirm for an offer made by hand.
//   auto-confirm on  -> "自动确认中": click to turn it off.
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
constexpr ui::ElementId kOfferScrollId = 14; // WindowTradeElementId::HandleVerticalScroll_14
constexpr int kButtonX = 18;
constexpr int kButtonY = 309;
constexpr int kButtonW = 100;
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

void AddButton(ui::WindowInstance& window)
{
    if (window.FindElementById(kButtonTextId) != nullptr || window.FindElementById(kButtonBackId) != nullptr) {
        return;
    }
    std::int32_t minSeq = 0;
    for (const auto& entry : window.sortedMap) {
        minSeq = std::min(minSeq, entry.second->seqNo);
    }
    // Smaller seqNo is drawn in front: label in front of its background, both in front of the window.
    auto* const back = new ui::WindowCanvasData;
    auto& backElement = ui::WindowRuntime_AddElement(window, kButtonBackId);
    backElement.type = ui::WindowElementType_Canvas;
    backElement.x = kButtonX;
    backElement.y = kButtonY;
    backElement.width = kButtonW;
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
    auto& textElement = ui::WindowRuntime_AddElement(window, kButtonTextId);
    textElement.type = ui::WindowElementType_Text;
    textElement.x = kButtonX;
    textElement.y = kButtonY + 3;
    textElement.width = kButtonW;
    textElement.height = kButtonH - 3;
    textElement.visible = 0;
    textElement.seqNo = minSeq - 2;
    textElement.data.text = text;
    textElement.mouseCallback = &ButtonCallback;
}

void RefreshButton(ui::WindowInstance& window, const ButtonMode mode)
{
    auto* const textElement = window.FindElementById(kButtonTextId);
    auto* const backElement = window.FindElementById(kButtonBackId);
    if (textElement == nullptr || backElement == nullptr) {
        return;
    }
    const int visible = mode == ButtonMode::Hidden ? 0 : 1;
    textElement->visible = visible;
    backElement->visible = visible;
    if (visible == 0) {
        return;
    }
    const wchar_t* label = L"交易所有物品";
    std::uint32_t fill = 0xFF7A5A30u;
    if (mode == ButtonMode::Arm) {
        label = L"自动确认";
    } else if (mode == ButtonMode::Armed) {
        label = L"自动确认中…";
        fill = 0xFF2F7A3Au;
    }
    if (textElement->mouseState != ui::WindowMouseState_None) {
        fill += 0x00202020u;
    }
    textElement->data.text->text = label;
    std::vector<ui::CanvasShape> shapes(2);
    shapes[0].type = render::CanvasShapeType::Rect;
    shapes[0].color = fill;
    shapes[0].w = static_cast<float>(kButtonW);
    shapes[0].h = static_cast<float>(kButtonH);
    shapes[1].type = render::CanvasShapeType::RectBorder;
    shapes[1].color = 0xFF3A2A12u;
    shapes[1].w = static_cast<float>(kButtonW);
    shapes[1].h = static_cast<float>(kButtonH);
    backElement->data.canvas->SetShapes(std::move(shapes));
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

void OnTradeWindowUpdate(ui::WindowInstance& window, const std::int32_t value)
{
    if (window.ownerSession == nullptr) {
        return;
    }
    if (value == -1) {
        gAutoConfirm[window.ownerSession] = false;
        AddButton(window);
    }
    AutoConfirm(window);
    RefreshButton(window, CurrentMode(*window.ownerSession));
}

} // namespace cg::tweaks
