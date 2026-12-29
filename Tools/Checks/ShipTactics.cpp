#include "../../Source/StarshatterWars/AIAgent/ShipTactics.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

using namespace ShipTactics;
static_assert(CommitRange(0.) == 80000. && CommitRange(11000.) == 11000.);
static_assert(Priority(20001,20000,true,true,true,true) == 0.);
static_assert(Priority(5000,20000,true,false,false,false) > Priority(500,20000,false,true,false,true));
static_assert(Priority(5000,20000,false,false,false,true) > Priority(4900,20000,false,false,false,false));

struct Point {
    double X;
    Point operator-(Point B) const { return {X-B.X}; }
    double SizeSquared() const { return X*X; }
};
struct Ship { Point GetLocation() const { return {0}; } };
struct Round {
    int Life, Eta;
    bool Direct;
    Point Location;
    int GetLife() const { return Life; }
    int GetEta() const { return Eta; }
    bool IsTracking(Ship*) const { return Direct; }
    Point GetLocation() const { return Location; }
};

int main()
{
    assert(LeadSeconds(1e6,0,0,1000,1000) == 1.);
    assert(LeadSeconds(1e6,0,0,1000,999) == 0.);
    assert(LeadSeconds(1e6,1e6,1e6,1000,3000) == 0.);
    assert(LeadSeconds(1e6,0,4e6,1000,3000) == 0.);
    assert(LeadSeconds(1e6,0,0,0,3000) == 0.);
    int trajectories = 0;
    for (int x=-400;x<=400;x+=40)
        for (int y=-400;y<=400;y+=40) {
            const double t = LeadSeconds(1e6,1000.*x,x*x+y*y,1000.,3000.);
            assert(t>0 && std::abs(std::hypot(1000.+x*t,y*t)-1000.*t)<1e-7);
            ++trajectories;
        }

    Ship observer;
    Round tracks[]={{1,2,true,{1000}},{1,5,true,{300}},{1,1,false,{200}},
                    {0,1,true,{150}},{1,2,true,{2000}}};
    std::array<int,5> order={0,1,2,3,4};
    int permutations=0;
    do {
        Round* chosen=nullptr;
        for (int i:order)
            if (MoreUrgent(&tracks[i],chosen,&observer)) chosen=&tracks[i];
        assert(chosen==tracks);
        ++permutations;
    } while (std::next_permutation(order.begin(),order.end()));
    std::printf("Passed %d intercept trajectories and %d missile orderings, range and priority checks\n",trajectories,permutations);
}
