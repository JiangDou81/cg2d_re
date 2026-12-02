#include "LuaInternal.hpp"
#include "cg/tweaks/ClientTweaks.hpp"
#include "cg/core/m_log.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/session/ClientSession.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

// Global `Tweaks` table for personal client tweaks (personal-tweaks branch only).
//   Tweaks.Get(name)        -> value, or nil + error
//   Tweaks.Set(name, value) -> value actually stored (speeds are clamped), or nil + error
// Names: "noFade" (boolean), "craftSpeed" (number), "gatherSpeed" (number),
//        "combatMode" ("normal" | "fast" | "skip"), "combatSpeed" (integer, fast-mode multiplier).
// Settings are process-wide and in memory only; luaUI/modules/tweaks.lua saves them.
//
// Craft window material auto-pick (policy in luaUI/modules/tweaks.lua):
//   Tweaks.OnCraftReady = function() ... end
//                           called when the craft window is (re)initialized for a recipe
//   Tweaks.CraftRecipe()  -> { skillId = n, materials = { { row, itemId, count, selected }, ... } }
//                            (rows with an item only), or nil when no recipe window is open
//   Tweaks.CraftSelect(i) -> material row (1..5) the item went into, or nil if rejected.
//                            `i` is the Player.items index of a bag item (9..28).
namespace cg::script {

static const char* CombatModeName(const tweaks::CombatMode mode)
{
    switch (mode) {
    case tweaks::CombatMode::Fast: return "fast";
    case tweaks::CombatMode::Skip: return "skip";
    default: return "normal";
    }
}

static int TweaksGet(lua_State* L)
{
    const char* const name = luaL_checkstring(L, 1);
    if (std::strcmp(name, "noFade") == 0) {
        lua_pushboolean(L, tweaks::NoSceneFade());
    } else if (std::strcmp(name, "craftSpeed") == 0) {
        lua_pushnumber(L, tweaks::CraftSpeed());
    } else if (std::strcmp(name, "gatherSpeed") == 0) {
        lua_pushnumber(L, tweaks::GatherSpeed());
    } else if (std::strcmp(name, "combatMode") == 0) {
        lua_pushstring(L, CombatModeName(tweaks::GetCombatMode()));
    } else if (std::strcmp(name, "combatSpeed") == 0) {
        lua_pushinteger(L, tweaks::CombatFastMultiplier());
    } else {
        lua_pushnil(L);
        lua_pushstring(L, "unknown tweak name");
        return 2;
    }
    return 1;
}

static int TweaksSet(lua_State* L)
{
    const char* const name = luaL_checkstring(L, 1);
    if (std::strcmp(name, "noFade") == 0) {
        tweaks::SetNoSceneFade(lua_toboolean(L, 2) != 0);
    } else if (std::strcmp(name, "craftSpeed") == 0) {
        tweaks::SetCraftSpeed(luaL_checknumber(L, 2));
    } else if (std::strcmp(name, "gatherSpeed") == 0) {
        tweaks::SetGatherSpeed(luaL_checknumber(L, 2));
    } else if (std::strcmp(name, "combatMode") == 0) {
        const char* const mode = luaL_checkstring(L, 2);
        if (std::strcmp(mode, "normal") == 0) {
            tweaks::SetCombatMode(tweaks::CombatMode::Normal);
        } else if (std::strcmp(mode, "fast") == 0) {
            tweaks::SetCombatMode(tweaks::CombatMode::Fast);
        } else if (std::strcmp(mode, "skip") == 0) {
            tweaks::SetCombatMode(tweaks::CombatMode::Skip);
        } else {
            lua_pushnil(L);
            lua_pushstring(L, "combatMode must be normal, fast or skip");
            return 2;
        }
    } else if (std::strcmp(name, "combatSpeed") == 0) {
        lua_Number value = luaL_checknumber(L, 2);
        if (!std::isfinite(static_cast<double>(value))) {
            value = tweaks::kDefaultCombatMultiplier;
        }
        const double clamped = std::clamp(static_cast<double>(value),
            static_cast<double>(tweaks::kMinCombatMultiplier), static_cast<double>(tweaks::kMaxCombatMultiplier));
        tweaks::SetCombatFastMultiplier(static_cast<int>(std::lround(clamped)));
    } else {
        lua_pushnil(L);
        lua_pushstring(L, "unknown tweak name");
        return 2;
    }
    lua_settop(L, 1);
    return TweaksGet(L);
}

static int TweaksCraftRecipe(lua_State* L)
{
    int skillId = 0;
    tweaks::CraftRecipeMaterial materials[5];
    if (!tweaks::ReadCraftRecipe(GetLuaConnection(L).Owner(), skillId, materials)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, skillId);
    lua_setfield(L, -2, "skillId");
    lua_createtable(L, 5, 0);
    int n = 0;
    for (int row = 0; row < 5; ++row) {
        if (materials[row].itemId < 0) {
            continue;
        }
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, row + 1);
        lua_setfield(L, -2, "row");
        lua_pushinteger(L, materials[row].itemId);
        lua_setfield(L, -2, "itemId");
        lua_pushinteger(L, materials[row].count);
        lua_setfield(L, -2, "count");
        lua_pushboolean(L, materials[row].selected);
        lua_setfield(L, -2, "selected");
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "materials");
    return 1;
}

static int TweaksCraftSelect(lua_State* L)
{
    const int index = static_cast<int>(luaL_checkinteger(L, 1));
    const int row = tweaks::SelectCraftMaterial(GetLuaConnection(L).Owner(), index - 9);
    if (row < 0) {
        lua_pushnil(L);
    } else {
        lua_pushinteger(L, row + 1);
    }
    return 1;
}

void RegLuaTweaks(lua_State* L)
{
    lua_newtable(L);
    lua_pushcfunction(L, SafeLuaCall<TweaksGet>);
    lua_setfield(L, -2, "Get");
    lua_pushcfunction(L, SafeLuaCall<TweaksSet>);
    lua_setfield(L, -2, "Set");
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftRecipe>);
    lua_setfield(L, -2, "CraftRecipe");
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftSelect>);
    lua_setfield(L, -2, "CraftSelect");
    lua_setglobal(L, "Tweaks");
}

} // namespace cg::script

namespace cg::tweaks {

void OnCraftRecipeReady(session::ClientSession& session)
{
    lua_State* const L = script::GetLuaState(session);
    if (L == nullptr || script::IsLuaShuttingDown(L)) {
        return;
    }
    const int top = lua_gettop(L);
    lua_getglobal(L, "Tweaks");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "OnCraftReady");
        if (lua_isfunction(L, -1) && lua_pcall(L, 0, 0, 0) != 0) {
            m_log_iw(L"[LUA] Tweaks.OnCraftReady error: %hs\n", lua_tostring(L, -1));
        }
    }
    lua_settop(L, top);
}

} // namespace cg::tweaks
