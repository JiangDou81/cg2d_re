#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/session/ClientSession.hpp"
#include "../ui/WindowRuntimeInternal.hpp"

// Craft window material auto-pick (personal-tweaks branch only).
//
// SelectCraftMaterial mirrors the recipe-material branch of the bag double-click handler
// (WindowCraft_HandleInventory, selection mode 0, original 0x00483150): fill the first free
// slot with a bag item that matches an unfilled recipe row in id and count.
namespace cg::tweaks {

namespace {

constexpr int kBagFirst = 8;
constexpr int kBagSize = 20;

bool CraftRecipeWindowOpen(session::ClientSession& session)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Craft);
    return window != nullptr && (window->state & 0x8000u) == 0
        && session.UiFrame().native.craft.selectionMode == 0;
}

} // namespace

bool ReadCraftRecipe(session::ClientSession& session, int& skillId, CraftRecipeMaterial (&materials)[5])
{
    if (!CraftRecipeWindowOpen(session)) {
        return false;
    }
    const auto& craft = session.UiFrame().native.craft;
    const auto& materialState = session.UiFrame().native.material;
    const auto& skill = session.WorldScene().playerSkills.skills[craft.skillIndex];
    const auto& recipe = skill.recipes8E8[craft.recipeIndex];
    skillId = skill.skillId;
    for (int row = 0; row < 5; ++row) {
        materials[row].itemId = recipe.items6C[row].itemId;
        materials[row].count = recipe.items6C[row].count;
        materials[row].selected = recipe.items6C[row].itemId >= 0 && materialState.materialValues[row] != 0;
    }
    return true;
}

int SelectCraftMaterial(session::ClientSession& session, const int position)
{
    if (position < 0 || position >= kBagSize || !CraftRecipeWindowOpen(session)) {
        return -1;
    }
    auto& craft = session.UiFrame().native.craft;
    auto& materialState = session.UiFrame().native.material;
    auto* const hoverMarks = reinterpret_cast<unsigned char*>(session.UiFrame().native.inventory.slotUseCounts.data());
    const int itemIndex = position + kBagFirst;
    const auto& item = session.WorldScene().playerItems[itemIndex];
    if (item.used == 0 || item.hasDescription == 0 || craft.itemMarks[itemIndex] != 0) {
        return -1;
    }
    int slot = 0;
    while (slot < 6 && craft.selectedSlots[slot] >= 0) {
        ++slot;
    }
    if (slot >= 6) {
        return -1;
    }
    const int count = item.count == 0 ? 1 : item.count;
    const auto& recipe =
        session.WorldScene().playerSkills.skills[craft.skillIndex].recipes8E8[craft.recipeIndex];
    for (int material = 0; material < 5; ++material) {
        const auto& required = recipe.items6C[material];
        if (required.itemId < 0 || materialState.materialValues[material] != 0
            || item.itemId != required.itemId || count < required.count) {
            continue;
        }
        materialState.materialValues[material] = 1;
        craft.selectedSlots[slot] = position;
        craft.selectionImages[slot] = item.imageNo;
        craft.selectionCounts[slot] = ui::detail::WindowCraft_CountRecipeMaterial(session, item.itemId);
        craft.materialIndices[slot] = material;
        craft.itemMarks[itemIndex] = 1;
        hoverMarks[itemIndex] = static_cast<unsigned char>(hoverMarks[itemIndex] + 1);
        return material;
    }
    return -1;
}

namespace {

constexpr ui::ElementId kButtonExecuteId = 26; // WindowCraftElementId::ButtonExecute_26
constexpr ui::ElementId kButtonContinueId = 27; // WindowCraftElementId::ButtonContinue

// Calls the element callback of a native craft window button as a left-click.
ui::WindowInstance* PressButton(session::ClientSession& session, const ui::ElementId elementId)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Craft);
    if (window == nullptr || (window->state & 0x8000u) != 0) {
        return nullptr;
    }
    auto* const element = window->FindElementById(elementId);
    if (element == nullptr || element->mouseCallback == nullptr) {
        return nullptr;
    }
    static_cast<void>(element->mouseCallback(*window, elementId, ui::MouseFlag_LDownEvent));
    return window;
}

} // namespace

bool PressCraftExecute(session::ClientSession& session)
{
    if (!CraftRecipeWindowOpen(session)) {
        return false;
    }
    return PressButton(session, kButtonExecuteId) != nullptr && session.UiFrame().native.craft.selectionMode == 1;
}

bool PressCraftContinue(session::ClientSession& session)
{
    auto& craft = session.UiFrame().native.craft;
    if (craft.selectionMode != 2) {
        return false;
    }
    // 继续 re-initializes by skill: only plain recipes go back to recipe mode (0); 装饰 255/606,
    // 精炼 2025 and 打包 2026 use other modes and are not supported.
    switch (session.WorldScene().playerSkills.skills[craft.skillIndex].skillId) {
    case 255:
    case 606:
    case 2025:
    case 2026:
        return false;
    default:
        break;
    }
    return PressButton(session, kButtonContinueId) != nullptr && CraftRecipeWindowOpen(session);
}


namespace {

bool ItemWorkWindowOpen(session::ClientSession& session)
{
    auto* const window = ui::WindowRuntime_FindInstance(session, ui::WindowId_Craft);
    return window != nullptr && (window->state & 0x8000u) == 0
        && session.UiFrame().native.craft.selectionMode == 3;
}

// Same split as WindowCraft_ClassifyWork: 2 = armor (types 7..14), 1 = weapon, 0 = neither.
int ClassifyRepairItem(const int itemType)
{
    if (itemType >= 7 && itemType <= 14) {
        return 2;
    }
    if ((itemType >= 0 && itemType <= 7) || (itemType >= 70 && itemType <= 79)) {
        return 1;
    }
    return 0;
}

} // namespace

bool ReadItemWork(session::ClientSession& session, int& skillId, int& selected)
{
    if (!ItemWorkWindowOpen(session)) {
        return false;
    }
    const auto& craft = session.UiFrame().native.craft;
    skillId = session.WorldScene().playerSkills.skills[craft.skillIndex].skillId;
    selected = craft.selectedItem >= kBagFirst && craft.selectedItem < kBagFirst + kBagSize
        ? craft.selectedItem - kBagFirst
        : -1;
    return true;
}

// Mirrors the selection-mode-3 branch of WindowCraft_HandleInventory (original 0x00483150),
// minus its 不需鉴定/不可鉴定 chat notices and fail sound.
bool SelectItemWork(session::ClientSession& session, const int position)
{
    if (position < 0 || position >= kBagSize || !ItemWorkWindowOpen(session)) {
        return false;
    }
    auto& craft = session.UiFrame().native.craft;
    if (craft.selectedItem >= 0) {
        return false;
    }
    const int itemIndex = position + kBagFirst;
    const auto& item = session.WorldScene().playerItems[itemIndex];
    if (item.used == 0) {
        return false;
    }
    const auto& skill = session.WorldScene().playerSkills.skills[craft.skillIndex];
    const int maxLevel = skill.level + (session.UiFrame().native.skillOperation.rebirthEnabled != 0 ? 1 : 0);
    switch (skill.skillId) {
    case 219:
    case 2033:
        if (item.hasDescription != 0 || item.level > maxLevel) {
            return false;
        }
        break;
    case 217:
    case 2031:
    case 218:
    case 2032: {
        const bool weaponSkill = skill.skillId == 217 || skill.skillId == 2031;
        const int kind = ClassifyRepairItem(item.itemType);
        if (item.hasDescription == 0 || kind == 0 || (kind == 2) == weaponSkill || item.level > maxLevel) {
            return false;
        }
        break;
    }
    default:
        return false;
    }
    auto* const hoverMarks = reinterpret_cast<unsigned char*>(session.UiFrame().native.inventory.slotUseCounts.data());
    craft.selectedItem = itemIndex;
    craft.selectedImage = item.imageNo;
    craft.selectedCount = ui::detail::WindowCraft_CountRecipeMaterial(session, item.itemId);
    hoverMarks[itemIndex] = static_cast<unsigned char>(hoverMarks[itemIndex] + 1);
    craft.itemMarks[itemIndex] = 1;
    return true;
}

} // namespace cg::tweaks
