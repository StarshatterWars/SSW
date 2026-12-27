#include "ssw/economy.hpp"
#include "ssw/game_bridge.hpp"
#include "ssw/crew_routines.hpp"
#include <iostream>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <fstream>
namespace {int checks=0;void check(bool v,const char* why){if(!v)throw std::runtime_error(why);++checks;}}
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("Catalog and actual UE fixture required");
    auto catalog=ssw::Catalog::load(argv[1]);auto fixture=ssw::read_json(argv[2]);
    ssw::World world(catalog);auto seed=world.state();seed["worldId"]="ue-integration-world";world.restore(seed);
    const auto request=ssw::json{{"action","bootstrap_npc"},{"format","SSW-UE-NPC-1"},{"sourceId","isolated-UE-fixture"},{"handoffId","actual-UE-wire"},{"snapshot",fixture}};
    auto accepted=world.execute(request);check(accepted.at("ok"),"Actual UE snapshot accepted");auto projection=world.execute({{"action","npc_projection"},{"worldId","ue-integration-world"}});
    const auto query=[&](const char* window){return world.execute({{"action","freight_lookup"},{"window",window},{"worldId","ue-integration-world"}});};
    const auto clientA=projection.at("traffic").at("journeys").at(0);
    const auto clientB=query("active").at("journeys").at(0);
    check(clientA.at("hullId")==clientB.at("hullId") && clientA.at("shipName")==clientB.at("shipName"),
          "Snapshot and scoped lookup agree on freighter identity");
    check(clientA.at("hullId")!="00000000000000000000000000000000" && clientA.at("hullId")!=clientA.at("id") &&
          !clientA.at("shipName").get<std::string>().empty(),"Freighter has its own hull and callsign");
    auto other=world.state();
    auto next=other["journeys"].at(0);
    next.erase("ue");
    next["id"]="Freight/independent";
    other["journeys"].push_back(next);
    const auto distinct=ssw::project_game(catalog,other).at("traffic").at("journeys");
    check(distinct.size()==2 && distinct[0]["hullId"]!=distinct[1]["hullId"] && distinct[0]["shipName"]!=distinct[1]["shipName"],
          "Two simultaneous deliveries have independent freighters");
    check(query("active").at("journeys").size()==1,"Active freight lookup");
    check(query("day").at("journeys").empty()&&query("week").at("journeys").empty()&&query("archive").at("journeys").empty(),"Open freight excluded from history");
    check(world.execute({{"action","freight_lookup"},{"window","active"},{"systems",{"MissingSystem"}}}).at("journeys").empty(),"Freight scope");
    {
        auto history=world.state();
        history["clock"]=1000000.;
        auto trip=history.at("journeys").at(0);
        trip["status"]="Delivered";
        history["journeys"]=ssw::json::array();
        for(int i=0;i<103;++i){
            trip["id"]="Freight/"+std::to_string(i);
            trip["finishedAt"]=1000000.-(i==0?86400.:i==1?604800.:604801.);
            history["journeys"].push_back(trip);
        }
        const auto page=[&](const char* window,size_t cursor=103){
            return ssw::freight_page(catalog,history,{{"window",window},{"cursor",cursor}});
        };
        check(page("day").at("journeys").size()==1,"One day inclusive cutoff");
        check(page("week").at("journeys").size()==2,"One week inclusive cutoff");
        const auto first=page("archive");
        check(first.at("journeys").size()==100&&first.at("cursor")==3,"Archive page size");
        const auto last=page("archive",first.at("cursor").get<size_t>());
        check(last.at("journeys").size()==3&&last.at("cursor")==0,"Archive continuation");
    }
    check(world.state().at("revision")==projection.at("revision"),"Lookups do not change the economy");
    check(catalog.watch_hulls.at("Orion")=="Alliance/6","Orion CV-6 registry");
    check(catalog.watch_hulls.at("Manticore")=="Hegemony/15","Manticore FC-15 registry");
    for (const auto* name : {"Orion", "Manticore"}) {
        const auto& posts = projection.at("crewRoutines").at(catalog.watch_hulls.at(name));
        check(posts.size()==6,"Paired watch posts");
        for (const auto& row : posts)
            check(row.at("reliefs").size()==3 && row.at("dwell")>0 && row.at("active")<3,"Active watch and reliefs");
    }
    for(int t=0;t<86400;t+=60) for (int post=0;post<6;++post) {
        int occupied=0;
        for (int relief=0;relief<3;++relief)
            occupied+=ssw::crew::plan(t,post,relief,false).onDuty?1:0;
        check(occupied==1,"One crew member on duty at each station through handover");
    }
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
    ssw::World commerce(catalog);
    auto commerceSeed=commerce.state();
    commerceSeed["worldId"]="hull-industry-test";
    commerceSeed["npcAuthorityActive"]=true;
    commerce.restore(commerceSeed);
    const auto yard=std::find_if(catalog.facilities.begin(),catalog.facilities.end(),[](const auto& row){return row.second.kind=="Shipyard";});
    check(yard!=catalog.facilities.end(),"Authored shipyard available");
    const auto yardStock=yard->second.system+"/"+yard->second.name+"/Output";
    const auto hullPrice=catalog.hull_prices.at("Falcon");
    const auto serial="f123456789abcdef0123456789abcdef";
    const auto appraisal=hullPrice/2+50;
    const ssw::json fittedHull={{"hullId",serial},{"design","Falcon"},{"hullValue",hullPrice},{"bHasCondition",true},
        {"hullCondition",0.5},{"components",ssw::json::array({{{"installedValue",100},{"bHasCondition",true},{"conditionPercent",50}}})}};
    const ssw::json sale={{"action","prepare_hull_trade"},{"id","sell-prep"},{"tradeId","sell-falcon"},{"actor","Pilot/Fixture"},
        {"hullId",serial},{"design","Falcon"},{"market",yardStock},{"side","Sell"},{"condition",0.5},{"hullData",fittedHull},
        {"expectedTotal",appraisal*catalog.hull_buyback_percent/100}};
    const auto soldPrepared=commerce.execute(sale);
    check(soldPrepared["state"]=="Prepared"&&commerce.state()["hullStock"][0].contains("escrow"),"An incoming hull stays reserved until escrow settles");
    auto settleHull=[](const char* id,const char* trade){return ssw::json{{"action","settle_external_trade"},{"id",id},{"tradeId",trade},{"actor","Pilot/Fixture"},{"playerEscrowId",trade}};};
    const auto sellCommand=settleHull("sell-settle","sell-falcon");
    const auto sold=commerce.execute(sellCommand);
    check(sold["state"]=="Committed"&&commerce.execute(sellCommand)==sold&&commerce.state()["hullStock"].size()==1,
        "Selling the same receipt twice adds only one hull");
    const auto usedStock=commerce.execute({{"action","npc_projection"}})["economy"]["usedHullStock"];
    check(usedStock.at(serial)==fittedHull,"Sold hull retains its exact fitting and condition in projection");
    auto purchase=sale;purchase["id"]="buy-prep";purchase["tradeId"]="buy-falcon";purchase["side"]="Buy";purchase["expectedTotal"]=appraisal;
    check(commerce.execute(purchase)["state"]=="Prepared","Purchase reserves the offered hull serial");
    auto competing=purchase;competing["id"]="other-buy";competing["tradeId"]="other-falcon";
    bool blocked=false;try{commerce.execute(competing);}catch(const std::exception&){blocked=true;}
    check(blocked,"Another receipt cannot reserve the same hull");
    const auto commerceCheckpoint=root/"EconomyWireCommerceCheckpoint.json";
    commerce.checkpoint(commerceCheckpoint);
    ssw::World commerceRestart(catalog);
    check(commerceRestart.load_checkpoint(commerceCheckpoint),"Restart retains hull escrow");
    const auto buyCommand=settleHull("buy-settle","buy-falcon");
    const auto bought=commerceRestart.execute(buyCommand);
    check(bought["state"]=="Committed"&&commerceRestart.execute(buyCommand)==bought&&commerceRestart.state()["hullStock"].empty(),
        "Reconnected purchase delivers the same serial once");
    const std::string carrier="ca000000000000000000000000000001";
    const auto carrierPrice=std::min(catalog.hull_prices.at("Stormhawk"),catalog.carrier_training_prices.at("Stormhawk"));
    const ssw::json carrierPurchase={{"action","prepare_hull_trade"},{"id","carrier-prep"},{"tradeId","carrier-hull"},
        {"actor","Pilot/Fixture"},{"hullId","ca000000000000000000000000000002"},{"design","Stormhawk"},{"side","Buy"},
        {"market","Fleet/"+carrier+"/Squadron Sales/Stormhawk"},{"carrierId",carrier},{"trainingPilot",true},{"expectedTotal",carrierPrice}};
    check(commerceRestart.execute(carrierPurchase)["state"]=="Prepared","Carrier serial reserved at the authored training price");
    commerceRestart.checkpoint(commerceCheckpoint);
    ssw::World carrierRestart(catalog);
    check(carrierRestart.load_checkpoint(commerceCheckpoint),"Carrier reservation survives reconnect");
    const auto carrierSettlement=settleHull("carrier-settle","carrier-hull");
    const auto delivered=carrierRestart.execute(carrierSettlement);
    check(delivered["state"]=="Committed"&&carrierRestart.execute(carrierSettlement)==delivered&&
        carrierRestart.state()["wallets"]["NPC/Carrier/"+carrier]==delivered["baseCredits"],"Carrier is paid once across retries");
    auto repeatCarrier=carrierPurchase;repeatCarrier["id"]="carrier-other";repeatCarrier["tradeId"]="carrier-repeat";
    blocked=false;try{carrierRestart.execute(repeatCarrier);}catch(const std::exception&){blocked=true;}
    check(blocked,"Settled carrier serial cannot be bought again");
    for(auto suffix:{"",".bak",".live"})std::filesystem::remove(std::filesystem::path(commerceCheckpoint.string()+suffix));
    const auto shop=std::find_if(catalog.facilities.begin(),catalog.facilities.end(),[&](const auto& row){
        const auto& f=row.second;const auto& r=catalog.recipes.at(f.recipe);
        return f.player_manufacturing&&f.lanes==1&&!r.inputs.empty()&&(r.hull=="None"||r.hull.empty())&&r.seconds>2&&r.seconds<3600;
    });
    check(shop!=catalog.facilities.end(),"Authored one-lane manufacturing facility available");
    const auto& worksite=shop->second;
    const auto& recipe=catalog.recipes.at(worksite.recipe);
    const auto source=worksite.system+"/"+worksite.name+"/Input";
    const auto outputHold=worksite.system+"/"+worksite.name+"/Output";
    ssw::World factory(catalog);
    auto factorySeed=factory.state();
    factorySeed["worldId"]="shared-industry-test";
    factorySeed["npcAuthorityActive"]=true;
    factorySeed["nextMarket"]=10000.0;factorySeed["nextDispatch"]=10000.0;
    double cost=double(worksite.installation_fee)+double(worksite.per_run_fee);
    for(const auto& material:recipe.inputs){
        const auto& good=catalog.goods.at(material.item);
        const auto scaled=material.quantity*worksite.player_material_multiplier;
        const auto amount=good.whole?std::ceil(scaled):scaled;
        cost+=amount*double(good.credits);
        factorySeed["inventories"][source]["stock"][material.item]=material.quantity+amount;
    }
    factory.restore(std::move(factorySeed));
    factory.advance(60);
    check(factory.status()["activeJobs"]==1,"NPC starts first in the shared lane");
    const ssw::json jobRequest={{"action","queue_player_job"},{"id","pilot-build-1"},{"actor","Pilot/Fixture"},{"playerEscrowId","pilot-build-1"},
        {"recipe",recipe.id},{"facility",worksite.id},{"runs",1},{"expectedTotal",static_cast<std::int64_t>(std::ceil(cost))}};
    const auto jobAccepted=factory.execute(jobRequest);
    check(jobAccepted["state"]=="Queued"&&factory.execute(jobRequest)==jobAccepted,"Duplicate player install returns the same queued job");
    const ssw::json jobStatus={{"action","player_job_status"},{"jobId",jobAccepted.at("jobId")},{"actor","Pilot/Fixture"}};
    check(factory.execute(jobStatus)["state"]=="Queued","Player uses the same occupied lane as the NPC");
    const auto factoryCheckpoint=root/"EconomyWirePlayerJobCheckpoint.json";
    factory.checkpoint(factoryCheckpoint);
    ssw::World factoryRestart(catalog);
    check(factoryRestart.load_checkpoint(factoryCheckpoint)&&factoryRestart.execute(jobRequest)==jobAccepted,"Queued job and escrow survive restart");
    factoryRestart.advance(recipe.seconds);
    check(factoryRestart.execute(jobStatus)["state"]=="Running","Player job starts when the NPC frees the lane");
    const auto npcUnits=factoryRestart.state()["inventories"][outputHold]["stock"][recipe.outputs.front().item];
    factoryRestart.advance(recipe.seconds*worksite.player_time_multiplier+1);
    const auto delivery=factoryRestart.execute(jobStatus);
    check(delivery["state"]=="Completed"&&delivery["products"].size()==recipe.outputs.size()&&factoryRestart.execute(jobStatus)==delivery,
        "Completed player output has one durable receipt");
    check(factoryRestart.state()["inventories"][outputHold]["stock"][recipe.outputs.front().item]==npcUnits,
        "Player output is not credited to NPC stock");
    auto suppliedRequest=jobRequest;
    suppliedRequest["id"]="pilot-supplied-1";
    suppliedRequest["playerEscrowId"]="pilot-supplied-1";
    suppliedRequest["expectedTotal"]=worksite.installation_fee+worksite.per_run_fee;
    suppliedRequest["playerMaterials"]=ssw::json::array();
    auto suppliedSeed=factoryRestart.state();
    for(const auto& material:recipe.inputs) {
        const auto scaled=material.quantity*worksite.player_material_multiplier;
        suppliedRequest["playerMaterials"].push_back({{"item",material.item},{"quantity",catalog.goods.at(material.item).whole?std::ceil(scaled):scaled}});
        suppliedSeed["inventories"][source]["stock"][material.item]=0;
    }
    ssw::World supplied(catalog);
    supplied.restore(std::move(suppliedSeed));
    auto badMaterials=suppliedRequest;
    badMaterials["id"]="pilot-supplied-invalid";
    badMaterials["playerEscrowId"]="pilot-supplied-invalid";
    badMaterials["playerMaterials"][0]["quantity"]=0;
    check(supplied.execute(badMaterials)["state"]=="Rejected","Server validates the exact player material quantities");
    const auto suppliedAccepted=supplied.execute(suppliedRequest);
    supplied.checkpoint(factoryCheckpoint);
    ssw::World suppliedRestart(catalog);
    check(suppliedRestart.load_checkpoint(factoryCheckpoint)&&suppliedAccepted["state"]=="Queued"&&
        suppliedRestart.execute(suppliedRequest)==suppliedAccepted,"Player-supplied installation is idempotent across restart");
    auto suppliedStatus=jobStatus;
    suppliedStatus["jobId"]=suppliedAccepted.at("jobId");
    suppliedRestart.advance(60);
    suppliedRestart.advance(recipe.seconds*worksite.player_time_multiplier+1);
    check(suppliedRestart.execute(suppliedStatus)["state"]=="Completed","Player-supplied job completes without facility material stock");
    for(auto suffix:{"",".bak",".live"})std::filesystem::remove(std::filesystem::path(factoryCheckpoint.string()+suffix));
    const auto final=recovered.execute({{"action","npc_projection"},{"worldId","ue-integration-world"}});
    check(final.at("traffic").at("journeys").size()>0,"Server publishes transport view data");
    auto historyFixture=world.state();
    historyFixture["clock"]=7200;
    historyFixture["journeys"]=ssw::json::array({trip});
    for(int index=0;index<110;++index) {
        auto archivedTrip=trip;
        archivedTrip["id"]="History/"+std::to_string(index);
        archivedTrip["status"]="Delivered";
        archivedTrip["due"]=index==109?3000:4000+index;
        historyFixture["journeys"].push_back(std::move(archivedTrip));
    }
    const auto filtered=ssw::project_game(catalog,historyFixture).at("traffic").at("journeys");
    check(filtered.size()==101&&filtered.front().at("phase")=="Traveling"&&
          filtered[1].at("nativeId")=="History/108"&&filtered.back().at("nativeId")=="History/9",
          "Transport projection retains active trips and only the latest 100 recent completions");
    check(historyFixture["journeys"].size()==111,"Cleaning the transport view preserves settlement records");
    auto output=root/"EconomyWireProjection.json";{std::ofstream file(output);file<<final.dump();}
    for(auto suffix:{"",".bak",".live"})std::filesystem::remove(std::filesystem::path(checkpoint.string()+suffix));
    std::cout<<checks<<" actual UE/native bridge checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
