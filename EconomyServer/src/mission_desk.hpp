#pragma once
#include "TrafficStop.h"
#include <random>
#include <cmath>
#include <set>

namespace ssw {
// Called only under the admission lock. The pilot registry validates the worker
// lease before dispatch. Its atomic checkpoint contains the mission journal.
class MissionDesk {
    json rewards=json::object();
    json agents=json::object(),rules=json::object(),ships=json::object(),titles;
    std::map<std::string,json> active;
    std::map<std::string,std::string> aliases;
    static json load(const std::filesystem::path& file){
        std::ifstream in(file);
        return json::parse(in);
    }
    static bool includes(const json& a,const json& v){
        return std::find(a.begin(),a.end(),v)!=a.end();
    }
    static std::int64_t now(){
        return std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }
    bool eligible(const json& a,const json& r,const json& c) const {
        const auto empire=c.at("empire").get<std::string>();
        const int rank=c.at("rank");
        if(rank<1 || !c.at("graduate").get<bool>() || rank<a.at("MinimumRank").get<int>() ||
           rank<r.at("MinimumRank").get<int>() || a.at("Level")<r.at("MinimumAgentLevel") ||
           (a.at("Empire")!="Neutral" && a.at("Empire")!=empire) ||
           r.value("Empire",empire)!=empire || !includes(a.at("DynamicPools"),r.at("Pool")) ||
           a.at("System")!=c.at("system") || a.at("Region")!=c.at("region") ||
           (r.contains("Systems") && !includes(r.at("Systems"),a.at("System")))) return false;
        if(r.contains("RequiredAnyCompletedMissionIds") && !r.at("RequiredAnyCompletedMissionIds").empty()){
            bool pass=false;
            for(auto& id:r.at("RequiredAnyCompletedMissionIds")) pass|=includes(c.at("completed"),id);
            if(!pass) return false;
        }
        const auto design=c.at("design").get<std::string>();
        if(!ships.contains(design) || !c.at("serviceable").get<bool>()) return false;
        const auto& hull=ships.at(design);
        const auto role=r.at("HullRole");
        const int type=hull.at("ShipType").get<int>();
        const double capacity=hull.at("CargoCapacity").at("Tonnes");
        return capacity>=r.at("CargoTonnes").get<double>() && (role=="any" ||
            (role=="police" && design=="ZodiacPolice") || (role=="fighter" && (type&6)) || (role=="shuttle" && ((type&8) || hull.at("Category")=="Transport")) ||
            (role=="freighter" && capacity>=5) || (role=="mining" &&
            (design.find("Prospector")!=std::string::npos || design.find("Rockhopper")!=std::string::npos)));
    }
public:
    explicit MissionDesk(const std::filesystem::path& data){
        if(!std::filesystem::exists(data/"Agents/dynamic_jobs.json")) return;
        const auto directory=load(data/"Agents/agents.json"), policies=load(data/"Agents/dynamic_jobs.json");
        for(auto& a:directory) agents[a.at("Name").get<std::string>()]=a;
        for(auto& r:policies.at("Jobs")) rules[r.at("Id").get<std::string>()]=r;
        for(auto& h:load(data/"Ships/ships.json")) ships[h.at("Row").get<std::string>()]=h;
        titles=load(data/"Agents/mission_titles.json");
        const auto terms=load(data/"Agents/mission_rewards.json");
        auto validate=[](const json& row){
            for(auto key:{"BaseCredits","RecoveryBonus","SecondaryObjectiveBonus","TimeBonus","TimeLimitSeconds","CompletionPoints"})
                if(!row.at(key).is_number_integer() || row.at(key)<0 || row.at(key)>1000000000)
                    throw std::runtime_error("Invalid mission reward");
            if(row.at("BaseCredits")==0 || row.at("CompletionPoints")<1 || row.at("CompletionPoints")>100000 ||
               (row.at("TimeBonus")>0 && row.at("TimeLimitSeconds")==0)) throw std::runtime_error("Invalid mission terms");
        };
        validate(terms.at("Default"));
        rewards["Default"]=terms.at("Default");
        for(const auto& row:terms.at("Missions")){
            validate(row);
            auto& slot=rewards[row.at("CampaignId").dump()][row.at("MissionId").dump()];
            if(!slot.is_null()) throw std::runtime_error("Duplicate mission terms");
            slot=row;
        }
    }
    json schedule_for(const std::string& campaign) const {
        if(!titles.contains("missionStartSeconds")) return {{"ids",json::object()},{"order",json::array()},{"titles",json::object()},{"times",json::object()},{"branches",json::object()}};
        std::string key=campaign.size()==2 && campaign.front()=='0'?campaign.substr(1):campaign;
        for(const auto& [id,name]:titles.at("campaigns").items()) if(name==campaign) key=id;
        auto times=titles.at("missionStartSeconds").value(key,json::object());
        json ids=json::object();
        if(!times.empty()) for(const auto& [alias,title]:titles.at("missions").at(key).items()) {
            for(const auto& [number,offset]:titles.at("missionStartSeconds").at(key).items())
                if(titles.at("missions").at(key).at(number)==title) {
                    ids[alias]=number;
                    ids[number]=number;
                    ids[title.get<std::string>()]=number;
                    times[alias]=offset;
                    times[title.get<std::string>()]=offset;
                }
        }
        return {{"branches",titles.value("missionBranches",json::object()).value(key,json::object())},{"titles",titles.at("missions").value(key,json::object())},{"times",times},{"ids",ids},{"order",titles.at("missionOrder").value(key,json::array())}};
    }
    json reward_for(const std::string& campaign,const std::string& mission) const {
        std::string key=campaign.size()==2 && campaign.front()=='0'?campaign.substr(1):campaign;
        for(const auto& [id,name]:titles.at("campaigns").items()) if(name==campaign) key=id;
        if(rewards.contains(key)){
            const auto& table=rewards.at(key);
            if(table.contains(mission)) return table.at(mission);
            if(titles.at("missions").contains(key)){
                const auto& labels=titles.at("missions").at(key);
                const auto title=labels.value(mission,mission);
                for(const auto& [id,name]:labels.items())
                    if(name==title && table.contains(id)) return table.at(id);
            }
        }
        return rewards.at("Default");
    }
    void forget(const std::string& ref){
        active.erase(ref);
        std::erase_if(aliases,[&](const auto& a){return a.second==ref;});
    }
    void index(const json& record,const json& state){
        const auto ref=record.at("reference").get<std::string>();
        const auto principal=record.at("principal").get<std::string>();
        aliases[principal]=ref;
        aliases["pilot-"+ref]=ref;
        if(record.contains("career")){
            const auto& c=record.at("career");
            const auto name=c.value("name","");
            if(!name.empty() && c.contains("empire")){
                const auto& empire=c.at("empire");
                const auto prefix=empire.is_string()?empire.get<std::string>():empire.dump();
                aliases[prefix+":"+name]=ref;
            }
        }
        if(state.contains("active")) active[ref]=state.at("active");
        else active.erase(ref);
    }
    std::string identity(const std::string& id) const {
        auto it=aliases.find(id);
        return it==aliases.end()?id:"pilot-"+it->second;
    }
    bool busy(const std::string& pilot) const {
        const auto it=aliases.find(pilot);
        return it!=aliases.end() && active.contains(it->second) && active.at(it->second).at("deadline")>now();
    }
    std::function<bool(const std::string&)> flying;
    json handle(json& state,const json& record,const json& cmd,const std::string& ticket){
        const auto time=now();
        if(state.is_null()) state={{"offers",json::object()},{"history",json::object()},{"sequence",0}};
        auto& offers=state.at("offers");
        auto& history=state.at("history");
        if(state.contains("active") && state.at("active").at("deadline")<=time){
            auto expired=state.at("active");
            expired["outcome"]="expired";
            history[expired.at("id").get<std::string>()]=expired;
            state.erase("active");
        }
        const auto op=cmd.value("op","status"), id=cmd.value("id","");
        auto fail=[](const char* reason){return json{{"accepted",false},{"reason",reason}};};
        if(op=="status") return {{"accepted",true}};
        if(op=="offer"){
            const auto agent=cmd.at("agent").get<std::string>();
            if(!agents.contains(agent)) return fail("Unknown agent");
            const auto& a=agents.at(agent);
            const auto& c=cmd.at("context");
            if(offers.contains(agent) && offers.at(agent).at("expires")>time &&
               eligible(a,rules.at(offers.at(agent).at("rule").get<std::string>()),c))
                return {{"accepted",true},{"offer",offers.at(agent)}};
            std::vector<std::string> ids;
            std::vector<double> weights;
            const auto seed=std::stoull(record.at("reference").get<std::string>(),nullptr,16);
            std::mt19937_64 rng(seed^std::uint64_t(time/300));
            for(auto& [key,r]:rules.items()){
                if(!eligible(a,r,c)) continue;
                bool done=false,cooling=false;
                for(const auto& old:history) if(old.at("rule")==key && old.at("agent")==agent){
                    done|=old.at("outcome")=="completed";
                    cooling|=old.at("created").get<std::int64_t>()+r.at("CooldownSeconds").get<int>()>time;
                }
                if(cooling || (done && (!r.at("Repeatable").get<bool>() ||
                    std::generate_canonical<double,53>(rng)>=r.at("RepeatChance").get<double>()))) continue;
                ids.push_back(key);weights.push_back(r.at("Weight"));
            }
            if(ids.empty()) return fail("No eligible local assignment");
            const auto key=ids[std::discrete_distribution<size_t>(weights.begin(),weights.end())(rng)];
            const auto& r=rules.at(key);
            const auto credits=std::llround(r.at("BaseCredits").get<double>()*
                (1+r.at("LevelCreditMultiplier").get<double>()*std::max(0,a.at("Level").get<int>()-1)));
            const auto title=titles.at("jobs").at(key).get<std::string>();
            offers[agent]={{"agent",agent},{"id",ticket},{"rule",key},{"kind",r.at("Kind")},
                {"title",title},{"created",time},{"expires",time+r.at("OfferExpirySeconds").get<int>()},
                {"region",a.at("Region")},{"system",a.at("System")},{"station",a.at("Station")},
                {"seed",1+rng()%2147483646},{"credits",credits},{"score",r.at("CompletionScore")}};
            for(auto field:{"TimeBonusSeconds","TimeBonusCredits","RecoveryBonusCredits"})
                offers[agent]["reward"][field]=r.at(field);
            return {{"accepted",true},{"offer",offers.at(agent)}};
        }
        if(op=="accept"){
            if(state.contains("active")) return state.at("active").at("id")==id ? json{{"accepted",true}}:fail("Mission already active");
            if(flying(identity(record.at("principal")))) return fail("Already on a sortie");
            const auto agent=cmd.at("agent").get<std::string>();
            if(!offers.contains(agent) || offers.at(agent).at("id")!=id || offers.at(agent).at("expires")<=time)
                return fail("Offer expired or unavailable");
            auto job=offers.at(agent);
            const auto& r=rules.at(job.at("rule").get<std::string>());
            if(!eligible(agents.at(agent),r,cmd.at("context"))) return fail("Eligibility changed");
            job["start"]=time;
            job["deadline"]=time+r.at("TimeLimitSeconds").get<int>();
            job["step"]=0;
            job["hull"]=cmd.at("context").at("hull");
            state["active"]=job;
            offers.clear();
            return {{"accepted",true}};
        }
        if(history.contains(id)) return {{"accepted",true},{"receipt",history.at(id)}};
        if(!state.contains("active") || state.at("active").at("id")!=id) return fail("Wrong assignment");
        auto& job=state.at("active");
        if(op=="abandon") job["outcome"]="abandoned";
        else{
            // These fields are supplied only by the authenticated simulation worker.
            if(cmd.at("hull")!=job.at("hull") || cmd.at("step").get<int>()!=job.at("step").get<int>()+1)
                return fail("Stale objective or wrong hull");
            if(job.at("kind")=="TrafficStop" && op!="failed"){
                using namespace traffic;
                State stop;
                if(job.contains("inspection")){
                    const auto& saved=job.at("inspection");
                    stop={Phase(saved.at("phase").get<int>()),saved.at("clearMask"),saved.at("scanning"),
                          saved.at("held"),saved.at("pursuit")};
                }
                if(op=="progress"){
                    const auto& event=cmd.at("objectives");
                    Sample sample{event.at("slot"),event.at("metres"),event.at("powered"),
                                  event.at("harmed"),event.at("seconds")};
                    if(sample.slot < -1 || sample.slot > 2 || sample.metres < 0 ||
                       !(sample.seconds > 0 && sample.seconds <= 1)) return fail("Invalid scan interval");
                    Advance(stop,job.at("seed").get<unsigned>(),sample);
                    job["inspection"]={{"phase",int(stop.phase)},{"clearMask",stop.clearMask},
                        {"scanning",stop.scanning},{"held",stop.held},{"pursuit",stop.pursuit}};
                    if(stop.phase==Phase::Harm || stop.phase==Phase::Escape){
                        job["outcome"]="failed";
                        job["reason"]=stop.phase==Phase::Harm?"Protected transport damaged":"Smuggler escaped";
                        state["enforcement"]=Standing(state.value("enforcement",0),stop.phase);
                        history[id]=job;
                        state.erase("active");
                        return {{"accepted",true},{"receipt",history.at(id)}};
                    }
                }else if(op=="complete" && (stop.phase!=Phase::Return || !cmd.value("recovered",false) ||
                                            cmd.at("deliveredPermille")!=1000)){
                    return fail("Interdiction and recovery required");
                }
            }
            if(op=="progress"){
                if(cmd.at("objectives").dump().size()>8192) return fail("Objective payload too large");
                job["objectives"]=cmd.at("objectives");job["step"]=cmd.at("step");
                return {{"accepted",true}};
            }
            if(op=="failed") job["outcome"]="failed";
            else if(op=="complete"){
                const auto& r=job.contains("reward")?job.at("reward"):rules.at(job.at("rule").get<std::string>());
                const int fraction=cmd.at("deliveredPermille");
                if(fraction<=0 || fraction>1000) return fail("Invalid delivery");
                const auto elapsed=time-job.at("start").get<std::int64_t>();
                job["award"]=job.at("credits").get<std::int64_t>()*fraction/1000+
                    (elapsed<=r.at("TimeBonusSeconds").get<int>()?r.at("TimeBonusCredits").get<int>():0)+
                    (cmd.at("recovered").get<bool>()?r.at("RecoveryBonusCredits").get<int>():0);
                if(job.at("kind")=="TrafficStop")
                    state["enforcement"]=traffic::Standing(state.value("enforcement",0),traffic::Phase::Return);
                job["outcome"]="completed";
                state["unpaid"][id]=job.at("award");
            } else return fail("Unknown operation");
        }
        history[id]=job;
        state.erase("active");
        return {{"accepted",true},{"receipt",history.at(id)}};
    }
    void project(json& rows,const json& pilots) const {
        if(rows.contains("Campaigns") && titles.contains("campaigns"))for(auto& row:rows["Campaigns"]){
            const auto key=row.at(0).get<std::string>();
            row[0]=titles.at("campaigns").value(key,key);
            if(titles.at("missions").contains(key))row[2]=titles.at("missions").at(key).value(row.at(2).get<std::string>(),row.at(2).get<std::string>());
        }
        auto& flights=rows["Missions"];
        auto& seats=rows["Aircrew"];
        for(auto& f:flights){
            const std::string campaign=f[1],mission=f[0];
            if(titles.contains("campaigns")){
                const auto key=campaign.size()==2 && campaign.front()=='0'?campaign.substr(1):campaign;
                f[1]=titles.at("campaigns").value(key,campaign);
                if(titles.at("missions").contains(key))f[0]=titles.at("missions").at(key).value(mission,mission);
            }
            for(auto& s:seats) if(s[4]==f[6]){
                s[0]=f[0];
                for(auto& p:pilots) if(s[1]=="pilot-"+p[1].get<std::string>()) s[1]=p[0];
            }
        }
        for(auto& p:pilots){
            const auto ref=p[1].get<std::string>();
            if(!active.contains(ref)) continue;
            const auto& job=active.at(ref);
            if(job.at("deadline")<=now())continue;
            const bool online=p[11]!="";
            const auto key=ref+"/"+job.at("id").get<std::string>();
            flights.push_back({job.at("title"),"Freeverse",online?1:0,0,0,online?0:1,key,job.at("credits")});
            seats.push_back({job.at("title"),p[0],online?"Active":"Offline",job.at("hull"),key});
        }
    }
};
}
