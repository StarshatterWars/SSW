#include "ssw/economy.hpp"
#include <iostream>
#include <stdexcept>

static void check(bool ok){if(!ok)throw std::runtime_error("Local freight invariant failed");}
int main(int argc,char** argv){
    if(argc!=3 || std::filesystem::exists(argv[2]))return 2;
    auto c=ssw::Catalog::load(argv[1]);
    check(c.route("Tarsus","tarsus").size()==1);
    check(c.route("Silessia","silessia").size()==1);
    check(c.route("Tarsus","not-a-system").empty());
    ssw::World world(c);
    auto initial=world.state();
    const double now=initial.at("clock");
    initial["nextDispatch"]=now+1000;
    initial["nextMarket"]=now+1000;
    initial["nextPulse"]=now+1000;
    initial["wallets"]["test-buyer"]=123;
    initial["wallets"]["test-seller"]=45;
    const std::string item="dust";
    const double mass=c.goods.at(item).tonnes;
    auto& bins=initial.at("inventories");
    for(const std::string id:{"test-source","test-destination","test-hold"}){
        bins[id]={{"owner",id=="test-destination"?"test-buyer":"test-seller"},
            {"system",id=="test-destination"?"silessia":"Silessia"},{"capacity",1000.0},
            {"active",true},{"reservedOutput",id=="test-destination"?mass:0.0},
            {"reservedPickup",ssw::json::object()},{"stock",ssw::json::object()}};
    }
    bins["test-hold"]["stock"][item]=1.;
    initial["journeys"].push_back({{"id","Freight/fixture"},{"source","test-source"},{"destination","test-destination"},
        {"buyer","test-buyer"},{"seller","test-seller"},{"item",item},{"quantity",1.},{"credits",9975},
        {"status","Transit"},{"hold","test-hold"},{"route",ssw::json::array()},{"due",1.6602069666338594e21}});
    world.restore(initial);
    world.checkpoint(argv[2]);
    ssw::World restored(c);
    check(restored.load_checkpoint(argv[2],false));
    const auto& trip=restored.state().at("journeys").back();
    check(trip.at("route").size()==1 && trip.at("due")==now+91.);
    check(restored.state().at("wallets")==initial.at("wallets"));
    check(restored.state().at("inventories")==bins);
    restored.advance(90);
    check(restored.state().at("wallets").at("test-seller")==45);
    restored.advance(1);
    auto settled=[&](const ssw::World& w){
        check(w.state().at("journeys").back().at("status")=="Delivered");
        check(w.state().at("inventories").at("test-destination").at("stock").at(item)==1.);
        check(w.state().at("wallets").at("test-seller")==10020);
        check(w.state().at("wallets").at("test-buyer")==123);
    };
    settled(restored);
    restored.checkpoint(argv[2]);
    check(world.load_checkpoint(argv[2],false));
    world.advance(120);
    settled(world);
    std::cout<<"PASS local route, 91 seconds, cargo and escrow unchanged until delivery, one payment across restart\n";
}
