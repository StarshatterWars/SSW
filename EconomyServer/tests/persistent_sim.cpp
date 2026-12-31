#include "ssw/universe.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>

#include <source_location>
#include <cmath>
#include <numbers>
#include <set>

using namespace ssw;
void expect(bool ok,std::source_location loc=std::source_location::current()){if(!ok)throw std::runtime_error("Simulation assertion failed line "+std::to_string(loc.line()));}
// Recover eccentric anomaly from the sampled coordinates independently of
// the production Newton solver. Check parent-relative metres, including moons.
void geography(const Universe& universe){
    const auto catalog=universe.index();
    const auto stamp=universe.clock(1797552000);
    constexpr double tau=2*std::numbers::pi;
    std::set<std::string> sites;
    for(auto utc:{1797552000LL,1797573601LL,1829174400LL}){
        const auto frame=universe.clock(utc);
        const double t=frame.at("stardateSeconds");
        expect(t==8672057600.+(utc-1797552000LL));
        expect(frame.at("catalogVersion")==stamp.at("catalogVersion") && frame.at("siteVersion")==stamp.at("siteVersion"));
        int moons=0, inclined=0, planets=0;
        std::set<std::string> seen;
        for(const auto& system:catalog){
            const auto snapshot=universe.sample(system.at("name"),utc);
            const auto& bodies=snapshot.at("bodies");
            for(const auto& body:bodies){
                auto verify=[&](const json& point,const json& origin,double a,double e,double sign){
                    const double period=point.at("periodSeconds"), i=point.at("inclinationRad");
                    if(period<=0)return;
                    auto d=[&](int k){return point.at("systemPositionM")[k].get<double>()-origin.at("systemPositionM")[k].get<double>();};
                    const double y=d(1)*std::cos(i)+d(2)*std::sin(i);
                    expect(std::abs(d(2)*std::cos(i)-d(1)*std::sin(i))<.05);
                    const double u=d(0)/a+e, v=y/(a*std::sqrt(1.-e*e));
                    expect(std::abs(std::hypot(u,v)-1.)*a<.05);
                    const double angle=std::atan2(v,u)-e*v;
                    expect(std::abs(std::remainder(angle-std::fmod(sign*tau*t/period,tau),tau))*a<.1);
                };
                const int p=body.at("parent");
                if(p>=0 && body.at("periodSeconds")>0){
                    if(bodies.at(p).at("parent")>=0)++moons;else ++planets;
                    verify(body,bodies.at(p),body.at("axisM"),body.at("eccentricity"),body.at("retrograde").get<bool>()?1.:-1.);
                }
                for(const auto& r:body.at("regions")){
                    if(r.at("periodSeconds")>0 && r.at("inclinationRad")!=0)++inclined;
                    verify(r,body,r.at("orbitM"),0.,-1.);
                }
            }
            for(const auto& site:snapshot.at("sites"))expect(seen.insert(site.at("id")).second);
        }
        expect(moons && planets && inclined && !seen.empty());
        if(!sites.empty())expect(sites==seen);
        sites=seen;
        std::cout<<utc<<": "<<planets<<" primary orbits, "<<moons<<" secondary, "<<inclined<<" inclined regions, "<<seen.size()<<" sites\n";
    }
}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    const std::filesystem::path root(argv[1]);
    Universe universe(root/"Galaxy/galaxy.json",Catalog::load(root));
    geography(universe);
    json state={{"worldId","test"}};
    universe.seed(state);
    expect(!state.at("beltLayouts").empty());
    auto changed=state;
    changed.at("beltLayouts").at("belt-001")="different-rock-order";
    bool blocked=false;
    try{universe.seed(changed);}catch(const std::runtime_error&){blocked=true;}
    expect(blocked);
    auto& first=state.at("formations").begin().value();
    auto name=first.at("name");
    first["name"]="obsolete";
    universe.seed(state);
    expect(first.at("name")==name);
    const json query={{"region","Jarnell"}};
    auto view=universe.fleets(state,query,0.);
    std::string id;
    for(const auto& f:view.at("near"))if(f.at("name")=="Orison")id=f.at("id");
    expect(!id.empty());
    auto& formation=state.at("formations").at(id);
    auto command=[&](double t,json cmd){
        cmd["formationId"]=id;
        cmd["version"]=formation.at("version");
        return universe.change(state,cmd,t);
    };
    command(0,{{"action","handoff"},{"worker","one"},{"region","Jarnell"}});
    bool rejected=false;
    try{command(30,{{"action","accept_handoff"},{"worker","one"}});}
    catch(const std::runtime_error&){rejected=true;}
    expect(rejected);
    command(31,{{"action","cancel_handoff"}});
    expect(formation.at("owner")=="universe");
    // Fork the actual persisted formation, then interrupt combat after the first
    // server checkpoint. Neither the first worker nor an expired offer may write.
    auto interrupted=state;
    auto lease=[&](int at,const char* action,const char* worker,bool success){
        auto& group=interrupted.at("formations").at(id);
        const auto before=group;
        json payload={{"formationId",id},{"version",group.at("version")},{"region","Jarnell"},
                      {"worker",worker},{"action",action},{"hulls",group.at("hulls")},{"positionM",group.at("positionM")}};
        bool applied=false;
        try{universe.change(interrupted,payload,at);applied=true;}
        catch(const std::runtime_error&){expect(group==before);}
        expect(applied==success);
    };
    lease(40,"handoff","first",true);
    lease(41,"accept_handoff","first",true);
    lease(50,"combat_checkpoint","first",true);
    interrupted=json::parse(interrupted.dump());
    lease(169,"cancel_handoff","second",false);
    lease(170,"return_fleet","first",false);
    lease(170,"cancel_handoff","second",true);
    lease(171,"handoff","second",true);
    lease(172,"accept_handoff","second",true);
    lease(173,"combat_checkpoint","first",false);
    lease(174,"return_fleet","second",true);
    expect(interrupted.at("formations").at(id).at("hulls")==formation.at("hulls"));
    const auto sample=universe.sample("Jarnell",1000);
    for(const auto& site:sample.at("sites")){
        if(site.at("region")!="Jarnell" || !site.contains("peerId"))continue;
        auto dest=site.at("peerId").get<std::string>();
        dest=dest.substr(5,dest.rfind('/')-5);
        command(32,{{"action","fleet_order"},{"order","transit"},{"endM",site.at("offsetM")},{"maxSpeedMps",1000}});
        const double end=formation.at("arrive");
        const double begin=formation.at("depart");
        double maxDrift=0;
        auto copies=[&](const json& snapshot){
            int count=0;
            for(const auto& row:snapshot.at("near"))if(row.at("id")==id)++count;
            return count;
        };
        for(double fraction:{.01,.25,.5,.75,.99}){
            const double at=begin+(end-begin)*fraction;
            const auto early=universe.fleets(state,query,at);
            const auto late=universe.fleets(json::parse(state.dump()),query,at);
            expect(copies(early)==1 && early==late);
            for(const auto& row:late.at("near"))if(row.at("id")==id){
                for(int axis=0;axis<3;++axis){
                    const double a=formation.at("startM")[axis],b=formation.at("endM")[axis];
                    const double u=fraction;
                    const double predicted=a+(b-a)*(10*std::pow(u,3)-15*std::pow(u,4)+6*std::pow(u,5));
                    maxDrift=std::max(maxDrift,std::abs(row.at("positionM")[axis].get<double>()-predicted));
                }
            }
        }
        expect(maxDrift<.001);
        std::cout<<"Late join and checkpoint drift "<<maxDrift<<" metres at 5 route samples\n";
        command(end+1,{{"action","fleet_order"},{"order","gate"},{"destination",dest}});
        expect(formation.at("region")==dest);
        expect(copies(universe.fleets(state,query,end+2))==0);
        const auto after=universe.fleets(state,{{"region",dest}},end+2);
        expect(copies(after)==1);
        std::set<std::string> hulls;
        for(const auto& row:after.at("near"))
            for(const auto& pair:row.at("hulls").items())expect(hulls.insert(pair.key()).second);
        break;
    }
    expect(formation.at("region")!="Jarnell");
    auto t=std::chrono::steady_clock::now();
    std::size_t bytes=0;
    for(int i=0;i<64;++i)bytes+=universe.fleets(state,query,1.e9+i).dump().size();
    std::cout<<"64 local views "<<bytes<<" bytes in "<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count()<<" ms\n";
    const std::string field="belt-001";
    auto status=[&](int day){
        json frame={{"system",sample},{"asteroidDay",day}};
        universe.project(frame,state);
        return frame.at("beltStatus").at(field);
    };
    const auto base=status(0).at("grades");
    expect(std::find(base.begin(),base.end(),"rare")!=base.end());
    for(int day=0;day<7;++day){
        for(std::size_t rock=0;rock<base.size();++rock){
            json receipt={{"remaining",0.}};
            universe.record_extraction(state,{{"fieldId",field},{"asteroidDay",day},{"rock",rock},{"fraction",1.}},receipt);
            expect(receipt.at("radiusScale")==0.);
        }
        expect(status(day).at("stress")==day+1);
    }
    const auto depleted=status(7).at("grades");
    for(const auto& g:depleted)expect(g=="common");
    expect(status(13).at("stress")==1 && status(14).at("grades")==base && status(1000).at("stress")==0);
    std::cout<<"Timeout recovery, paired crossing, seven heavy and seven quiet days passed\n";
}
