#include "ssw/universe.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>

#include <source_location>

using namespace ssw;
void expect(bool ok,std::source_location loc=std::source_location::current()){if(!ok)throw std::runtime_error("Simulation assertion failed line "+std::to_string(loc.line()));}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    const std::filesystem::path root(argv[1]);
    Universe universe(root/"Galaxy/galaxy.json",Catalog::load(root));
    json state={{"worldId","test"}};
    universe.seed(state);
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
    const auto sample=universe.sample("Jarnell",1000);
    for(const auto& site:sample.at("sites")){
        if(site.at("region")!="Jarnell" || !site.contains("peerId"))continue;
        auto dest=site.at("peerId").get<std::string>();
        dest=dest.substr(5,dest.rfind('/')-5);
        command(32,{{"action","fleet_order"},{"order","transit"},{"endM",site.at("offsetM")},{"maxSpeedMps",1000}});
        const double end=formation.at("arrive");
        command(end+1,{{"action","fleet_order"},{"order","gate"},{"destination",dest}});
        expect(formation.at("region")==dest);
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
