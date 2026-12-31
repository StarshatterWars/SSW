#include "../../Source/StarshatterWars/System/SharedPrediction.h"
#include "../../Source/StarshatterWars/System/PilotInputHistory.h"
#include <chrono>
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
    InputHistory history;
    for(int i=1;i<=24;++i) check(history.Push({i,i*.05,0,100}));
    check(history.Count==16 && history.At(0).Id==9);
    double total=0.,pos=0.,speed=0.;
    auto step=[&](Move move,double dt){
        check(move.Id>12 && dt>0.);
        pos+=speed*dt+.5*move.Throttle*dt*dt;
        speed+=move.Throttle*dt;
        total+=dt;
    };
    check(history.Replay(12,1.,1.25,.12,step));
    check(std::abs(total-.4)<1.e-9 && std::abs(pos-8.)<1.e-9 && history.Count==12);
    check(!history.Replay(13,1.,1.25,.12,step) && !history.Replay(11,2.,1.25,.12,step));
    check(history.Replay(24,2.,1.3,.1,step) && !history.Count && history.Latest().Id==24);
    check(!history.Push({23,1.4,0,0}));
    // At 500 m/s, a 100 ms change in queue age used to displace a ship by
    // 50 m even if the server reported perfectly uniform motion.
    InputHistory timing;
    for(int i=1;i<=8;++i) check(timing.Push({i,i*.05,0,100}));
    auto seconds=[&](int ack,double stamp,double now) {
        double duration=0.;
        check(timing.Replay(ack,stamp,now,.12,[&](Move move,double dt){
            check(move.Id>=ack && dt>0.);
            duration+=dt;
        }));
        check(std::abs(duration-timing.Horizon)<1.e-9 && duration<=.400000001);
        return duration;
    };
    const double a=seconds(1,2001.,.35);
    const double b=seconds(5,2001.1,.48);
    check(std::abs(500.*(.1+b-a-.13))<1.63);
    const double c=seconds(8,2001.3,.55);
    check(std::abs(500.*(.2+c-b-.07))<.88);
    check(!timing.Replay(9,2001.4,.54,.12,step));
    check(timing.Sample==2001.3 && timing.Ack==8 && std::abs(timing.Horizon-c)<1.e-9);
    check(std::abs(seconds(8,2002.,1.3)-.12)<1.e-9);
    // A packet gap followed by two compressed acknowledgements must not
    // reset to 400 ms of extrapolation on either fresh sample.
    InputHistory burst;
    auto noop=[](Move,double){};
    for(int i=1;i<=4;++i) check(burst.Push({i,i*.065,0,100}));
    check(burst.Replay(2,1.,.325,.12,noop));
    for(int i=5;i<=14;++i) check(burst.Push({i,i*.065,0,100}));
    check(burst.Replay(8,1.6,.925,.12,noop));
    check(burst.Horizon<.16 && burst.Horizon>.10);
    check(burst.Replay(12,1.85,1.125,.12,noop));
    check(burst.Horizon<.115 && burst.Horizon>.045);
    check(burst.Push({15,2.,0,100}));
    check(burst.Replay(14,3.,2.5,.12,noop));
    check(std::abs(burst.Horizon-.145)<1.e-8);
    const auto begin=std::chrono::steady_clock::now();
    double checksum=0.;
    InputHistory full;
    for(int i=1;i<=16;++i) check(full.Push({i,i*.025,0,100}));
    for(int i=0;i<100000;++i)
        check(full.Replay(0,i,.425,.12,[&](Move m,double dt){checksum+=m.Throttle*dt;}));
    check(std::abs(checksum-4.e6)<.001);
    std::cout<<"Bounded replay, duplicates, stale ack and overflow passed. Queue + scalar integration in us per update: "
             <<std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-begin).count()/100000.<<std::endl;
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
    // Identical 10 Hz telemetry for both predictors. Smooth changes in speed,
    // 5% random loss, a burst outage and periodic packet reordering.
    for (int hz : {30,60,120}) {
        auto x=[](double t){return 350.*t + 125.*std::sin(t);};
        auto v=[](double t){return 350. + 125.*std::cos(t);};
        std::mt19937 random(408);
        std::vector<std::pair<double,double>> path;
        for (int i=0; i<1200; ++i) {
            if (random()%100<5 || (i>=240 && i<246)) continue;
            const double t=i*.1;
            path.emplace_back(t+.08+(random()%81)*.001+(i%23==0?.17:0.),t);
        }
        std::sort(path.begin(),path.end());
        Track<double> original, flight;
        std::size_t n=0;
        int stale=0;
        double previous=0.,jump=0.;
        std::vector<double> oldError,error,correction;
        for(int frame=0;frame<120*hz;++frame){
            const double t=double(frame)/hz;
            while(n<path.size() && path[n].first<=t){
                const double s=path[n++].second;
                const double before=flight.Read(t);
                const bool first=flight.Sent<0.;
                const bool accepted=flight.Feed(s+2000.,t,x(s),v(s),d,.24,1./hz);
                check(original.Feed(s+2000.,t,x(s),v(s),d)==accepted);
                if (!accepted) ++stale;
                if (!first) jump=std::max(jump,std::abs(flight.Read(t)-before));
            }
            const double pos=flight.Read(t);
            if(t>4.){
                oldError.push_back(std::abs(original.Read(t)-x(t)));
                error.push_back(std::abs(pos-x(t)));
                correction.push_back(std::abs(pos-previous-(x(t)-x(t-1./hz))));
            }
            previous=pos;
        }
        auto p95=[](auto& values){std::sort(values.begin(),values.end());return values[values.size()*95/100];};
        const auto prior=p95(oldError),now=p95(error),step=p95(correction);
        std::cout<<hz<<" Hz p95 position error "<<prior<<" -> "<<now<<" m, p95 frame correction "
                 <<step<<" m, maximum update jump "<<jump<<" m, stale "<<stale<<std::endl;
        check(stale>0 && jump<1.e-6 && now<prior*.5 && step<20./hz);
    }
    std::cout<<"Clock, outage, stale, reordered, duplicate, delayed, teleport and 30/60/120 Hz checks passed"<<std::endl;
}
