#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ssw::prediction {
// A server timestamp advances on the local monotonic clock between heartbeats.
// Stop after four missed heartbeats. Never use client wall time to repair a gap.
struct Clock
{
    double Stamp = 0., Received = 0., LastSample = 0.;
    double Read(double Now) const
    {
        return Stamp > 0. ? Stamp + std::clamp(Now - Received, 0., 8.) : 0.;
    }
    bool Feed(double Time, double Now, double RoundTrip)
    {
        if (!std::isfinite(Time) || !std::isfinite(Now) || !std::isfinite(RoundTrip) ||
            Time <= LastSample || Now < Received) return false;
        const double Estimate = Time + std::clamp(RoundTrip * .5, 0., .25);
        const double Current = Read(Now);
        // A delayed sample must not extend an expired clock.
        if (Estimate + 1. < Current) return false;
        LastSample = Time;
        Stamp = std::max(Current, Estimate);
        Received = Now;
        return true;
    }
};

template<class Vector>
struct Track
{
    double Sent = -1., Received = 0., TransitBaseline = 0., Late = 0., Jitter = 0.;
    Vector Position{}, Velocity{}, Residual{};
    Vector Read(double Now) const
    {
        // Keep the short stop on a stable connection. When packets bunch up,
        // allow one delayed sample plus missed updates before holding position.
        const double Horizon = .30 + std::clamp((Jitter - .04) * 2.5, 0., .40);
        const double Age = std::clamp(Now - Received, 0., Horizon);
        const double T = std::clamp(Age / .18, 0., 1.);
        return Position + Velocity * std::min(Horizon, Age + Late) + Residual * (1. - T*T*(3. - 2.*T));
    }
    template<class Distance>
    bool Feed(double Stamp, double Now, Vector Point, Vector Speed, Distance SquaredDistance)
    {
        if (!std::isfinite(Stamp) || !std::isfinite(Now) || Stamp <= Sent || Now < Received) return false;
        const Vector Previous = Sent < 0. ? Point : Read(Now);
        const bool Snap = Sent < 0. || SquaredDistance(Previous, Point) > 1000.*1000.;
        // The clocks have different origins. Estimate only the additional
        // delay above the fastest arrival, allowing slow drift between clocks.
        const double Transit = Now - Stamp;
        TransitBaseline = Snap ? Transit : std::min(Transit, TransitBaseline + .002 * (Now - Received));
        Late = std::clamp(Transit - TransitBaseline, 0., .25);
        // Decay the peak rather than flickering between deadlines every sample.
        Jitter = Snap ? 0. : std::max(Late, Jitter - .01 * (Now - Received));
        Residual = Snap ? Point - Point : Previous - (Point + Speed * Late);
        Position = Point;
        Velocity = Speed;
        Received = Now;
        Sent = Stamp;
        return true;
    }
};
}
