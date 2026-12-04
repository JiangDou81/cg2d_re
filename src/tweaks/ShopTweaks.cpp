#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/audio/LegacyAudio.hpp"
#include "cg/platform/KeyState.hpp"
#include "cg/session/ClientSession.hpp"
#include "../ui/WindowRuntimeInternal.hpp"
#include "../world/BattleState.hpp"
#include "../world/PlayerState.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>

// Shop window quantity shortcuts (personal-tweaks branch only).
//
// On the -/+ buttons of the shop window (window 53), in buy mode (shopMode 0) and item
// exchange mode (shopMode 2):
//   right-click +   -> the largest quantity the shop will accept for that row
//   right-click -   -> 0
//   Ctrl + click +/- -> +10 / -10 (repeats while held, like a plain click)
// Plain clicks and holding keep the original behavior.
//
// Buy: the maximum is what 确定 accepts: money covers the total, the stacks fit in the free
// bag slots (stack size = item maximum), and the client cap of 9999.
// Exchange: the original +/- buttons already check the payment items and bag slots (payment
// stacks used up free a slot) on every step, so the maximum is reached by repeating that
// exact step check (copied from WindowShop_ButtonIncrease/Decrease, mode 2) until it refuses.
namespace cg::tweaks {

namespace {

constexpr std::int32_t kBuyLimit = 9999; // kShopPurchaseQuantityLimit in WindowShop.cpp
constexpr std::int32_t kCtrlStep = 10;
constexpr std::int32_t kVkControl = 17;
constexpr std::int32_t kMaxExchangeSteps = 100000;

using ui::detail::kShopCatalogCapacity;

std::int32_t ShopMode(session::ClientSession& session)
{
    return std::bit_cast<std::int8_t>(session.UiFrame().native.material.shopMode);
}

bool CtrlHeld(session::ClientSession& session)
{
    return (platform::ReadSessionKeyState(session, kVkControl) & 2u) != 0;
}

std::int32_t StackSize(const ui::detail::WindowShopItem& record)
{
    return record.maximum > 0 ? record.maximum : 1;
}

// ---- buy (mode 0) ----

std::int32_t BuyMaximum(session::ClientSession& session, std::int32_t row)
{
    auto& shop = session.UiFrame().native.shop;
    const auto& record = shop.items[row];
    std::int64_t otherCost = 0;
    std::int32_t otherStacks = 0;
    for (std::int32_t index = 0; index < kShopCatalogCapacity; ++index) {
        const auto& item = shop.items[index];
        if (index == row || item.used == 0) continue;
        otherCost += static_cast<std::int64_t>(item.price) * item.selected;
        const std::int32_t divisor = item.maximum > 0 ? item.maximum : 2; // as WindowShop_CountBuySlots
        otherStacks += (divisor + item.selected - 1) / divisor;
    }
    std::int64_t result = kBuyLimit;
    const std::int64_t money = session.WorldScene().player->valueFC;
    if (record.price > 0) {
        result = std::min<std::int64_t>(result, std::max<std::int64_t>(0, money - otherCost) / record.price);
    }
    const std::int32_t divisor = record.maximum > 0 ? record.maximum : 2;
    const std::int32_t freeStacks = world::CountFreeInventorySlots_518C60(session) - otherStacks;
    result = std::min<std::int64_t>(result, static_cast<std::int64_t>(std::max(0, freeStacks)) * divisor);
    return static_cast<std::int32_t>(std::max<std::int64_t>(0, result));
}

// ---- exchange (mode 2) ----

std::int32_t SumExchangeStacks(const ui::ShopWindowRuntimeState& shop)
{
    std::int32_t total = 0;
    for (std::int32_t index = 0; index < kShopCatalogCapacity; ++index) {
        total += shop.items[index].count;
    }
    return total;
}

// Payment stacks fully used up by `cost` (in bag order).
std::int32_t ReleasedPaymentStacks(session::ClientSession& session, std::int32_t cost)
{
    const auto& shop = session.UiFrame().native.shop;
    std::int32_t remaining = cost;
    std::int32_t released = 0;
    for (std::int32_t slot = 8; slot < 28; ++slot) {
        const auto& item = session.WorldScene().playerItems[slot];
        if (item.used != 0 && item.itemId == shop.currencyItemId) {
            remaining -= item.count;
            if (remaining < 0) break;
            ++released;
        }
    }
    return released;
}

// Amount the original + would add to this row now (0: refused). Mode 2 hover path of
// WindowShop_ButtonIncrease.
std::int32_t ExchangeIncrement(session::ClientSession& session, std::int32_t row)
{
    const auto& shop = session.UiFrame().native.shop;
    const auto& record = shop.items[row];
    if (record.used == 0) return 0;
    std::int32_t price = record.price;
    const std::int32_t cost = shop.total + price;
    if (shop.available < cost) return 0;
    std::int32_t remaining = cost;
    std::int32_t increment = remaining;
    std::int32_t released = 0;
    std::int32_t slot = 8;
    for (; slot < 28; ++slot) {
        const auto& item = session.WorldScene().playerItems[slot];
        if (item.used != 0 && item.itemId == shop.currencyItemId) {
            remaining -= item.count;
            if (remaining < 0) break;
            increment = remaining;
            ++released;
        }
    }
    std::int32_t available = released + world::CountFreeInventorySlots_518C60(session) - SumExchangeStacks(shop);
    const std::int32_t maximum = StackSize(record);
    const std::int32_t numerator = record.selected + maximum;
    const std::int32_t occupied = record.count;
    if (numerator / maximum > occupied) --available;
    if (available >= 0) return 1;
    if (price <= 0) return 0;
    std::int32_t accumulated = 0;
    std::int32_t deficit = -available;
    for (; slot < 28; ++slot) {
        const auto& item = session.WorldScene().playerItems[slot];
        if (item.used != 0 && item.itemId == shop.currencyItemId) {
            const std::int32_t candidate = (item.count - increment + price - 1) / price + 1;
            if (shop.available < price * candidate + shop.total) return 0;
            accumulated += candidate;
            if ((numerator + accumulated - 1) / maximum - occupied <= deficit) return accumulated;
            ++deficit;
        }
    }
    return 0;
}

// Amount the original - would remove from this row now (0: refused). Mode 2 hover path of
// WindowShop_ButtonDecrease.
std::int32_t ExchangeDecrement(session::ClientSession& session, std::int32_t row)
{
    const auto& shop = session.UiFrame().native.shop;
    const auto& record = shop.items[row];
    const std::int32_t selected = record.selected;
    if (selected <= 0) return 0;
    const std::int32_t free = world::CountFreeInventorySlots_518C60(session);
    const std::int32_t occupied = SumExchangeStacks(shop);
    if (ReleasedPaymentStacks(session, shop.total - record.price) + free - occupied >= 0) return 1;
    const std::int32_t maximum = StackSize(record);
    std::int32_t candidate = selected % maximum;
    if (candidate == 0) candidate = maximum;
    if (selected < candidate) return 0;
    const std::int32_t available = ReleasedPaymentStacks(session, shop.total - record.price * candidate) + free;
    const std::int32_t adjusted = (selected - candidate + maximum - 1) / maximum;
    return available >= adjusted - record.count + occupied ? candidate : 0;
}

void SetExchangeSelected(ui::ShopWindowRuntimeState& shop, std::int32_t row, std::int32_t selected)
{
    auto& record = shop.items[row];
    record.selected = selected;
    const std::int32_t maximum = StackSize(record);
    record.count = (selected + maximum - 1) / maximum;
    std::int32_t total = 0; // as WindowShop_RefreshExchangeAmount, needed by the next step check
    for (std::int32_t index = 0; index < kShopCatalogCapacity; ++index) {
        const auto& item = shop.items[index];
        if (item.used != 0) total += item.price * item.selected;
    }
    shop.total = total;
}

// Steps the row up (or down) with the original step checks until `limit` items have been
// added (removed) or a step is refused. Returns true if the quantity changed.
bool StepExchange(session::ClientSession& session, std::int32_t row, bool increase, std::int32_t limit)
{
    auto& shop = session.UiFrame().native.shop;
    const std::int32_t start = shop.items[row].selected;
    for (std::int32_t step = 0; step < kMaxExchangeSteps; ++step) {
        const std::int32_t selected = shop.items[row].selected;
        if (std::abs(selected - start) >= limit) break;
        const std::int32_t delta = increase ? ExchangeIncrement(session, row) : ExchangeDecrement(session, row);
        if (delta <= 0) break;
        SetExchangeSelected(shop, row, increase ? selected + delta : selected - delta);
    }
    return shop.items[row].selected != start;
}

} // namespace

bool HandleShopQuantityButton(ui::WindowInstance& window, std::int32_t row, std::int32_t state, bool increase,
    ShopRefreshFn refresh)
{
    if (!window.ownerSession || row < 0 || row >= kShopCatalogCapacity) return false;
    auto& session = *window.ownerSession;
    const std::int32_t mode = ShopMode(session);
    if (mode != 0 && mode != 2) return false;
    const bool rightClick = (state & ui::MouseFlag_RDownEvent) != 0;
    const bool ctrlClick = (state & ui::MouseFlag_LRepeatDown) != 0 && CtrlHeld(session);
    if (!rightClick && !ctrlClick) return false;

    auto& shop = session.UiFrame().native.shop;
    auto& record = shop.items[row];
    if (record.used == 0) return true;
    const std::int32_t before = record.selected;
    if (mode == 0) {
        std::int32_t target;
        if (rightClick) {
            target = increase ? BuyMaximum(session, row) : 0;
        } else if (increase) {
            target = std::max(before, std::min(before + kCtrlStep, BuyMaximum(session, row)));
        } else {
            target = std::max(0, before - kCtrlStep);
        }
        record.selected = target;
    } else {
        const std::int32_t limit = rightClick ? kMaxExchangeSteps : kCtrlStep;
        StepExchange(session, row, increase, limit);
    }
    const bool changed = record.selected != before;
    static_cast<void>(audio::PlaySe_52C450(session, changed ? 51 : 55, 320));
    shop.message = -1;
    if (refresh) refresh(window);
    return true;
}

void DecorateShopQuantityHint(ui::WindowInstance& window, std::int32_t state, bool increase)
{
    if (!window.ownerSession || (state & ui::MouseFlag_Hover) == 0) return;
    auto& session = *window.ownerSession;
    const std::int32_t mode = ShopMode(session);
    if (mode != 0 && mode != 2) return;
    auto& hoverText = session.UiFrame().hoverText;
    if (hoverText.empty()) return;
    hoverText += increase ? L"（右键：最大数量，Ctrl+左键：+10）" : L"（右键：清零，Ctrl+左键：-10）";
}

} // namespace cg::tweaks
