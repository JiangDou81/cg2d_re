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
//   Tweaks.CraftExecute() -> true if crafting started: presses 执行 (recipe mode, all materials
//                            placed, enough MP; otherwise the window's own fail sound)
//   Tweaks.CraftContinue() -> true if the window went back to recipe mode: presses 继续 on a
//                            recipe craft result (not 装饰/精炼/打包)
//   Tweaks.OnCraftResult = function() ... end
//                           called when the craft window shows a craft result
//   Tweaks.MoveItem(from, to) -> true if sent. Moves a whole bag stack onto another bag slot
//                            (Player.items indices 9..28), like dragging it in the bag: the
//                            server merges equal stacks, swaps others, moves into empty slots.
//
// 鉴定/修理 item auto-pick (craft window single-item mode, policy in luaUI/modules/tweaks.lua):
//   Tweaks.OnItemWorkReady = function() ... end
//                           called when the window is (re)initialized for 鉴定/修理/刻印
//   Tweaks.ItemWork()     -> { skillId = n, selected = i or nil } (Player.items index of the
//                            chosen bag item), or nil when no item-work window is open
//   Tweaks.ItemWorkSelect(i) -> true if bag item `i` (9..28) was chosen for 鉴定/修理
//
// Item use (auto-eat policy in luaUI/modules/tweaks.lua):
//   Tweaks.UseItemOnSelf(i) -> true if sent. Uses bag item `i` (9..28) on the player itself,
//                            without the target windows (only items usable outside battle).
//                            false: not usable now (battle/action) or not sent.
//   Tweaks.UseItem(i)     -> true if sent. Uses bag item `i` (9..28) like a double-click (no
//                            target choice; for scripted items such as 空的箱子).
//
// Scripted crafting runs (/batchCraft, policy in luaUI/modules/batchcraft.lua):
//   Tweaks.CraftOpen(itemId) -> true, or nil + "norecipe" | "busy". Opens the craft window for the
//                            player's recipe that makes itemId, like clicking it in the skill window
//   Tweaks.CraftCost()    -> MP the open recipe costs, or nil when no recipe window is open
//   Tweaks.Dialog()       -> { type, buttons, first, lines = { ... } } for an open NPC text or
//                            selection dialog (types 0/1/2), else nil. buttons: 1 OK, 2 cancel,
//                            4 yes, 8 no, 16 back, 32 next. first: index in lines of the first
//                            clickable line (0: none). Lines are GBK strings.
//   Tweaks.DialogReply(button [, line]) -> true if sent: clicks that button, or with button 0
//                            the clickable line `line` (index in lines). Closes the window.
//   Tweaks.Nearby([range]) -> { { x, y, category, index, name }, ... } map objects within range
//                            (default 1) tiles of the player
//   Tweaks.TalkTo(x, y)   -> true if sent: talks to the object on adjacent tile (x, y)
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

static int TweaksMoveItem(lua_State* L)
{
    const int from = static_cast<int>(luaL_checkinteger(L, 1));
    const int to = static_cast<int>(luaL_checkinteger(L, 2));
    constexpr int kBagFirst = 9;
    constexpr int kBagLast = 28;
    if (from < kBagFirst || from > kBagLast || to < kBagFirst || to > kBagLast || from == to) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto result = GetLuaConnection(L).MoveItemStackRequest(from - 1, to - 1, -1);
    lua_pushboolean(L, result == network::SendResult::Queued);
    return 1;
}

static int TweaksItemWork(lua_State* L)
{
    int skillId = 0;
    int selected = -1;
    if (!tweaks::ReadItemWork(GetLuaConnection(L).Owner(), skillId, selected)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, skillId);
    lua_setfield(L, -2, "skillId");
    if (selected >= 0) {
        lua_pushinteger(L, selected + 9);
        lua_setfield(L, -2, "selected");
    }
    return 1;
}

static int TweaksItemWorkSelect(lua_State* L)
{
    const int index = static_cast<int>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, tweaks::SelectItemWork(GetLuaConnection(L).Owner(), index - 9));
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

static int TweaksCraftExecute(lua_State* L)
{
    lua_pushboolean(L, tweaks::PressCraftExecute(GetLuaConnection(L).Owner()));
    return 1;
}

static int TweaksCraftContinue(lua_State* L)
{
    lua_pushboolean(L, tweaks::PressCraftContinue(GetLuaConnection(L).Owner()));
    return 1;
}

static int TweaksUseItemOnSelf(lua_State* L)
{
    const int index = static_cast<int>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, tweaks::UseItemOnSelf(GetLuaConnection(L).Owner(), index - 9));
    return 1;
}

static int TweaksUseItem(lua_State* L)
{
    const int index = static_cast<int>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, tweaks::UseItem(GetLuaConnection(L).Owner(), index - 9));
    return 1;
}

static int TweaksCraftOpen(lua_State* L)
{
    const int itemId = static_cast<int>(luaL_checkinteger(L, 1));
    switch (tweaks::OpenCraftRecipe(GetLuaConnection(L).Owner(), itemId)) {
    case tweaks::CraftOpenResult::Opened:
        lua_pushboolean(L, 1);
        return 1;
    case tweaks::CraftOpenResult::Busy:
        lua_pushnil(L);
        lua_pushstring(L, "busy");
        return 2;
    default:
        lua_pushnil(L);
        lua_pushstring(L, "norecipe");
        return 2;
    }
}

static int TweaksCraftCost(lua_State* L)
{
    const int cost = tweaks::ReadCraftRecipeCost(GetLuaConnection(L).Owner());
    if (cost < 0) {
        lua_pushnil(L);
    } else {
        lua_pushinteger(L, cost);
    }
    return 1;
}

static int TweaksDialog(lua_State* L)
{
    tweaks::NpcDialogInfo info;
    if (!tweaks::ReadNpcDialog(GetLuaConnection(L).Owner(), info)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, info.type);
    lua_setfield(L, -2, "type");
    lua_pushinteger(L, info.buttons);
    lua_setfield(L, -2, "buttons");
    lua_pushinteger(L, info.firstSelectable > 0 ? info.firstSelectable + 1 : 0);
    lua_setfield(L, -2, "first");
    lua_createtable(L, static_cast<int>(info.lines.size()), 0);
    for (std::size_t i = 0; i < info.lines.size(); ++i) {
        lua_pushlstring(L, info.lines[i].data(), info.lines[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "lines");
    return 1;
}

static int TweaksDialogReply(lua_State* L)
{
    const int button = static_cast<int>(luaL_checkinteger(L, 1));
    const int line = static_cast<int>(luaL_optinteger(L, 2, 0));
    lua_pushboolean(L, tweaks::ReplyNpcDialog(GetLuaConnection(L).Owner(), button, line - 1));
    return 1;
}

static int TweaksNearby(lua_State* L)
{
    const int range = static_cast<int>(luaL_optinteger(L, 1, 1));
    std::vector<tweaks::NearbyObject> objects;
    tweaks::ListNearbyObjects(GetLuaConnection(L).Owner(), range, objects);
    lua_createtable(L, static_cast<int>(objects.size()), 0);
    int n = 0;
    for (const auto& object : objects) {
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, object.x);
        lua_setfield(L, -2, "x");
        lua_pushinteger(L, object.y);
        lua_setfield(L, -2, "y");
        lua_pushinteger(L, object.category);
        lua_setfield(L, -2, "category");
        lua_pushinteger(L, object.objectIndex);
        lua_setfield(L, -2, "index");
        lua_pushlstring(L, object.name.data(), object.name.size());
        lua_setfield(L, -2, "name");
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

static int TweaksTalkTo(lua_State* L)
{
    const int x = static_cast<int>(luaL_checkinteger(L, 1));
    const int y = static_cast<int>(luaL_checkinteger(L, 2));
    lua_pushboolean(L, tweaks::TalkTo(GetLuaConnection(L).Owner(), x, y));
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
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftExecute>);
    lua_setfield(L, -2, "CraftExecute");
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftContinue>);
    lua_setfield(L, -2, "CraftContinue");
    lua_pushcfunction(L, SafeLuaCall<TweaksMoveItem>);
    lua_setfield(L, -2, "MoveItem");
    lua_pushcfunction(L, SafeLuaCall<TweaksItemWork>);
    lua_setfield(L, -2, "ItemWork");
    lua_pushcfunction(L, SafeLuaCall<TweaksItemWorkSelect>);
    lua_setfield(L, -2, "ItemWorkSelect");
    lua_pushcfunction(L, SafeLuaCall<TweaksUseItemOnSelf>);
    lua_setfield(L, -2, "UseItemOnSelf");
    lua_pushcfunction(L, SafeLuaCall<TweaksUseItem>);
    lua_setfield(L, -2, "UseItem");
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftOpen>);
    lua_setfield(L, -2, "CraftOpen");
    lua_pushcfunction(L, SafeLuaCall<TweaksCraftCost>);
    lua_setfield(L, -2, "CraftCost");
    lua_pushcfunction(L, SafeLuaCall<TweaksDialog>);
    lua_setfield(L, -2, "Dialog");
    lua_pushcfunction(L, SafeLuaCall<TweaksDialogReply>);
    lua_setfield(L, -2, "DialogReply");
    lua_pushcfunction(L, SafeLuaCall<TweaksNearby>);
    lua_setfield(L, -2, "Nearby");
    lua_pushcfunction(L, SafeLuaCall<TweaksTalkTo>);
    lua_setfield(L, -2, "TalkTo");
    lua_setglobal(L, "Tweaks");
}

} // namespace cg::script

namespace cg::tweaks {

namespace {

// Calls the Lua function stored in Tweaks[field] in the session's UI Lua state, if any.
void CallTweaksHook(session::ClientSession& session, const char* const field)
{
    lua_State* const L = script::GetLuaState(session);
    if (L == nullptr || script::IsLuaShuttingDown(L)) {
        return;
    }
    const int top = lua_gettop(L);
    lua_getglobal(L, "Tweaks");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, field);
        if (lua_isfunction(L, -1) && lua_pcall(L, 0, 0, 0) != 0) {
            m_log_iw(L"[LUA] Tweaks.%hs error: %hs\n", field, lua_tostring(L, -1));
        }
    }
    lua_settop(L, top);
}

} // namespace

void OnCraftRecipeReady(session::ClientSession& session)
{
    CallTweaksHook(session, "OnCraftReady");
}

void OnCraftResult(session::ClientSession& session)
{
    CallTweaksHook(session, "OnCraftResult");
}

void OnItemWorkReady(session::ClientSession& session)
{
    CallTweaksHook(session, "OnItemWorkReady");
}

} // namespace cg::tweaks
