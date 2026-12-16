#pragma once
#include <array>
#include <cstdint>

namespace ssw::crew {
// Three reliefs per post. Only the current watch occupies the physical post.
// Slots 0-5 correspond to paired deck 11, deck 12 and stair patrols on Orion.
enum class Activity { Patrol, Inspect, StandWatch, Relief, Eat, Sleep, Exercise, Socialize, Play, Wait };
inline constexpr std::array<const char*, 10> names{
    "Patrol","Inspect","StandWatch","Relief","Eat","Sleep","Exercise","Socialize","Play","Wait"};
struct Routine { Activity activity; int dwell; bool onDuty; };
inline Routine plan(std::int64_t seconds, int post, int relief, bool manticore)
{
    if (seconds < 0 || post < 0 || post >= 6 || relief < 0 || relief >= 3)
        return {Activity::Wait, 3, false};
    const int day = (int(seconds % 86400) + (manticore ? 900 : 0) + post * 120 + (3-relief)*28800) % 86400;
    if (day < 300) return {Activity::Relief, 4, true};
    if (day < 28800)
    {
        const int phase = (day / 600 + post) % 4;
        if (phase == 1) return {Activity::Inspect, 5, true};
        if (phase == 3) return {Activity::StandWatch, 7, true};
        return {Activity::Patrol, 3, true};
    }
    if (day >= 57600) return {Activity::Sleep, 0, false};
    if (day < 32400 || day >= 54000) return {Activity::Eat, 0, false};
    if (day < 36000) return {Activity::Exercise, 0, false};
    return {(day / 3600 + post) % 2 ? Activity::Socialize : Activity::Play, 0, false};
}
}
