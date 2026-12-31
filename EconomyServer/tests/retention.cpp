#include "ssw/economy.hpp"
#include <iostream>
#include <stdexcept>

int main(int argc,char** argv){
    if(argc!=4 && argc!=5) return 2;
    using namespace ssw;
    auto data=Catalog::load(argv[1]);
    World world(data);
    if(!world.load_checkpoint(argv[2],false)) return 3;
    if(argc==5 && std::string_view(argv[4])=="sweep"){
        auto snapshot=world.state();
        auto& inventory=snapshot.at("inventories");
        const std::string prefix="Traffic/Freight/99999999999";
        auto sample=inventory.at(world.state().at("journeys").back().at("source").get<std::string>());
        sample["stock"]=json::object();
        sample["reservedPickup"]=json::object();
        sample["reservedOutput"]=0;
        for(int n=0;n<5;++n) inventory[prefix+std::to_string(n)]=sample;
        inventory[prefix+"1"]["reservedOutput"]=1.0;
        auto item=world.catalog().goods.begin()->first;
        inventory[prefix+"2"]["stock"][item]=0.000001;
        snapshot["testReference"]="Freight/999999999993";
        snapshot["otherReference"]=prefix+"4";
        world.restore(std::move(snapshot));
        if(world.sweep_empty_freight()!=1 || world.state().at("inventories").contains(prefix+"0") ||
           world.sweep_empty_freight()!=0) throw std::runtime_error("Unsafe sweep");
        std::cout<<"PASS quiet-day sweep, reference and balance guards, idempotency"<<std::endl;
        return 0;
    }
    if(argc==5){
        world.enable_reporting();
        world.advance(std::stod(argv[4]));
    }
    world.validate();
    world.checkpoint(argv[3]);
    std::cout<<world.status()<<std::endl;
    return 0;
}
