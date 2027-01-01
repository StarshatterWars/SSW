// Build in the checkout with -I EconomyServer/third_party and run from the repository root.
#include "../../Source/StarshatterWars/Display/MiningReportRange.h"
#include <json.hpp>
#include <cassert>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace MiningReportRange;
struct Frontier : std::vector<const std::string*> {
    void Add(const std::string* name){ push_back(name); }
};
int main(){
    std::ifstream file("Content/GameData/Galaxy/farcasters.json");
    const auto gates=nlohmann::json::parse(file);
    std::map<std::string,std::string> regions;
    std::map<std::string,std::set<std::string>> edges;
    for(const auto& g:gates) regions[g.at("region")]=g.at("system");
    for(const auto& g:gates) edges[g.at("system")].insert(regions.at(g.at("destination")));
    Frontier all;
    for(const auto& pair:edges) all.Add(&pair.first);
    int checks=0;
    for(const auto* from:all){
        std::map<std::string,int> distances{{*from,0}};
        for(int d=0;d<int(all.size());++d)
            for(const auto& [name,n]:distances)
                if(n==d) for(const auto& to:edges.at(name))distances.try_emplace(to,n+1);
        for(int level=0;level<=10;++level){
            assert(Unlocked(level)==level/2);
            for(int i=0;i<=MaxIndex;++i){
                assert((i<=Unlocked(level))==(level>=Required(i)));
                if(i>Unlocked(level)) continue;
                std::set<std::string> seen{*from};
                Frontier first;
                first.Add(from);
                Expand(first,all,Hops(i),[&](auto* a,auto* b){
                    return edges.at(*a).contains(*b)&&seen.insert(*b).second;
                });
                for(auto* dest:all){
                    assert(seen.contains(*dest)==(distances.contains(*dest)&&distances.at(*dest)<=std::max(i-1,0)));
                    ++checks;
                }
            }
        }
    }
    assert(all.size()==21 && MaxIndex==5 && Hops(MaxIndex)==4);
    std::cout<<checks<<" range checks passed across "<<all.size()<<" systems\n";
}
