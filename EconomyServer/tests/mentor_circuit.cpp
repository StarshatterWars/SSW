#include "MentorCircuit.h"
#include <algorithm>
#include <cassert>
#include <initializer_list>
#include <cstdio>
using namespace MentorCircuit;

int main()
{
    constexpr Action expected[]={Action::StopAndLaunch,Action::WaveOff,Action::StopAndLaunch,Action::TouchAndGo,Action::Park};
    for(int pass=0;pass<5;++pass)
    {
        const auto mode=Next(pass);
        assert(mode==expected[pass]);
        if(mode==Action::WaveOff) continue;
        for(double side:{-1.,1.})
        {
            auto prev=Sample(mode,0.,side);
            assert(prev.forward==-30 && prev.right==side*32 && prev.speed==EntrySpeed);
            int stopped=0;
            for(int n=1;n<=30000 && !prev.done;++n)
            {
                auto p=Sample(mode,n*.001,side);
                const auto step=std::hypot(p.forward-prev.forward,p.right-prev.right)*1000.;
                // The last launch sample may be a fraction of one millisecond.
                if(p.done && p.speed>0) assert(step<=p.speed+.001);
                else assert(std::abs(step-p.speed)<.1);
                assert(p.forward>=prev.forward-1e-8 && side*p.right>=32. && side*p.right<=106.001);
                assert(side*p.right<=69 || (p.forward>42 && p.forward<132));
                if(p.speed<.001) ++stopped;
                prev=p;
            }
            assert(prev.done);
            if(mode==Action::Park) assert(prev.forward==87 && prev.right==106.*side && prev.speed==0);
            else
            {
                assert(prev.forward>440 && prev.speed>=165 && prev.right==32*side);
                assert(mode==Action::TouchAndGo ? stopped==0 : stopped>=3000);
            }
        }
    }
    for(double scale:{1.,2.}) for(double side:{-1.,1.})
    {
        // Unreal static mesh bounds in metres at catalog scale. Include pivot offsets.
        const double halfSpan=scale==1. ? 9.0 : 40.;
        const double nose=scale==1. ? 12.1 : 53.3;
        const double tail=scale==1. ? 12.1 : 41.5;
        double clearance=1e6;
        for(int n=0;n<5000;++n)
        for(auto p:{Departure(n*.01,side,scale), Sample(Action::Park,n*.01,side,scale)})
        {
            // Test full box perimeter, not only the centre path, in each lane.
            for(int j=0;j<=100;++j)
            for(int edge=0;edge<4;++edge)
            {
                const double x=edge<2 ? (edge==0 ? nose : -tail) : -tail+(nose+tail)*j/100.;
                const double y=edge<2 ? halfSpan*(j/50.-1.) : (edge==2 ? halfSpan : -halfSpan);
                const double f=p.forward+x*std::cos(p.yaw)-y*std::sin(p.yaw);
                const double r=side*(p.right+x*std::sin(p.yaw)+y*std::cos(p.yaw));
                double gap=std::min(r,136.*scale-r);
                if(r>=73.*scale) gap=std::min(gap,std::min(f-40.*scale,134.*scale-f));
                clearance=std::min(clearance,gap);
            }
        }
        std::printf("scale %.0f, side %.0f, minimum plan margin %.2f m\n",scale,side,clearance);
        std::fflush(stdout);
        assert(clearance>0);
        const auto parked=Sample(Action::Park,60.,side,scale);
        const auto start=Departure(0.,side,scale);
        assert(parked.forward==start.forward && parked.right==start.right && start.speed==0);
        for(int n=0;n<=5000;++n)
        {
            const auto a=Departure(n*.01,side,scale);
            assert(side*a.right>=32.*scale-.001 && side*a.right<=106.*scale);
            if (side*a.right>=69.*scale) assert(a.forward>42.*scale && a.forward<132.*scale);
        }
        const auto end=Departure(50.,side,scale);
        assert(end.done && end.speed==0 && std::abs(end.forward-116.*scale)<.001 && std::abs(end.yaw)<.001);
    }
    puts("Mentor passes both lanes, normal stops, foul-deck sequence, touch-and-go and parking.");
}
