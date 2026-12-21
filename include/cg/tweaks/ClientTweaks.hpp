#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cg::session { class ClientSession; }
namespace cg::ui { struct WindowInstance; }

// Personal client tweaks (personal-tweaks branch only; never sent upstream).
// Process-wide settings, changed from Lua through the global `Tweaks` table
// (src/script/LuaTweaks.cpp). Default values keep the original client behavior.
namespace cg::tweaks {

inline constexpr double kMinSpeed = 0.1;
inline constexpr double kMaxSpeed = 1000.0;

// true: scene transitions (login into world, map change, battle in/out, logout)
// finish on their first frame instead of playing the fade/slide effect.
bool NoSceneFade() noexcept;
void SetNoSceneFade(bool value) noexcept;

// Speed multipliers for the craft/gather wait. 1 = original, 2 = half the wait.
// Values are clamped to [kMinSpeed, kMaxSpeed].
double CraftSpeed() noexcept;
void SetCraftSpeed(double value) noexcept;
double GatherSpeed() noexcept;
void SetGatherSpeed(double value) noexcept;

// Applies the speed multiplier to a wait in milliseconds.
std::uint32_t ScaleCraftDuration(std::uint32_t durationMs) noexcept;
std::uint32_t ScaleGatherDuration(std::uint32_t durationMs) noexcept;

// Battle animation playback on this client only (the server and other clients are unaffected).
//   Normal: original speed.
//   Fast:   battle actions run CombatFastMultiplier() times per frame.
//   Skip:   each turn's animation (and fighters walking into formation) runs to the end
//           within one frame, with battle sound effects muted.
enum class CombatMode : int { Normal = 0, Fast = 1, Skip = 2 };

inline constexpr int kMinCombatMultiplier = 2;
inline constexpr int kMaxCombatMultiplier = 16;
inline constexpr int kDefaultCombatMultiplier = 4;

CombatMode GetCombatMode() noexcept;
void SetCombatMode(CombatMode mode) noexcept;
// Clamped to [kMinCombatMultiplier, kMaxCombatMultiplier].
int CombatFastMultiplier() noexcept;
void SetCombatFastMultiplier(int value) noexcept;

// Called once per frame at the top of the battle scene handler, before the original
// update pass; runs the extra passes for Fast/Skip (src/tweaks/CombatTweaks.cpp).
void AdvanceBattleAnimation(session::ClientSession& session);
// true: PlaySe should stay silent for this session (Skip mode during battle playback).
bool MuteBattleSoundEffect(session::ClientSession& session) noexcept;

// Craft window material auto-pick (src/tweaks/CraftTweaks.cpp). The picking policy lives in
// Lua (luaUI/modules/tweaks.lua); C++ only reports the recipe and performs single selections.
//
// Called at the end of the craft window's recipe-mode initialization, i.e. when the window
// opens for a recipe and when 执行/继续 resets it for the next item. Calls the Lua function
// stored in `Tweaks.OnCraftReady` (if any) in the session's UI Lua state.
void OnCraftRecipeReady(session::ClientSession& session);
// Called when the craft window shows a craft result (before 执行/继续 starts the next one).
// Calls the Lua function stored in `Tweaks.OnCraftResult` (if any).
void OnCraftResult(session::ClientSession& session);

struct CraftRecipeMaterial {
    int itemId = -1;
    int count = 0;
    bool selected = false; // a bag item is already placed for this material
};

// true when the craft window is open in recipe mode; fills skillId and the five material
// rows (itemId < 0: unused row).
bool ReadCraftRecipe(session::ClientSession& session, int& skillId, CraftRecipeMaterial (&materials)[5]);

// Places the bag item at `position` (0..19) into the first free material slot, with the
// same checks and state changes as double-clicking it in the craft window. Recipe materials
// only (no gems). Returns the material row it fills (0..4), or -1 if it was rejected.
int SelectCraftMaterial(session::ClientSession& session, int position);

// Continuous crafting (连续执行 button, policy in luaUI/modules/tweaks.lua). Both press the
// native button of the craft window, i.e. call its element callback with a left-click, so
// every check, sound and state change is the window's own.
// 执行 in recipe mode: returns true if crafting started (all materials placed, enough MP).
bool PressCraftExecute(session::ClientSession& session);
// 继续 on a recipe craft result: returns true if the window is back in recipe mode.
bool PressCraftContinue(session::ClientSession& session);

// Single-item mode of the craft window (技能 鉴定 219/2033, 武器修理 217/2031, 防具修理 218/2032).
// Called at the end of the item-work initialization, i.e. when the window opens and when
// 继续 resets it after a result. Calls the Lua function stored in `Tweaks.OnItemWorkReady`.
void OnItemWorkReady(session::ClientSession& session);

// true when the craft window is open in item-work mode; skillId is the skill in use and
// selected the bag position (0..19) already chosen, or -1.
bool ReadItemWork(session::ClientSession& session, int& skillId, int& selected);

// Chooses the bag item at `position` (0..19) for 鉴定/修理, with the double-click checks
// of the window (without its chat notice) plus the skill-level check for repair. Only when
// nothing is chosen yet; engraving (220) is not supported. Returns true if it was chosen.
bool SelectItemWork(session::ClientSession& session, int position);

// Item use on the player without the target windows (src/tweaks/ItemUseTweaks.cpp).
// Uses the bag item at `position` (0..19) on the player itself: sends the item use start (Ak),
// the target choice "player" (mjCv 0) and the item use (iVfo row 0), like double-clicking it
// and picking yourself in both target windows. Only for items usable outside battle.
// Returns true if all three were sent.
bool UseItemOnSelf(session::ClientSession& session, int position);
// Uses bag item `position` (0..19) like a plain double-click: only the item-use request (Ak), no
// target choice. For items the server handles at once, e.g. scripted items (IuMs) such as the
// material boxes; an item that asks for a target opens the target window as usual.
// Same conditions as the double-click. Returns true if sent.
bool UseItem(session::ClientSession& session, int position);
// Drops bag item `position` (0..19) on the ground, like dragging it out of the bag window: sends the
// drop request (QpfE) at the player's tile; the server places it on a free tile nearby or refuses.
// Not while the player is in an action that blocks it or during a scene transition. Returns true if sent.
bool DropItem(session::ClientSession& session, int position);
// Called by the item-use target reply handlers (LY text targets, nFV attribute targets); true
// when the reply answers a UseItemOnSelf request and must be dropped (it would open a window).
bool ConsumeItemTextTargetReply(session::ClientSession& session);
bool ConsumeItemAttributeTargetReply(session::ClientSession& session);

// Trade window "交易所有物品" button and auto-confirm (src/tweaks/TradeTweaks.cpp).
// Called at the end of every trade window update; value -1 is the window's first update.
void OnTradeWindowUpdate(ui::WindowInstance& window, std::int32_t value);

// Scripted trading (cooperative crafting, policy in luaUI/modules/cocraft.lua).
// Turns toward the player on tile (x, y) (adjacent, or 2 tiles in one of the 8 directions) and
// sends the trade request, like the trade shortcut. False if not sent (busy, 500 ms gate, range).
bool StartTrade(session::ClientSession& session, int x, int y);
struct TradeInfo {
    std::string partner; // GBK
    int own = 0;         // 0 nothing offered, 1 offered, 2 confirmed
    int other = 0;       // same for the other side
    int phase = 0;       // 0 item selection, 3 both offers shown
};
// True while the trade window is open.
bool ReadTrade(session::ClientSession& session, TradeInfo& info);
// Puts the bag items at `positions` (0..19) into the offer (skipping untradeable ones), sends the
// offer and turns on auto-confirm (confirms once the other side has offered). Only before our
// offer is sent. `gold` > 0 offers that much gold too. Returns the number of items offered, or -1 if
// nothing was sent.
int OfferTrade(session::ClientSession& session, const std::vector<int>& positions, int gold = 0);
// Closes the trade window, which cancels the trade. False if it is not open.
bool CancelTrade(session::ClientSession& session);
// The 允许交易 option of the status bar (player option bit 0x20): others can trade with us only when on.
bool TradeAllowed(session::ClientSession& session);
// Turns it on or off like its status bar button (only sends when it differs). True if it is (or was sent) so.
bool SetTradeAllowed(session::ClientSession& session, bool allowed);
// The trade target list (window 44, 请选择对象) the server sends for a trade request: true while open.
bool ReadTradeTargets(session::ClientSession& session, std::vector<std::string>& names);
// Picks the row named `gbkName` like a click: sends the choice and opens the trade window. False if absent.
bool SelectTradeTarget(session::ClientSession& session, const std::string& gbkName);

// Turns the player toward tile (x, y), adjacent or 2 tiles away in a straight line or an exact
// diagonal, and tells the server (src/tweaks/AutomationTweaks.cpp). False if out of range.
bool FaceTile(session::ClientSession& session, int x, int y);

// Local message transport between clients (src/tweaks/IpcTweaks.cpp): one non-blocking UDP
// socket per session on 127.0.0.1. OpenIpc returns its port (opening it the first time), 0 on error.
inline constexpr std::size_t kIpcMaxMessage = 60000;
struct IpcMessage {
    int port = 0;     // sender's port
    std::string data;
};
int OpenIpc(session::ClientSession& session);
unsigned long IpcProcessId() noexcept;
bool SendIpc(session::ClientSession& session, int port, const std::string& data);
// Appends every datagram waiting on the socket (at most 256 per call).
void ReceiveIpc(session::ClientSession& session, std::vector<IpcMessage>& out);

// Shop window quantity shortcuts (src/tweaks/ShopTweaks.cpp), buy and item exchange modes only.
// Called at the top of the -/+ button handlers with the row's item index: right-click + sets
// the largest accepted quantity, right-click - sets 0, Ctrl+click changes it by 10. Returns
// true when it handled the event (the handler then returns 1); `refresh` redraws the window.
using ShopRefreshFn = void (*)(ui::WindowInstance&);
bool HandleShopQuantityButton(ui::WindowInstance& window, std::int32_t row, std::int32_t state, bool increase,
    ShopRefreshFn refresh);
// Called after the -/+ handlers set their hover hint; appends the shortcut help to it.
void DecorateShopQuantityHint(ui::WindowInstance& window, std::int32_t state, bool increase);

// Scripted crafting runs (/batchCraft; src/tweaks/AutomationTweaks.cpp). Policy in Lua.
enum class CraftOpenResult : int { Opened = 0, NoRecipe = 1, Busy = 2 };
// Opens the craft window for the player's recipe that makes `itemId`, like clicking that recipe
// in the skill window (same checks). Opened also when it is already open for that recipe.
CraftOpenResult OpenCraftRecipe(session::ClientSession& session, int itemId);
// MP the open recipe costs (as the window checks it), or -1 when no recipe window is open.
int ReadCraftRecipeCost(session::ClientSession& session);

// The NPC text/selection dialog (types 0, 1, 2) once its window is open (window 37, or 36).
// See docs/batchcraft.md in the game folder.
struct NpcDialogInfo {
    int type = -1;
    int buttons = 0;          // bit mask: 1 OK, 2 cancel, 4 yes, 8 no, 16 back, 32 next
    int firstSelectable = 0;  // first line that can be clicked (0: none)
    std::vector<std::string> lines; // GBK
};
bool ReadNpcDialog(session::ClientSession& session, NpcDialogInfo& info);
// Answers it as a click: `button` (one bit of the mask), or with button 0 the line `row`
// (0-based index into lines, at or after firstSelectable). Closes the window. True if sent.
bool ReplyNpcDialog(session::ClientSession& session, int button, int row);

// Whatever NPC window the server opened last (npcDialog: any window type, e.g. 27 the exchange
// choice and 28 the item exchange shop of the bar-pressing NPCs). type -1: none.
struct NpcWindowInfo {
    int type = -1;
    int request = 0;   // the server's sequence number for the reply
    int target = 0;    // the NPC's object index
    int currencyItemId = 0;          // type 28: the item paid with
    std::vector<std::string> items;  // types 6 and 28: names of the items offered (GBK), row order
    std::vector<int> prices;         // types 6 and 28: price of each row (type 6: gold)
    struct SellRow {
        int slot = 0;      // wire bag slot 8..27 (Player.items index - 1)
        int count = 0;     // the server's count field for the row
        int maximum = 0;   // most units the row sells at once (the native window's default choice)
        int price = 0;     // gold per unit
        bool allowed = false; // false: the NPC does not buy this item
        std::string name;  // GBK
    };
    std::vector<SellRow> sell;       // type 7: the bag items offered, as the sell window lists them
};
bool ReadNpcWindow(session::ClientSession& session, NpcWindowInfo& info);
// Sends `gbkText` as the reply to that window with `button` (0 for a choice or a list), as the
// window's own click would, and closes the shop choice / shop window (52, 53) if open. True if sent.
bool ReplyNpcWindow(session::ClientSession& session, int button, const std::string& gbkText);

struct NearbyObject {
    int x = 0;
    int y = 0;
    int category = 0;
    int objectIndex = 0;
    std::string name; // GBK
};
// Map objects (characters, NPCs, ground items) within `range` tiles of the player.
void ListNearbyObjects(session::ClientSession& session, int range, std::vector<NearbyObject>& out);
// Talks to the object on the adjacent tile (x, y), like clicking it: turns toward it first (the
// server talks to what the character faces), then sends the talk request. True if sent.
bool TalkTo(session::ClientSession& session, int x, int y);
// Sends a chat line (GBK) as if typed, e.g. a server command such as /bank. True if sent.
bool SendChatLine(session::ClientSession& session, const std::string& gbkText);

// The bank window (window 41) shows one page of 20 slots; the server sends no item ids, only
// image, count, name, memo and description.
struct BankItem {
    bool used = false;
    int imageNo = 0;
    int count = 0;
    std::string name; // GBK
    std::string memo; // GBK
    std::string description; // GBK, lines joined with '\n'
};
// The 20 slots of the page shown, while the bank window is open.
bool ReadBank(session::ClientSession& session, std::vector<BankItem>& items);
// Asks the server for bank page `page` (1-based), like the page buttons. True if sent.
bool SelectBankPage(session::ClientSession& session, int page);
// Moves items like dragging them in the bank window: source/target are bag slots 8..27 or bank
// slots 100..119 of the page shown (bag<->bank, or bank<->bank on that page); amount -1 for the
// whole stack. True if sent.
bool MoveBankItem(session::ClientSession& session, int source, int target, int amount);

// Windows always open at their default (Ctrl+F12) position (src/tweaks/WindowTweaks.cpp).
// Called when a window starts its opening animation; does nothing if it is already open.
void ResetWindowOpenPosition(session::ClientSession& session, std::int32_t id);

} // namespace cg::tweaks
