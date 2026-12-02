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

} // namespace cg::tweaks
