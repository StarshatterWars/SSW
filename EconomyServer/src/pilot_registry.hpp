#pragma once
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <map>

#include "mission_desk.hpp"
namespace ssw {
// Private, immutable Freeverse registration receipts. Never projected into the
// NPC snapshot. Only a trusted worker may submit a validated UE career.
class PilotRegistry {
    std::filesystem::path root;
    std::mutex writer;
    MissionDesk& desk;
    std::map<std::string,json> summaries;
    // Public logout handles are independent of worker credentials and save versions.
    std::map<std::string,std::pair<std::string,std::int64_t>> sessions;
    static std::int64_t monotonic() {
        return std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    bool indexed=false;
    static json summary(const json& record) {
        const auto career=record.value("career",json::object());
        auto name=career.value("callsign",std::string());
        if(name.empty() || career.value("bCallsignFromPlatform",false)) name="Cadet";
        return json::array({name,record.at("reference"),record.at("origin")=="register"?"New":"Migrated",
            career.value("homeSystem","Janus"),career.value("homeRegion","Janek"),career.value("rank",0),
            career.value("bTrainingGraduate",false)?"Yes":"No",career.contains("hangarShips")?career.at("hangarShips").size():0,
            career.contains("skills")?career.at("skills").size():0,record.at("origin")=="register"?"None":(record.value("recoveredPrevious",false)?"Previous":"Current"),
            record.value("banned",false)?"Yes":"No"});
    }
    static bool hex(const std::string& s, size_t n) {
        return s.size()==n && s.find_first_not_of("0123456789abcdef")==std::string::npos &&
               s.find_first_not_of('0')!=std::string::npos;
    }
    static void check(bool ok) {
        if(!ok) throw std::invalid_argument("Invalid pilot registration");
    }
    static json read(const std::filesystem::path& path) {
        std::ifstream in(path,std::ios::binary);
        if(!in) throw std::runtime_error("Pilot storage unavailable");
        return json::parse(in);
    }
    static void publish(const std::filesystem::path& path,const json& record) {
        auto tmp=path;
        tmp+=".pending";
        {
            std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
            out<<record;
            out.close();
            if(!out) throw std::runtime_error("Pilot write failed");
        }
#ifdef _WIN32
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|MOVEFILE_REPLACE_EXISTING))
            throw std::runtime_error("Pilot commit failed");
#else
        auto sync=[](const auto& p){
            int fd=::open(p.c_str(),O_RDONLY);
            if(fd<0) throw std::runtime_error("Pilot storage unavailable");
            int result=::fsync(fd);
            ::close(fd);
            if(result) throw std::runtime_error("Pilot sync failed");
        };
        sync(tmp);
        std::filesystem::rename(tmp,path);
        sync(path.parent_path());
#endif
    }
    // Mirror exactly the latest acknowledged revision, not an earlier wallet.
    // A verified replica is authoritative during an interrupted two-file write.
    static json checked(const std::filesystem::path& path){
        auto mirror=path;
        mirror+=".verified";
        if(!std::filesystem::exists(mirror)) return read(path); // legacy
        const auto envelope=read(mirror);
        const auto& value=envelope.at("record");
        check(envelope.at("file")==path.filename().string() && envelope.at("checksum")==checksum(value));
        bool exact=false;
        try{exact=read(path)==value;}catch(const std::exception&){}
        if(!exact) publish(path,value);
        return value;
    }
    static std::uint64_t checksum(const json& record){
        std::uint64_t value=14695981039346656037ull;
        for(unsigned char ch:record.dump()){value^=ch;value*=1099511628211ull;}
        return value;
    }
    static void commit(const std::filesystem::path& path,const json& value){
        auto mirror=path;
        mirror+=".verified";
        publish(mirror,{{"record",value},{"file",path.filename().string()},{"checksum",checksum(value)}});
        publish(path,value);
    }
    // A durable intent makes a crash during deletion recoverable. The remaining
    // marker prevents silently restoring the old career from a legacy save.
    void finish_delete(const std::string& key) {
        check(hex(key,32));
        for(const char* suffix:{".current.verified.pending",".json.verified.pending",".current.verified",".json.verified",".current.pending",".json.pending",".current",".json"})
            std::filesystem::remove(root/(key+suffix));
        publish(root/(key+".deleted"),true);
        std::filesystem::remove(root/(key+".deleting"));
    }
public:
    PilotRegistry(std::filesystem::path path,MissionDesk& missions):root(std::move(path)),desk(missions) {}
    json roster(const std::string& world) {
        std::lock_guard lock(writer);
        if(!indexed){
            summaries.clear();
            if(std::filesystem::exists(root)){
                std::vector<std::string> interrupted;
                for(const auto& entry:std::filesystem::directory_iterator(root))
                    if(entry.path().extension()==".deleting" && read(entry.path())==world)
                        interrupted.push_back(entry.path().stem().string());
                for(const auto& key:interrupted) finish_delete(key);
                std::vector<std::filesystem::path> mirrors;
                for(const auto& entry:std::filesystem::directory_iterator(root))
                    if(entry.path().extension()==".verified") mirrors.push_back(entry.path().parent_path()/entry.path().stem());
                for(const auto& path:mirrors) checked(path);
                for(const auto& entry:std::filesystem::directory_iterator(root)){
                    if(entry.path().extension()!=".json")continue;
                    const auto record=checked(entry.path());
                    if(record.at("worldId")!=world) continue;
                    const auto principal=record.at("principal").get<std::string>();
                    check(entry.path().stem().string()==principal.substr(4));
                    if(!std::filesystem::exists(entry.path().string()+".verified")) commit(entry.path(),record);
                    summaries.emplace(principal,summary(record));
                    desk.index(record,json::object());
                    auto save=entry.path();
                    save.replace_extension(".current");
                    if(std::filesystem::exists(save)){
                        auto live=checked(save);
                        check(live.at("worldId")==world && live.at("principal")==principal && live.at("reference")==record.at("reference"));
                        if(!std::filesystem::exists(save.string()+".verified")) commit(save,live);
                        desk.index(record,live.value("desk",json::object()));
                        if(live.value("generation","")==record.value("generation","") && live.at("principal")==principal)
                            sessions[principal]={live.value("logoutHandle",""),live.value("expires",std::int64_t{})};
                    }
                }
            }
            indexed=true;
        }
        json result=json::array();
        const auto now=monotonic();
        for(const auto& [principal,row]:summaries){
            result.push_back(row);
            auto it=sessions.find(principal);
            const bool active=it!=sessions.end() && it->second.second>now && it->second.second-now<=25;
            result.back().push_back(active?it->second.first:"");
        }
        return result;
    }
    json moderate(const json& request,const std::string& world,const std::string& generation) {
        const auto ref=request.at("reference").get<std::string>();
        const bool logout=request.contains("logout");
        const bool deleting=request.contains("delete");
        const bool target=!deleting && !logout && request.at("banned").get<bool>();
        check(hex(ref,16) && request.size()==2);
        std::lock_guard lock(writer);
        // A browser can address only an already projected, unambiguous reference.
        std::string account;
        for(const auto& [principal,row]:summaries) if(row.at(1)==ref) {
            check(account.empty());
            account=principal;
        }
        check(indexed && account.starts_with("EOS:") && hex(account.substr(4),32));
        auto path=root/(account.substr(4)+".json");
        auto record=checked(path);
        check(record.at("worldId")==world && record.at("reference")==ref && record.at("principal")==account);
        if(deleting){
            const auto key=account.substr(4);
            const auto name=record.value("career",json::object()).value("name","");
            const auto confirmation=name.empty()?summaries.at(account).at(0).get<std::string>():name;
            check(!confirmation.empty() && request.at("delete")==confirmation);
            const auto current=root/(key+".current");
            if(std::filesystem::exists(current) || std::filesystem::exists(current.string()+".verified")){
                const auto live=checked(current);
                check(live.at("principal")==account && live.at("reference")==ref && live.at("worldId")==world);
                const auto wall=std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                const auto remaining=live.value("expires",std::int64_t{})-monotonic();
                if(live.value("generation","")==record.value("generation","") && remaining>0 &&
                   (remaining<=25 || live.value("wallExpires",std::int64_t{})>wall))
                    return {{"ok",false},{"error","Pilot is online"}};
            }
            if(record.value("banned",false) || desk.flying(desk.identity(account)))
                return {{"ok",false},{"error","Pilot banned or assigned to a sortie"}};
            publish(root/(key+".deleting"),world);
            finish_delete(key);
            desk.forget(ref);
            summaries.erase(account);
            sessions.erase(account);
            return {{"ok",true},{"reference",ref},{"deleted",true}};
        }
        if(logout){
            const auto handle=request.at("logout").get<std::string>();
            const auto it=sessions.find(account);
            check(hex(handle,16) && it!=sessions.end() && it->second.first==handle &&
                  it->second.second>monotonic() && !record.value("banned",false));
            record["generation"]=generation;
            commit(path,record);
            sessions.erase(account);
            return {{"ok",true},{"reference",ref},{"logout",handle}};
        }
        if(record.value("banned",false)!=target){
            record["banned"]=target;
            // Rotate the ownership generation even on an immediate unban. An
            // old worker must never be able to resume writing that career.
            record["generation"]=generation;
            commit(path,record);
            sessions.erase(account);
            summaries[account]=summary(record);
        }
        return {{"ok",true},{"reference",ref},{"banned",target}};
    }
    json run(const json& request,const std::string& world,const std::string& reference) {
        const std::string principal=request.at("principal"), owner=request.at("authorityId");
        check(principal.starts_with("EOS:") && hex(principal.substr(4),32) && hex(owner,32));
        check(request.at("worldId")==world && !world.empty() && !request.contains("banned"));
        const auto path=root/(principal.substr(4)+".json");
        std::lock_guard lock(writer);
        if(std::filesystem::exists(root/(principal.substr(4)+".deleting")) ||
           (request.at("action")=="migrate" && std::filesystem::exists(root/(principal.substr(4)+".deleted"))))
            return {{"ok",false},{"error","Fresh registration required"}};
        const bool exists=std::filesystem::exists(path) || std::filesystem::exists(path.string()+".verified");
        const auto action=request.at("action").get<std::string>();
        json result={{"principal",principal},{"worldId",world},{"authorityId",owner},{"ok",true}};
        json prior;
        if(exists) {
            prior=checked(path);
            check(prior.at("schema")==1 && prior.at("worldId")==world && prior.at("principal")==principal);
            if(!prior.contains("banned")) prior["banned"]=false;
        }
        if(exists && prior.at("banned").get<bool>()) return {{"ok",false},{"error","Pilot suspended"}};
        if(action=="acquire" || action=="sync" || action=="release"){
            const auto session=request.at("sessionId").get<std::string>();
            check(hex(session,32));
            const auto now=std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            const auto conflict=[](){return json{{"ok",false},{"error","Pilot lease or checkpoint conflict"}};};
            if(!exists){
                check(action=="acquire");
                result["missing"]=true;
                return result;
            }
            const auto save=root/(principal.substr(4)+".current");
            const bool saved=std::filesystem::exists(save) || std::filesystem::exists(save.string()+".verified");
            json live=saved?checked(save):json{{"schema",1},{"principal",principal},{"worldId",world},
                {"reference",prior.at("reference")},{"version","0"}};
            check(live.at("worldId")==world && live.at("principal")==principal && live.at("schema")==1 &&
                  live.at("reference")==prior.at("reference"));
            // A service restart does not revoke a still-connected worker. Use the
            // kernel monotonic clock on the same boot, UTC after a host reboot.
            const auto wall=std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const auto expires=live.value("expires",std::int64_t{});
            const auto generation=prior.value("generation","");
            const bool held=live.value("generation","")==generation && expires>now && (expires-now<=25 || live.value("wallExpires",std::int64_t{})>wall);
            const bool mine=live.value("writer","")==owner && live.value("session","")==session;
            if(action=="acquire"){
                if((held && !mine) || (mine && live.value("generation","")!=generation)) return conflict();
                if(!held || !mine) live["logoutHandle"]=reference;
                // Only the original checkpoint may seed an old, registration-only record.
                if(!live.contains("payload") && prior.at("authorityId")!=owner) return conflict();
                live["generation"]=generation;
                live["writer"]=owner;
                live["session"]=session;
                if(live.contains("payload")) result["payload"]=live.at("payload");
            }else{
                if(!held || !mine || live.at("version")!=request.at("version")) return conflict();
                const auto& data=request.at("payload").get_ref<const std::string&>();
                check(data.starts_with("R1ZBU") && data.size()>=24 && data.size()%4==0 &&
                      data.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")==std::string::npos);
                if(request.contains("settled")){
                    for(const auto& id:request.at("settled"))
                        if(live.contains("desk") && live["desk"].contains("unpaid"))live["desk"]["unpaid"].erase(id.get<std::string>());
                }
                if(request.contains("mission") && action=="sync"){
                    try{result["mission"]=desk.handle(live["desk"],prior,request.at("mission"),reference);}
                    catch(const json::exception&){return conflict();}
                }
                live["payload"]=data;
                live["version"]=reference;
            }
            live["wallExpires"]=action=="release"?0:wall+25;
            live["expires"]=action=="release"?0:now+25;
            result["version"]=live.at("version");
            if(live.contains("desk")){
                auto& journal=live.at("desk");
                result["enforcement"]=journal.value("enforcement",0);
                if(journal.contains("active")) result["activeMission"]=journal.at("active");
                if(journal.contains("unpaid")) result["unpaid"]=journal.at("unpaid");
            }
            commit(save,live);
            if(action=="sync" && request.contains("mission"))desk.index(prior,live.at("desk"));
            if(action=="release") sessions.erase(principal);
            else sessions[principal]={live.value("logoutHandle",""),now+25};
            return result;
        }
        if(exists && prior.at("authorityId")!=owner)
            return {{"ok",false},{"error","Pilot already bound to another checkpoint"}};
        if(action=="lookup"){
            result["found"]=exists;
            if(exists) result["record"]=prior;
            return result;
        }
        check(action=="register" || action=="migrate");
        auto record=result;
        record["schema"]=1;
        if(exists && prior.contains("generation")) record["generation"]=prior.at("generation");
        record["reference"]=exists?prior.at("reference").get<std::string>():reference;
        // Only the separate operations endpoint can change moderation state.
        record["banned"]=exists && prior.at("banned").get<bool>();
        record["origin"]=action;
        record["credits"]="50000";
        if(action=="migrate"){
            const auto& bundle=request.at("bundle");
            const std::string digest=bundle.at("sourceDigest"),base=bundle.at("baseSlot"),
                profile=bundle.at("profileSlot"),credits=bundle.at("credits");
            check(bundle.at("schema")==1 && hex(digest,40) && base.starts_with("PlayerSave_") &&
                  base.size()==43 && base.find_first_not_of("0123456789abcdefABCDEF",11)==std::string::npos);
            check(profile==base || (profile.starts_with(base+"_Profile_") && profile.size()==base.size()+41 &&
                  profile.find_first_not_of("0123456789abcdefABCDEF",base.size()+9)==std::string::npos));
            const auto& files=bundle.at("files");
            check(files.is_object() && files.contains(base) && files.contains(profile));
            for(auto& [slot,hash]:files.items())
                check(slot.size()<=200 && slot.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==std::string::npos &&
                      hex(hash.get<std::string>(),40));
            std::int64_t amount{};
            auto parsed=std::from_chars(credits.data(),credits.data()+credits.size(),amount);
            check(parsed.ec==std::errc{} && amount>=0 && std::to_string(amount)==credits);
            auto career=json::parse(bundle.at("career").get<std::string>());
            check(career.is_object() && !career.empty() && !career.contains("economy") && !career.contains("traffic"));
            for(const auto* field:{"banned","hudMode","hudColor","mfdModes","forceFeedbackLevel","chatMacros",
                                    "gridMode","gunSightMode","localStateRevision","viewedFactionBriefings"})
                career.erase(field);
            record["career"]=std::move(career);
            record["credits"]=credits;
            record["sourceDigest"]=digest;
            record["profileSlot"]=profile;
            record["files"]=files;
            record["recoveredPrevious"]=bundle.at("recoveredPrevious").get<bool>();
            const auto& wallets=bundle.at("ledger").at("wallets");
            check(wallets.is_object() && wallets.size()==1 &&
                  (wallets.contains(principal) || wallets.contains("eOS:"+principal.substr(4))) &&
                  wallets.begin().value()==credits);
            record["legacyLedger"]=bundle.at("ledger");
        } else check(!request.contains("bundle") && !request.contains("credits"));
        if(exists && prior!=record) return {{"ok",false},{"error","Existing pilot cannot be overwritten"}};
        if(!exists){
            std::filesystem::create_directories(root);
#ifndef _WIN32
            std::filesystem::permissions(root,std::filesystem::perms::owner_all);
#endif
            if(action=="migrate"){
                // Claim first. Interrupted commits can be retried only by the same account.
                for(const auto& key:{record.at("sourceDigest").get<std::string>(),record.at("profileSlot").get<std::string>()}){
                    auto claim=root/(key+".claim");
                    if(std::filesystem::exists(claim)){
                        if(read(claim)!=principal) return {{"ok",false},{"error","Save already claimed"}};
                    }else publish(claim,principal);
                }
            }
            auto row=summary(record);
            commit(path,record);
            desk.index(record,json::object());
            if(indexed) summaries[principal]=std::move(row);
        }
        result["created"]=!exists;
        return result;
    }
};
}
