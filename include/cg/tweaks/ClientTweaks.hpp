#pragma once

#include <cstdint>

namespace cg::session { class ClientSession; }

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

} // namespace cg::tweaks
