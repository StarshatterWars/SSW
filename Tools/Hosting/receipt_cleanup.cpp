// Offline Linux maintenance for a stopped, fenced economy. No HTTP mutation route.
#include "ssw/economy.hpp"
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <chrono>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <cerrno>
#include <cstdlib>
#include <vector>
namespace fs = std::filesystem;
using ssw::json;
namespace {
void require(bool ok, const char* text) { if (!ok) throw std::runtime_error(text); }
struct DirectoryLock {
    int fd;
    explicit DirectoryLock(const fs::path& dir) : fd(open(dir.c_str(), O_DIRECTORY|O_RDONLY|O_CLOEXEC)) {
        require(fd >= 0, "Cannot open state directory");
        if (flock(fd, LOCK_EX|LOCK_NB)) {
            close(fd);
            throw std::runtime_error("Economy directory is in use. Stop the authority first.");
        }
    }
    ~DirectoryLock() { close(fd); }
};
bool finished(const json& state, const json& command, const json& receipt) {
    if (!receipt.value("ok",false)) return false;
    const auto action = command.at("action").get<std::string>();
    if (receipt.at("action") != action) return false;
    if (action=="buy" || action=="publish_repair_demand") return true;
    if (action!="settle_external_trade" && action!="cancel_external_trade") return false;
    const auto key = command.at("tradeId").get<std::string>();
    const auto& trades = state.at("externalTrades");
    if (!trades.contains(key)) return false;
    const auto& trade = trades.at(key);
    return trade.at("actor")==command.at("actor") && receipt.at("state")==trade.at("state") &&
        (trade.at("state")=="Committed" || trade.at("state")=="Cancelled");
}
struct Plan {
    json records = json::object();
    std::vector<std::string> undated;
};
Plan plan(const json& state, int64_t now, int days) {
    require(days>0 && days<=36500, "Invalid retention days");
    Plan result;
    if (!state.contains("commandRequests")) return result;
    const auto& requests = state.at("commandRequests");
    const auto& receipts = state.at("receipts");
    const auto dates = state.value("receiptObservedUtc", json::object());
    require(requests.is_object() && dates.is_object(), "Invalid receipt index");
    for (const auto& [id, request] : requests.items()) {
        if (!receipts.contains(id)) continue;
        const auto& row = receipts.at(id);
        if (request.at("id")!=id || row.at("id")!=id ||
            row.at("worldId")!=state.at("worldId") || !finished(state,request,row)) continue;
        if (!dates.contains(id)) { result.undated.push_back(id); continue; }
        require(dates.at(id).is_number_integer(), "Invalid observation date");
        const auto seen = dates.at(id).get<int64_t>();
        require(seen>0 && seen<=now,"Invalid observation time or clock rollback");
        if (seen <= now - int64_t(days)*86400)
            result.records[id]={{"request",request},{"receipt",row},{"firstSeenUtc",seen}};
    }
    return result;
}
void archive(const fs::path& dir, int directory, const json& state, const Plan& p, int64_t now) {
    auto name=(dir/"transactions-XXXXXX").string();
    const auto body=json{{"schema",1},{"worldId",state.at("worldId")},{"revision",state.at("revision")},
        {"archivedUtc",now},{"records",p.records}}.dump();
    int fd=mkstemp(name.data());
    require(fd>=0,"Could not create private archive");
    try {
        for (size_t offset=0;offset<body.size();) {
            const auto n=write(fd,body.data()+offset,body.size()-offset);
            if (n<0 && errno==EINTR) continue;
            require(n>0,"Archive write failed");
            offset+=size_t(n);
        }
        require(fsync(fd)==0,"Archive sync failed");
        const int result=close(fd); fd=-1;
        require(result==0 && fsync(directory)==0,"Archive commit failed");
        require(ssw::read_json(name).dump()==body,"Archive verification failed");
        std::cout<<"Verified archive "<<name<<"\n";
    } catch (...) { if(fd>=0)close(fd); throw; }
}
void clean(ssw::World& world,const fs::path& dir,int directory,int64_t now,int days,bool apply) {
    const auto& original=world.state();
    const auto p=plan(original,now,days);
    std::cout<<(apply?"Apply":"Preview")<<" eligible="<<p.records.size()
        <<" newly observed="<<p.undated.size()<<" retentionDays="<<days<<"\n";
    if (!apply || (p.records.empty() && p.undated.empty())) return;
    if (!p.records.empty()) archive(dir,directory,original,p,now);
    auto state=original;
    for (const auto& id : p.undated) state["receiptObservedUtc"][id]=now;
    for (const auto& [id, record] : p.records.items()) {
        // World::execute rejects a used ID with no matching request. Never allow a second debit.
        state["receipts"][id]={{"archived",true}};
        state["commandRequests"].erase(id);
        state["receiptObservedUtc"].erase(id);
    }
    state["revision"]=state.at("revision").get<uint64_t>()+1;
    world.restore(std::move(state));
    world.checkpoint(dir/"economy.json");
    require(fsync(directory)==0,"Checkpoint directory sync failed");
}
}
#ifndef SSW_RETENTION_TEST
int main(int argc,char** argv) try {
    require(argc==4 || argc==5,"Usage: receipt-cleanup GameData StateDirectory Days [--apply]");
    require(argc==4 || std::string(argv[4])=="--apply","Unknown option");
    size_t end=0;
    const int days=std::stoi(argv[3],&end);
    require(end==std::string(argv[3]).size(),"Invalid day count");
    umask(0077);
    const fs::path dir=argv[2];
    DirectoryLock lock(dir);
    const auto file=dir/"economy.json";
    require(fs::is_regular_file(file) && fs::is_regular_file(dir/"economy.json.live"),"Fenced checkpoint required");
    ssw::World world(ssw::Catalog::load(argv[1]));
    require(world.load_checkpoint(file) && world.state().at("npcAuthorityActive")==true,"Live checkpoint required");
    std::ifstream fence(dir/"economy.json.live");
    std::string id;
    require((fence>>id) && id==world.state().at("worldId").get<std::string>(),"World fence mismatch");
    const int64_t now=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    clean(world,dir,lock.fd,now,days,argc==5);
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
#endif
