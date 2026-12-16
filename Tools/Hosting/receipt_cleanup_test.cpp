#define SSW_RETENTION_TEST
#include "receipt_cleanup.cpp"
int main(int argc,char** argv) try {
    require(argc==2,"Expected GameData directory");
    char temp[]="/tmp/ssw-retention-XXXXXX";
    require(mkdtemp(temp)!=nullptr,"Unable to create fixture directory");
    const fs::path dir=temp;
    DirectoryLock lock(dir);
    bool refused=false;
    try { DirectoryLock second(dir); } catch(const std::exception&) { refused=true; }
    require(refused,"Must respect the live writer lock");
    const auto catalog=ssw::Catalog::load(argv[1]);
    ssw::World world(catalog);
    auto seed=world.state();
    seed["worldId"]=std::string(64,'b');
    seed["npcAuthorityActive"]=true;
    world.restore(std::move(seed));
    const json create={{"id","create-1"},{"action","create_account"},{"actor","Pilot/Fixture"},{"system","Janus"},{"capacityTonnes",48}};
    world.execute(create);
    const json purchase={{"id","purchase-1"},{"action","buy"},{"actor","Pilot/Fixture"},{"market","Janus/NPC Market/Stock"},{"item","industrial concentrate"},{"quantity",1}};
    const auto reply=world.execute(purchase);
    const auto file=dir/"economy.json";
    world.checkpoint(file);
    constexpr int64_t start=1700000000;
    constexpr int64_t month=30*86400;
    const auto revision=world.state().at("revision");
    clean(world,dir,lock.fd,start,30,false);
    require(world.state().at("revision")==revision,"Dry run changed revision");
    clean(world,dir,lock.fd,start,30,true);
    require(plan(world.state(),start+month-1,30).records.empty(),"Premature removal");
    require(world.execute(purchase)==reply,"Recent retry changed");
    const auto balance=world.state().at("wallets").at("Pilot/Fixture");
    require(!finished(json::object(),json{{"action","register_sites"}},
        json{{"ok",true},{"action","register_sites"}}),"Stable site registration ID must stay replayable");
    const json trade={{"actor","Pilot/Fixture"},{"tradeId","one"},{"action","settle_external_trade"}};
    const json receipt={{"action","settle_external_trade"},{"state","Committed"},{"ok",true}};
    json active={{"externalTrades",{{"one",{{"actor","Pilot/Fixture"},{"state","Prepared"}}}}}};
    require(!finished(active,trade,receipt),"Prepared trade offered for cleanup");
    active["externalTrades"]["one"]["state"]="Committed";
    require(finished(active,trade,receipt),"Completed trade not eligible");
    clean(world,dir,lock.fd,start+month,30,true);
    ssw::World restored(catalog);
    require(restored.load_checkpoint(file),"Checkpoint failed to reload");
    require(!restored.state().at("commandRequests").contains("purchase-1"),"Old command retained");
    require(restored.state().at("commandRequests").contains("create-1"),"Protected command lost");
    bool rejected=false;
    try { restored.execute(purchase); } catch(const std::exception&) { rejected=true; }
    require(rejected && restored.state().at("wallets").at("Pilot/Fixture")==balance,"Duplicate charge");
    require(plan(restored.state(),start+month,30).records.empty(),"Repeated cleanup would duplicate archive");
    int count=0;
    for(const auto& entry:fs::directory_iterator(dir)) if(entry.path().filename().string().starts_with("transactions-")) {
        const auto record=ssw::read_json(entry.path()).at("records").at("purchase-1");
        require(record.at("request")==purchase && record.at("receipt")==reply,"Archive mismatch");
        ++count;
    }
    require(count==1,"Expected a single verified archive");
    std::cout<<"PASS retention, checkpoint restart, archival and duplicate protection\n";
    fs::remove_all(dir);
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
