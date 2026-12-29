#include "../../Source/StarshatterWars/AIAgent/ShipTactics.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

using namespace ShipTactics;
static_assert(!RejoinEscort(2500., -400., false));
static_assert(RejoinEscort(2500., 350., false));
static_assert(RejoinEscort(3700., -50., false));
static_assert(RejoinEscort(2000., -300., true));
static_assert(!RejoinEscort(1750., -300., true));
static_assert(CanCoverOnReturn(4300., -280., .8));
static_assert(!CanCoverOnReturn(4300., -280., -.8));
static_assert(!CanCoverOnReturn(5300., -280., .8));
static_assert(!CanCoverOnReturn(3200., 100., .9));
static_assert(CanCoverOnReturn(3100., -100., -.3));
static_assert(CommitRange(0.) == 80000. && CommitRange(11000.) == 11000.);
static_assert(Priority(20001,20000,true,true,true,true) == 0.);
static_assert(Priority(5000,20000,true,false,false,false) > Priority(500,20000,false,true,false,true));
static_assert(Priority(5000,20000,false,false,false,true) > Priority(4900,20000,false,false,false,false));

static_assert(WithSolution(0.,1.) == 0.);
static_assert(WithSolution(4.,1.) > WithSolution(4.1,-1.));
static_assert(WithSolution(4.,1.) < WithSolution(6.,-1.));

static_assert(WithSolution(Priority(0,8000,false,true,true,true),1.) < Priority(8000,8000,true,false,false,false));
static_assert(WithSolution(Priority(0,8000,false,false,true,true),1.) < Priority(8000,8000,false,true,false,false));
static_assert(WithSolution(Priority(0,8000,false,false,false,true),1.) < Priority(8000,8000,false,false,true,false));

static_assert(MissileScore(90,100,500,50,50,2,true)==0.);
static_assert(MissileScore(500,100,500,50,50,2,true)==0.);
static_assert(MissileScore(200,100,500,50,50,0,true)==0.);
static_assert(MissileScore(200,100,500,50,50,2,false)>MissileScore(200,100,500,500,50,2,true));
static_assert(MissileScore(200,100,500,500,500,2,false)>MissileScore(200,100,500,50,500,2,true));
static_assert(LaunchFraction(false,false,2)==.9 && LaunchFraction(true,false,2)==.75);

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
