#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ssw::prediction {
// Client-local time only. Timestamps and integration durations never enter a control RPC.
struct Move {
    std::int64_t Id=0;
    double Time=0.;
    std::uint64_t Axes=0;
    std::uint8_t Throttle=0;
};
struct InputHistory {
    std::array<Move,16> Moves{};
    unsigned Head=0, Count=0;
    Move Active{};
    std::int64_t Ack=0;
    double Sample=-1.;
    double Received=-1., Horizon=0.;
    const Move& At(unsigned index) const { return Moves[(Head+index)%Moves.size()]; }
    bool Push(Move m) {
        if (!std::isfinite(m.Time) || m.Id<=Ack ||
            (Count && (m.Id<=At(Count-1).Id || m.Time<At(Count-1).Time))) return false;
        if (Count==Moves.size()) { Head=(Head+1)%Moves.size(); --Count; }
        Moves[(Head+Count++)%Moves.size()]=m;
        return true;
    }
    // Called once per authoritative snapshot, never on intermediate render frames.
    template<class Step>
    bool Replay(std::int64_t ack,double stamp,double now,double latency,Step step) {
        if (ack<Ack || stamp<=Sample || !std::isfinite(now) || !std::isfinite(stamp) ||
            !std::isfinite(latency)) return false;
        const double elapsed=now-Received;
        const double interval=stamp-Sample;
        // A late snapshot is still useful for clock alignment after Present stops
        // extrapolating. Never turn a full round trip of pending controls into
        // one-way prediction time when a batch finally arrives.
        const bool established=Received>=0. && Ack>0;
        const bool continuous=established && elapsed>=0. && elapsed<=1. && interval<=1. &&
            ((elapsed<=.4 && interval<=.5) || (Count && At(Count-1).Id>ack));
        if (Received>=0. && elapsed<0.) return false;
        Sample=stamp;
        Received=now;
        Ack=ack;
        while(Count && At(0).Id<=ack) {
            Active=At(0);
            Head=(Head+1)%Moves.size();
            --Count;
        }
        if (Active.Id!=ack) Active={};
        // The oldest pending input jumps whenever acknowledgements arrive in batches.
        // Advance the prior presentation clock using timestamp differences only:
        // server stamp + horizon advances by local elapsed time, regardless of jitter.
        // Ease toward the input backlog by at most 25 ms per second. Reset after
        // long outages, before the first applied control, and on a new hull/region.
        const double backlog=Count?std::clamp(now-At(0).Time,0.,.4):std::clamp(latency,0.,.15);
        if (continuous) {
            // Backlog includes the outbound trip. Aim for the age of the incoming
            // state plus half a 20 Hz control step when a ping estimate exists.
            const double target=latency>0.?std::min(backlog,latency+.025):backlog;
            const double carried=Horizon+elapsed-interval;
            const double slew=.025*elapsed;
            Horizon=std::clamp(carried+std::clamp(target-carried,-slew,slew),0.,.4);
        } else if (established && Count) {
            Horizon=latency>0.?std::min(backlog,latency+.025):backlog*.5;
        } else Horizon=backlog;
        double t=now-Horizon;
        auto command=Active;
        for(unsigned i=0;i<Count;++i) {
            const auto& next=At(i);
            const double end=std::clamp(next.Time,t,now);
            if(end>t) step(command,end-t);
            t=end;
            command=next;
        }
        if(now>t) step(command,now-t);
        return true;
    }
    Move Latest() const {return Count?At(Count-1):Active;}
};
}
