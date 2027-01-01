#pragma once

// Pure simulation policy. Slot numbers are stable across a worker handoff.
namespace ssw::traffic {
enum class Phase { Inspect, Pursue, Return, Harm, Escape };
struct State {
    Phase phase = Phase::Inspect;
    int clearMask = 0;
    int scanning = -1;
    double held = 0;
    double pursuit = 0;
};
struct Sample {
    int slot;                 // -1 if no traffic contact is targeted
    double metres;
    bool powered;
    bool harmed;              // damage to any protected transport
    double seconds;
};
inline int ContrabandSlot(unsigned seed) {
    return ((seed ^ (seed >> 16)) * 2654435761u) % 3u;
}
inline void Advance(State& state, unsigned seed, const Sample& sample) {
    if (state.phase != Phase::Inspect && state.phase != Phase::Pursue) return;
    if (sample.harmed) { state.phase = Phase::Harm; return; }
    const bool chase = state.phase == Phase::Pursue;
    if (chase && (state.pursuit += sample.seconds) >= 90.) {
        state.phase = Phase::Escape;
        return;
    }
    const int slot = sample.slot;
    const int suspect = ContrabandSlot(seed);
    if (!sample.powered || slot < 0 || slot > 2 || (state.clearMask & (1 << slot)) ||
        (chase && slot != suspect) || !(sample.metres >= 0 && sample.metres <= (chase ? 500. : 1500.))) {
        state.scanning = -1;
        state.held = 0;
        return;
    }
    if (state.scanning != slot) state.held = 0;
    state.scanning = slot;
    state.held += sample.seconds;
    if (state.held < (chase ? 4. : 3.)) return;
    state.scanning = -1;
    state.held = 0;
    if (chase) state.phase = Phase::Return;
    else if (slot == suspect) state.phase = Phase::Pursue;
    else state.clearMask |= 1 << slot;
}
inline int Standing(int current, Phase outcome) {
    const int value = current + (outcome == Phase::Return ? 2 : outcome == Phase::Harm ? -5 :
                                 outcome == Phase::Escape ? -1 : 0);
    return value > 100 ? 100 : value < -100 ? -100 : value;
}
}
