#include "ssw/timelines.hpp"
#include <algorithm>
#include "campaign_sets.hpp"
#include <iostream>

namespace ssw {
namespace {
using Error = TimelineRegistry::Error;
using Clock = TimelineRegistry::Clock;
constexpr size_t seats=8;
std::int64_t campaignUtc() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
bool advertised(const json& meta){
    return meta.at("mode")=="coop" && meta.value("public",false) && meta.at("campaignId")=="2";
}
void deploy_campaign(json& state){
    const auto campaign=state.at("campaign").at("campaignId");
        // Campaign opening deployment only. Freeverse and restored runs keep their locations.
        if(campaign=="3" || campaign=="03" || campaign=="Operation Shining Fortress"){
            for(auto& group:state.at("formations")){
                if(group.at("hulls").contains("Alliance/3") && group.at("hulls").at("Alliance/3").at("name")=="Titan"){
                    group["region"]="Borova";
                    group["system"]="Borova";
                }
            }
        }
}
bool scheduled(const json& meta) {
    return meta.value("startsAtUtc",std::int64_t{0})>campaignUtc();
}
constexpr auto lease = std::chrono::minutes(2);

// Narrative time is independent of the continuously running Freeverse and
// the occupied campaign simulation. Store integer seconds and a UTC anchor.
// Elapsed time beyond the next hold is discarded, never banked.
using Seconds=std::int64_t;
Seconds campaign_seconds(const json& meta,Seconds now) {
    const Seconds base=meta.value("campaignSeconds",Seconds{0});
    if(!meta.contains("clockAnchorUtc"))return base;
    const Seconds elapsed=std::max<Seconds>(0,now-meta.at("clockAnchorUtc").get<Seconds>());
    return std::min(base+elapsed,meta.value("holdAtSeconds",base+elapsed));
}
void resume_story(json& meta,Seconds current,Seconds now,const json& times) {
    meta["campaignSeconds"]=current;
    meta["clockAnchorUtc"]=now;
    meta.erase("holdAtSeconds");
    for(const auto& value:times) {
        const auto start=value.get<Seconds>();
        if(start>current && (!meta.contains("holdAtSeconds") || start<meta.at("holdAtSeconds").get<Seconds>()))
            meta["holdAtSeconds"]=start;
    }
}

std::string label(const json& body, const char* key) {
    const auto value = body.at(key).get<std::string>();
    if (value.empty() || value.size()>128 || value.find_first_of("\r\n\0",0,3)!=std::string::npos)
        throw Error{400,"Invalid identifier"};
    return value;
}
void check_id(const std::string& id) {
    if (id.size()!=64 || id.find_first_not_of("0123456789abcdef")!=std::string::npos)
        throw Error{400,"Invalid worldId"};
}
}

struct TimelineRegistry::Run {
    struct Session { std::string pilot; Clock::time_point expires; };
    std::mutex mutex;
    World world;
    std::filesystem::path file;
    std::map<std::string,Session> sessions;
    // Isolated patrols expire with the participant's lease. They never enter the story ledger.
    std::map<std::string,json> patrols;
    Clock::time_point last=Clock::now();
    bool dirty=false, failed=false;
    json plan; // Immutable catalog snapshot, protected by this run's mutex.

    Run(const Catalog& seed, std::filesystem::path path):world(seed),file(std::move(path)) {}

    bool online(const json& pilot) const {
        return std::any_of(sessions.begin(), sessions.end(), [&](const auto& entry){
            return entry.second.pilot==pilot.get_ref<const std::string&>();
        });
    }

    // A disconnected pilot is a casualty, never an empty seat. Called while holding
    // the run lock, including after a restart (leases are deliberately not restored).
    void reconcile() {
        std::erase_if(patrols,[this](const auto& entry){return !online(entry.first);});
        auto& meta=world.state_.at("campaign");
        if (!meta.contains("sortie")) return;
        auto& flight=meta.at("sortie");
        bool survivor=false, changed=false;
        for (auto& slot:flight.at("slots")) {
            if (slot.at("control")!="pilot") continue;
            if (online(slot.at("pilotId"))) { survivor=true; continue; }
            slot["control"]="lost";
            changed=true;
        }
        if (!survivor) {
            flight["outcome"]="lost";
            meta["sortieHistory"].push_back(flight);
            meta.erase("sortie");
            changed=true;
        }
        if (changed) {
            meta["revision"]=meta.at("revision").get<std::uint64_t>()+1;
            dirty=true;
            save();
        }
    }

    void advance(Clock::time_point now) {
        if (failed) throw Error{503,"Campaign unavailable"};
        auto until=last;
        for (const auto& [key,s]:sessions) until=std::max(until,std::min(now,s.expires));
        if (until>last) {
            try { world.advance(std::chrono::duration<double>(until-last).count()); }
            catch (...) { failed=true; throw Error{503,"Campaign clock suspended"}; }
            dirty=true;
        }
        last=now;
        std::erase_if(sessions,[now](const auto& pair){return pair.second.expires<=now;});
        reconcile();
    }

    void save() {
        if (!dirty) return;
        try { world.checkpoint(file); dirty=false; }
        catch (...) { failed=true; throw Error{503,"Campaign checkpoint failed"}; }
    }
};

TimelineRegistry::TimelineRegistry(std::filesystem::path root, Catalog seed,
                                   const Universe& universe, Token token)
    :root_(std::move(root)),seed_(std::move(seed)),universe_(universe),token_(std::move(token)) {}

std::shared_ptr<TimelineRegistry::Run> TimelineRegistry::resolve(const std::string& id,bool joining) {
    check_id(id);
    std::lock_guard lock(registry_);
    if (auto it=runs_.find(id);it!=runs_.end()) return it->second;
    if (!joining) throw Error{403,"Session required"};
    const auto file=root_/id/"economy.json";
    if (!std::filesystem::exists(file)) throw Error{403,"Membership required"};
    auto run=std::make_shared<Run>(seed_,file);
    // Never fall back to an older membership list after a revocation.
    try {
        if (!run->world.load_checkpoint(file,false)) throw Error{503,"Missing campaign"};
        universe_.seed(run->world.state_);
        run->dirty=true;
        const auto& state=run->world.state();
        const auto& meta=state.at("campaign");
        if (state.at("worldId")!=id || meta.at("schema")!=1 ||
            !meta.at("members").is_array() || meta.at("members").size()>(meta.at("mode")=="solo"?1:seats) ||
            (meta.contains("invites") && !meta.at("invites").is_array()) ||
            (meta.contains("revoked") && !meta.at("revoked").is_array()) ||
             std::find(meta.at("members").begin(),meta.at("members").end(),meta.at("leader"))==meta.at("members").end())
            throw Error{503,"Invalid campaign checkpoint"};
        if (meta.at("catalogVersion")!=universe_.clock(0).at("catalogVersion"))
            throw Error{409,"Campaign requires catalog migration"};
    } catch (const std::exception&) { throw Error{503,"Cannot restore campaign"}; }
    runs_.emplace(id,run);
    return run;
}

// Only live timelines can have connected crew. Never wake an idle world for Ops.
// Never enforce admission using redacted names or truncated Ops references.
std::vector<std::string> TimelineRegistry::occupied_pilots(const std::string& except) {
    std::vector<std::shared_ptr<Run>> current;
    {
        std::lock_guard guard(registry_);
        for(const auto& [id,run]:runs_) if(id!=except) current.push_back(run);
    }
    std::vector<std::string> ids;
    for(const auto& run:current){
        std::lock_guard lock(run->mutex);
        const auto& meta=run->world.state().at("campaign");
        for(const auto& entry:run->patrols)ids.push_back(entry.first);
        if(!meta.contains("sortie")) continue;
        for(const auto& slot:meta.at("sortie").at("slots"))
            if(slot.at("control")=="pilot") ids.push_back(slot.at("pilotId").get<std::string>());
    }
    return ids;
}

json TimelineRegistry::manage(const json& command){
    const auto action=label(command,"campaignAction"),ref=label(command,"reference");
    if((action!="delete" && action!="restart") || ref.size()!=16)throw Error{400,"Invalid campaign control"};
    std::string id;
    if(std::filesystem::exists(root_))for(const auto& dir:std::filesystem::directory_iterator(root_)){
        const auto name=dir.path().filename().string();
        if(dir.is_symlink() || !dir.is_directory() || name.size()!=64 || !name.starts_with(ref))continue;
        if(!id.empty())throw Error{409,"Ambiguous campaign"};
        id=name;
    }
    if(id.empty())throw Error{404,"Unknown campaign"};
    auto run=resolve(id,true);
    std::scoped_lock lock(newsMutex_,run->mutex,registry_);
    if(run.use_count()!=2 || run->failed || !run->sessions.empty())
        throw Error{409,"Campaign is busy"};
    const auto& meta=run->world.state().at("campaign");
    if(meta.contains("sortie") || command.at("revision")!=meta.at("revision"))
        throw Error{409,"Campaign changed or in flight"};
    const auto archive=root_.parent_path()/"retired-campaigns";
    std::filesystem::create_directories(archive);
    const auto retired=archive/(id+"-"+token_());
    std::shared_ptr<Run> fresh;
    if(action=="restart"){
        fresh=std::make_shared<Run>(seed_,run->file);
        auto& state=fresh->world.state_;
        universe_.seed(state);
        state["worldId"]=id;
        auto& copy=state["campaign"]=json::object();
        for(auto k:{"schema","campaignId","mode","leader","public","invites","members","revoked","catalogVersion"})
            if(meta.contains(k))copy[k]=meta.at(k);
        copy["epoch"]=copy["startsAtUtc"]=campaignUtc();
        copy["campaignSeconds"]=0;
        copy["missions"]=json::array();
        copy["revision"]=meta.at("revision").get<std::uint64_t>()+1;
        deploy_campaign(state);
        fresh->dirty=true;
    }
    std::filesystem::rename(root_/id,retired);
    if(fresh){
        try{std::filesystem::create_directory(root_/id);fresh->save();}
        catch(...){
            if(std::filesystem::exists(root_/id))std::filesystem::rename(root_/id,archive/(id+"-failed-"+token_()));
            std::filesystem::rename(retired,root_/id);
            throw;
        }
        runs_[id]=fresh;
    }else runs_.erase(id);
    announcements_.erase(id);
    newsIndexed_=false;
    return {{"ok",true},{"reference",ref},{"campaignAction",action}};
}

void TimelineRegistry::mission_roster(json& roster) {
    std::vector<std::pair<std::string,std::shared_ptr<Run>>> current;
    {
        std::lock_guard guard(registry_);
        current.assign(runs_.begin(),runs_.end());
    }
    // Include cold campaigns without activating their clocks or granting leases.
    if(std::filesystem::exists(root_))for(const auto& dir:std::filesystem::directory_iterator(root_)){
        const auto key=dir.path().filename().string();
        if(dir.is_symlink() || !dir.is_directory() || key.size()!=64 ||
           std::any_of(current.begin(),current.end(),[&](const auto& item){return item.first==key;}))continue;
        try{current.emplace_back(key,resolve(key,true));}catch(const Error&){continue;}
    }
    auto& monitor=roster["Campaigns"]=json::array();
    auto& missions=roster["Missions"]=json::array();
    auto& crew=roster["Aircrew"]=json::array();
    for(const auto& [id,run]:current){
        std::lock_guard lock(run->mutex);
        if(run->failed) continue;
        const auto& meta=run->world.state().at("campaign");
        const auto campaign=meta.at("campaignId").get<std::string>();
        if(run->plan.is_null() && mission_schedule)run->plan=mission_schedule(campaign);
        const auto& plan=run->plan;
        const auto seconds=campaign_seconds(meta,campaignUtc());
        std::string next,remaining,progress;
        if(plan.is_object()){
            json done=json::object();
            for(const auto& leg:meta.at("missions")){
                const auto key=leg.at("missionId").get<std::string>();
                done[plan.at("ids").value(key,key)]=true;
                for(const auto& skip:leg.value("bypassed",json::array()))done[skip.get<std::string>()]=true;
            }
            size_t count=0;
            for(const auto& item:plan.at("order")){
                const auto key=item.get<std::string>();
                if(done.contains(key)){++count;continue;}
                if(!next.empty())continue;
                next=plan.at("titles").value(key,key);
                const auto gate=sets::gate(key,meta);
                auto goals=gate.value("objectives",json::array()),met=gate.value("completedObjectives",json::array());
                if(key=="2204"){
                    goals={"Minefield A","Minefield B","Minefield C","Minefield D","Minefield E","Udel 805"};
                    met=meta.value("trellisResults",json::array());
                }
                for(const auto& goal:goals)if(std::find(met.begin(),met.end(),goal)==met.end())
                    remaining+=(remaining.empty()?"":", ")+goal.get<std::string>();
            }
            progress=std::to_string(count)+"/"+std::to_string(plan.at("order").size());
        }
        const bool flying=meta.contains("sortie");
        const std::string phase=scheduled(meta)?"Scheduled":flying?"In flight":next.empty()?"Story complete":
            !meta.contains("clockAnchorUtc") || seconds>=meta.value("holdAtSeconds",seconds+1)?"Waiting":"Running";
        monitor.push_back({campaign,id.substr(0,16),flying?meta.at("sortie").at("missionId"):json(""),0,0,0,"",
            advertised(meta)?"Public":meta.at("mode")=="solo"?"Solo":"Invite only",phase,seconds,progress,next,remaining,
            meta.value("operations",json::object()).value("titan",""),meta.at("revision"),
            !flying && run->sessions.empty()?"Offline":"Busy"});
        if(!flying)continue;
        const auto& flight=meta.at("sortie");
        const auto now=Clock::now();
        const auto ref=id.substr(0,16)+"/"+flight.at("attemptId").get<std::string>();
        size_t active=0,ai=0,lost=0,offline=0;
        auto add=[&](const json& slot,bool support){
            const auto pilot=slot.value("pilotId","");
            const bool online=!pilot.empty() && std::any_of(run->sessions.begin(),run->sessions.end(),
                [&](const auto& item){return item.second.pilot==pilot && item.second.expires>now;});
            std::string status;
            if(slot.at("control")=="ai"){++ai;status=support?"AI reserve":"AI";}
            else if(slot.at("control")=="lost"){++lost;status="Lost";}
            else if(online){++active;status="Active";}
            else{++offline;status="Offline";}
            // Campaign IDs are empire:callsign. Do not project provider credentials.
            auto label=pilot.empty()?"":pilot.size()>48 || pilot.find("EOS:")!=std::string::npos ||
                pilot.find("Steam:")!=std::string::npos || pilot.find('@')!=std::string::npos?"Pilot":pilot;
            crew.push_back({flight.at("missionId"),label,status,slot.at("aircraft"),ref});
        };
        for(const auto& slot:flight.at("slots")) add(slot,false);
        if(flight.contains("support")) for(const auto& slot:flight.at("support")) add(slot,true);
        auto& row=monitor.back();
        row[3]=active;row[4]=ai;row[5]=lost;row[6]=ref;
        missions.push_back({flight.at("missionId"),meta.at("campaignId"),active,ai,lost,offline,ref,
            flight.contains("reward")?flight.at("reward").at("BaseCredits"):json(nullptr)});
    }
}

json TimelineRegistry::request(const std::string& op,const json& input,const std::string& session,const std::string& graduate) {
    if (!input.is_object()) throw Error{400,"Object required"};
    if ((op=="create" || op=="join") && label(input,"pilotId")!=graduate)
        throw Error{403,"Pass flight training first"};
    if (op=="browse" || op=="news") {
        const auto pilot=label(input,"pilotId");
        json rows=json::array();
        std::unique_lock newsLock(newsMutex_,std::defer_lock);
        if(op=="news")newsLock.lock();
        if ((op!="news" || !newsIndexed_) && std::filesystem::exists(root_)) for (const auto& dir:std::filesystem::directory_iterator(root_)) {
            if (dir.is_symlink() || !dir.is_directory()) continue;
            const auto id=dir.path().filename().string();
            try {
                auto run=resolve(id,true);
                std::lock_guard lock(run->mutex);
                if (run->failed) continue;
                const auto& meta=run->world.state().at("campaign");
                if (op=="news") {
                    if (advertised(meta) && meta.contains("startsAtUtc"))
                        announcements_[id]={{"campaignId",meta.at("campaignId")},{"startsAtUtc",meta.at("startsAtUtc")}};
                    std::lock_guard guard(registry_);
                    if (run.use_count()==2 && run->sessions.empty() && !run->dirty) runs_.erase(id);
                    continue;
                }
                const auto& members=meta.at("members");
                const bool mine=std::find(members.begin(),members.end(),pilot)!=members.end();
                const auto blocked=meta.value("revoked",json::array());
                const bool open=advertised(meta) &&
                    std::find(blocked.begin(),blocked.end(),pilot)==blocked.end();
                const auto invites=meta.value("invites",json::array());
                const bool invited=std::find(invites.begin(),invites.end(),pilot)!=invites.end();
                if (open || mine || invited) {
                    const auto now=Clock::now();
                    const auto online=std::count_if(run->sessions.begin(),run->sessions.end(),
                        [now](const auto& item){return item.second.expires>now;});
                    rows.push_back({{"worldId",id},{"campaignId",meta.at("campaignId")},{"leader",meta.at("leader")},
                        {"mode",meta.at("mode")},{"public",open},{"member",mine},{"invited",invited},
                        {"capacity",meta.at("mode")=="solo"?1:seats},{"pilots",members.size()},
                        {"startsAtUtc",meta.value("startsAtUtc",std::int64_t{0})},{"scheduled",scheduled(meta)},
                        {"online",online},{"inFlight",meta.contains("sortie")},{"completed",meta.at("missions").size()}});
                }
                // Don't retain an idle simulation just because somebody opened the browser.
                std::lock_guard guard(registry_);
                if (run.use_count()==2 && run->sessions.empty() && !run->dirty) runs_.erase(id);
            } catch (const Error&) { continue; }
        }
        if(op=="news"){
            newsIndexed_=true;
            const Seconds now=campaignUtc();
            for(auto it=announcements_.begin();it!=announcements_.end();){
                const auto start=it->second.at("startsAtUtc").get<Seconds>();
                if(now-start>=86400){it=announcements_.erase(it);continue;}
                if(start<=now || input.value("includeUpcoming",false))rows.push_back(it->second);
                ++it;
            }
            newsLock.unlock();
            if(input.value("includeUpcoming",false)){
                std::erase_if(rows.get_ref<json::array_t&>(),[](const json& item){
                    const auto id=item.at("campaignId").get<std::string>();
                    return id!="2" && id!="3" && id!="4" && id!="5";
                });
                std::sort(rows.begin(),rows.end(),[now](const json& a,const json& b){
                    auto x=a.at("startsAtUtc").get<Seconds>(), y=b.at("startsAtUtc").get<Seconds>();
                    if(x==y)return a.at("campaignId")<b.at("campaignId");
                    if((x>now)!=(y>now))return x>now;
                    return x>now ? x<y : x>y;
                });
                auto& list=rows.get_ref<json::array_t&>();
                list.erase(std::unique(list.begin(),list.end()),list.end());
                if(list.size()>32)list.resize(32);
                return {{"starts",rows},{"nowUtc",now}};
            }
            std::sort(rows.begin(),rows.end(),[](const json& a,const json& b){
                return a.at("startsAtUtc")==b.at("startsAtUtc") ? a.at("campaignId")<b.at("campaignId") :
                    a.at("startsAtUtc")>b.at("startsAtUtc");
            });
            return {{"bulletins",rows}};
        }
        return {{"campaigns",rows},{"qualified",graduate==pilot}};
    }
    if (op=="create") {
        if (!session.empty() || input.contains("worldId")) throw Error{400,"New run requires a fresh identity"};
        const auto mode=label(input,"mode"),leader=label(input,"pilotId"),campaign=label(input,"campaignId");
        if (mode!="solo" && mode!="coop") throw Error{400,"Unknown campaign mode"};
        if(input.value("public",false) && (campaign!="2" || mode!="coop"))
            throw Error{403,"Public registration is open only for Operation Highland"};
        const auto id=token_();
        check_id(id);
        const auto nowUtc=campaignUtc();
        auto epoch=nowUtc;
        if (input.contains("startsAtUtc")) {
            const auto& start=input.at("startsAtUtc");
            if (!start.is_number_integer() || start<=0 || start>253402300799LL)
                throw Error{400,"Expected a UTC start in Unix seconds"};
            epoch=std::max(nowUtc,start.get<std::int64_t>());
        }
        auto run=std::make_shared<Run>(seed_,root_/id/"economy.json");
        auto& state=run->world.state_;
        universe_.seed(state);
        state["worldId"]=id;
        state["campaign"]={{"schema",1},{"campaignId",campaign},{"mode",mode},{"leader",leader},
            {"public",mode=="coop" && input.value("public",false)},{"invites",json::array()},
            {"members",json::array({leader})},{"epoch",epoch},{"startsAtUtc",epoch},{"catalogVersion",universe_.clock(epoch).at("catalogVersion")},
            {"campaignSeconds",0},{"missions",json::array()},{"revision",0}};
        deploy_campaign(state);
        std::filesystem::create_directories(root_);
        if (!std::filesystem::create_directory(root_/id)) throw Error{409,"Run already exists"};
        run->dirty=true;
        run->save();
        if(state.at("campaign").at("public")==true){
            std::lock_guard lock(newsMutex_);
            announcements_[id]={{"campaignId",campaign},{"startsAtUtc",epoch}};
        }
        return {{"worldId",id},{"campaign",state["campaign"]}};
    }

    const auto id=label(input,"worldId");
    auto run=resolve(id,op=="join");
    std::lock_guard lock(run->mutex);
    const auto now=Clock::now();
    run->advance(now);
    auto& state=run->world.state_;
    auto& meta=state.at("campaign");
    auto& members=meta.at("members");
    if (!meta.contains("invites")) meta["invites"]=json::array();
    auto& invites=meta.at("invites");
    if (!meta.contains("revoked")) meta["revoked"]=json::array();
    auto& blocked=meta.at("revoked");
    if (op=="join") {
        // Derive availability from persisted UTC even after a restart. The
        // monotonic session clock starts only when a pilot actually joins.
        if (scheduled(meta)) throw Error{409,"Campaign has not started yet"};
        if (!session.empty()) throw Error{400,"Join requires an adapter identity"};
        if (meta.contains("sortie")) throw Error{409,"Flight roster locked until debrief"};
        const auto pilot=label(input,"pilotId");
        if (std::find(members.begin(),members.end(),pilot)==members.end()) {
            auto invite=std::find(invites.begin(),invites.end(),pilot);
            if (std::find(blocked.begin(),blocked.end(),pilot)!=blocked.end() ||
                meta.at("mode")!="coop" || (!advertised(meta) && invite==invites.end()))
                throw Error{403,"Membership required"};
            if (members.size()>=seats) throw Error{409,"Campaign full"};
            if (invite!=invites.end()) invites.erase(invite);
            members.push_back(pilot);
            meta["revision"]=meta.at("revision").get<std::uint64_t>()+1;
            run->dirty=true;
            run->save();
        }
        const auto key=token_();
        std::erase_if(run->sessions,[&](const auto& pair){return pair.second.pilot==pilot;});
        run->sessions.emplace(key,Run::Session{pilot,now+lease});
        return {{"worldId",id},{"session",key},{"leaseSeconds",std::chrono::duration_cast<std::chrono::seconds>(lease).count()}};
    }
    auto it=run->sessions.find(session);
    if (it==run->sessions.end()) throw Error{403,"Session required"};
    const auto pilot=it->second.pilot;
    it->second.expires=now+lease;
    if (op=="leave") {
        run->sessions.erase(it);
        run->reconcile();
        run->save();
        return {{"worldId",id},{"left",true}};
    }
    const auto utc=campaignUtc();
    if(mission_schedule && run->plan.is_null())
        run->plan=mission_schedule(meta.at("campaignId").get<std::string>());
    const auto& plan=run->plan;
    // Only regional debriefs attest objective results. Flight names are not evidence.
    if(input.contains("operationResult") && op!="complete")throw Error{400,"Expected a debrief"};
    const bool highland=plan.is_object() && plan.at("ids").contains("2204");
    const auto objectiveNames=json::array({"Minefield A","Minefield B","Minefield C","Minefield D","Minefield E","Udel 805"});
    const auto& cleared=meta.contains("trellisResults") ? meta.at("trellisResults") : json::array();
    if(input.contains("trellisResults") && (!highland || op!="complete"))
        throw Error{400,"Unexpected Trellis results"};
    const auto storyTime=campaign_seconds(meta,utc);
    const auto instant=meta.at("epoch").get<std::int64_t>()+static_cast<std::int64_t>(state.at("clock").get<double>());
    auto frame=universe_.clock(instant);
    if(op=="regional" && run->patrols.contains(pilot))throw Error{409,"Independent sortie is isolated"};
    if(op=="regional"){
        const double nowUtc=meta.at("epoch").get<double>()+state.at("clock").get<double>();
        const auto action=label(input,"action");
        if(action=="fleet_view")return universe_.fleets(state,input,nowUtc);
        if(action!="fleet_order" && action!="handoff" && action!="accept_handoff" && action!="cancel_handoff" &&
           action!="return_fleet" && action!="combat_checkpoint" && action!="update_site" && action!="redeem_ore" && action!="salvage_hulk" &&
           action!="mine_to_hold" && action!="mining_hold")
            throw Error{400,"Invalid regional operation"};
        json reply;
        auto request=input;
        if(action=="mine_to_hold" || action=="mining_hold"){
            request["actor"]=pilot;
            if(action=="mine_to_hold") request["id"]=json::array({pilot,label(input,"id")}).dump();
        }
        if(action=="redeem_ore"){
            request["actor"]=pilot;
            request["extractionId"]=json::array({pilot,label(input,"extractionId")}).dump();
        }
        try{reply=run->world.execute(request,&universe_,nowUtc);}
        catch(const std::exception&){throw Error{409,"Campaign conflict"};}
        if(action=="mining_hold")return reply;
        run->dirty=true;
        run->save();
        return reply;
    }
    if(op=="endpatrol"){
        auto job=run->patrols.find(pilot);
        if(job==run->patrols.end() || label(input,"attemptId")!=job->second.at("attemptId").get<std::string>())
            throw Error{409,"No matching independent sortie"};
        run->patrols.erase(job);
        return {{"worldId",id},{"released",true}};
    }
    if (op=="state" || op=="patrol") {
        frame["worldId"]=id;
        frame["campaign"]=meta;
        if(mission_schedule) {
            const auto& ids=plan.at("ids");
            const auto& titles=plan.at("titles");
            const auto& order=plan.at("order");
            json done=json::object();
            auto& personal=frame["flown"]=json::array();
            for(const auto& leg:meta.at("missions")){
                const auto old=leg.at("missionId").get<std::string>();
                const auto key=ids.value(old,old);
                done[key]=true;
                if(leg.contains("bypassed"))for(const auto& skip:leg.at("bypassed"))
                    done[skip.get<std::string>()]=false;
                if(leg.contains("crew") && std::find(leg.at("crew").begin(),leg.at("crew").end(),pilot)!=leg.at("crew").end())
                    personal.push_back(key);
            }
            auto& recap=frame["catchUp"]=json::array();
            for(const auto& leg:order){
                const auto legId=leg.get<std::string>();
                const auto title=titles.value(legId,legId);
                if(!done.contains(legId)){
                    const Seconds start=plan.at("times").at(legId).get<Seconds>();
                    frame["nextStory"]={{"missionId",legId},{"title",title},{"startSeconds",start},
                        {"timeReached",storyTime>=start},{"inFlight",meta.contains("sortie")}};
                    frame["nextStory"].update(sets::gate(legId,meta));
                    if(highland && legId=="2204"){
                        frame["nextStory"]["operation"]="Break the Blockade";
                        frame["nextStory"]["objectives"]=objectiveNames;
                        frame["nextStory"]["completedObjectives"]=cleared;
                        frame["nextStory"]["blocked"]=cleared.size()!=objectiveNames.size();
                    }
                    break;
                }
                if(done.at(legId)==true && std::find(personal.begin(),personal.end(),legId)==personal.end())recap.push_back(title);
            }
        }
        const auto next=frame.value("nextStory",json::object());
        const auto campaign=meta.at("campaignId").get<std::string>();
        const bool eligible=pilot!=meta.at("leader").get<std::string>() && meta.at("mode")=="coop" && campaign.size()==1 && campaign>="2" && campaign<="5" &&
            frame.contains("catchUp") && !frame.at("catchUp").empty() && !next.empty() &&
            (!next.value("timeReached",false) || next.value("blocked",false)) && !meta.contains("sortie");
        const auto jobs=json::array({"IS_Patrol_01","IS_Escort_01"});
        if(op=="patrol"){
            if(!eligible || run->patrols.contains(pilot))throw Error{409,"Independent sortie unavailable"};
            const auto key=label(input,"templateId");
            if(std::find(jobs.begin(),jobs.end(),key)==jobs.end())throw Error{400,"Invalid independent template"};
            if(unavailable && unavailable(pilot))throw Error{409,"Pilot already flying"};
            run->patrols.emplace(pilot,json{{"templateId",key},{"attemptId",token_()},{"campaignId",campaign}});
        }
        if(run->patrols.contains(pilot))frame["independentSortie"]=run->patrols.at(pilot);
        else if(eligible)frame["independentOffers"]=jobs;
        frame["campaignSeconds"]=storyTime;
        frame["campaignPaused"]=!meta.contains("clockAnchorUtc") || (meta.contains("holdAtSeconds") && storyTime>=meta.at("holdAtSeconds").get<Seconds>());
        frame["economySeconds"]=state.at("clock");
        frame["economyRevision"]=state.at("revision");
        frame["online"]=run->sessions.size();
        if (input.contains("system")) {
            const auto system=label(input,"system");
            if (!universe_.has(system)) throw Error{404,"Unknown system"};
            frame["system"]=universe_.sample(system,instant);
            universe_.project(frame,state);
            auto& remaining=frame["beltRemaining"]=json::object();
            if (state.contains("beltDay") && state.at("beltDay")==frame.at("asteroidDay")) {
                for (const auto& body:frame["system"].at("bodies"))
                    for (const auto& region:body.at("regions")) if (region.contains("asteroidField")) {
                        const std::string field=region.at("asteroidField").at("id");
                        if (state.at("beltRemaining").contains(field)) remaining[field]=state.at("beltRemaining").at(field);
                    }
            }
        }
        return frame;
    }
    if(run->patrols.contains(pilot)) throw Error{409,"Finish independent sortie first"};
    if (op=="extract") {
        auto command=input;
        if (command.at("catalogVersion")!=frame.at("catalogVersion") ||
            command.at("asteroidDay")!=frame.at("asteroidDay") || !command.at("rock").is_number_unsigned() ||
            command.at("rock")>=universe_.belt_size(label(command,"fieldId")))
            throw Error{409,"Invalid campaign mining request"};
        command["action"]="extract_asteroid";
        command["actor"]=pilot;
        command["id"]=json::array({pilot,label(command,"id")}).dump();
        json result;
        try { result=run->world.execute(command,&universe_,static_cast<double>(instant)); }
        catch (const std::exception&) { throw Error{409,"Campaign claim conflict"}; }
        run->dirty=true;
        run->save();
        result["id"]=input.at("id");
        return result;
    }
    const auto ownsSlot=[&](){
        if (!meta.contains("sortie")) return false;
        const auto& slots=meta.at("sortie").at("slots");
        return std::any_of(slots.begin(),slots.end(),[&](const json& slot){
            return slot.at("control")=="pilot" && slot.at("pilotId")==pilot;
        });
    };
    if (op=="reserves") {
        if (!ownsSlot()) throw Error{403,"Active flight crew required"};
        auto& flight=meta.at("sortie");
        if (flight.at("attemptId")!=label(input,"attemptId")) throw Error{409,"Wrong sortie"};
        if (flight.contains("support")) return {{"worldId",id},{"campaign",meta}};
        auto& ready=flight.at("ready");
        if (ready.empty()) throw Error{409,"No serviceable squadron reserve"};
        json support=json::array();
        while (!ready.empty() && support.size()<2) {
            support.push_back({{"aircraft",ready.front()},{"control","ai"}});
            ready.erase(ready.begin());
        }
        flight["support"]=std::move(support);
        flight["requestedBy"]=pilot;
        meta["revision"]=meta.at("revision").get<std::uint64_t>()+1;
        run->dirty=true;
        run->save();
        return {{"worldId",id},{"campaign",meta}};
    }
    // The authority can finish a live sortie via a surviving pilot if its leader drops.
    if (meta.at("leader")!=pilot && !(op=="complete" && !run->online(meta.at("leader")) && ownsSlot()))
        throw Error{403,"Campaign leader required"};
    json times=json::object();
    bool advances=false;
    json bypassed=json::array();
    std::string outcome;
    Seconds nextHold=-1;
    if ((op=="sortie" || op=="complete") && mission_schedule) {
        times=plan.value("times",json::object());
        const auto& ids=plan.at("ids");
        const auto& order=plan.at("order");
        const auto key=label(input,"missionId");
        const auto canonical=ids.value(key,key);
        json done=json::object();
        for(const auto& previous:meta.at("missions")){
            const auto old=previous.at("missionId").get<std::string>();
            done[ids.value(old,old)]=true;
            if(previous.contains("bypassed"))for(const auto& skip:previous.at("bypassed"))
                done[skip.get<std::string>()]=false;
        }
        if(done.contains(canonical) && done.at(canonical)==false)
            throw Error{409,"Mission outside the selected branch"};
        if(!done.contains(canonical) && sets::gate(canonical,meta).value("blocked",false))
            throw Error{409,"Finish the current campaign operation first"};
        if(highland && canonical=="2204" && !done.contains(canonical) &&
           cleared.size()!=objectiveNames.size())
            throw Error{409,"Clear all five Trellis minefields and destroy Udel first"};
        const auto& branches=plan.at("branches");
        if(branches.contains(canonical) && done.contains(canonical)){
            for(const auto& row:meta.at("missions"))
                if(op=="complete" && row.at("attemptId")==input.at("attemptId") && row.at("missionId")==key &&
                   row.value("outcome","")==input.value("outcome",""))return {{"worldId",id},{"campaign",meta}};
            throw Error{409,"Campaign branch already resolved"};
        }
        if(input.contains("outcome") && (op!="complete" || !branches.contains(canonical)))
            throw Error{400,"Unexpected campaign result"};
        for(auto leg=order.begin();leg!=order.end();++leg){
            const auto legId=leg->get<std::string>();
            if(done.contains(legId))continue;
            if(legId!=canonical && !done.contains(canonical) &&
               std::find(order.begin(),order.end(),canonical)!=order.end())
                throw Error{409,"Complete the preceding story mission first"};
            if(legId==canonical){
                auto next=leg+1;
                if(op=="complete" && branches.contains(legId)){
                    if(!meta.contains("sortie"))throw Error{409,"A branch requires a live sortie"};
                    if(!input.contains("outcome"))throw Error{400,"Campaign result required"};
                    outcome=label(input,"outcome");
                    const auto& routes=branches.at(legId);
                    if(!routes.contains(outcome))throw Error{400,"Unknown campaign result"};
                    const auto target=std::find(next,order.end(),routes.at(outcome));
                    if(target==order.end())throw Error{409,"Invalid forward story branch"};
                    while(next!=target)bypassed.push_back(*next++);
                }
                while(next!=order.end() && done.contains(next->get<std::string>()))++next;
                if(next!=order.end())nextHold=times.at(next->get<std::string>()).get<Seconds>();
                advances=next==order.end() || nextHold>storyTime;
            }
            break;
        }
        if(times.value(key,Seconds{0})>storyTime)
            throw Error{409,"Mission start time has not been reached"};
    }
    if (op=="sortie") {
        const auto mission=label(input,"missionId"), attempt=label(input,"attemptId");
        if (input.at("expectedStep")!=meta.at("missions").size()) throw Error{409,"Stale campaign step"};
        const auto& aircraft=input.at("aircraft");
        const auto ready=input.value("ready",json::array());
        if (!aircraft.is_array() || aircraft.empty() || aircraft.size()>64 || !ready.is_array() || ready.size()>64)
            throw Error{400,"Invalid flight inventory"};
        json seen=json::object();
        for (const auto* list : {&aircraft,&ready}) for (const auto& entry:*list) {
            if (!entry.is_string() || entry.empty() || entry.get_ref<const std::string&>().empty() ||
                entry.get_ref<const std::string&>().size()>128 || seen.contains(entry.get<std::string>()))
                throw Error{400,"Invalid or duplicate aircraft"};
            seen[entry.get<std::string>()]=true;
        }
        if (meta.contains("sortie")) {
            const auto& current=meta.at("sortie");
            if (current.at("attemptId")==attempt && current.at("missionId")==mission &&
                current.at("aircraft")==aircraft && current.at("inventory")==ready)
                return {{"worldId",id},{"campaign",meta}};
            throw Error{409,"Flight roster already locked"};
        }
        for (const auto& row:meta.at("missions")) if (row.at("attemptId")==attempt) throw Error{409,"Attempt closed"};
        if (meta.contains("sortieHistory")) for (const auto& row:meta.at("sortieHistory"))
            if (row.at("attemptId")==attempt) throw Error{409,"Attempt closed"};
        json order=json::array(), slots=json::array();
        const auto enqueue=[&](const json& who){
            if (run->online(who) && !run->patrols.contains(who.get<std::string>()) && std::find(order.begin(),order.end(),who)==order.end()) order.push_back(who);
        };
        if (meta.contains("waiting")) for (const auto& who:meta.at("waiting")) enqueue(who);
        for (const auto& who:members) enqueue(who);
        for (const auto& hull:aircraft) {
            json slot={{"aircraft",hull},{"control","ai"}};
            if (!order.empty()) {
                if(unavailable && unavailable(order.front().get<std::string>()))
                    throw Error{409,"Pilot already has an active mission"};
                slot["control"]="pilot";
                slot["pilotId"]=order.front();
                order.erase(order.begin());
            }
            slots.push_back(std::move(slot));
        }
        meta["waiting"]=order;
        meta["sortie"]={{"missionId",mission},{"attemptId",attempt},{"slots",slots},
                        {"aircraft",aircraft},{"inventory",ready},{"ready",ready}};
        if(mission_reward) meta["sortie"]["reward"]=mission_reward(meta.at("campaignId").get<std::string>(),mission);
    } else if (op=="grant" || op=="revoke") {
        if (meta.at("mode")!="coop") throw Error{403,"Solo campaign"};
        const auto target=label(input,"memberId");
        if (target==pilot) throw Error{409,"Cannot change leader membership"};
        auto member=std::find(members.begin(),members.end(),target);
        auto invite=std::find(invites.begin(),invites.end(),target);
        if (op=="grant" && member==members.end() && invite==invites.end()) {
            if (members.size()>=seats || invites.size()>=seats-1) throw Error{409,"Campaign full"};
            const auto revoked=std::find(blocked.begin(),blocked.end(),target);
            if (revoked!=blocked.end()) blocked.erase(revoked);
            invites.push_back(target);
        } else if (op=="revoke" && invite!=invites.end()) {
            invites.erase(invite);
        } else if (op=="revoke" && member!=members.end()) {
            if (meta.value("public",false)) blocked.push_back(target);
            members.erase(member);
            std::erase_if(run->sessions,[&](const auto& pair){return pair.second.pilot==target;});
            run->reconcile();
        } else return {{"worldId",id},{"campaign",meta}};
    } else if (op=="complete") {
        const auto mission=label(input,"missionId"),attempt=label(input,"attemptId");
        auto& log=meta.at("missions");
        for (const auto& row:log) if (row.at("attemptId")==attempt) {
            if (row.at("missionId")!=mission) throw Error{409,"Attempt already recorded"};
            return {{"worldId",id},{"campaign",meta}};
        }
        if (input.at("expectedStep")!=log.size()) throw Error{409,"Stale campaign step"};
        if (meta.contains("sortieHistory")) for (const auto& row:meta.at("sortieHistory"))
            if (row.at("attemptId")==attempt) throw Error{409,"Sortie closed"};
        json operations;
        if(input.contains("operationResult")){
            operations=sets::report(meta,plan,mission,input.at("operationResult"));
            if(operations.contains("titan") && !meta.value("operations",json::object()).contains("titan")){
                bool alive=false;
                for(const auto& group:state.at("formations"))
                    if(group.at("hulls").contains("Alliance/3") && group.at("hulls").at("Alliance/3").at("name")=="Titan")
                        alive=true;
                if(alive!=input.at("operationResult").at("titanAlive").get<bool>() ||
                   (!alive && !state.at("losses").contains("Alliance/3")))
                    throw Error{409,"Commit the Titan fleet checkpoint before debrief"};
            }
        }
        auto results=cleared;
        if(input.contains("trellisResults")){
            const auto& facts=input.at("trellisResults");
            if(!meta.contains("sortie") || !facts.is_array() || facts.empty() || facts.size()>objectiveNames.size())
                throw Error{409,"Expected results for a live Trellis sortie"};
            for(const auto& fact:facts){
                if(std::find(objectiveNames.begin(),objectiveNames.end(),fact)==objectiveNames.end())
                    throw Error{400,"Unknown Trellis objective"};
                if(std::find(results.begin(),results.end(),fact)==results.end())results.push_back(fact);
            }
        }
        json crew=json::array();
        if (meta.contains("sortie")) {
            auto& flight=meta.at("sortie");
            for(const auto& slot:flight.at("slots"))
                if(slot.at("control")=="pilot" && run->online(slot.at("pilotId")))crew.push_back(slot.at("pilotId"));
            if (flight.at("attemptId")!=attempt || flight.at("missionId")!=mission) throw Error{409,"Wrong sortie"};
            flight["outcome"]="complete";
            meta["sortieHistory"].push_back(flight);
            meta.erase("sortie");
        }
        // Only a new debrief can release a hold. A replay of an earlier
        // leg, a duplicate attempt or a reserve sortie cannot skip a milestone.
        const auto start=times.value(mission,Seconds{-1});
        if (times.empty() || (advances && start==storyTime && (!meta.contains("clockAnchorUtc") ||
            meta.value("holdAtSeconds",Seconds{-1})==storyTime)))
        {
            resume_story(meta,storyTime,utc,times);
            if(nextHold>=0)meta["holdAtSeconds"]=nextHold;
            else if(!times.empty()){meta.erase("holdAtSeconds");meta.erase("clockAnchorUtc");}
        }
        log.push_back({{"crew",crew},{"campaignSeconds",storyTime},{"attemptId",attempt},{"missionId",mission},{"leader",pilot},{"at",instant}});
        if(input.contains("trellisResults")){
            meta["trellisResults"]=std::move(results);
            log.back()["trellisResults"]=input.at("trellisResults");
        }
        if(!operations.is_null()){
            meta["operations"]=std::move(operations);
            log.back()["operationResult"]=input.at("operationResult");
        }
        if(!outcome.empty()){
            log.back()["outcome"]=outcome;
            log.back()["bypassed"]=bypassed;
        }
    } else throw Error{404,"Unknown campaign operation"};
    meta["revision"]=meta.at("revision").get<std::uint64_t>()+1;
    run->dirty=true;
    run->save();
    return {{"worldId",id},{"campaign",meta}};
}

void TimelineRegistry::flush(bool closing) {
    std::vector<std::pair<std::string,std::shared_ptr<Run>>> active;
    {
        std::lock_guard lock(registry_);
        active.assign(runs_.begin(),runs_.end());
    }
    bool failed=false;
    for (auto& [id,run]:active) {
        std::lock_guard lock(run->mutex);
        try {
            run->advance(Clock::now());
            run->save();
            if (run->sessions.empty()) {
                std::lock_guard guard(registry_);
                if (run.use_count()==2) runs_.erase(id);
            }
        } catch (const Error& e) {
            failed=true;
            std::cerr<<"Campaign "<<id<<": "<<e.message<<'\n';
        }
    }
    if (failed && closing) throw std::runtime_error("Campaign shutdown checkpoint failed");
}
}
