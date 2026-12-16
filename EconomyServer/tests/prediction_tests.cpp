#include "../../Source/StarshatterWars/System/SharedPrediction.h"
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <random>
#include <vector>
#include <utility>

static void check(bool ok) { if (!ok) std::abort(); }
int main(int argc, char** argv)
{
    using namespace ssw::prediction;
    Clock server;
    if (argc == 2 && std::string_view(argv[1]) == "--samples") {
        double utc, now, rtt, last = 0.;
        int count = 0;
        while (std::cin >> utc >> now >> rtt) {
            if (count == 3) {
                check(now - last >= 10.);
                check(server.Read(now) == server.Read(last + 8.));
                check(utc > server.Read(now));
            }
            check(server.Feed(utc, now, rtt));
            check(server.Read(now) >= utc && server.Read(now) < utc + 1.1);
            last = now;
            ++count;
        }
        check(count == 5);
        return 0;
    }
    check(server.Read(4.)==0.);
    check(server.Feed(1000.,1.,.1));
    check(server.Read(2.)>1001.);
    check(!server.Feed(1000.,1.1,.2));
    check(!server.Feed(999.,3.,.1));
    check(server.Read(40.)==server.Read(10.));
    check(!server.Feed(1002.,41.,.1));
    check(server.Feed(1050.,42.,0.) && server.Read(42.)==1050.);
    Track<double> ship;
    auto d=[](double a,double b){return (a-b)*(a-b);};
    check(ship.Feed(0,0,0,100,d));
    check(std::abs(ship.Read(.05)-5.)<1e-6);
    check(ship.Feed(.1,.14,10,100,d));
    check(std::abs(ship.Read(.14)-14.)<1e-6);
    check(!ship.Feed(.09,.15,9,100,d));
    check(!ship.Feed(.1,.19,10,100,d));
    check(std::abs(ship.Read(2.)-40.)<1e-6);
    check(ship.Feed(2.,2.,200,100,d));
    check(std::abs(ship.Read(2.)-40.)<1e-6);
    check(std::abs(ship.Read(2.19)-219.)<1e-6);
    check(ship.Feed(3.,3.,5000.,0.,d) && ship.Read(3.)==5000.);
    for (int hz : {30,60,120}) {
        Track<double> run;
        double last=0.;
        for (int i=0;i<hz*10;++i) {
            const double t=double(i)/hz;
            if(i%(hz/10)==0) run.Feed(t,t,t*100,100,d);
            const double value=run.Read(t);
            check(value>=last && std::abs(value-t*100)<1e-5);
            last=value;
        }

        // Two minutes at 10 snapshots/sec with 80-160 ms one-way delay,
        // deterministic packet loss and a clock origin independent of the client.
        std::mt19937 rng(242);
        std::vector<std::pair<double,double>> packets;
        for (int i=0; i<1200; ++i) {
            if (rng()%100 < 5) continue;
            const double t=i*.1;
            packets.emplace_back(t+.08+(rng()%81)*.001,t);
        }
        std::sort(packets.begin(),packets.end());
        Track<double> delayed;
        std::size_t index=0;
        double previous=0.;
        int held=0;
        for(int i=0; i<120*hz; ++i) {
            const double t=double(i)/hz;
            while (index<packets.size() && packets[index].first<=t) {
                const double ts=packets[index++].second;
                check(delayed.Feed(ts+5000., t, ts*100., 100., d));
            }
            if (delayed.Sent < 0.) continue;
            const double position=delayed.Read(t);
            if (t>1.) {
                check(position>=previous-1e-6);
                check((position-previous)*hz < 160.);
                if (std::abs(position-previous)<1e-6) ++held;
            }
            previous=position;
        }
        check(held < hz/4 && previous > 11950.);
        std::cout << hz << " Hz, " << index << " received, " << held << " held frames, no reversals\n";
    }
    std::cout<<"Clock, outage, stale, reordered, duplicate, delayed, teleport and 30/60/120 Hz checks passed"<<std::endl;
}
