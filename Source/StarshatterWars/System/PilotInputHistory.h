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
        Sample=stamp;
        Ack=ack;
        while(Count && At(0).Id<=ack) {
            Active=At(0);
            Head=(Head+1)%Moves.size();
            --Count;
        }
        if (Active.Id!=ack) Active={};
        const double start=Count?At(0).Time:now-std::clamp(latency,0.,.15);
        double t=std::clamp(start,now-.4,now);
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
