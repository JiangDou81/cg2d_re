#include "cg/tweaks/ClientTweaks.hpp"

#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/session/ClientSession.hpp"

#include <algorithm>

// Battle animation speed-up / skip (personal-tweaks branch only).
//
// Battle playback is driven entirely by YobiUpdateAll_404C50: animation frames, movement
// and waits count update calls, not wall-clock time. Running extra update passes per
// frame therefore plays the same sequence faster. Anything the extra passes queue for
// drawing is discarded, so only the original pass of the frame is shown.
namespace cg::tweaks {

namespace {

constexpr std::int32_t kBattleSceneType = 10;
constexpr std::int32_t kStateEnterFormation = 3;
constexpr std::int32_t kStateCommandInput = 4;
constexpr std::int32_t kStatePlayTurn = 6;
// Skip mode: upper bound of passes per frame; an unfinished turn continues next frame.
constexpr int kSkipPassLimit = 5000;

CombatMode gCombatMode = CombatMode::Normal;
int gCombatFastMultiplier = kDefaultCombatMultiplier;

bool IsBattlePlayback(session::ClientSession& session) noexcept
{
    const auto& scene = session.WorldScene();
    return scene.sceneType == kBattleSceneType
        && (scene.sceneState == kStateEnterFormation || scene.sceneState == kStatePlayTurn);
}

} // namespace

CombatMode GetCombatMode() noexcept { return gCombatMode; }

void SetCombatMode(const CombatMode mode) noexcept
{
    switch (mode) {
    case CombatMode::Normal:
    case CombatMode::Fast:
    case CombatMode::Skip:
        gCombatMode = mode;
        break;
    default:
        gCombatMode = CombatMode::Normal;
        break;
    }
}

int CombatFastMultiplier() noexcept { return gCombatFastMultiplier; }

void SetCombatFastMultiplier(const int value) noexcept
{
    gCombatFastMultiplier = std::clamp(value, kMinCombatMultiplier, kMaxCombatMultiplier);
}

void AdvanceBattleAnimation(session::ClientSession& session)
{
    const CombatMode mode = gCombatMode;
    if (mode == CombatMode::Normal || !IsBattlePlayback(session)) {
        return;
    }
    const int passes = mode == CombatMode::Skip ? kSkipPassLimit : gCombatFastMultiplier - 1;
    const auto graphicCount = render::gGraphicQueue.count;
    const auto textCount = render::gTextQueue.count;
    for (int pass = 0; pass < passes && IsBattlePlayback(session); ++pass) {
        static_cast<void>(yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(yobi::SortBattleActions_405C30(session));
        render::gGraphicQueue.count = graphicCount;
        render::gTextQueue.count = textCount;
    }
}

bool MuteBattleSoundEffect(session::ClientSession& session) noexcept
{
    if (gCombatMode != CombatMode::Skip) {
        return false;
    }
    // Everything in battle except command input (state 4), where the UI makes sounds,
    // and the scene enter/exit states (0, 1, 7+). States 2 and 5 are covered because the
    // frame that finishes a turn still runs one original update pass after the state moved on.
    const auto& scene = session.WorldScene();
    return scene.sceneType == kBattleSceneType
        && scene.sceneState >= 2 && scene.sceneState <= kStatePlayTurn
        && scene.sceneState != kStateCommandInput;
}

} // namespace cg::tweaks
