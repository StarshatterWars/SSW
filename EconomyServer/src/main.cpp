#include "ssw/economy.hpp"
#include "ssw/universe.hpp"
#include "ssw/timelines.hpp"
#include <cstdlib>
#include <httplib.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iostream>
#include <sstream>
#include <mutex>
#include <set>
#include <memory>
#include <random>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#ifdef __linux__
#include <csignal>
#include <sys/file.h>
static_assert(std::atomic<bool>::is_always_lock_free);
static std::atomic<bool> termination_requested{false};
static void request_termination(int) { termination_requested.store(true, std::memory_order_relaxed); }
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <fcntl.h>
struct LocalAuthority {
    int socket_fd = -1;
    int directory_fd = -1;
    LocalAuthority(const LocalAuthority&) = delete;
    explicit LocalAuthority(const std::filesystem::path& directory) {
        sockaddr_un address{};
        address.sun_family=AF_UNIX;
#ifdef SSW_ECONOMY_TEST_SERVICE
        const std::string name="ssw-test-";
#else
        const std::string name="ssw-live-";
#endif
        const auto id=name+std::to_string(geteuid());
        std::copy(id.begin(),id.end(),address.sun_path+1);
        socket_fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
        directory_fd=open(directory.c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC);
        if (socket_fd<0 || directory_fd<0 ||
            bind(socket_fd,reinterpret_cast<const sockaddr*>(&address),
                static_cast<socklen_t>(offsetof(sockaddr_un,sun_path)+1+id.size()))!=0 ||
            flock(directory_fd,LOCK_EX|LOCK_NB)!=0) {
            if(socket_fd>=0) close(socket_fd);
            if(directory_fd>=0) close(directory_fd);
            throw std::runtime_error("Economy authority or state directory unavailable");
        }
    }
    ~LocalAuthority(){close(directory_fd);close(socket_fd);}
};
#endif
#endif
namespace {
std::string service_environment(const char* name) {
#ifdef _WIN32
    char* data=nullptr;
    std::size_t size=0;
    if(_dupenv_s(&data,&size,name)!=0) throw std::runtime_error("Environment read failed");
    const std::unique_ptr<char,decltype(&std::free)> holder(data,&std::free);
    return holder ? holder.get() : "";
#else
    const char* value=std::getenv(name);
    return value ? value : "";
#endif
}
using clock_type=std::chrono::steady_clock;
ssw::json projection_patch(const ssw::json& before,const ssw::json& after)
{
    if(!before.is_object()||!after.is_object())return after;
    auto patch=ssw::json::object();
    for(const auto& [name,value]:before.items())if(!after.contains(name))patch[name]=nullptr;
    for(const auto& [name,value]:after.items()){
        const auto previous=before.find(name);
        if(previous==before.end())patch[name]=value;
        else if(*previous!=value)patch[name]=projection_patch(*previous,value);
    }
    return patch;
}
double exact_utc(){return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::int64_t utc(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
unsigned long process_id(){
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}
std::string token(){
    std::array<unsigned char,32> bytes{};
#ifdef _WIN32
    if(BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0)throw std::runtime_error("Could not generate local authority key");
#else
    std::random_device random;for(auto& byte:bytes)byte=static_cast<unsigned char>(random());
#endif
    std::string result;constexpr char hex[]="0123456789abcdef";for(auto byte:bytes){result+=hex[byte>>4];result+=hex[byte&15];}return result;
}
void respond(httplib::Response& response,const ssw::json& body,int code=200){response.status=code;response.set_header("Cache-Control","no-store");response.set_content(body.dump(),"application/json");}
}
#include "pilot_registry.hpp"
int run(int argc,char** argv){
    try{
        std::filesystem::path data,state_directory;int port=17881;bool await_bootstrap=false;
        for(int i=1;i<argc;++i){const std::string arg=argv[i];if((arg=="--data"||arg=="--state"||arg=="--port")&&i+1<argc){const std::string value=argv[++i];if(arg=="--data")data=std::filesystem::path(std::u8string(value.begin(),value.end()));else if(arg=="--state")state_directory=std::filesystem::path(std::u8string(value.begin(),value.end()));else port=std::stoi(value);}else if(arg=="--await-bootstrap"){await_bootstrap=true;}else if(arg=="--version"){std::cout<<"FractalEconomy / FractalVerse Universe Service 1.0 (protocol 1)\n";return 0;}else throw std::runtime_error("Usage: FractalEconomy --data <GameData> --state <save directory> [--port 17881]");}
        if(data.empty()||state_directory.empty()||port<1024||port>65535)throw std::runtime_error("A data directory, separate state directory and valid loopback port are required");
        data=std::filesystem::absolute(data);state_directory=std::filesystem::absolute(state_directory);std::filesystem::create_directories(state_directory);
#ifdef _WIN32
        // The fixture executable exercises the same exclusivity rules alongside an installed server.
#ifdef SSW_ECONOMY_TEST_SERVICE
        const wchar_t* mutex_name=L"Local\\SSW-FractalEconomy-TestAuthority-v1";
        const wchar_t* writer_name=L"Local\\SSW-NPCEconomy-TestWriter-v1";
#else
        const wchar_t* mutex_name=L"Local\\SSW-FractalEconomy-Authority-v1";
        const wchar_t* writer_name=L"Local\\SSW-NPCEconomy-Writer-v1";
#endif
        HANDLE instance=CreateMutexW(nullptr,FALSE,mutex_name);if(!instance||GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("An economy authority is already running in this Windows session");
#endif
#ifdef __linux__
        const LocalAuthority authority(state_directory);
#endif
        const auto checkpoint=state_directory/"economy.json";
        ssw::World world(ssw::Catalog::load(data));
        if(!service_environment("SSW_NPC_REPORTING").empty()) world.enable_reporting();
        const ssw::Universe universe(data/"Galaxy/galaxy.json",world.catalog());
        // Capture clean seed data before restoring any Freeverse inventories or traffic.
        ssw::TimelineRegistry campaigns(state_directory/"campaigns",world.catalog(),universe,token);
        const bool restored=world.load_checkpoint(checkpoint);if(world.state().value("worldId",std::string()).empty()){auto identified=world.state();identified["worldId"]=token();world.restore(identified);world.checkpoint(checkpoint);}if(!restored){if(await_bootstrap){auto standby=world.state();standby["npcAuthorityActive"]=false;world.restore(standby);}world.checkpoint(checkpoint);}
        #ifdef _WIN32
        HANDLE writer=nullptr;
        const auto claim_writer=[&]{if(writer)return;SetLastError(ERROR_SUCCESS);HANDLE candidate=CreateMutexW(nullptr,FALSE,writer_name);if(!candidate||GetLastError()==ERROR_ALREADY_EXISTS){if(candidate)CloseHandle(candidate);throw std::runtime_error("Another game or service owns NPC advancement; handoff must quiesce it first");}writer=candidate;};
        if(!await_bootstrap||world.state().value("npcAuthorityActive",false))claim_writer();
#endif
        {
            auto initial=world.state();
            universe.seed(initial);
            if(initial!=world.state()){
                world.restore(std::move(initial));
                world.checkpoint(checkpoint);
            }
        }
        const auto regional_key=token();
        {std::ofstream secret(state_directory/"regional.key",std::ios::trunc);if(!(secret<<regional_key))throw std::runtime_error("Could not write regional key");}
        const auto key=token();{std::ofstream secret(state_directory/"authority.key",std::ios::trunc);if(!(secret<<key))throw std::runtime_error("Could not write local authority key");}
        const auto began=clock_type::now();std::mutex mutex;std::condition_variable wake;std::atomic<bool> stopping{false};std::string persistence_error;
        using Projection=std::shared_ptr<const ssw::json>;
        std::deque<Projection> projections;
        // Publish only completed revisions. Health readers never queue behind a save or a projection.
        std::mutex heartbeat_mutex;
        ssw::json heartbeat;
        auto published=began;
        // Startup already sweeps the restored checkpoint. Repeat on the
        // first active tick of each UTC day, even with no freight activity.
        auto sweep_day=std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
        std::int64_t last_sweep_utc=0;
        std::size_t last_sweep_count=0;
        const auto catalog_counts=universe.counts();
        auto publish=[&] {
            auto snapshot=world.status();
            snapshot["catalog"]=catalog_counts;
            snapshot["lastDailySweepUtc"]=last_sweep_utc;
            snapshot["lastDailySweepRemoved"]=last_sweep_count;
            std::error_code size_error;
            const auto bytes=std::filesystem::file_size(checkpoint,size_error);
            if(!size_error) snapshot["checkpointBytes"]=bytes;
            const auto& trips=world.state().at("journeys");
            snapshot["outstandingFreight"]=std::count_if(trips.begin(),trips.end(),[](const auto& trip){
                const auto& status=trip.at("status");
                return status=="Pickup" || status=="Transit" || status=="Stranded";
            });
            snapshot["marketSeries"]=world.state().at("history").size();
            snapshot["checkpointReady"]=persistence_error.empty();
            snapshot["persistenceError"]=persistence_error;
            std::lock_guard guard(heartbeat_mutex);
            heartbeat=std::move(snapshot);
            published=clock_type::now();
        };
        publish();
        auto read_status=[&] {
            std::unique_lock current(mutex,std::try_to_lock);
            if(current.owns_lock())publish();
            std::lock_guard guard(heartbeat_mutex);
            auto result=heartbeat;
            const double age=std::chrono::duration<double>(clock_type::now()-published).count();
            result["snapshotAgeSeconds"]=age;
            result["worldBusy"]=!current.owns_lock();
            if(age>60 || stopping.load())result["online"]=false;
            return result;
        };
        std::condition_variable projection_changed;
        bool display_waiting=false;
        httplib::Server http;http.new_task_queue=[] {return new httplib::ThreadPool(4);};http.set_payload_max_length(16*1024*1024);http.set_read_timeout(5,0);http.set_write_timeout(5,0);http.set_keep_alive_max_count(1);
#ifdef _WIN32
        http.set_socket_options([](socket_t socket){int yes=1;setsockopt(socket,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&yes),sizeof(yes));});
#endif
        const auto authorized=[&](const httplib::Request& request,httplib::Response& response){if(request.get_header_value("X-SSW-Authority")!=key&&request.get_header_value("Authorization")!="Bearer "+key){respond(response,{{"ok",false},{"error","Local gameplay-authority key required"}},403);return false;}return true;};
        // Never reinterpret a campaign session as an unscoped Freeverse request.
        http.set_pre_routing_handler([](const httplib::Request& req,httplib::Response& res){
            if (req.has_header("X-SSW-Session") && !req.path.starts_with("/v2/campaigns/")) {
                respond(res,{{"error","Campaign session on wrong route"}},403);
                return httplib::Server::HandlerResponse::Handled;
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });
        std::mutex admission;
        ssw::MissionDesk desk(data);
        campaigns.mission_schedule=[&desk](const std::string& c){return desk.schedule_for(c);};
        campaigns.mission_reward=[&desk](const std::string& c,const std::string& id){return desk.reward_for(c,id);};
        ssw::PilotRegistry pilots(state_directory/"pilots",desk);
        pilots.roster(world.state().at("worldId").get<std::string>());
        std::set<std::string> occupied;
        auto snapshot_flights=[&](const std::string& except){
            occupied.clear();
            for(const auto& id:campaigns.occupied_pilots(except))
                occupied.insert(desk.identity(id));
        };
        desk.flying=[&](const std::string& key){return occupied.contains(key);};
        campaigns.unavailable=[&](const std::string& pilot){
            return desk.busy(pilot) || !occupied.insert(desk.identity(pilot)).second;
        };
        http.Post(R"(/v2/campaigns/([a-z]+))",[&](const httplib::Request& req,httplib::Response& res){
            if (!authorized(req,res)) return;
            if (stopping.load()) {respond(res,{{"error","Service draining"}},503);return;}
            const bool regional=req.matches[1].str()=="regional";
            if(regional && req.get_header_value("X-SSW-Regional")!=regional_key){respond(res,{{"error","Regional authority required"}},403);return;}
            if (req.body.size()>(regional?262144u:16384u)) {respond(res,{{"error","Campaign request too large"}},413);return;}
            try {
                const auto body=ssw::json::parse(req.body);
                if((body.contains("outcome") || body.contains("trellisResults") || body.contains("operationResult")) && req.get_header_value("X-SSW-Regional")!=regional_key){
                    respond(res,{{"error","Regional result required"}},403);return;
                }
                std::unique_lock guard(admission,std::defer_lock);
                if(req.matches[1].str()=="sortie" || req.matches[1].str()=="patrol"){
                    guard.lock();
                    snapshot_flights(body.at("worldId").get<std::string>());
                }
                respond(res,campaigns.request(req.matches[1].str(),body,
                                               req.get_header_value("X-SSW-Session"), req.get_header_value("X-SSW-Graduate")));
            } catch (const ssw::TimelineRegistry::Error& e) {
                respond(res,{{"error",e.message}},e.status);
            } catch (const ssw::json::exception&) {
                respond(res,{{"error","Invalid campaign request"}},400);
            } catch (const std::out_of_range&) {
                respond(res,{{"error","Unknown catalog entry"}},400);
            } catch (const std::exception&) {
                respond(res,{{"error","Campaign service unavailable"}},503);
            }
        });
        http.Get("/livez",[&](const httplib::Request&,httplib::Response& response){
            const bool live=!stopping.load();
            respond(response,{{"live",live}},live?200:503);
        });
        http.Get("/readyz",[&](const httplib::Request&,httplib::Response& response){
            const auto status=read_status();
            const bool active=status.at("npcAuthorityActive");
            const bool checkpoint_ready=status.at("checkpointReady");
            const bool ready=active && checkpoint_ready && status.at("online").get<bool>();
            respond(response,{{"ready",ready},{"checkpointReady",checkpoint_ready},{"active",active}},ready?200:503);
        });
        http.Get("/campaign-starts",[&](const httplib::Request&,httplib::Response& res){
            try {
                respond(res,campaigns.request("news",{{"pilotId","launcher"},{"includeUpcoming",true}},"",""));
            } catch(const std::exception&) {respond(res,{{"error","Schedule unavailable"}},503);}
        });
        http.Get("/status",[&](const httplib::Request&,httplib::Response& response){
            auto status=read_status();
            const auto precise=exact_utc();
            const auto now=static_cast<std::int64_t>(precise);
            status["serverUtcPrecise"]=precise;
            status["handoffProtocol"]=1;
            status["processId"]=process_id();
            status["serverUtc"]=now;
            status["universe"]=universe.clock(now);
            status["uptimeSeconds"]=std::chrono::duration<double>(clock_type::now()-began).count();
            status["authorityScope"]="Universe clock and orbits, NPC inventories, production and transport; player assets remain in player records";
            respond(response,status);
        });
        // These reads never acquire the economy writer lock or project player data.
        const auto universe_read=[&](const httplib::Request& request,httplib::Response& response,const std::string& name){
            if(!authorized(request,response)) return;
            if(!name.empty() && !universe.has(name)){
                respond(response,{{"error","Unknown system"}},404);
                return;
            }
            const auto now=utc();
            auto result=universe.clock(now);
            {
                std::lock_guard guard(heartbeat_mutex);
                if(stopping.load() || !heartbeat.at("checkpointReady").get<bool>() ||
                    !heartbeat.at("npcAuthorityActive").get<bool>() || clock_type::now()-published>std::chrono::seconds(60)){
                    respond(response,{{"error","Universe is not ready"}},503);
                    return;
                }
                result["worldId"]=heartbeat.at("worldId");
                result["economyRevision"]=heartbeat.at("revision");
                result["economySeconds"]=heartbeat.at("economySeconds");
            }
            if(name.empty()){
                if(request.get_param_value("catalogVersion")!=result.at("catalogVersion").get<std::string>())
                {
                    result["systems"]=universe.index();
                    result["farcasters"]=universe.gates();
                }
            } else {
                result["system"]=universe.sample(name,now);
                // Changes only. An absent rock is full. Reads do not write or advance the world.
                result["beltRemaining"]=ssw::json::object();
                std::lock_guard guard(mutex);
                const auto& state=world.state();
                universe.project(result,state);
                if(state.contains("beltDay") && state.at("beltDay")==result.at("asteroidDay")){
                    const auto& changed=state.at("beltRemaining");
                    for(const auto& body:result.at("system").at("bodies"))
                        for(const auto& region:body.at("regions")) if(region.contains("asteroidField")){
                            const std::string id=region.at("asteroidField").at("id");
                            if(changed.contains(id)) result["beltRemaining"][id]=changed.at(id);
                        }
                }
            }
            respond(response,result);
        };
        http.Get("/v1/universe",[&](const httplib::Request& request,httplib::Response& response){
            universe_read(request,response,{});
        });
        http.Get(R"(/v1/universe/systems/([^/]{1,96}))",[&](const httplib::Request& request,httplib::Response& response){
            universe_read(request,response,request.matches[1].str());
        });
        // Authored public definitions only. Tactical ownership and hidden intelligence
        // never travel in the launcher catalog.
        ssw::json definitions={{"oob",ssw::json::object()}};
        if(std::ifstream agents(data/"Agents/agents.json");agents){
            definitions["agents"]=ssw::json::parse(agents);
            for(const std::string name:{"skills","skillbooks","advanced_skillbooks","training"}){
                std::ifstream source(data/"Skills"/(name+".json"));
                if(source)definitions["skills"][name]=ssw::json::parse(source);
            }
            for(const auto& file:std::filesystem::directory_iterator(data/"Campaigns/OOB")){
                if(file.path().extension()!=".json")continue;
                std::ifstream navy(file.path());
                definitions["oob"][file.path().stem().string()]=ssw::json::parse(navy);
            }
        }
        definitions["worldId"]=world.state().at("worldId");
        // Only authored manufacturing data crosses the session boundary.
        auto items=ssw::json::array(),recipes=ssw::json::array(),prints=ssw::json::array();
        if(std::filesystem::exists(data/"Production/blueprints.json")){
            auto& production=definitions["production"];
            for(const std::string file:{"Cargo/cargo","Cargo/recipes","Production/facilities",
                                        "Production/factories","Production/blueprints","Production/blueprint_services"}){
                std::ifstream source(data/(file+".json"));
                if(!source)throw std::runtime_error("Missing production catalog "+file);
                production[file]=ssw::json::parse(source);
            }
            const auto& catalog=world.catalog();
            for(const auto& row:production.at("Cargo/cargo"))
                items.push_back({row.at("DisplayName"),row.at("Name"),row.at("Type"),row.at("Unit"),
                    row.at("Size"),row.at("Value"),row.at("Rarity"),row.at("bIllicit")?"Yes":"No"});
            for(const auto& row:production.at("Cargo/recipes")){
                const auto id=row.at("Name").get<std::string>();
                if(!catalog.recipes.contains(id) || !catalog.goods.contains(row.at("CargoItem").get<std::string>()))
                    throw std::runtime_error("Invalid production recipe "+id);
                std::vector<std::string> inputs;
                for(const auto& input:row.at("Inputs"))
                    inputs.push_back(input.at("Quantity").dump()+" "+input.at("Item").get<std::string>());
                recipes.push_back({id,row.at("CargoItem"),row.at("Activity"),row.at("SecondsPerBatch"),
                    row.at("OutputQuantity"),row.at("OutputUnit"),inputs,row.at("Minerals")});
            }
            std::set<std::string> offered;
            for(const auto& row:production.at("Production/blueprints")){
                const auto id=row.at("Recipe").get<std::string>();
                if(!catalog.recipes.contains(id) || !offered.emplace(id).second ||
                   row.at("CopyPrice")<=0 || row.at("CopyPrice")>=row.at("OriginalPrice") || row.at("CopyRuns")<=0)
                    throw std::runtime_error("Invalid blueprint offer "+id);
                prints.push_back({row.at("DisplayName"),id,row.at("OriginalPrice"),row.at("CopyPrice"),row.at("CopyRuns")});
            }
        }
        auto productionRows=ssw::json::array();
        if(definitions.contains("production")){
            for(const auto& group:{"Production/facilities","Production/factories"}){
                for(const auto& site:definitions.at("production").at(group)){
                    std::set<std::string> available;
                    available.insert(site.at("Recipe").get<std::string>());
                    for(const auto& recipeField:{"AdditionalRecipes","AutomatedRecipes"})
                        for(const auto& id:site.at(recipeField))available.insert(id.get<std::string>());
                    available.erase("");
                    available.erase("None");
                    productionRows.push_back({site.at("Facility"),site.contains("System")?"Facility":"Profile",
                        site.value("System",""),site.value("Region",""),site.at("FacilityType"),site.at("ProductionLanes"),
                        0,0,0,0,site.at("bPlayerManufacturing")?"Yes":"No",available,site.at("Name")});
                }
            }
        }
        for(const auto& [domain,file]:std::initializer_list<std::pair<std::string,std::string>>{
            {"awards","Awards/awards"},
            {"awards","Awards/marakan"},
            {"components","Systems/sys"},
            {"ships","Ships/ships"},
            {"galaxy","Galaxy/galaxy"},
            {"shipFits","Ships/default_fits"},
            {"weapons","Weapons/wep"},
            {"weapons","Ships/missile_stores"},
            {"mining","Cargo/mining_crystals"},
            {"mining","Cargo/mining_drones"},
            {"mining","Cargo/mining_fittings"},
            {"services","Production/fleet_repairs"},
            {"services","Production/station_services"},
            {"guilds","Guilds/guilds"},
            {"commerce","Cargo/credit_pricing"},
            {"commerce","Ships/store_clothing"},
            {"commerce","Ships/store_equipment"}}){
            std::ifstream source(data/(std::string(file)+".json"));
            if(!source) throw std::runtime_error(std::string("Missing pilot catalog ")+file);
            auto table=ssw::json::parse(source);
            if(std::string_view(file)=="Systems/sys"){
                if(table.at("ComponentGrades").size()!=5 || table.at("Systems").empty() || table.at("Subcomponents").empty())
                    throw std::runtime_error("Invalid component catalog");
            }else if(domain=="awards" && (table.at("ranks").empty() || table.at("medals").empty()))
                throw std::runtime_error("Invalid award catalog");
            if(table.empty() || (!table.is_array() && !table.is_object()))
                throw std::runtime_error("Empty universe table "+file);
            definitions[domain][file]=std::move(table);
        }
        const auto& hulls=definitions.at("ships").at("Ships/ships");
        const auto& galaxy=definitions.at("galaxy").at("Galaxy/galaxy");
        if(!hulls.is_array() || !galaxy.at("systems").is_array() || galaxy.at("systems").empty())
            throw std::runtime_error("Invalid managed universe definitions");
        std::set<std::string> hullRows;
        for(const auto& hull:hulls){
            const auto row=hull.at("Row").get<std::string>();
            if(row.empty() || !hullRows.insert(row).second)
                throw std::runtime_error("Missing or duplicate hull row: "+row);
        }
        const auto& fits=definitions.at("shipFits").at("Ships/default_fits");
        std::set<std::string> names{"Balanced","Max Defense","Max Damage"},systems;
        for(const auto& sys:definitions.at("components").at("Systems/sys").at("Systems"))
            systems.insert(sys.at("Name").get<std::string>());
        for(const auto& fit:fits){
            if(!names.erase(fit.at("Name").get<std::string>()) || !fit.at("Grades").is_object() ||
               !fit.at("BaseGrade").is_number_integer() || fit.at("BaseGrade")<1 || fit.at("BaseGrade")>5)
                throw std::runtime_error("Invalid default ship fit");
            for(const auto& [system,grade]:fit.at("Grades").items())
                if(!systems.contains(system) || !grade.is_number_integer() || grade<1 || grade>5)
                    throw std::runtime_error("Invalid fit grade for "+system);
        }
        if(!names.empty()) throw std::runtime_error("Incomplete ship fits");
        const auto sessionCatalog=definitions.dump();
        // Same checksum as the checkpoint reader. Transport authentication remains mandatory.
        const auto launchCatalog=ssw::json{{"schema",1},{"worldId",definitions.at("worldId")},
            {"checksum",ssw::digest(sessionCatalog)},{"payload",sessionCatalog}}.dump();
        if(launchCatalog.size()>8388608)throw std::runtime_error("Launcher catalog exceeds the session limit");
        // Immutable per-table manifest. The request path only accepts keys in this snapshot.
        ssw::json parts=ssw::json::object(), index=ssw::json::object();
        for(const auto& [domain,group]:definitions.items()){
            if(domain=="worldId") continue;
            if(group.is_array()) parts[domain]=group;
            else for(const auto& [name,rows]:group.items()) parts[domain+":"+name]=rows;
        }
        for(const auto& [name,rows]:parts.items()) index[name]=ssw::digest(rows.dump());
        const auto manifest=ssw::json{{"schema",1},{"worldId",definitions.at("worldId")},
            {"checksum",ssw::digest(sessionCatalog)},{"tables",index}}.dump();
        http.Get("/v1/universe/catalog/index",[&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            res.set_content(manifest,"application/json");
        });
        http.Get(R"(/v1/universe/catalog/([0-9a-f]{16}(,[0-9a-f]{16}){0,11}))",
            [&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            std::set<std::string> requested;
            std::istringstream query(req.matches[1].str());
            for(std::string part;std::getline(query,part,',');) requested.insert(part);
            auto delta=ssw::json::object();
            for(const auto& [name,hash]:index.items())
                if(requested.erase(hash.get<std::string>())) delta[hash.get<std::string>()]=parts.at(name);
            if(!requested.empty()){respond(res,{{"error","Refresh the catalog index"}},409);return;}
            respond(res,{{"worldId",definitions.at("worldId")},{"tables",delta}});
        });
        http.Get("/v1/universe/catalog",[&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            res.set_content(launchCatalog,"application/json");
        });
        // The private viewer gets a fixed projection. Never include learned
        // levels, pilot IDs, training queues or the raw definitions payload.
        auto skillRows=ssw::json::array(),trainingRows=ssw::json::array();
        if(definitions.contains("skills") && definitions.at("skills").size()==4){
            const auto& books=definitions.at("skills");
            std::map<int,ssw::json> standard,advanced;
            for(const auto& offer:books.at("skillbooks"))standard.emplace(offer.at("SkillTypeID").get<int>(),offer);
            for(const auto& offer:books.at("advanced_skillbooks"))advanced.emplace(offer.at("SkillTypeID").get<int>(),offer);
            for(const auto& skill:books.at("skills")){
                const int id=skill.at("SkillTypeID");
                const auto& basic=standard.at(id);
                const auto& extra=advanced.at(id);
                std::vector<std::string> requiresList;
                for(const auto& item:skill.at("Prerequisites")){
                    const auto name=item.get<std::string>();
                    requiresList.push_back(name+" "+std::to_string(skill.at("RequiredSkillLevels").value(name,1)));
                }
                skillRows.push_back({skill.at("DisplayName"),skill.at("Group"),id,skill.at("MaximumLevel"),
                    skill.at("MinimumRank"),requiresList,basic.at("BasePrice"),extra.at("BasePrice"),
                    extra.at("UnlockLevel"),basic.at("IsPublished") && basic.at("IsAvailableForPurchase")?"Available":"Unavailable",
                    skill.at("TrainingMultiplier"),skill.at("Description")});
            }
            int level=0;
            for(const auto& seconds:books.at("training").at("LevelSeconds"))
                trainingRows.push_back({++level,seconds});
        }

        const auto moderation_key=service_environment("SSW_MODERATION_KEY");

        http.Post("/v1/ops/moderate",[&](const httplib::Request& req,httplib::Response& res){
            if(req.remote_addr!="127.0.0.1" || moderation_key.size()<48 ||
               req.get_header_value("X-SSW-Moderation")!=moderation_key ||
               req.get_header_value("X-SSW-Ops")!="pilot-status" ||
               req.get_header_value("Content-Type")!="application/json"){
                respond(res,{{"error","Private moderation required"}},403);return;
            }
            if(req.body.size()>256){respond(res,{{"error","Too large"}},413);return;}
            try{
                if(stopping.load()){respond(res,{{"error","Service draining"}},503);return;}
                const auto command=ssw::json::parse(req.body);
                std::lock_guard guard(admission);
                if(command.contains("campaignAction")){
                    try{respond(res,campaigns.manage(command));}
                    catch(const ssw::TimelineRegistry::Error& e){respond(res,{{"error",e.message}},e.status);}
                    return;
                }
                if(command.contains("delete")) snapshot_flights("");
                auto result=pilots.moderate(command,definitions.at("worldId").get<std::string>(),token());
                respond(res,result,result.at("ok").get<bool>()?200:409);
            }catch(const ssw::json::exception&){respond(res,{{"error","Invalid status request"}},400);}
             catch(const std::invalid_argument&){respond(res,{{"error","Unknown pilot or invalid request"}},400);}
             catch(const std::exception&){respond(res,{{"error","Status change failed"}},503);}
        });
        http.Post("/v1/universe/pilot",[&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            if(req.remote_addr!="127.0.0.1" || req.get_header_value("X-SSW-Regional")!=regional_key){
                respond(res,{{"error","Private pilot authority required"}},403);return;
            }
            try {
                auto input=ssw::json::parse(req.body);
                std::string identity;
                {
                    std::lock_guard lock(mutex);
                    if(stopping.load() || !persistence_error.empty() || !world.state().value("npcAuthorityActive",false)){
                        respond(res,{{"error","Pilot registration unavailable"}},503);return;
                    }
                    identity=world.state().at("worldId");
                }
                std::unique_lock guard(admission,std::defer_lock);
                if(input.contains("mission") || input.at("action")=="register" || input.at("action")=="migrate"){
                    guard.lock();
                    if(input.contains("mission") && input.at("mission").value("op","")=="accept") snapshot_flights("");
                }
                auto reply=pilots.run(input,identity,token().substr(0,16));
                respond(res,reply,reply.at("ok").get<bool>()?200:409);
            }catch(const ssw::json::exception&){respond(res,{{"error","Malformed pilot record"}},400);}
             catch(const std::invalid_argument&){respond(res,{{"error","Invalid pilot request"}},400);}
             catch(const std::exception&){respond(res,{{"error","Pilot storage unavailable"}},503);}
        });
        http.Get("/v1/universe/definitions",[&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            if(req.remote_addr!="127.0.0.1" || req.get_header_value("X-SSW-Regional")!=regional_key){
                respond(res,{{"error","Supervisor required"}},403);return;
            }
            res.set_content(sessionCatalog,"application/json");
        });
        http.Get("/v1/ops/roster",[&](const httplib::Request& req,httplib::Response& res){
            if(!authorized(req,res))return;
            if(req.remote_addr!="127.0.0.1" || req.get_header_value("X-SSW-Regional")!=regional_key){
                respond(res,{{"error","Private operations only"}},403);return;
            }
            std::unique_lock lock(mutex);
            auto roster=universe.roster(world.state(),utc());
            // Project per-facility counts only. Job IDs, ownership and escrow stay private.
            std::map<std::string,std::map<std::string,int>> counts;
            for(const auto& job:world.state().at("jobs"))
                ++counts[job.at("facility").get<std::string>()][job.at("status").get<std::string>()];
            lock.unlock();
            auto& industry=roster["Production"]=productionRows;
            for(auto& site:industry)if(site.at(1)=="Facility"){
                auto& jobs=counts[site.at(12).get<std::string>()];
                int col=6;
                for(const auto* status:{"Running","Queued","Blocked","Paused"})site[col++]=jobs[status];
            }
            try { roster["Pilots"]=pilots.roster(definitions.at("worldId").get<std::string>()); }
            catch(const std::exception&){respond(res,{{"error","Pilot roster unavailable"}},503);return;}
            roster["Items"]=items;
            roster["Recipes"]=recipes;
            roster["Blueprints"]=prints;
            roster["Skills"]=skillRows;
            roster["Training"]=trainingRows;
            {
                std::lock_guard guard(admission);
                campaigns.mission_roster(roster);
                desk.project(roster,roster.at("Pilots"));
            }
            respond(res,roster);
        });
        http.Get("/v1/snapshot",[&](const httplib::Request& request,httplib::Response& response){if(!authorized(request,response))return;std::lock_guard lock(mutex);respond(response,world.state());});
        http.Post("/v1/commands",[&](const httplib::Request& request,httplib::Response& response){if(!authorized(request,response))return;try{const auto command=ssw::json::parse(request.body);
            const auto action=command.value("action",std::string());
            if(action=="create_account"||action=="buy"){respond(response,{{"ok",false},{"error","Player wallets and cargo belong to the player domain; use prepared external trades"}},400);return;}
            std::unique_lock lock(mutex);
            if(stopping.load()){respond(response,{{"ok",false},{"error","Service draining"}},503);return;}
            // Validate scope before projection cache hits or long polling.
            if (command.contains("worldId") && command.at("worldId")!=world.state().at("worldId")) {
                respond(response,{{"ok",false},{"error","Freeverse world mismatch"}},400);
                return;
            }
            if (action=="update_site" || action=="fleet_order" || action=="handoff" || action=="accept_handoff" ||
                action=="combat_checkpoint" || action=="return_fleet" || action=="cancel_handoff" || action=="mine_to_hold" || action=="mining_hold" || action=="salvage_hulk" || action=="redeem_ore" || action=="fleet_view") {
                if(request.get_header_value("X-SSW-Regional")!=regional_key){respond(response,{{"error","Regional authority required"}},403);return;}
                if(!world.state().value("npcAuthorityActive",false) || command.at("worldId")!=world.state().at("worldId"))
                    throw std::runtime_error("World unavailable");
                if(action=="mining_hold"){
                    auto view=world.execute(command,&universe,exact_utc());
                    lock.unlock();respond(response,view);return;
                }
                if(action=="fleet_view"){
                    auto view=universe.fleets(world.state(),command,exact_utc());
                    lock.unlock();respond(response,view);return;
                }
            }
            if(action=="freight_lookup"){auto page=world.execute(command);lock.unlock();respond(response,page);return;}
            if(action=="npc_projection"){
                if(!display_waiting && command.value("waitForDisplayChange",false) && command.contains("sinceRevision") &&
                    command.at("sinceRevision")==world.state().at("revision")){
                    display_waiting=true;
                    projection_changed.wait_for(lock,std::chrono::seconds(50),[&]{
                        return stopping.load() || command.at("sinceRevision")!=world.state().at("revision");
                    });
                    display_waiting=false;
                    if(stopping.load()){respond(response,{{"ok",false},{"error","Economy service is shutting down"}},503);return;}
                }
                const auto& state=world.state();
                if(command.contains("worldId")&&command.at("worldId")!=state.at("worldId"))
                    throw std::runtime_error("Projection belongs to another world");
                Projection retired;
                if(projections.empty()||projections.back()->at("revision")!=state.at("revision")){
                    publish();
                    projections.push_back(std::make_shared<const ssw::json>(world.execute(command)));
                    if(projections.size()>2){
                        retired=std::move(projections.front());
                        projections.pop_front();
                    }
                }
                const auto latest=projections.back();
                Projection baseline;
                if(command.contains("sinceRevision"))
                    for(const auto& entry:projections)if(entry->at("revision")==command.at("sinceRevision"))baseline=entry;
                lock.unlock();
                retired.reset();
                if(baseline){
                    auto patch=projection_patch(*baseline,*latest);
                    auto check=*baseline;
                    check.merge_patch(patch);
                    if(check==*latest){
                        respond(response,{{"ok",true},{"worldId",latest->at("worldId")},{"revision",latest->at("revision")},
                            {"baseRevision",baseline->at("revision")},{"projectionPatch",std::move(patch)}});
                        return;
                    }
                }
                respond(response,*latest);
                return;
            }
            if(action=="player_job_status"||action=="external_trade_status"||action=="quote_external_trade"||(action=="observe_freight"&&!command.value("lost",false))){respond(response,world.execute(command));if(action=="observe_freight")wake.notify_all();return;}if(!persistence_error.empty()){respond(response,{{"ok",false},{"error","Economy persistence is unavailable; mutations suspended"}},503);return;}const auto before=world.state();try{
#ifdef _WIN32
            if(action=="bootstrap_npc")claim_writer();
#endif
            if(action=="extract_asteroid"){
                const auto stamp=universe.clock(utc());
                if(!world.state().value("npcAuthorityActive",false) ||
                   command.at("worldId")!=world.state().at("worldId") ||
                   command.at("catalogVersion")!=stamp.at("catalogVersion") ||
                   command.at("asteroidDay")!=stamp.at("asteroidDay") ||
                   !command.at("rock").is_number_unsigned() ||
                   command.at("rock")>=universe.belt_size(command.at("fieldId").get<std::string>()))
                    throw std::runtime_error("Stale or invalid belt claim");
            }
            auto reply=world.execute(command,&universe,exact_utc());try{world.checkpoint(checkpoint);}catch(const std::exception& error){persistence_error=error.what();throw;}respond(response,reply);}catch(...){world.restore(before);
#ifdef _WIN32
            if(!before.value("npcAuthorityActive",false)&&writer&&action=="bootstrap_npc"){CloseHandle(writer);writer=nullptr;}
#endif
            throw;}publish();wake.notify_all();projection_changed.notify_all();}catch(const std::exception& error){respond(response,{{"ok",false},{"error",error.what()}},400);}});
        http.Post("/shutdown",[&](const httplib::Request& request,httplib::Response& response){if(!authorized(request,response))return;std::lock_guard lock(mutex);try{world.checkpoint(checkpoint);respond(response,{{"ok",true}});stopping=true;wake.notify_all();projection_changed.notify_all();http.stop();}catch(const std::exception& error){respond(response,{{"ok",false},{"error",error.what()}},503);}});
        // Bind before starting the scheduler: a failed port bind must not advance a second universe.
        if(!http.bind_to_port("127.0.0.1",port))throw std::runtime_error("Could not bind the loopback economy port");
        std::thread scheduler([&]{auto last=clock_type::now(),saved=last;bool was_advancing=false;std::unique_lock lock(mutex);while(!stopping.load()){
            const auto now=clock_type::now();const double elapsed=std::chrono::duration<double>(now-last).count();last=now;
            const bool advancing=persistence_error.empty()&&(!await_bootstrap||world.state().value("npcAuthorityActive",false));
            try{if(advancing){
                const auto today=std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
                if(today>sweep_day){
                    const auto removed=world.sweep_empty_freight();
                    last_sweep_utc=std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                    last_sweep_count=removed;
                    sweep_day=today;
                    std::cout<<"UTC daily freight sweep removed "<<removed<<" holds"<<std::endl;
                }
                world.advance(was_advancing?std::min(elapsed,86400.0):0.0);projection_changed.notify_all();if(now-saved>=std::chrono::minutes(5)){publish();world.checkpoint(checkpoint);saved=now;}}}catch(const std::exception& error){persistence_error=error.what();std::cerr<<"Economy suspended: "<<persistence_error<<'\n';}
            publish();was_advancing=advancing;
            const double wait=std::clamp(world.next_deadline()-world.state().at("clock").get<double>(),.05,30.0);wake.wait_for(lock,std::chrono::duration<double>(wait));
        }});
        std::cout<<"FractalEconomy ready on 127.0.0.1:"<<port<<"; restored="<<restored<<"; no Unreal runtime\n"<<std::flush;
#ifdef __linux__
        // Signal handlers only set a lock-free flag. Drain requests on a normal thread.
        std::jthread drain([&](std::stop_token done){
            while(!done.stop_requested() && !stopping.load()){
                if(termination_requested.load() && http.is_running()){
                    stopping=true;
                    wake.notify_all();
                    projection_changed.notify_all();
                    http.stop();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        });
#endif
        std::jthread campaign_timer([&](std::stop_token stop){
            std::mutex m;
            std::condition_variable_any timer;
            std::unique_lock guard(m);
            while (!stop.stop_requested()) {
                timer.wait_for(guard,stop,std::chrono::seconds(30),[]{return false;});
                if (!stop.stop_requested()) campaigns.flush(false);
            }
        });
        const bool listening=http.listen_after_bind();stopping=true;wake.notify_all();scheduler.join();
#ifdef __linux__
        drain.request_stop();
        drain.join();
        if(termination_requested.load()) world.checkpoint(checkpoint);
#endif
        campaign_timer.request_stop();
        campaign_timer.join();
        campaigns.flush(true);
        if(!listening)throw std::runtime_error("Economy HTTP service stopped unexpectedly");
#ifdef _WIN32
        if(writer)CloseHandle(writer);CloseHandle(instance);
#endif
        return 0;
    }catch(const std::exception& error){std::cerr<<"FractalEconomy: "<<error.what()<<'\n';return 1;}
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv){
    // Preserve Unicode install/save paths from the Windows command line.
    std::vector<std::string> arguments;arguments.reserve(argc);
    for(int i=0;i<argc;++i){const auto utf8=std::filesystem::path(argv[i]).u8string();arguments.emplace_back(utf8.begin(),utf8.end());}
    std::vector<char*> pointers;pointers.reserve(argc);for(auto& argument:arguments)pointers.push_back(argument.data());
    return run(argc,pointers.data());
}
#else
int main(int argc,char** argv){
#ifdef __linux__
    umask(0077);
    std::signal(SIGTERM,request_termination);
    std::signal(SIGINT,request_termination);
#endif
    return run(argc,argv);
}
#endif
