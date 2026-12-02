#include "LuaInternal.hpp"
#include "cg/tweaks/ClientTweaks.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

// Global `Tweaks` table for personal client tweaks (personal-tweaks branch only).
//   Tweaks.Get(name)        -> value, or nil + error
//   Tweaks.Set(name, value) -> value actually stored (speeds are clamped), or nil + error
// Names: "noFade" (boolean), "craftSpeed" (number), "gatherSpeed" (number),
//        "combatMode" ("normal" | "fast" | "skip"), "combatSpeed" (integer, fast-mode multiplier).
// Settings are process-wide and in memory only; luaUI/modules/tweaks.lua saves them.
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

void RegLuaTweaks(lua_State* L)
{
    lua_newtable(L);
    lua_pushcfunction(L, SafeLuaCall<TweaksGet>);
    lua_setfield(L, -2, "Get");
    lua_pushcfunction(L, SafeLuaCall<TweaksSet>);
    lua_setfield(L, -2, "Set");
    lua_setglobal(L, "Tweaks");
}

} // namespace cg::script
