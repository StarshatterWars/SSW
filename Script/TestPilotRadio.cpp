#include "TrafficStopRadio.h"
#include <cassert>
#include <iostream>

int main()
{
    using namespace PilotRadio;
    using namespace ssw::traffic;
    int n=0;
    for (auto group: Groups)
    {
        assert(group.First == n && group.Size <= 9);
        n += group.Size;
    }
    assert(n == NavalCount);
    for(unsigned seed=0; seed<100; ++seed)
    {
        const int runner = ContrabandSlot(seed);
        State state;
        assert(TrafficCall(state,state,true)==OnStation);
        assert(TrafficCall(state,state,false)==-1);
        auto step = [&](int slot, double seconds, int expected)
        {
            auto before=state;
            Advance(state,seed,{slot,400.,true,false,seconds});
            assert(TrafficCall(before,state,false)==expected);
            assert(TrafficCall(state,state,false)==-1);
        };
        step((runner+1)%3,1.,Scan);
        step((runner+1)%3,2.,Cleared);
        step(runner,1.,Scan);
        step(runner,1.,-1);
        step(runner,1.,Pursuit);
        State chase=state;
        step(runner,1.,StopEngines);
        step(runner,3.,Detained);
        state=chase;
        step(-1,90.,Escaped);
        state=chase;
        Advance(state,seed,{runner,400.,true,true,1.});
        assert(TrafficCall(chase,state,false)==Harmed);
    }
    std::cout << "32 menu calls and 8 customs transitions across 100 seeds passed\n";
}
