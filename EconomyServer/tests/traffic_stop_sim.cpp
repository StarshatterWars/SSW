// Exercise the shared flight policy without Unreal, sockets or a renderer.
#include "TrafficStop.h"
#include <cassert>
#include <cmath>
#include <iostream>

using namespace ssw::traffic;

int main() {
    int slots = 0, runs = 0;
    for (unsigned seed = 1; seed <= 100; ++seed) {
        const int runner = ContrabandSlot(seed);
        slots |= 1 << runner;
        for (int hz : {10, 30, 60, 120}) {
            const double dt = 1. / hz;
            State state;
            for (int i = 0; i < 3; ++i) {
                const int target = (runner + 1 + i) % 3;
                for (int frame = 0; frame < hz * 3 - 1; ++frame)
                    Advance(state, seed, {target, 1500., true, false, dt});
                assert(state.phase == Phase::Inspect);
                Advance(state, seed, {target, 1501., true, false, dt});
                assert(state.held == 0);
                for (int frame = 0; frame <= hz * 3 && state.phase == Phase::Inspect; ++frame)
                    Advance(state, seed, {target, 1500., true, false, dt});
                if (target != runner) assert(state.clearMask & (1 << target));
            }
            assert(state.phase == Phase::Pursue && state.clearMask == (7 ^ (1 << runner)));
            // Idealised straight-line catch, not a benchmark of the aircraft flight model.
            double separation = 1500.;
            while (state.phase == Phase::Pursue) {
                separation = std::max(300., separation - (140. - 95.) * dt);
                Advance(state, seed, {runner, separation, true, false, dt});
            }
            assert(state.phase == Phase::Return && state.pursuit > 26 && state.pursuit < 27);
            State late;
            late.phase = Phase::Pursue;
            late.pursuit = 89.5;
            late.held = 3.5;
            late.scanning = runner;
            Advance(late, seed, {runner, 500., true, false, .5});
            assert(late.phase == Phase::Escape);
            State harm;
            Advance(harm, seed, {-1, 0., false, true, dt});
            assert(harm.phase == Phase::Harm);
            ++runs;
        }
    }
    assert(slots == 7);
    assert(Standing(99, Phase::Return) == 100 && Standing(-99, Phase::Harm) == -100);
    std::cout << "PASS " << runs << " pursuit simulations, three slots, 10-120 Hz, deadline and standing bounds\n";
}
