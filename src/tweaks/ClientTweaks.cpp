#include "cg/tweaks/ClientTweaks.hpp"

#include <algorithm>
#include <cmath>

namespace cg::tweaks {

namespace {

bool gNoSceneFade = false;
double gCraftSpeed = 1.0;
double gGatherSpeed = 1.0;

double ClampSpeed(const double value) noexcept
{
    if (!std::isfinite(value)) {
        return 1.0;
    }
    return std::clamp(value, kMinSpeed, kMaxSpeed);
}

std::uint32_t Scale(const std::uint32_t durationMs, const double speed) noexcept
{
    if (speed == 1.0) {
        return durationMs;
    }
    // speed >= kMinSpeed keeps the result within 10x of a uint32 wait; clamp anyway.
    const double scaled = std::round(static_cast<double>(durationMs) / speed);
    return static_cast<std::uint32_t>(std::clamp(scaled, 0.0, 4294967295.0));
}

} // namespace

bool NoSceneFade() noexcept { return gNoSceneFade; }
void SetNoSceneFade(const bool value) noexcept { gNoSceneFade = value; }

double CraftSpeed() noexcept { return gCraftSpeed; }
void SetCraftSpeed(const double value) noexcept { gCraftSpeed = ClampSpeed(value); }
double GatherSpeed() noexcept { return gGatherSpeed; }
void SetGatherSpeed(const double value) noexcept { gGatherSpeed = ClampSpeed(value); }

std::uint32_t ScaleCraftDuration(const std::uint32_t durationMs) noexcept { return Scale(durationMs, gCraftSpeed); }
std::uint32_t ScaleGatherDuration(const std::uint32_t durationMs) noexcept { return Scale(durationMs, gGatherSpeed); }

} // namespace cg::tweaks
