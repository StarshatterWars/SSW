#include "ssw/economy.hpp"
#include "ssw/game_bridge.hpp"
#include <iostream>
#include <stdexcept>
#include <fstream>
namespace {int checks=0;void check(bool v,const char* why){if(!v)throw std::runtime_error(why);++checks;}}
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("Catalog and actual UE fixture required");auto catalog=ssw::Catalog::load(argv[1]);auto fixture=ssw::read_json(argv[2]);
    ssw::World world(catalog);auto seed=world.state();seed["worldId"]="ue-integration-world";world.restore(seed);
    const auto request=ssw::json{{"action","bootstrap_npc"},{"format","SSW-UE-NPC-1"},{"sourceId","isolated-UE-fixture"},{"handoffId","actual-UE-wire"},{"snapshot",fixture}};
    auto accepted=world.execute(request);check(accepted.at("ok"),"Actual UE snapshot accepted");auto projection=world.execute({{"action","npc_projection"},{"worldId","ue-integration-world"}});
    check(!projection["economy"]["wallets"].contains("Pilot"),"Player wallet never enters service projection");
    check(!projection["economy"]["inventories"].contains("Pilot/Cargo"),"Player cargo never enters service projection");
    bool exact=false;for(const auto& [owner,balance]:projection["economy"]["wallets"].items()){(void)owner;if(balance=="9007199254740993")exact=true;}check(exact,"Real UE serialization retains int64 credits above double precision");
    check(world.state()["jobs"].size()==1&&world.state()["jobs"][0]["status"]=="Running","Running NPC job migrated without consuming inputs again");
    check(world.state()["jobs"][0]["owner"]=="Civilian industry"&&projection["economy"]["jobs"][0]["owner"]=="Civilian industry","Job ownership survives import and projection");
    check(world.state()["journeys"].size()==1&&world.state()["journeys"][0]["status"]=="Transit","Loaded freight remains in transit");
    const auto trip=world.state()["journeys"][0];const auto dest=trip.at("destination").get<std::string>(),hold=trip.at("hold").get<std::string>(),item=trip.at("item").get<std::string>();
    const double initial=world.state()["inventories"][dest]["stock"].value(item,0.0);
    check(world.state()["inventories"][hold]["stock"].value(item,0.0)==trip.at("quantity").get<double>(),"Migrated freight has actual held cargo");
    world.advance(16);check(world.state()["deliveredFreight"].get<int>()>=1,"Migrated cargo credited only at server unload");
    check(world.state()["inventories"][hold]["stock"].value(item,0.0)==0,"Unloaded cargo removed from its source hold once");
    check(world.state()["inventories"][dest]["stock"].value(item,0.0)==initial+trip.at("quantity").get<double>(),"Destination receives exact migrated shipment");
    world.advance(15);check(world.state()["completedBatches"].get<int>()>=1,"Migrated production completes on its remaining deadline");
    const auto root=std::filesystem::path(argv[2]).parent_path();const auto checkpoint=root/"EconomyWireIntegrationCheckpoint.json";
    world.checkpoint(checkpoint);ssw::World recovered(catalog);check(recovered.load_checkpoint(checkpoint),"Live UE-derived checkpoint restored");check(recovered.state()==world.state(),"All NPC records retain identity across restart");
    recovered.advance(3600);check(recovered.state()["completedBatches"].get<int>()>1,"Unloaded server keeps processing the Janus loop");recovered.validate();
    // Stop a running batch between deadlines and resume it from the saved checkpoint.
    ssw::World maintenance(catalog);
    maintenance.restore(seed);
    maintenance.execute(request);
    const auto facility=maintenance.state()["jobs"][0]["facility"];
    maintenance.advance(5);
    ssw::json offline={{"id","maintenance-start"},{"action","set_facility_operational"},{"facility",facility},{"operational",false}};
    const auto pauseReceipt=maintenance.execute(offline);
    check(maintenance.state()["jobs"][0]["status"]=="Paused"&&maintenance.state()["jobs"][0]["remaining"]==25,
        "Facility outage immediately freezes remaining work");
    maintenance.checkpoint(checkpoint);
    ssw::World restarted(catalog);
    check(restarted.load_checkpoint(checkpoint),"Restart recovers paused job");
    check(restarted.execute(offline)==pauseReceipt,"Outage retry returns the same durable receipt");
    restarted.advance(40);
    check(restarted.state()["jobs"][0]["status"]=="Paused"&&restarted.state()["jobs"][0]["remaining"]==25,
        "Outage time does not consume paused work");
    restarted.execute({{"id","maintenance-end"},{"action","set_facility_operational"},{"facility",facility},{"operational",true}});
    restarted.advance(24);
    check(restarted.state()["jobs"][0]["status"]=="Running","Resumed batch waits for its remaining duration");
    restarted.advance(1);
    check(restarted.state()["jobs"][0]["status"]=="Completed","Resumed batch completes at the persisted deadline");
    ssw::World market(catalog);
    auto marketSeed=market.state();
    marketSeed["worldId"]="queued-order-test";
    marketSeed["npcAuthorityActive"]=true;
    marketSeed["nextMarket"]=180.0;
    marketSeed["nextDispatch"]=180.0;
    market.restore(std::move(marketSeed));
    const std::string marketId="Janus/NPC Market/Stock", commodity=catalog.item("industrial concentrate");
    const auto stock=market.state().at("inventories").at(marketId).at("stock").at(commodity).get<double>();
    const ssw::json order={{"id","queued-buy"},{"action","queue_external_order"},{"tradeId","order-1"},{"actor","Pilot/QueuedFixture"},
        {"market",marketId},{"item",commodity},{"quantity",1},{"side","Buy"},{"limitPrice","100000"}};
    const auto orderReceipt=market.execute(order);
    check(orderReceipt["state"]=="Queued","Server records limit order without moving stock");
    check(market.execute(order)==orderReceipt,"Duplicate placement returns original receipt");
    market.advance(60);
    const ssw::json status={{"action","external_trade_status"},{"tradeId","order-1"},{"actor","Pilot/QueuedFixture"}};
    check(market.execute(status)["state"]=="Queued","An unconfirmed order cannot reserve stock");
    const ssw::json arm={{"id","arm-order-1"},{"action","arm_external_order"},{"tradeId","order-1"},
        {"actor","Pilot/QueuedFixture"},{"playerEscrowId","order-1"}};
    const auto armed=market.execute(arm);
    check(armed["escrowConfirmed"]==true&&market.execute(arm)==armed,"Saved player escrow confirmation is idempotent");
    market.advance(60);
    check(market.execute(status)["state"]=="Prepared","Eligible queued order reserves stock");
    check(market.state()["inventories"][marketId]["stock"][commodity]==stock,"Matching does not deliver before player escrow confirmation");
    const auto marketCheckpoint=root/"EconomyWireOrderCheckpoint.json";
    market.checkpoint(marketCheckpoint);
    ssw::World orderRestart(catalog);
    check(orderRestart.load_checkpoint(marketCheckpoint),"Restart recovers queued-order reservation");
    const ssw::json settle={{"id","settled-order-1"},{"action","settle_external_trade"},{"actor","Pilot/QueuedFixture"},
        {"tradeId","order-1"},{"playerEscrowId","order-1"}};
    const auto settlement=orderRestart.execute(settle);
    check(settlement["state"]=="Committed"&&orderRestart.execute(settle)==settlement,"Retry after reconnect returns the same settlement");
    check(orderRestart.state()["inventories"][marketId]["stock"][commodity]==stock-1,"Stock transfers only once");
    for(auto suffix:{"",".bak",".live"})std::filesystem::remove(std::filesystem::path(marketCheckpoint.string()+suffix));
    const auto final=recovered.execute({{"action","npc_projection"},{"worldId","ue-integration-world"}});
    check(final.at("traffic").at("journeys").size()>0,"Server publishes transport view data");
    auto output=root/"EconomyWireProjection.json";{std::ofstream file(output);file<<final.dump();}
    for(auto suffix:{"",".bak",".live"})std::filesystem::remove(std::filesystem::path(checkpoint.string()+suffix));
    std::cout<<checks<<" actual UE/native bridge checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
