#pragma once
#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <map>

namespace ssw {
// Private, immutable Freeverse registration receipts. Never projected into the
// NPC snapshot. Only a trusted worker may submit a validated UE career.
class PilotRegistry {
    std::filesystem::path root;
    std::mutex writer;
    std::map<std::string,json> summaries;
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
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH))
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
public:
    explicit PilotRegistry(std::filesystem::path path):root(std::move(path)) {}
    json roster(const std::string& world) {
        std::lock_guard lock(writer);
        if(!indexed){
            summaries.clear();
            if(std::filesystem::exists(root)){
                for(const auto& entry:std::filesystem::directory_iterator(root)){
                    if(entry.path().extension()!=".json")continue;
                    const auto record=read(entry.path());
                    if(record.at("worldId")==world) summaries.emplace(record.at("principal").get<std::string>(),summary(record));
                }
            }
            indexed=true;
        }
        json result=json::array();
        for(const auto& pair:summaries) result.push_back(pair.second);
        return result;
    }
    json run(const json& request,const std::string& world,const std::string& reference) {
        const std::string principal=request.at("principal"), owner=request.at("authorityId");
        check(principal.starts_with("EOS:") && hex(principal.substr(4),32) && hex(owner,32));
        check(request.at("worldId")==world && !world.empty() && !request.contains("banned"));
        const auto path=root/(principal.substr(4)+".json");
        std::lock_guard lock(writer);
        const bool exists=std::filesystem::exists(path);
        const auto action=request.at("action").get<std::string>();
        json result={{"principal",principal},{"worldId",world},{"authorityId",owner},{"ok",true}};
        json prior;
        if(exists) {
            prior=read(path);
            check(prior.at("schema")==1 && prior.at("worldId")==world && prior.at("principal")==principal);
            if(!prior.contains("banned")) prior["banned"]=false;
            if(prior.at("authorityId")!=owner) return {{"ok",false},{"error","Pilot already bound to another checkpoint"}};
        }
        if(action=="lookup"){
            result["found"]=exists;
            if(exists) result["record"]=prior;
            return result;
        }
        check(action=="register" || action=="migrate");
        auto record=result;
        record["schema"]=1;
        record["reference"]=exists?prior.at("reference").get<std::string>():reference;
        // Reserved for future multiplayer moderation. Imports cannot set or clear it.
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
            publish(path,record);
            if(indexed) summaries[principal]=std::move(row);
        }
        result["created"]=!exists;
        return result;
    }
};
}
