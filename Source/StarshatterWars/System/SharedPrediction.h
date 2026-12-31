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
    double Lead = 0., MeanLate = 0.;
    Vector Position{}, Velocity{}, Residual{}, Acceleration{};
    Vector Project(double Seconds) const
    {
        // Integrate the last observed acceleration for at most 200 ms.
        // Coast at the resulting velocity if the next snapshot is late.
        const double T = std::min(Seconds, .2);
        return Position + Velocity * Seconds + Acceleration * (T * (Seconds - .5*T));
    }
    Vector Read(double Now) const
    {
        // Keep the short stop on a stable connection. When packets bunch up,
        // allow one delayed sample plus missed updates before holding position.
        const double Horizon = .30 + std::clamp((Jitter - .04) * 2.5, 0., .40);
        const double Age = std::clamp(Now - Received, 0., Horizon);
        const double T = std::clamp(Age / .18, 0., 1.);
        return Project(Lead + std::min(Horizon, Age + Late)) + Residual * (1. - T*T*(3. - 2.*T));
    }
    template<class Distance>
    bool Feed(double Stamp, double Now, Vector Point, Vector Speed, Distance SquaredDistance, double RoundTrip = 0., double FrameSeconds = 0.)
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
        const double Interval = Stamp - Sent;
        const bool Timed = RoundTrip > 0. && std::isfinite(RoundTrip);
        // RTT already includes typical jitter. Subtract its running mean so
        // the above per-packet excess isn't added twice. Cap asymmetric links.
        MeanLate = Snap ? 0. : MeanLate + .025*(std::min(Late,.10) - MeanLate);
        // Presentation consumes a snapshot on the first frame after arrival.
        const double Phase = std::isfinite(FrameSeconds) ? .5*std::clamp(FrameSeconds,0.,.04) : 0.;
        const double Target = Timed ? std::clamp(.5*RoundTrip + Phase - MeanLate, 0., .15) : 0.;
        Lead = Snap ? 0. : Lead + std::clamp(Target-Lead, -.01, .01);
        Acceleration = Speed - Speed;
        if (Timed && !Snap && Interval >= .01 && Interval <= .31 &&
            SquaredDistance(Speed,Velocity) <= 400.*400.*Interval*Interval)
            Acceleration = (Speed - Velocity) * (1./Interval);
        Position = Point;
        Velocity = Speed;
        Residual = Snap ? Point - Point : Previous - Project(Lead + Late);
        Received = Now;
        Sent = Stamp;
        return true;
    }
};
}
