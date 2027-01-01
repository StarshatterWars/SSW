#include "ssw/economy.hpp"
#include "ssw/universe.hpp"
#include "ssw/external_trade.hpp"
#include "ssw/game_bridge.hpp"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <iostream>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace ssw {
namespace {
bool fleet_supply_depot(const std::string& name){return name.starts_with("Fleet Supply/");}
bool fleet_freight_depot(const std::string& name){return fleet_supply_depot(name)||name.starts_with("Fleet Repair/");}
bool fleet_supply_item(const std::string& item){
    return item=="water"||item=="military rations"||item=="fleet ammunition"||
        item=="military spare parts"||item=="field medical supplies";
}
constexpr double epsilon=1.e-7;
std::string normalized(std::string text){
    std::string result;for(unsigned char ch:text)if(std::isalnum(ch))result+=static_cast<char>(std::tolower(ch));return result;
}
void require(bool value,const std::string& reason){if(!value)throw std::runtime_error(reason);}
double positive(double value,const std::string& name){require(std::isfinite(value)&&value>0,name+" must be finite and positive");return value;}
std::int64_t credits(double value){require(std::isfinite(value)&&value>=0&&value<9.e15,"Credit amount out of range");return static_cast<std::int64_t>(std::ceil(value));}
std::string warehouse(const Facility& facility,bool output){return facility.system+"/"+facility.name+(output?"/Output":"/Input");}
bool contains(const std::vector<std::string>& values,const std::string& value){return std::find(values.begin(),values.end(),value)!=values.end();}
double factor(double stock,double demand){return std::clamp(.8+std::max(1.0,demand)/std::max(1.0,stock),.85,3.0);}
}
json read_json(const std::filesystem::path& path){std::ifstream file(path);if(!file){const auto utf8=path.u8string();throw std::runtime_error("Cannot read catalog: "+std::string(utf8.begin(),utf8.end()));}json data;file>>data;return data;}
std::string digest(const std::string& text){std::uint64_t hash=14695981039346656037ull;for(unsigned char ch:text){hash^=ch;hash*=1099511628211ull;}std::ostringstream out;out<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return out.str();}
std::string Catalog::item(const std::string& authored) const {
    auto direct=goods.find(authored);if(direct!=goods.end())return direct->first;
    const auto key=normalized(authored);for(const auto& [name,good]:goods){(void)good;if(normalized(name)==key)return name;}
    throw std::runtime_error("Unknown cargo item: "+authored);
}
Catalog Catalog::load(const std::filesystem::path& root){
    Catalog result;
    for (const std::string faction : {"Alliance","Hegemony"}) {
        const auto groups=read_json(root/"Campaigns"/"OOB"/(faction+".json"));
        for (const auto& group : groups) {
            if (!group.contains("Unit") || !group.at("Unit").is_array()) continue;
            for (const auto& unit : group.at("Unit")) {
                if (unit.value("UnitClass","")!="Carrier") continue;
                const auto name=unit.value("UnitName","");
                if (name!="Orion" && name!="Manticore") continue;
                const auto registry=unit.value("UnitRegnum","");
                require(!registry.empty() && result.watch_hulls.emplace(name,faction+"/"+registry).second,
                    "Missing or duplicate watch carrier in OOB");
            }
        }
    }
    for(const auto& row:read_json(root/"Cargo/cargo.json")){
        Good good;good.id=row.at("Name");good.tonnes=row.at("Size").get<double>();require(std::isfinite(good.tonnes)&&good.tonnes>=0,"Invalid cargo mass");good.credits=row.at("Value");good.illicit=row.value("bIllicit",false);good.consumable=row.value("bCivilianConsumable",false)||row.value("Type",std::string())=="FinishedGoods";good.whole=row.value("Unit",std::string("t"))!="t";good.preview_quantity=row.value("PreviewQuantity",0.0);
        const std::map<std::string,int> rarities={{"Common",0},{"Uncommon",1},{"Rare",2},{"Exotic",3},{"Legendary",4}};const auto rarity=rarities.find(row.value("Rarity",std::string("Common")));good.rarity=rarity==rarities.end()?0:rarity->second;
        require(!good.id.empty()&&good.credits>=0,"Invalid cargo row");require(result.goods.emplace(good.id,good).second,"Duplicate cargo item");
    }
    for(const auto& row:read_json(root/"Cargo/recipes.json")){
        Recipe recipe;recipe.id=row.at("Name");recipe.activity=row.value("Activity",std::string("Manufacturing"));recipe.hull=row.value("ShipDesign",std::string("None"));recipe.input_tonnes=positive(row.at("InputTonnes"),"Recipe input");recipe.seconds=positive(row.at("SecondsPerBatch"),"Batch duration");
        for(const auto& material:row.value("Minerals",json::array()))recipe.minerals.push_back(result.item(material));
        for(const auto& material:row.value("Inputs",json::array()))recipe.inputs.push_back({result.item(material.at("Item")),positive(material.at("Quantity"),"Input quantity")});
        if(row.contains("Outputs"))for(const auto& output:row.at("Outputs")){
            recipe.outputs.push_back({result.item(output.at("Item")),positive(output.at("Quantity"),"Output quantity")});
        }
        if(recipe.outputs.empty() && (recipe.hull=="None"||recipe.hull.empty()))recipe.outputs.push_back({result.item(row.at("CargoItem")),positive(row.value("OutputQuantity",row.value("OutputTonnes",1.0)),"Legacy output")});
        require(result.recipes.emplace(recipe.id,recipe).second,"Duplicate recipe");
    }
    for(const auto& row:read_json(root/"Production/facilities.json")){
        Facility facility;facility.id=row.at("Name");facility.name=row.at("Facility");facility.system=row.at("System");facility.region=row.at("Region");facility.recipe=row.at("Recipe");facility.capacity=positive(row.at("CapacityTonnes"),"Facility capacity");facility.lanes=row.value("ProductionLanes",1);
        require(facility.lanes>=1&&facility.lanes<=16,"Invalid production lane count");
        facility.kind=row.value("FacilityType",std::string("Factory"));facility.surface=row.value("bSurface",false);facility.activities=row.value("AllowedActivities",std::vector<std::string>{"Refining","Manufacturing"});facility.recipes=row.value("AutomatedRecipes",std::vector<std::string>{});facility.recipes.push_back(facility.recipe);
        facility.player_manufacturing=row.value("bPlayerManufacturing",false);
        facility.player_recipes=row.value("AdditionalRecipes",std::vector<std::string>{});
        facility.player_recipes.push_back(facility.recipe);
        facility.maximum_player_runs=row.value("MaximumPlayerRuns",1);
        facility.player_material_multiplier=row.value("PlayerMaterialMultiplier",1.0);
        facility.player_time_multiplier=row.value("PlayerTimeMultiplier",1.0);
        facility.installation_fee=row.value("InstallationFeeCredits",std::int64_t{0});
        facility.per_run_fee=row.value("PerRunFeeCredits",std::int64_t{0});
        require(facility.maximum_player_runs>0&&facility.player_material_multiplier>=.5&&facility.player_material_multiplier<=2&&
            facility.player_time_multiplier>=.25&&facility.player_time_multiplier<=4&&facility.installation_fee>=0&&facility.per_run_fee>=0,
            "Invalid player manufacturing terms");
        require(result.recipes.contains(facility.recipe),"Facility references unknown recipe");require(result.facilities.emplace(facility.id,facility).second,"Duplicate facility");
    }
    for(const auto& row:read_json(root/"Cargo/background_mining.json")){
        Mine mine;mine.id=row.at("Id");mine.system=row.at("System");mine.region=row.at("Region");mine.item=result.item(row.at("Item"));mine.reserve=positive(row.at("ReserveTonnes"),"Deposit reserve");mine.rate=positive(row.at("RateTonnesPerSecond"),"Mining rate");mine.capacity=positive(row.at("StorageTonnes"),"Mining storage");mine.surface=row.value("SurfaceRegion",std::string());
        mine.planet_warehouse=row.value("PlanetWarehouse",std::string());
        require(mine.surface.empty()==mine.planet_warehouse.empty(),"Incomplete lunar freight chain");
        require(mine.surface.empty() || (mine.surface!=mine.region && mine.planet_warehouse!=mine.region &&
            mine.planet_warehouse!=mine.surface && result.goods.at(mine.item).tonnes>0),"Invalid lunar freight chain");
        result.mines.push_back(std::move(mine));
    }
    const auto galaxy=read_json(root/"Galaxy/galaxy.json");
    // A freight hop must correspond to an outbound regional jump gate. Keep
    // authored ordering for existing valid routes and preserve one-way gates.
    std::map<std::string,std::string> owner;
    std::vector<std::pair<std::string,std::string>> exits;
    const auto visit=[&](auto&& self,const json& body,const std::string& system)->void {
        if(body.contains("region")) for(const auto& region:body.at("region")) {
            const std::string name=region.at("name");
            require(owner.emplace(name,system).second,"Ambiguous gate region: "+name);
            for(const auto& to:region.value("link",std::vector<std::string>{})) exits.emplace_back(system,to);
        }
        for(auto field:{"stellar","planet","moon"}) if(body.contains(field))
            for(const auto& child:body.at(field)) self(self,child,system);
    };
    for(const auto& system:galaxy.at("systems")) visit(visit,system,system.at("name").get<std::string>());
    std::map<std::string,std::vector<std::string>> outbound;
    for(const auto& [from,region]:exits) {
        require(owner.contains(region),"Unresolved gate destination: "+region);
        if(from!=owner.at(region)) outbound[from].push_back(owner.at(region));
    }
    for(const auto& system:galaxy.at("systems")) {
        const std::string name=system.at("name");
        auto& links=result.links[name];
        const auto& gates=outbound[name];
        const auto append=[&](const std::string& dest){
            if(std::find(links.begin(),links.end(),dest)==links.end()) links.push_back(dest);
        };
        for(const auto& dest:system.value("link",std::vector<std::string>{}))
            if(std::find(gates.begin(),gates.end(),dest)!=gates.end()) append(dest);
        for(const auto& dest:gates) append(dest);
    }
    for (const auto& ship : read_json(root/"Ships/ships.json")) {
        const auto design=ship.at("ShipName").get<std::string>();
        const auto price=ship.value("BaseCost",std::int64_t{0});
        if (price>0) result.hull_prices.emplace(design,price);
    }
    result.hull_buyback_percent=read_json(root/"Ships/commerce.json").at("buyback_percent");
    const auto carrier_sales=read_json(root/"Production/carrier_fighter_sales.json");
    require(carrier_sales.at("schemaVersion")==1,"Invalid carrier sales policy");
    result.carrier_training_prices=carrier_sales.at("trainingPrices").get<decltype(result.carrier_training_prices)>();
    require(result.hull_buyback_percent>=1 && result.hull_buyback_percent<=100,"Invalid hull buyback policy");
    result.markets=read_json(root/"Cargo/economy.json");const auto fees=read_json(root/"Cargo/transaction_fees.json");result.gst_basis_points=fees.value("GstBasisPoints",200);result.service_basis_points=fees.value("ServiceFeeBasisPoints",100);
    require(result.gst_basis_points>=0&&result.gst_basis_points<=10000&&result.service_basis_points>=0&&result.service_basis_points<=10000,"Invalid transaction fees");
    return result;
}
std::vector<std::string> Catalog::route(const std::string& from,const std::string& to) const {
    // Imported inventory system names may differ from catalog keys only by case.
    if(!links.contains(from)||!links.contains(to)){
        const auto resolve=[this](const std::string& name)->std::string{
            if(links.contains(name))return name;
            for(const auto& [candidate,_]:links)
                if(candidate.size()==name.size() && std::equal(candidate.begin(),candidate.end(),name.begin(),
                    [](unsigned char a,unsigned char b){return std::tolower(a)==std::tolower(b);}))return candidate;
            return {};
        };
        const auto a=resolve(from), b=resolve(to);
        return a.empty()||b.empty()?std::vector<std::string>{}:route(a,b);
    }
    std::queue<std::string> pending;std::map<std::string,std::string> parent;pending.push(from);parent[from]="";
    while(!pending.empty()){
        auto node=pending.front();pending.pop();if(node==to){std::vector<std::string> path;for(auto current=to;!current.empty();current=parent.at(current))path.push_back(current);std::reverse(path.begin(),path.end());return path;}
        for(const auto& neighbor:links.at(node))if(links.contains(neighbor)&&!parent.contains(neighbor)){parent[neighbor]=node;pending.push(neighbor);}
    }
    return {};
}
World::World(Catalog catalog):catalog_(std::move(catalog)){initialize();}
void World::inventory(const std::string& key,const std::string& owner,const std::string& system,double capacity){
    if(state_["inventories"].contains(key))return;
    state_["inventories"][key]={{"owner",owner},{"system",system},{"capacity",capacity},{"active",true},{"reservedOutput",0.0},{"reservedPickup",json::object()},{"stock",json::object()}};
    if(!state_["wallets"].contains(owner))state_["wallets"][owner]=10000000;
}
void World::initialize(){
    state_={{"schema",1},{"npcAuthorityActive",false},{"worldId",""},{"revision",0},{"clock",0.0},{"sequence",0},{"dispatchCursor",0},{"nextPulse",60.0},{"nextMarket",60.0},{"nextDispatch",60.0},{"completedBatches",0},{"deliveredFreight",0},{"inventories",json::object()},{"wallets",json::object()},{"mines",json::object()},{"jobs",json::array()},{"journeys",json::array()},{"receipts",json::object()},{"history",json::object()},{"events",json::array()},{"hullStock",json::array()}};
    add_catalog_mines();
    add_catalog_facilities();
    std::map<std::string,std::string> exclusive;
    for(const auto& market:catalog_.markets)for(const auto& item:market.value("ExclusiveSupply",json::array()))exclusive[catalog_.item(item)]=market.at("Name");
    for(const auto& market:catalog_.markets){
        const std::string system=market.at("Name"),hold=system+"/NPC Market/Stock";inventory(hold,"NPC/"+hold,system,1.e12);
        std::set<std::string> products;for(const auto& item:market.value("Production",json::array()))products.insert(catalog_.item(item));for(const auto& [item,source]:exclusive)if(source==system)products.insert(item);
        for(const auto& item:products){const auto& good=catalog_.goods.at(item);if(good.tonnes<=0)continue;if(exclusive.contains(item)&&exclusive.at(item)!=system)continue;if(good.illicit&&!market.value("bIllicitTrade",false)&&!exclusive.contains(item))continue;const double seed=std::max(1.0,std::min(good.preview_quantity,double(160>>good.rarity)))*2;
            // Same finite starter-stock policy as SSW: not an inexhaustible restock.
            deposit(hold,item,seed);
        }
    }
    validate();
}
// A checkpoint can predate newly authored plants. Preserve retired sites and
// existing reservations, balances and stock, including inactive warehouses.
void World::add_catalog_facilities() {
    auto& holds=state_.at("inventories");
    for(const auto& entry:catalog_.facilities) {
        const auto& site=entry.second;
        const auto input=warehouse(site,false), output=warehouse(site,true);
        const bool new_output=!holds.contains(output);
        inventory(input,"NPC/"+site.id,site.system,site.capacity);
        inventory(output,"NPC/"+site.id,site.system,site.capacity);
        if(new_output) holds.at(output)["hullStorage"]=site.kind=="Shipyard";
    }
}
void World::add_catalog_mines() {
    const double now=state_.at("clock");
    auto& mines=state_.at("mines");
    for(const auto& mine:catalog_.mines) {
        const auto transfer=mine.system+"/"+mine.region+"/Ore";
        auto hold=transfer;
        inventory(transfer,"NPC/"+transfer,mine.system,mine.capacity);
        if(!mine.surface.empty()){
            hold=mine.system+"/"+mine.surface+"/Ore";
            const auto planet=mine.system+"/"+mine.planet_warehouse+"/Ore";
            inventory(hold,"NPC/"+hold,mine.system,mine.capacity);
            inventory(planet,"NPC/"+planet,mine.system,10000.0);
        }
        if(!mines.contains(mine.id))
            mines[mine.id]={{"remaining",mine.reserve},{"inventory",hold},{"lastAt",now},{"due",now+60.0}};
        else if(!mine.surface.empty())
            mines[mine.id]["inventory"]=hold; // Existing ore and in-flight shipments retain their original inventories.
    }
}
std::string World::id(const std::string& prefix){auto number=state_["sequence"].get<std::uint64_t>()+1;state_["sequence"]=number;return prefix+std::to_string(number);}
double World::quantity(const std::string& hold,const std::string& item) const {if(!state_["inventories"].contains(hold))return 0;return state_["inventories"][hold]["stock"].value(item,0.0);}
double World::available(const std::string& hold,const std::string& item) const {return quantity(hold,item)-state_["inventories"][hold]["reservedPickup"].value(item,0.0);}
double World::used(const std::string& hold) const {double total=0;const auto& inventory=state_["inventories"][hold];const auto masses=inventory.find("unitMass");for(const auto& [item,amount]:inventory["stock"].items())total+=amount.get<double>()*(masses==inventory.end()?catalog_.goods.at(item).tonnes:masses->value(item,catalog_.goods.at(item).tonnes));return total;}
void World::deposit(const std::string& hold,const std::string& item,double amount){positive(amount,"Deposit");require(state_["inventories"].contains(hold),"Unknown destination");require(used(hold)+amount*catalog_.goods.at(item).tonnes<=state_["inventories"][hold]["capacity"].get<double>()+epsilon,"Storage capacity exceeded");state_["inventories"][hold]["stock"][item]=quantity(hold,item)+amount;}
bool World::take(const std::string& hold,const std::string& item,double amount){if(!std::isfinite(amount)||amount<=0||available(hold,item)+epsilon<amount)return false;state_["inventories"][hold]["stock"][item]=std::max(0.0,quantity(hold,item)-amount);return true;}
double World::next_deadline() const {
    double next=std::min({state_["nextPulse"].get<double>(),state_["nextMarket"].get<double>(),state_["nextDispatch"].get<double>()});
    for(const auto& job:state_["jobs"])
        if(job["status"].get_ref<const std::string&>()=="Running")
            next=std::min(next,job["due"].get<double>());
    for(const auto& trip:state_["journeys"]){
        const auto& phase=trip["status"].get_ref<const std::string&>();
        if(!trip.contains("playerHauler")&&(phase=="Pickup"||phase=="Transit"||phase=="Stranded"))
            next=std::min(next,trip["due"].get<double>());
    }
    return next;
}
namespace {
bool temporary_hold(const std::string& key){
    constexpr std::string_view prefix="Traffic/Freight/";
    return key.starts_with(prefix) && key.size()>prefix.size() &&
        key.find_first_not_of("0123456789",prefix.size())==std::string::npos;
}
void compact_holds(json& state){
    // A journey may refer to its hold implicitly by ID. Receipts, command
    // results and extension data also count as references. Ignore only market
    // samples (numeric rows) and the inventory index keys themselves.
    std::set<std::string> keep;
    auto protect=[&](const std::string& id){
        if(id.starts_with("Freight/")) keep.insert("Traffic/"+id);
        if(temporary_hold(id)) keep.insert(id);
    };
    auto scan=[&](auto&& self,const json& node)->void{
        if(node.is_string()) protect(node.get_ref<const std::string&>());
        else if(node.is_structured()) for(const auto& [key,value]:node.items()){
            if(node.is_object()) protect(key);
            self(self,value);
        }
    };
    for(const auto& [key,value]:state.items())
        if(key!="inventories" && key!="history" && key!="npcReportQueue") scan(scan,value);
    auto& index=state.at("inventories");
    for(const auto& row:index) scan(scan,row);
    auto empty=[](const json& items){
        return items.is_object() && std::all_of(items.begin(),items.end(),[](const json& n){return n==0;});
    };
    for(auto it=index.begin();it!=index.end();){
        const auto& row=it.value();
        if(temporary_hold(it.key()) && !keep.contains(it.key()) && row.size()==7 &&
           row.contains("owner") && row.contains("system") && row.contains("capacity") &&
           row.contains("active") && row.at("reservedOutput")==0 &&
           empty(row.at("reservedPickup")) && empty(row.at("stock"))) it=index.erase(it);
        else ++it;
    }
}
}
std::size_t World::sweep_empty_freight(){
    const auto before=state_.at("inventories").size();
    compact_holds(state_);
    const auto removed=before-state_.at("inventories").size();
    if(removed) state_["revision"]=state_.at("revision").get<std::uint64_t>()+1;
    return removed;
}

void World::retire_records(){
    bool freight=false;
    for(const char* key:{"jobs","journeys"}){
        auto& rows=state_[key];
        if(rows.size()<=2000) continue;
        std::size_t excess=rows.size()-2000;
        rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const json& row){
            if(!excess) return false;
            const auto& status=row.at("status");
            const bool trip=key==std::string_view("journeys");
            if(status!="Cancelled" && !(trip ? status=="Delivered" || status=="Lost" || status=="Returned"
                                              : status=="Completed")) return false;
            if(reporting_ && !row.contains("playerHauler") &&
               row.value("id",std::string()).starts_with(trip?"Freight/":"Job/")){
                const auto seq=state_.value("npcReportSequence",std::uint64_t{})+1;
                state_["npcReportSequence"]=seq;
                state_["npcReportQueue"].push_back({{"seq",seq},{"kind",key},{"utc",std::time(nullptr)},{"row",row}});
            }
            freight|=trip;
            --excess;
            return true;
        }),rows.end());
    }
    if(freight) compact_holds(state_);
}

void World::advance(double seconds){require(std::isfinite(seconds)&&seconds>=0&&seconds<=86400,"Advance is outside the one-day catch-up budget");const double target=state_["clock"].get<double>()+seconds;std::size_t events=0;for(double at=next_deadline();at<=target;at=next_deadline()){require(++events<=200000,"Event catch-up budget exceeded");state_["clock"]=at;step(at);}state_["clock"]=target;validate();}
void World::step(double now){
    if(now+epsilon>=state_["nextPulse"].get<double>()){
        double next=now+60;
        for(const auto& mine:catalog_.mines){auto& data=state_["mines"][mine.id];const auto due=data.value("due",now);if(due>now+epsilon){next=std::min(next,due);continue;}
            const std::string hold=data["inventory"];auto& inv=state_["inventories"][hold];const double elapsed=std::max(0.0,now-data.value("lastAt",now-60));
            if(inv["active"].get<bool>()){const double count=std::min({data["remaining"].get<double>()/catalog_.goods.at(mine.item).tonnes,mine.rate*elapsed/catalog_.goods.at(mine.item).tonnes,std::max(0.0,(inv["capacity"].get<double>()-used(hold)-inv["reservedOutput"].get<double>())/catalog_.goods.at(mine.item).tonnes)});if(count>epsilon){deposit(hold,mine.item,count);data["remaining"]=std::max(0.0,data["remaining"].get<double>()-count*catalog_.goods.at(mine.item).tonnes);}}
            data["lastAt"]=now;data["due"]=now+60;
        }
        state_["nextPulse"]=next;
    }
    expire_external_trades(state_,catalog_);freight(now);production(now);
    if(now+epsilon>=state_["nextMarket"].get<double>()){sample_market(now);state_["nextMarket"]=now+60;}
    retire_records();
    state_["revision"]=state_["revision"].get<std::uint64_t>()+1;
}
void World::update_production_availability(double now){
    const auto& inventories = state_.at("inventories");
    for (auto& job : state_.at("jobs")) {
        const auto& phase=job.at("status").get_ref<const std::string&>();
        const bool running=phase=="Running";
        if (!running && phase!="Paused") continue;
        const auto& facility = catalog_.facilities.at(job.at("facility").get<std::string>());
        const auto input = job.value("input", warehouse(facility, false));
        const auto output = job.value("output", warehouse(facility, true));
        const auto operational = [&](const auto& key) {
            const auto found = inventories.find(key);
            return found != inventories.end() && found->at("active").template get<bool>();
        };
        const bool active = operational(input) && operational(output)
                         && operational(warehouse(facility, false)) && operational(warehouse(facility, true));
        if (running && !active) {
            job["remaining"] = std::max(0.0, job.at("due").get<double>() - now);
            job["status"] = "Paused";
        } else if (!running && active) {
            job["due"] = now + job.at("remaining").get<double>();
            job["status"] = "Running";
        }
    }
}
void World::production(double now){
    update_production_availability(now);
    for(auto& job:state_["jobs"]){
        if(job["status"].get_ref<const std::string&>()!="Running"||job["due"].get<double>()>now+epsilon)continue;
        const auto& f=catalog_.facilities.at(job.at("facility").get<std::string>());const auto output=job.value("output",warehouse(f,true));auto& inv=state_["inventories"][output];
        inv["reservedOutput"]=std::max(0.0,inv["reservedOutput"].get<double>()-job["reservedMass"].get<double>());
        if (job.contains("playerEscrowId")) {
            state_["playerJobDeliveries"][job.at("id").get<std::string>()]={
                {"state","Completed"},{"owner",job.at("owner")},{"products",job.at("products")},{"facility",f.id},
                {"playerEscrowId",job.at("playerEscrowId")},{"totalCredits",job.at("totalCredits")}};
        } else {
            for(const auto& product:job["products"])deposit(output,product.at("item"),product.at("quantity"));
        }
        if(job.contains("hull")&&job["hull"]!="None"&&job["hull"]!="")state_["hullStock"].push_back({{"id",id("Hull/")},{"design",job["hull"]},{"facility",f.id},{"inventory",output}});
        job["status"]="Completed";state_["completedBatches"]=state_["completedBatches"].get<std::size_t>()+1;state_["events"].push_back({{"type","ProductionCompleted"},{"job",job["id"]},{"facility",f.id},{"at",now}});
    }
    std::map<std::string,int> lanes;std::map<std::string,std::set<int>> occupied;for(const auto& j:state_["jobs"])if(j["status"]=="Running"||j["status"]=="Paused"){const auto key=j["facility"].get<std::string>();++lanes[key];occupied[key].insert(j.value("lane",0));}
    const auto start=[&](json& job){
        const auto& f=catalog_.facilities.at(job.at("facility").get<std::string>());const auto& r=catalog_.recipes.at(job.at("recipe").get<std::string>());
        const auto input=job.value("input",warehouse(f,false)),output=job.value("output",warehouse(f,true));auto& in=state_["inventories"][input];auto& out=state_["inventories"][output];
        if(!in["active"].get<bool>()||!out["active"].get<bool>()||
            !state_["inventories"].at(warehouse(f,false)).at("active").get<bool>()||
            !state_["inventories"].at(warehouse(f,true)).at("active").get<bool>()||lanes[f.id]>=f.lanes||!contains(f.activities,r.activity))return false;
        const bool player_supplied=job.value("playerSuppliesMaterials",false);
        if(!player_supplied)
            for(const auto& m:job["materials"])if(available(input,m.at("item"))+epsilon<m.at("quantity").get<double>())return false;
        const double mass=job.at("reservedMass");if(used(output)+out["reservedOutput"].get<double>()+mass>out["capacity"].get<double>()+epsilon)return false;
        if (job.contains("playerEscrowId")) {
            const auto owner=in.at("owner").get<std::string>();
            const auto balance=state_["wallets"].at(owner).get<std::int64_t>();
            const auto payment=job.at("totalCredits").get<std::int64_t>();
            if (balance>std::numeric_limits<std::int64_t>::max()-payment) return false;
            state_["wallets"][owner]=balance+payment;
        }
        if(!player_supplied)
            for(const auto& m:job["materials"])require(take(input,m.at("item"),m.at("quantity")),"Atomic job material debit failed");
        int lane=0;while(occupied[f.id].contains(lane))++lane;job["lane"]=lane;occupied[f.id].insert(lane);out["reservedOutput"]=out["reservedOutput"].get<double>()+mass;job["status"]="Running";job["due"]=now+job.value("duration",r.seconds);++lanes[f.id];return true;
    };
    for(auto& j:state_["jobs"])if(j["status"]=="Queued"||j["status"]=="Blocked")start(j);
    std::set<std::pair<std::string,std::string>> pending;for(const auto& j:state_["jobs"])if(j["status"]=="Queued"||j["status"]=="Blocked")pending.emplace(j["facility"].get<std::string>(),j["recipe"].get<std::string>());
    std::map<std::string,double> repairShortages;
    for(const auto& [name,store]:state_["inventories"].items()){
        if(!fleet_freight_depot(name)||!store.at("active").get<bool>()||!store.contains("desired"))continue;
        for(const auto& [item,amount]:store["desired"].items())
            repairShortages[item]+=std::max(0.0,amount.get<double>()-quantity(name,item));
    }
    for(const auto& [key,f]:catalog_.facilities){
        if(f.kind=="Storage")continue;
        const auto input=warehouse(f,false),output=warehouse(f,true);
        if(!state_["inventories"].at(input).at("active").get<bool>()||
           !state_["inventories"].at(output).at("active").get<bool>())continue;
        auto recipes=f.recipes;
        const auto repairNeeded=[&](const std::string& recipeId){
            const auto& recipe=catalog_.recipes.at(recipeId);
            return std::any_of(recipe.outputs.begin(),recipe.outputs.end(),[&](const auto& product){
                const auto shortage=repairShortages.find(product.item);
                return shortage!=repairShortages.end()&&shortage->second>quantity(output,product.item)+epsilon;
            });
        };
        std::stable_partition(recipes.begin(),recipes.end(),repairNeeded);
        while(lanes[key]<f.lanes){bool started=false;
            for(const auto& recipe_id:recipes){
                if(recipe_id.starts_with("Make_ship_part_")&&!repairNeeded(recipe_id))continue;
                const auto& r=catalog_.recipes.at(recipe_id);if(!contains(f.activities,r.activity))continue;
                if(pending.contains({key,recipe_id}))continue;
                if(std::any_of(r.inputs.begin(),r.inputs.end(),[&](const auto& material){
                    return available(input,material.item)+epsilon<material.quantity;
                }))continue;
                auto materials=r.inputs;double needed=r.input_tonnes;if(materials.empty())for(const auto& mineral:r.minerals){const double n=std::min(available(input,mineral),needed/catalog_.goods.at(mineral).tonnes);if(n>epsilon){materials.push_back({mineral,n});needed-=n*catalog_.goods.at(mineral).tonnes;}}
                if(r.inputs.empty()&&needed>epsilon)continue;
                json consumed=json::array(),products=json::array();double mass=0;for(const auto& m:materials)consumed.push_back({{"item",m.item},{"quantity",m.quantity}});for(const auto& p:r.outputs){products.push_back({{"item",p.item},{"quantity",p.quantity}});mass+=p.quantity*catalog_.goods.at(p.item).tonnes;}
                json job={{"owner","Civilian industry"},{"facility",key},{"recipe",r.id},{"status","Queued"},{"duration",r.seconds},{"products",products},{"materials",consumed},{"reservedMass",mass},{"hull",r.hull}};
                if(start(job)){job["id"]=id("Job/");state_["jobs"].push_back(job);started=true;break;}
            }if(!started)break;
        }
    }
    if(state_["events"].size()>1000)state_["events"].erase(state_["events"].begin(),state_["events"].end()-1000);
}
namespace {
constexpr std::int64_t repair_haul_reward=250;

void refund_unclaimed_guild_project(json& state,const std::string& shipment){
    auto projects=state.find("guildRepairProjects");
    if(projects==state.end())return;
    auto project=projects->find(shipment);
    if(project==projects->end()||project->at("state")!="Funded")return;
    const auto sponsor=state.at("guilds").at(project->at("guild").get<std::string>()).at("leader").get<std::string>();
    auto& wallet=state.at("wallets").at(sponsor);
    const auto funds=wallet.get<std::int64_t>();
    const auto escrow=project->at("escrow").get<std::int64_t>();
    require(funds<=std::numeric_limits<std::int64_t>::max()-escrow,"Guild refund overflow");
    wallet=funds+escrow;
    (*project)["escrow"]=0;
    (*project)["state"]="Cancelled";
}
}

namespace {
double freight_seconds(const json& trip){
    const auto nodes=trip.at("route").size();
    const auto legs=nodes>1 ? nodes-1 : std::size_t{1};
    return trip.value("travelSeconds",90.0*legs+trip.at("quantity").get<double>());
}

void repair_local_transit(json& state,const Catalog& catalog){
    const double now=state.at("clock");
    const auto& bins=state.at("inventories");
    for(auto& trip:state.at("journeys")){
        if(trip.at("status")!="Transit" || trip.contains("playerHauler") || trip.contains("travelSeconds") ||
           !trip.at("route").empty() || trip.at("due").get<double>()-now < 1.e20)continue;
        const auto& src=bins.at(trip.at("source").get<std::string>());
        const auto& dst=bins.at(trip.at("destination").get<std::string>());
        auto path=catalog.route(src.at("system"),dst.at("system"));
        if(path.size()!=1)continue;
        // Keep cargo, reservations and escrow intact. Normal unloading settles exactly once.
        trip["route"]=path;
        trip["due"]=now+freight_seconds(trip);
    }
}
}

void World::freight(double now){
    for(auto& t:state_["journeys"]){
        if(t.contains("playerHauler"))continue;
        const auto& phase=t["status"].get_ref<const std::string&>();if((phase!="Pickup"&&phase!="Transit"&&phase!="Stranded")||t["due"].get<double>()>now+epsilon)continue;
        const std::string source=t["source"],destination=t["destination"],item=t["item"],buyer=t["buyer"],seller=t["seller"];
        const double n=t["quantity"],mass=n*catalog_.goods.at(item).tonnes;const auto price=t["credits"].get<std::int64_t>();auto& src=state_["inventories"][source];auto& dst=state_["inventories"][destination];
        if(t.value("observedUntil",0.0)>now&&!t.value("arrived",false)){t["due"]=now+1;continue;}
        std::string hold=t.value("hold",std::string());if(hold.empty()){hold="Traffic/"+t.at("id").get<std::string>();t["hold"]=hold;}
        if(!state_["inventories"].contains(hold))state_["inventories"][hold]={{"owner",seller},{"system",src["system"]},{"capacity",std::max(1000.0,mass)},{"active",true},{"reservedOutput",0.0},{"reservedPickup",json::object()},{"stock",json::object()}};
        if(phase=="Pickup"){
            refund_unclaimed_guild_project(state_,t.at("id"));
            src["reservedPickup"][item]=std::max(0.0,src["reservedPickup"].value(item,0.0)-n);
            if(!src["active"].get<bool>()||!take(source,item,n)){dst["reservedOutput"]=std::max(0.0,dst["reservedOutput"].get<double>()-mass);state_["wallets"][buyer]=state_["wallets"][buyer].get<std::int64_t>()+price;t["status"]="Cancelled";t["finishedAt"]=now;continue;}
            deposit(hold,item,n);t["status"]="Transit";t["arrived"]=false;t["due"]=now+freight_seconds(t);continue;
        }
        if(!dst["active"].get<bool>()){
            if(src["active"].get<bool>()&&used(source)+mass<=src["capacity"].get<double>()+epsilon&&take(hold,item,n)){
                deposit(source,item,n);dst["reservedOutput"]=std::max(0.0,dst["reservedOutput"].get<double>()-mass);state_["wallets"][buyer]=state_["wallets"][buyer].get<std::int64_t>()+price;t["status"]="Returned";t["finishedAt"]=now;
            }else {t["status"]="Stranded";t["due"]=now+60;}continue;
        }
        if(quantity(hold,item)+epsilon<n){t["status"]="Stranded";t["due"]=now+60;continue;}
        dst["reservedOutput"]=std::max(0.0,dst["reservedOutput"].get<double>()-mass);require(take(hold,item,n),"Freight cargo missing at unloading");deposit(destination,item,n);
        state_["wallets"][seller]=state_["wallets"][seller].get<std::int64_t>()+price;t["status"]="Delivered";t["finishedAt"]=now;state_["deliveredFreight"]=state_["deliveredFreight"].get<std::size_t>()+1;
        state_["events"].push_back({{"type","FreightUnloaded"},{"journey",t["id"]},{"destination",destination},{"item",item},{"quantity",n},{"at",now}});
    }
    if(now+epsilon<state_["nextDispatch"].get<double>())return;
    state_["nextDispatch"]=now+60;
    std::vector<std::string> sources;for(const auto& [key,inv]:state_["inventories"].items())if(inv["active"].get<bool>()&&!inv["stock"].empty()&&(key.ends_with("/Ore")||key.ends_with("/Output")))sources.push_back(key);
    // Lunar ore has a fixed destination for each local leg. Only the planetary warehouse
    // participates as an ordinary upstream supplier for industry.
    struct LocalLeg {std::string destination,from,to;double seconds;};
    std::map<std::string,LocalLeg> lunar;
    for(const auto& mine:catalog_.mines){
        if(mine.surface.empty())continue;
        const auto surface=mine.system+"/"+mine.surface;
        const auto station=mine.system+"/"+mine.region;
        const auto planet=mine.system+"/"+mine.planet_warehouse;
        lunar.try_emplace(surface+"/Ore",LocalLeg{station+"/Ore",surface,station,120.0});
        lunar.try_emplace(station+"/Ore",LocalLeg{planet+"/Ore",station,planet,180.0});
    }
    if(sources.empty())return;
    const auto cursor=state_["dispatchCursor"].get<std::size_t>(),budget=std::min<std::size_t>(32,sources.size());
    std::map<std::pair<std::string,std::string>,std::vector<std::string>> routes;
    const auto routeFor = [&](const std::string& from, const std::string& to) -> const std::vector<std::string>& {
        auto [entry, inserted] = routes.try_emplace({from, to});
        if (inserted) entry->second = catalog_.route(from, to);
        return entry->second;
    };
    struct FreightDemand { std::string destination; const std::string* system; double desired; };
    std::map<std::string,std::vector<FreightDemand>> demandByItem;
    std::map<std::pair<std::string,std::string>,double> inbound;
    for(const auto& trip:state_.at("journeys")){
        const auto& status=trip.at("status");
        if(status=="Pickup"||status=="Transit"||status=="Stranded")
            inbound[{trip.at("destination"),trip.at("item")}]+=trip.at("quantity").get<double>();
    }
    for(const auto& [key,facility]:catalog_.facilities){
        (void)key;
        if(facility.kind=="Storage")continue;
        const auto destination=warehouse(facility,false);
        if(!state_["inventories"][destination]["active"].get<bool>())continue;
        std::map<std::string,double> desired;
        for(const auto& recipeId:facility.recipes){
            const auto& recipe=catalog_.recipes.at(recipeId);
            if(!contains(facility.activities,recipe.activity))continue;
            for(const auto& input:recipe.inputs)
                desired[input.item]=std::max(desired[input.item],input.quantity*20);
            for(const auto& item:recipe.minerals){
                const auto& good=catalog_.goods.at(item);
                if(good.tonnes>0)desired[item]=std::max(desired[item],recipe.input_tonnes*5/good.tonnes);
            }
        }
        for(const auto& [item,amount]:desired)
            if(amount>0)demandByItem[item].push_back({destination,&facility.system,amount});
    }
    for(const auto& [destination,depot]:state_.at("inventories").items()){
        if(!fleet_freight_depot(destination)||!depot.at("active").get<bool>()||!depot.contains("desired"))continue;
        const auto& system=depot.at("system").get_ref<const std::string&>();
        for(const auto& [item,count]:depot.at("desired").items()){
            const double desired=count.get<double>();
            if(desired>0&&catalog_.goods.contains(item))demandByItem[item].push_back({destination,&system,desired});
        }
    }
    for(std::size_t scan=0;scan<budget;++scan){const auto source=sources[(cursor+scan)%sources.size()];const auto& src=state_["inventories"][source];bool done=false;
        const auto& sourceSystem = src["system"].get_ref<const std::string&>();
        for(const auto& [item,value]:src["stock"].items()){
            (void)value;const auto& good=catalog_.goods.at(item);if(good.tonnes<=0||available(source,item)<=epsilon||item.ends_with(" assembled hull"))continue;
            if(const auto leg=lunar.find(source);leg!=lunar.end()){
                const auto& [destination,from,to,seconds]=leg->second;
                auto& dst=state_["inventories"].at(destination);
                if(!dst.at("active").get<bool>())continue;
                const double room=std::max(0.0,dst.at("capacity").get<double>()-used(destination)
                    -dst.at("reservedOutput").get<double>());
                double n=std::min({available(source,item),room/good.tonnes,48.0/good.tonnes});
                if(good.whole)n=std::floor(n);
                if(n<=epsilon)continue;
                const std::string buyer=dst.at("owner"),seller=src.at("owner");
                state_["inventories"][source]["reservedPickup"][item]=src["reservedPickup"].value(item,0.0)+n;
                dst["reservedOutput"]=dst.at("reservedOutput").get<double>()+n*good.tonnes;
                state_["journeys"].push_back({{"id",id("Freight/")},{"source",source},{"destination",destination},
                    {"buyer",buyer},{"seller",seller},{"item",item},{"quantity",n},{"credits",0},{"status","Pickup"},
                    {"route",{from,to}},{"due",now+n*good.tonnes},{"travelSeconds",seconds}});
                done=true;
                break;
            }
            std::vector<std::pair<std::size_t,std::pair<std::string,double>>> targets;
            if(const auto demands=demandByItem.find(item);demands!=demandByItem.end())
                for(const auto& demand:demands->second){
                    if(demand.destination==source)continue;
                    const auto& path=routeFor(sourceSystem,*demand.system);
                    if(!path.empty())targets.push_back({path.size(),{demand.destination,demand.desired}});
                }
            if(source.ends_with("/Output")){const auto market=src["system"].get<std::string>()+"/NPC Market/Stock";if(state_["inventories"].contains(market))targets.push_back({1,{market,std::max(1.0,std::min(good.preview_quantity,40.0))}});}
            std::sort(targets.begin(),targets.end(),[](const auto& a,const auto& b){
                const bool aFleet=fleet_freight_depot(a.second.first);
                const bool bFleet=fleet_freight_depot(b.second.first);
                return aFleet!=bFleet?aFleet:a<b;
            });
            for(const auto& [hops,target]:targets){const auto& [destination,desired]=target;auto& dst=state_["inventories"][destination];const double room=(dst["capacity"].get<double>()-used(destination)-dst["reservedOutput"].get<double>())/good.tonnes;
                const bool fleet=fleet_freight_depot(destination);
                const double incoming=fleet?inbound[{destination,item}]:dst["reservedOutput"].get<double>()/good.tonnes;
                const double maxMass=fleet_supply_depot(destination)&&item=="water"?240.0:48.0;
                double n=std::min({available(source,item),room,std::max(0.0,desired-quantity(destination,item)-incoming),maxMass/good.tonnes});if(good.whole)n=std::floor(n);if(n<=epsilon)continue;
                const auto& path=routeFor(sourceSystem,dst["system"].get_ref<const std::string&>());
                if(path.empty())continue; // No debit or reservation before a valid route exists.
                const auto ask=credits(double(good.credits)*factor(available(source,item),1)),bid=credits(double(good.credits)*factor(quantity(destination,item),desired));if(!fleet&&ask>bid)continue;const auto total=fleet?0:credits(n*double(ask));const std::string buyer=dst["owner"],seller=src["owner"];if(state_["wallets"][buyer].get<std::int64_t>()<total)continue;
                state_["wallets"][buyer]=state_["wallets"][buyer].get<std::int64_t>()-total;state_["inventories"][source]["reservedPickup"][item]=state_["inventories"][source]["reservedPickup"].value(item,0.0)+n;dst["reservedOutput"]=dst["reservedOutput"].get<double>()+n*good.tonnes;
                state_["journeys"].push_back({{"id",id("Freight/")},{"source",source},{"destination",destination},{"buyer",buyer},{"seller",seller},{"item",item},{"quantity",n},{"credits",total},{"status","Pickup"},{"route",path},{"due",now+(fleet?120.0:n*good.tonnes)}});inbound[{destination,item}]+=n;done=true;(void)hops;break;
            }if(done)break;
        }
    }state_["dispatchCursor"]=(cursor+budget)%sources.size();
}
void World::sample_market(double now){
    const double last=state_.value("lastConsumption",0.0),elapsed=std::max(0.0,now-last);state_["lastConsumption"]=now;
    const auto hour=static_cast<std::int64_t>(std::floor(now/3600)),prior=state_.value("incomeHour",std::int64_t{0});state_["incomeHour"]=hour;
    std::map<std::string,double> supplies;
    for(const auto& [name,store]:state_["inventories"].items())if(name.ends_with("/Output")||name.ends_with("/NPC Market/Stock"))for(const auto& [item,count]:store["stock"].items()){(void)count;supplies[store["system"].get<std::string>()+"/"+item]+=available(name,item);}
    for(const auto& market:catalog_.markets){const std::string system=market.at("Name"),hold=system+"/NPC Market/Stock",residents="Residents/"+system;const double scale=std::clamp(market.value("DemandScale",1.0),.1,10.0);
        if(!state_["wallets"].contains(residents))state_["wallets"][residents]=20000000;
        if(hour>prior)state_["wallets"][residents]=std::min(std::int64_t{100000000},state_["wallets"][residents].get<std::int64_t>()+(hour-prior)*50000);
        if(!state_["inventories"].contains(hold))continue;
        auto& inv=state_["inventories"][hold];if(!inv["active"].get<bool>())continue;
        auto& desired=inv["desired"];if(!desired.is_object())desired=json::object();
        const auto exclusive=market.value("ExclusiveSupply",json::array());
        const bool allowsIllicit=market.value("bIllicitTrade",false);
        for(const auto& [item,good]:catalog_.goods){if(good.tonnes<=0||good.credits<=0)continue;const bool legal=!good.illicit||allowsIllicit||std::find(exclusive.begin(),exclusive.end(),item)!=exclusive.end();
            if(good.consumable&&legal)desired[item]=std::max(1.0,std::floor(std::min(good.preview_quantity,40.0)*scale));
            const auto key=system+"/"+item;double supply=supplies[key];
            if(supply<=0&&!state_["history"].contains(key)&&!desired.contains(item))continue;
            auto& meta=state_["consumption"][key];if(!meta.is_object())meta={{"initial",std::max(1.0,supply)},{"remainder",0.0}};
            if(good.consumable&&legal){const double want=meta.value("remainder",0.0)+meta.at("initial").get<double>()*.01*scale*elapsed/3600;double count=std::min(available(hold,item),good.whole?std::floor(want):want);const auto cost=credits(count*double(good.credits));
                if(count>epsilon&&state_["wallets"][residents].get<std::int64_t>()>=cost&&take(hold,item,count)){state_["wallets"][residents]=state_["wallets"][residents].get<std::int64_t>()-cost;const auto owner=inv["owner"].get<std::string>();state_["wallets"][owner]=state_["wallets"][owner].get<std::int64_t>()+cost;supply-=count;}
                meta["remainder"]=good.whole?want-std::floor(want):0.0;
            }
            auto& series=state_["history"][key];if(!series.is_array())series=json::array();if(series.empty()||now-series.back().at("at").get<double>()>=300){const double demand=std::max(1.0,std::round(std::max(1.0,std::min(good.preview_quantity,double(160>>good.rarity)))*.15*scale));series.push_back({{"at",now},{"supply",supply},{"demand",demand},{"price",double(good.credits)*factor(supply,demand)}});if(series.size()>288)series.erase(series.begin(),series.end()-288);
                while(!series.empty() && series.front().at("at").get<double>()<=now-86400) series.erase(series.begin());}
        }
    }
}
json World::execute(const json& command,const Universe* space,double instant){
    const std::string action=command.at("action");
    if(action=="bootstrap_npc"){
        auto result=bootstrap(command);
        if(space)space->seed(state_);
        return result;
    }
    if(command.contains("worldId"))require(command.at("worldId")==state_.value("worldId",std::string()),"Economy world identity changed; refusing cross-world replay");
    if(action=="mining_hold"){
        require(space && command.contains("worldId"),"Universe authority required");
        const std::string id=command.at("hold");
        json hold={{"version",0},{"hold",id},{"tonnes",0.}};
        if(state_.contains("shipOreHolds") && state_.at("shipOreHolds").contains(id)){
            hold=state_.at("shipOreHolds").at(id);
            require(hold.at("actor")==command.at("actor"),"Wrong hold owner");
        }
        return {{"ok",true},{"worldId",state_.at("worldId")},{"inventory",hold}};
    }
    if(action=="freight_lookup")return freight_page(catalog_,state_,command);
    if(action=="npc_projection")return project_game(catalog_,state_);
    const auto is_repair_material=[&](const std::string& item,double quantity){
        if(item.starts_with("ship_part_"))return catalog_.goods.at(item).whole&&std::floor(quantity)==quantity;
        return item=="military spare parts"||item=="structural alloy"||item=="repair kit";
    };
    if(action=="observe_freight"&&!command.value("lost",false)){
        auto& rows=state_["journeys"];auto found=std::find_if(rows.begin(),rows.end(),[&](const json& t){return t.at("id")==command.at("journey");});require(found!=rows.end(),"Unknown freight journey");auto& t=*found;
        if(command.value("phase",std::string())==t["status"].get<std::string>()){
            t["observedUntil"]=state_["clock"].get<double>()+5;t["arrived"]=command.value("arrived",false);
            const bool repairPickup=t["status"]=="Pickup"&&t.at("destination").get<std::string>().starts_with("Fleet Repair/");
            if(t["arrived"].get<bool>()&&!repairPickup)t["due"]=std::min(t["due"].get<double>(),state_["clock"].get<double>()+1);
        }
        return {{"ok",true},{"worldId",state_["worldId"]}};
    }
    if(action=="quote_external_trade")return quote_external_trade(state_,catalog_,command);
    if(action=="external_trade_status"){
        const auto& trade=state_.at("externalTrades").at(command.at("tradeId").get<std::string>());
        require(trade.at("actor")==command.at("actor"),"Trade belongs to another player");
        auto current=trade;current["ok"]=true;return current;
    }
    if (action=="player_job_status") {
        const auto key=command.at("jobId").get<std::string>();
        const auto owner=command.at("actor").get<std::string>();
        const auto deliveries=state_.find("playerJobDeliveries");
        if (deliveries!=state_.end()&&deliveries->contains(key)) {
            auto record=deliveries->at(key);
            require(record.at("owner")==owner,"Job belongs to another player");
            record["ok"]=true;record["jobId"]=key;record["worldId"]=state_.at("worldId");
            return record;
        }
        const auto& jobs=state_.at("jobs");
        const auto job=std::find_if(jobs.begin(),jobs.end(),[&](const auto& row){return row.at("id")==key;});
        require(job!=jobs.end()&&job->value("owner",std::string())==owner&&job->contains("playerEscrowId"),"Unknown player job");
        return {{"ok",true},{"worldId",state_.at("worldId")},{"jobId",key},{"state",job->at("status")}};
    }
    const std::string receipt=command.at("id");require(!receipt.empty()&&receipt.size()<=128,"Invalid command id");
    if(state_["receipts"].contains(receipt)){
        require(state_.contains("commandRequests")&&state_["commandRequests"].contains(receipt)&&state_["commandRequests"][receipt]==command,"Request id belongs to an older or different command");
        return state_["receipts"][receipt];
    }
    if(command.contains("expectedRevision"))require(command.at("expectedRevision")==state_["revision"],"Stale economy revision");
    const auto before=state_;const auto before_catalog=catalog_;try{
        json reply={{"ok",true},{"id",receipt},{"action",action},{"worldId",state_.value("worldId",std::string())}};
        if(action=="update_site" || action=="fleet_order" || action=="handoff" || action=="accept_handoff" || action=="combat_checkpoint" || action=="return_fleet" || action=="cancel_handoff" || action=="mine_to_hold" || action=="salvage_hulk" || action=="redeem_ore"){
            require(space && command.contains("worldId"),"Universe authority required");
            if(action=="mine_to_hold"){
                const auto& ore=catalog_.goods.at(catalog_.item(command.at("mineral")));
                require(!ore.whole && ore.tonnes==1. && !ore.consumable,"Invalid bulk mineral");
            }
            reply.update(space->change(state_,command,instant));
        }else if(action=="extract_asteroid"){
            // The authority validates field, rock, catalog and UTC day before dispatch.
            // Fractional quantities avoid treating a rock's total mass as ore tonnage.
            const auto day=command.at("asteroidDay").get<std::int64_t>();
            const auto old_day=state_.value("beltDay",std::int64_t{-1});
            require(day>=0 && day>=old_day,"Stale asteroid day");
            if(day!=old_day){
                state_["beltDay"]=day;
                state_["beltRemaining"]=json::object();
            }
            const std::string field=command.at("fieldId");
            const auto key=std::to_string(command.at("rock").get<std::uint64_t>());
            auto& changed=state_["beltRemaining"][field];
            if(changed.is_null()) changed=json::object();
            const double left=changed.value(key,1.0);
            const double amount=command.at("fraction");
            require(command.at("expectedRemaining")==left,"Stale asteroid quantity");
            require(amount>0 && amount<=left && left-amount<left,"Invalid extraction");
            changed[key]=left-amount;
            reply["remaining"]=left-amount;
            reply["asteroidDay"]=day;
            require(space,"Mining needs an authoritative catalog");
            space->record_extraction(state_,command,reply);
        }else if(action=="prepare_hull_trade"||action=="queue_external_order"||action=="arm_external_order"||action=="prepare_external_trade"||action=="settle_external_trade"||action=="cancel_external_trade"||action=="external_trade_status"){
            const auto result=external_trade(state_,catalog_,command);for(const auto& [key,value]:result.items())reply[key]=value;
        }else if(action=="queue_player_job"){
            try {
                require(state_.value("npcAuthorityActive",false),"Live NPC authority is required");
                const auto actor=command.at("actor").get<std::string>();
                require(actor.starts_with("Pilot/")&&actor.size()<=128,"Trusted player principal required");
                require(command.at("playerEscrowId")==receipt,"Durable player funds and blueprint escrow required");
                const auto& facility=catalog_.facilities.at(command.at("facility").get<std::string>());
                const auto& recipe=catalog_.recipes.at(command.at("recipe").get<std::string>());
                require(facility.player_manufacturing&&contains(facility.activities,recipe.activity)&&contains(facility.player_recipes,recipe.id),"Facility does not offer this player recipe");
                require(!recipe.inputs.empty()&&(recipe.hull.empty()||recipe.hull=="None"),"This recipe requires a specialized material or hull workflow");
                const auto runs=command.at("runs");
                require(runs.is_number_integer()&&runs>0&&runs<=facility.maximum_player_runs&&runs<=1000000,"Invalid run count");
                const auto count=runs.get<int>();
                const auto duration=positive(recipe.seconds*count*facility.player_time_multiplier,"Batch duration");
                const auto input=warehouse(facility,false),output=warehouse(facility,true);
                require(state_.at("inventories").at(input).at("active").get<bool>()&&state_.at("inventories").at(output).at("active").get<bool>(),
                    "Facility is offline");
                auto materials=json::array(),products=json::array();
                const bool player_supplied=command.contains("playerMaterials");
                double cost=double(facility.installation_fee)+double(facility.per_run_fee)*count,mass=0;
                for (const auto& material:recipe.inputs) {
                    const auto& good=catalog_.goods.at(material.item);
                    const auto scaled=material.quantity*count*facility.player_material_multiplier;
                    const auto quantity=good.whole?std::ceil(scaled):scaled;
                    materials.push_back({{"item",material.item},{"quantity",quantity}});
                    if(!player_supplied)cost+=quantity*double(good.credits);
                }
                for (const auto& product:recipe.outputs) {
                    const auto quantity=product.quantity*count;
                    products.push_back({{"item",product.item},{"quantity",quantity}});
                    mass+=quantity*catalog_.goods.at(product.item).tonnes;
                }
                if(player_supplied) {
                    const auto& escrow=command.at("playerMaterials");
                    require(escrow.is_array()&&escrow.size()==materials.size(),"Player material quote changed");
                    for(std::size_t index=0;index<materials.size();++index) {
                        const auto quantity=escrow[index].at("quantity").get<double>();
                        require(catalog_.item(escrow[index].at("item"))==materials[index].at("item").get<std::string>()&&std::isfinite(quantity)&&
                            std::abs(quantity-materials[index].at("quantity").get<double>())<=epsilon,"Player material quote changed");
                    }
                }
                const auto total=credits(cost);
                require(command.at("expectedTotal").is_number_integer()&&command.at("expectedTotal")==total,"Manufacturing material quote changed");
                require(mass<=state_.at("inventories").at(output).at("capacity").get<double>(),"Output exceeds facility capacity");
                const auto key=id("PlayerJob/");
                state_["jobs"].push_back({{"id",key},{"owner",actor},{"facility",facility.id},{"recipe",recipe.id},
                    {"input",input},{"output",output},{"duration",duration},{"status","Queued"},{"due",0},
                    {"materials",materials},{"products",products},{"reservedMass",mass},{"hull","None"},
                    {"playerEscrowId",receipt},{"playerSuppliesMaterials",player_supplied},{"totalCredits",total}});
                reply["jobId"]=key;reply["state"]="Queued";reply["totalCredits"]=total;
            } catch (const std::exception& rejection) {
                reply["jobId"]=receipt;reply["state"]="Rejected";reply["reason"]=rejection.what();
            }
        }else if(action=="cancel_player_job"){
            const auto key=command.at("jobId").get<std::string>();
            const auto actor=command.at("actor").get<std::string>();
            auto& jobs=state_.at("jobs");
            const auto job=std::find_if(jobs.begin(),jobs.end(),[&](const auto& row){return row.at("id")==key;});
            require(job!=jobs.end()&&job->contains("playerEscrowId")&&job->at("owner")==actor,"Unknown player job");
            require(job->at("status")=="Queued"||job->at("status")=="Blocked","Only a job that has not started can be cancelled");
            (*job)["status"]="Cancelled";
            state_["playerJobDeliveries"][key]={{"state","Cancelled"},{"owner",actor},{"products",json::array()},
                {"playerEscrowId",job->at("playerEscrowId")},{"totalCredits",job->at("totalCredits")}};
            reply["jobId"]=key;reply["state"]="Cancelled";
        }else if(action=="register_sites"){
            register_game_sites(catalog_,state_,command);
            update_production_availability(state_.at("clock"));
        }else if(action=="publish_repair_demand"){
            const auto actor=command.at("actor").get<std::string>();
            const auto fleet=command.at("fleet").get<std::string>();
            const auto faction=command.at("faction").get<int>();
            require(state_.value("npcAuthorityActive",false)&&actor.starts_with("Pilot/")&&actor.size()<=128&&
                fleet.size()==32&&std::all_of(fleet.begin(),fleet.end(),[](unsigned char c){return std::isxdigit(c)!=0;})&&
                faction>0&&faction<=255,"Invalid repair demand identity");
            auto& stores=state_.at("inventories");
            bool changed=false;
            const auto publish=[&](const json& depots,bool supplies){
            const auto prefix=(supplies?"Fleet Supply/":"Fleet Repair/")+fleet+"/"+std::to_string(faction)+"/";
            require(depots.is_object()&&depots.size()<=128,"Invalid fleet depot list");
            for(auto& [key,store]:stores.items()){
                if(!key.starts_with(prefix)||depots.contains(key.substr(prefix.size())))continue;
                if(store.value("repairDemandOwner",std::string())==actor&&!store.value("desired",json::object()).empty()){
                    store["desired"]=json::object();changed=true;
                }
            }
            for(const auto& [system,materials]:depots.items()){
                require(!system.empty()&&system.find('/')==std::string::npos&&
                    (catalog_.links.contains(system) ||
                        std::any_of(stores.begin(),stores.end(),[&](const auto& inv){return inv.at("system")==system;})),
                    "Unknown repair depot system");
                require(materials.is_object()&&materials.size()<=64,"Invalid repair material list");
                json desired=json::object();
                for(const auto& [name,amount]:materials.items()){
                    const auto item=catalog_.item(name);
                    const double quantity=positive(amount,"Repair stock target");
                    require((supplies?fleet_supply_item(item):is_repair_material(item,quantity))&&quantity<=1000000,"Invalid fleet stock target");
                    desired[item]=quantity;
                }
                const auto depot=prefix+system;
                if(!stores.contains(depot))inventory(depot,(supplies?"NPC/FleetSupply/":"NPC/FleetRepair/")+fleet,system,1000000);
                auto& store=stores.at(depot);
                const auto owner=store.value("repairDemandOwner",actor);
                require(owner==actor,"Repair depot belongs to another pilot");
                changed|=store.value("desired",json::object())!=desired;
                store["repairDemandOwner"]=actor;
                store["desired"]=std::move(desired);
                auto& wallets=state_.at("wallets");
                const auto account=store.at("owner").get<std::string>();
                if(!wallets.contains(account))wallets[account]=0;
            }
            };
            publish(command.at("depots"),false);
            if(command.contains("supplies"))publish(command.at("supplies"),true);
            if(changed)state_["nextDispatch"]=std::min(state_.at("nextDispatch").get<double>(),state_.at("clock").get<double>()+1);
            reply["state"]="Accepted";
        }else if(action=="debit_fleet_repair"||action=="cancel_fleet_repair_debit"){
            const bool cancel=action=="cancel_fleet_repair_debit";
            const auto actor=command.at("actor").get<std::string>();
            const auto repair=command.at("repair").get<std::string>();
            const auto depot=command.at("depot").get<std::string>();
            const auto debitId="fleet-repair-debit/"+repair;
            const auto cancelId="fleet-repair-cancel/"+repair;
            require(state_.value("npcAuthorityActive",false)&&actor.starts_with("Pilot/")&&actor.size()<=128&&
                repair.size()==32&&std::all_of(repair.begin(),repair.end(),[](unsigned char c){return std::isxdigit(c)!=0;})&&
                depot.starts_with("Fleet Repair/")&&receipt==(cancel?cancelId:debitId),"Invalid fleet repair debit identity");
            const auto verifyBound=[&](const std::string& id){
                const auto& prior=state_.at("commandRequests").at(id);
                require(prior.at("actor")==actor&&prior.at("depot")==depot,"Repair debit belongs to another pilot or depot");
            };
            if(cancel&&state_.at("receipts").contains(debitId)){
                verifyBound(debitId);
                reply["state"]=state_.at("receipts").at(debitId).at("state");
            }else if(!cancel&&state_.at("receipts").contains(cancelId)){
                verifyBound(cancelId);
                reply["state"]="Cancelled";
            }else if(cancel){
                reply["state"]="Cancelled";
            }else{
                const auto& materials=command.at("materials");
                require(materials.is_object()&&!materials.empty()&&materials.size()<=64,"Invalid fleet repair material list");
                std::map<std::string,double> required;
                for(const auto& [name,amount]:materials.items()){
                    const auto item=catalog_.item(name);
                    const double count=positive(amount,"Repair debit quantity");
                    require(is_repair_material(item,count)&&count<=1000000&&required.emplace(item,count).second,
                        "Invalid or repeated fleet repair material");
                }
                const auto entry=state_.at("inventories").find(depot);
                if(entry==state_.at("inventories").end()||!entry->at("active").get<bool>()||
                    entry->value("repairDemandOwner",std::string())!=actor||
                    std::any_of(required.begin(),required.end(),[&](const auto& material){return available(depot,material.first)+epsilon<material.second;})){
                    reply["state"]="Blocked";
                    return reply;
                }
                for(const auto& [item,count]:required){
                    require(take(depot,item,count),"Fleet repair stock changed during debit");
                    auto& desired=(*entry)["desired"];
                    if(desired.contains(item))desired[item]=std::max(0.0,desired.at(item).get<double>()-count);
                }
                reply["state"]="Debited";
            }
            reply["repair"]=repair;
        }else if(action=="create_npc_guild"||action=="set_guild_member"||action=="fund_guild_repair_project"||
                 action=="cancel_guild_repair_project"){
            require(state_.value("npcAuthorityActive",false),"Live economy authority required");
            const auto guildId=command.at("guild").get<std::string>();
            const auto actor=command.at("actor").get<std::string>();
            require(guildId.starts_with("Guild/")&&guildId.size()>6&&guildId.size()<=80,"Invalid guild ID");
            auto& guilds=state_["guilds"];
            if(guilds.is_null())guilds=json::object();
            if(action=="create_npc_guild"){
                const auto name=command.at("name").get<std::string>();
                require(actor.starts_with("NPC/")&&actor.size()>4&&actor.size()<=128&&
                    state_.at("wallets").contains(actor),"Guild requires an existing NPC sponsor account");
                require(!guilds.contains(guildId)&&!name.empty()&&name.size()<=80,"Invalid or existing guild");
                guilds[guildId]={{"name",name},{"leader",actor},{"members",{{actor,"Leader"}}}};
                reply["state"]="Created";
            }else{
                auto& guild=guilds.at(guildId);
                auto& members=guild.at("members");
                const auto role=members.value(actor,std::string());
                if(action=="set_guild_member"){
                    require(role=="Leader","Only the guild leader can assign member roles");
                    const auto member=command.at("member").get<std::string>();
                    const auto assigned=command.at("role").get<std::string>();
                    require(member.size()<=128&&(member.starts_with("Pilot/")||member.starts_with("NPC/"))&&
                        !member.ends_with("/")&&member!=guild.at("leader").get<std::string>(),"Invalid guild member");
                    require(assigned=="Member"||assigned=="ProjectManager"||assigned=="Removed","Invalid guild role");
                    if(assigned=="Removed")members.erase(member);
                    else members[member]=assigned;
                    reply["state"]="Updated";
                }else{
                    require(role=="Leader"||role=="ProjectManager","Guild project permission required");
                    const auto shipment=command.at("journey").get<std::string>();
                    auto& projects=state_["guildRepairProjects"];
                    if(projects.is_null())projects=json::object();
                    auto& wallet=state_.at("wallets").at(guild.at("leader").get<std::string>());
                    const auto funds=wallet.get<std::int64_t>();
                    if(action=="cancel_guild_repair_project"){
                        auto& project=projects.at(shipment);
                        require(project.at("guild")==guildId&&project.at("state")=="Funded",
                            "Only an unclaimed guild project can be cancelled");
                        refund_unclaimed_guild_project(state_,shipment);
                        reply["state"]="Cancelled";
                    }else{
                        const auto& trips=state_.at("journeys");
                        const auto trip=std::find_if(trips.begin(),trips.end(),[&](const auto& row){return row.at("id")==shipment;});
                        require(trip!=trips.end()&&trip->at("status")=="Pickup"&&!trip->contains("playerHauler")&&
                            trip->at("destination").template get<std::string>().starts_with("Fleet Repair/"),
                            "An unclaimed repair booking is required");
                        require(!projects.contains(shipment)||projects.at(shipment).at("state")=="Cancelled",
                            "A guild project already funds this shipment");
                        require(funds>=repair_haul_reward,"Insufficient NPC guild funds");
                        wallet=funds-repair_haul_reward;
                        projects[shipment]={{"guild",guildId},{"state","Funded"},{"escrow",repair_haul_reward}};
                        reply["state"]="Funded";
                    }
                    reply["journey"]=shipment;
                }
            }
            reply["guild"]=guildId;
        }else if(action=="claim_repair_haul"||action=="deliver_repair_haul"){
            const auto actor=command.at("actor").get<std::string>();
            const auto shipment=command.at("journey").get<std::string>();
            auto& trips=state_.at("journeys");
            auto trip=std::find_if(trips.begin(),trips.end(),[&](const auto& row){return row.at("id")==shipment;});
            auto reject=[&](const char* why){reply["state"]="Rejected";reply["reason"]=why;};
            if(!state_.value("npcAuthorityActive",false)||!actor.starts_with("Pilot/")||actor.size()>128||
                trip==trips.end()||!trip->at("destination").get<std::string>().starts_with("Fleet Repair/")){
                reject("Unknown repair shipment.");
            }else{
                auto& row=*trip;
                const std::string source=row.at("source"),destination=row.at("destination"),item=row.at("item");
                auto& src=state_.at("inventories").at(source);
                auto& dst=state_.at("inventories").at(destination);
                const auto count=row.at("quantity").get<double>();
                const auto mass=count*catalog_.goods.at(item).tonnes;
                const auto now=state_.at("clock").get<double>();
                const auto reward=repair_haul_reward;
                json* project=nullptr;
                if(auto projects=state_.find("guildRepairProjects"); projects!=state_.end()){
                    auto entry=projects->find(shipment);
                    if(entry!=projects->end()&&entry->at("state")!="Cancelled")project=&*entry;
                }
                if(action=="claim_repair_haul"){
                    const double capacity=command.at("mass");
                    const bool alreadyHauling=std::any_of(trips.begin(),trips.end(),[&](const auto& active){
                        return active.at("status")=="Transit"&&active.value("playerHauler",std::string())==actor;
                    });
                    if(row.at("status")!="Pickup"||row.contains("playerHauler")||!src.at("active").get<bool>()||
                        !dst.at("active").get<bool>()||!std::isfinite(capacity)||capacity<=0||std::abs(capacity-mass)>epsilon||
                        src.at("reservedPickup").value(item,0.0)+epsilon<count||quantity(source,item)+epsilon<count||alreadyHauling){
                        reject("The booked pickup or reserved cargo is no longer available.");
                    }else{
                        auto hold=row.value("hold",std::string());
                        if(hold.empty()){hold="Traffic/"+shipment;row["hold"]=hold;}
                        if(!state_.at("inventories").contains(hold))
                            inventory(hold,row.at("seller"),src.at("system"),std::max(1000.0,mass));
                        src["reservedPickup"][item]=std::max(0.0,src.at("reservedPickup").value(item,0.0)-count);
                        require(take(source,item,count),"Repair pickup stock missing");
                        deposit(hold,item,count);
                        row["status"]="Transit";
                        row["playerHauler"]=actor;
                        row["playerHaulClaim"]=receipt;
                        if(project){
                            require(project->at("state")=="Funded","Guild project is unavailable");
                            (*project)["state"]="Claimed";
                            (*project)["hauler"]=actor;
                        }
                        reply["state"]="Claimed";
                        reply["reward"]=reward;
                    }
                }else{
                    const auto claim=command.at("claim").get<std::string>();
                    if(row.at("status")!="Transit"||row.value("playerHauler",std::string())!=actor||
                        row.value("playerHaulClaim",std::string())!=claim){
                        reject("This pilot does not hold the booked repair freight.");
                    }else if(!dst.at("active").get<bool>()||dst.at("reservedOutput").get<double>()+epsilon<mass||
                        quantity(row.at("hold"),item)+epsilon<count){
                        reply["state"]="Blocked";
                        reply["reason"]="The repair depot cannot receive the cargo yet.";
                        return reply;
                    }else{
                        const std::string seller=row.at("seller");
                        const auto price=row.at("credits").get<std::int64_t>();
                        const auto balance=state_.at("wallets").value(seller,std::int64_t{0});
                        require(price>=0&&balance<=std::numeric_limits<std::int64_t>::max()-price,"Repair freight settlement overflow");
                        dst["reservedOutput"]=std::max(0.0,dst.at("reservedOutput").get<double>()-mass);
                        require(take(row.at("hold"),item,count),"Repair freight missing at unloading");
                        deposit(destination,item,count);
                        state_["wallets"][seller]=balance+price;
                        row["status"]="Delivered";
                        row["finishedAt"]=now;
                        state_["deliveredFreight"]=state_["deliveredFreight"].get<std::size_t>()+1;
                        state_["events"].push_back({{"type","FreightUnloaded"},{"journey",shipment},{"destination",destination},{"item",item},{"quantity",count},{"at",now}});
                        if(project){
                            require(project->at("state")=="Claimed"&&project->at("hauler")==actor&&
                                project->at("escrow")==reward,"Guild project escrow or claimant mismatch");
                            (*project)["state"]="Completed";
                            (*project)["escrow"]=0;
                            (*project)["deliveredQuantity"]=count;
                            (*project)["payoutReceipt"]=receipt;
                            reply["guild"]=project->at("guild");
                        }
                        reply["state"]="Delivered";
                        reply["reward"]=reward;
                    }
                }
            }
        }else if(action=="observe_freight"){
            auto& rows=state_["journeys"];auto found=std::find_if(rows.begin(),rows.end(),[&](const json& t){return t.at("id")==command.at("journey");});require(found!=rows.end(),"Unknown freight journey");auto& t=*found;
            if(!t.contains("playerHauler")&&(t["status"]=="Pickup"||t["status"]=="Transit"||t["status"]=="Stranded")){
                if(command.value("lost",false)){
                    refund_unclaimed_guild_project(state_,t.at("id"));
                    const std::string source=t["source"],destination=t["destination"],item=t["item"],buyer=t["buyer"];
                    if(t["status"]=="Pickup")state_["inventories"][source]["reservedPickup"][item]=std::max(0.0,state_["inventories"][source]["reservedPickup"].value(item,0.0)-t["quantity"].get<double>());
                    const double mass=t["quantity"].get<double>()*catalog_.goods.at(item).tonnes;auto& dst=state_["inventories"][destination];dst["reservedOutput"]=std::max(0.0,dst["reservedOutput"].get<double>()-mass);
                    if(t.contains("hold"))state_["inventories"][t.at("hold").get<std::string>()]["stock"]=json::object();
                    state_["wallets"][buyer]=state_["wallets"][buyer].get<std::int64_t>()+t["credits"].get<std::int64_t>();t["status"]="Lost";t["finishedAt"]=state_.at("clock");
                }else if(command.value("phase",std::string())==t["status"].get<std::string>()){t["observedUntil"]=state_["clock"].get<double>()+5;t["arrived"]=command.value("arrived",false);if(t["arrived"].get<bool>())t["due"]=std::min(t["due"].get<double>(),state_["clock"].get<double>()+1);}
            }
        }else if(action=="create_account"){
            const std::string actor=command.at("actor");require(!actor.empty()&&actor.size()<=128&&actor.starts_with("Pilot/"),"Invalid pilot account");require(!state_["wallets"].contains(actor),"Account already exists");state_["wallets"][actor]=5000;inventory(actor+"/Cargo",actor,command.at("system"),positive(command.value("capacityTonnes",48.0),"Cargo capacity"));
        }else if(action=="buy"){
            const std::string actor=command.at("actor"),source=command.at("market"),destination=actor+"/Cargo",item=catalog_.item(command.at("item"));const double count=positive(command.at("quantity"),"Purchase quantity");require(count<=1.e6,"Purchase quantity too large");require(source.ends_with("/NPC Market/Stock")&&state_["inventories"].contains(source)&&state_["inventories"].contains(destination),"Unknown trade endpoint");auto& src=state_["inventories"][source];auto& dst=state_["inventories"][destination];require(src["active"].get<bool>()&&dst["active"].get<bool>()&&src["system"]==dst["system"],"Trade requires an operational local market");require(dst["owner"]==actor,"Inventory owner mismatch");const auto& good=catalog_.goods.at(item);require(good.tonnes>0,"Passengers require a separate berth manifest");require(!good.whole||std::floor(count)==count,"Whole-unit item requires an integer amount");const auto unit=external_unit_price(state_,catalog_,source,item);const auto total=credits(double(unit)*count);const std::int64_t denominator=10000+catalog_.gst_basis_points;const auto fees=(total/denominator)*catalog_.gst_basis_points+((total%denominator)*catalog_.gst_basis_points)/denominator;const auto base=total-fees;
            require(state_["wallets"].contains(actor)&&state_["wallets"][actor].get<std::int64_t>()>=total,"Insufficient credits");require(used(destination)+dst["reservedOutput"].get<double>()+count*good.tonnes<=dst["capacity"].get<double>()+epsilon,"Cargo hold full");require(take(source,item,count),"Market stock unavailable");deposit(destination,item,count);state_["wallets"][actor]=state_["wallets"][actor].get<std::int64_t>()-total;const std::string seller=src["owner"];state_["wallets"][seller]=state_["wallets"][seller].get<std::int64_t>()+base;state_["wallets"]["Treasury"]=state_["wallets"].value("Treasury",std::int64_t{0})+fees;reply["baseCredits"]=base;reply["feesCredits"]=fees;reply["totalCredits"]=total;
        }else if(action=="set_facility_operational"){
            const auto& facility=catalog_.facilities.at(command.at("facility").get<std::string>());const bool active=command.at("operational");state_["inventories"][warehouse(facility,false)]["active"]=active;state_["inventories"][warehouse(facility,true)]["active"]=active;
            update_production_availability(state_.at("clock"));
        }else throw std::runtime_error("Unsupported economy command");
        state_["revision"]=state_["revision"].get<std::uint64_t>()+1;reply["revision"]=state_["revision"];state_["receipts"][receipt]=reply;state_["commandRequests"][receipt]=command;validate();return reply;
    }catch(...){state_=before;catalog_=before_catalog;throw;}
}
json World::status() const {
    std::size_t active=0;for(const auto& job:state_["jobs"])if(job["status"]=="Running")++active;
    return {{"npcAuthorityActive",state_.value("npcAuthorityActive",false)},{"worldId",state_.value("worldId",std::string())},{"protocol",1},{"server","FractalEconomy"},{"online",true},{"revision",state_["revision"]},{"economySeconds",state_["clock"]},{"inventories",state_["inventories"].size()},{"activeJobs",active},{"completedJobs",state_["completedBatches"]},{"deliveredFreight",state_["deliveredFreight"]},{"mines",catalog_.mines.size()},{"facilities",catalog_.facilities.size()},{"recipes",catalog_.recipes.size()},{"goods",catalog_.goods.size()}};
}
void World::validate() const {
    require(state_.at("schema")==1,"Unsupported economy snapshot schema");require(std::isfinite(state_.at("clock").get<double>())&&state_.at("clock").get<double>()>=0,"Invalid economy clock");
    if(state_.value("npcAuthorityActive",false))require(!state_.value("worldId",std::string()).empty(),"Live economy needs a persistent world identity");
    if(state_.contains("shipOreHolds")){
        const auto& holds=state_.at("shipOreHolds");
        require(holds.is_object(),"Invalid ore inventory table");
        for(const auto& [id,hold]:holds.items()){
            const auto last=hold.at("lastReceipt").get<std::string>();
            const auto& receipt=state_.at("receipts").at(last);
            const auto& request=state_.at("commandRequests").at(last);
            const double tonnes=hold.at("tonnes");
            require(hold.at("hold")==id && request.at("hold")==id && request.at("actor")==hold.at("actor") &&
                    receipt.at("worldId")==state_.at("worldId") && receipt.at("action")=="mine_to_hold" &&
                    receipt.at("inventory")==hold && hold.at("mineral")==request.at("mineral") &&
                    std::isfinite(tonnes) && tonnes>0. && tonnes<=request.at("capacityTonnes").get<double>()+epsilon,
                    "Ore balance does not match committed receipt");
        }
    }
    for(const char* deadline:{"nextPulse","nextMarket","nextDispatch"}){
        const double value=state_.at(deadline);require(std::isfinite(value)&&value>=state_.at("clock").get<double>()-epsilon,"Invalid scheduler deadline");
    }
    require(state_.at("jobs").is_array()&&state_.at("journeys").is_array()&&state_.at("receipts").is_object(),"Incomplete economy collections");
    for(const auto& [mine,record]:state_.at("mines").items()){
        (void)mine;const double remaining=record.at("remaining");require(std::isfinite(remaining)&&remaining>=0,"Invalid finite ore reserve");
        require(state_.at("inventories").contains(record.at("inventory").get<std::string>()),"Missing ore warehouse");
    }
    for(const auto& [owner,balance]:state_.at("wallets").items()){(void)owner;require(balance.is_number_integer()&&balance.get<std::int64_t>()>=0,"Negative or invalid wallet");}
    for(const auto& [hold,inventory]:state_.at("inventories").items()){
        const double capacity=inventory.at("capacity"),reserved=inventory.at("reservedOutput");require(std::isfinite(capacity)&&capacity>0&&std::isfinite(reserved)&&reserved>=-epsilon,"Invalid storage capacity/reservation");require(used(hold)+reserved<=capacity+epsilon,"Inventory/output reservations exceed capacity");
        for(const auto& [item,count]:inventory.at("reservedPickup").items()){
            require(catalog_.goods.contains(item)&&count.is_number()&&std::isfinite(count.get<double>())&&count.get<double>()>=-epsilon,"Invalid pickup reservation");
            require(count.get<double>()<=inventory.at("stock").value(item,0.0)+epsilon,"Pickup reservation exceeds inventory stock");
        }
        for(const auto& [item,count]:inventory.at("stock").items()){require(catalog_.goods.contains(item),"Unknown item in checkpoint");require(std::isfinite(count.get<double>())&&count.get<double>()>=-epsilon,"Invalid stock quantity");require(inventory.at("reservedPickup").value(item,0.0)<=count.get<double>()+epsilon,"Pickup reservation exceeds source stock");}
    }
}
void World::restore(json snapshot){auto old=state_;auto old_catalog=catalog_;state_=std::move(snapshot);try{restore_game_facilities(catalog_,state_);add_catalog_mines();add_catalog_facilities();validate();}catch(...){state_=std::move(old);catalog_=std::move(old_catalog);throw;}}
void World::export_reports(const std::filesystem::path& path){
    if(!reporting_ || !state_.contains("npcReportQueue")) return;
    // Only publish committed rows. A restart replays the last batch. The
    // archive checks its per-world sequence before counting any row.
    auto dir=path.parent_path()/"npc-reports";
    std::filesystem::create_directories(dir);
    auto file=dir/(std::to_string(state_.at("npcReportSequence").get<std::uint64_t>())+".json");
    auto tmp=file;
    tmp+=".tmp";
    std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
    out << json{{"world",state_.at("worldId")},{"rows",state_.at("npcReportQueue")}};
    out.close();
    require(bool(out),"Cannot write NPC reports");
    std::filesystem::rename(tmp,file);
    state_.erase("npcReportQueue");
}
void World::checkpoint(const std::filesystem::path& path) {
    validate();if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
    if(state_.value("npcAuthorityActive",false)){
        // Once live exchanges are possible, restoring an older generation can
        // resurrect spent stock while a player retains an applied receipt.
        // Leave a persistent fence before publishing the first live checkpoint.
        auto live=path;live+=".live";
        if(!std::filesystem::exists(live)){std::ofstream marker(live,std::ios::binary);require(bool(marker),"Cannot persist live authority recovery fence");marker<<state_.at("worldId").get<std::string>();marker.flush();require(bool(marker),"Cannot flush live authority recovery fence");}
        {std::ifstream marker(live,std::ios::binary);std::string identity;std::getline(marker,identity);require(identity==state_.at("worldId").get<std::string>(),"Live recovery fence belongs to another or incomplete world");}
#ifdef _WIN32
        HANDLE fence=CreateFileW(live.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);require(fence!=INVALID_HANDLE_VALUE,"Cannot open live recovery fence");const bool durable=FlushFileBuffers(fence)!=FALSE;CloseHandle(fence);require(durable,"Cannot flush live recovery fence");
#endif
    }
    const auto payload=state_.dump(); // Serialize once. A second JSON tree costs gigabytes on a live world.
    if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
    auto temporary=path;temporary+=".tmp";auto backup=path;backup+=".bak";
    {std::ofstream out(temporary,std::ios::binary|std::ios::trunc);require(bool(out),"Cannot create economy checkpoint");out<<"{\"checksum\":\""<<digest(payload)<<"\",\"payload\":"<<payload<<",\"schema\":1}";out.flush();require(bool(out),"Cannot write economy checkpoint");}
#ifdef _WIN32
    HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);require(file!=INVALID_HANDLE_VALUE,"Cannot flush checkpoint");const bool flushed=FlushFileBuffers(file)!=FALSE;CloseHandle(file);require(flushed,"Checkpoint flush failed");
    if(std::filesystem::exists(path))require(ReplaceFileW(path.c_str(),temporary.c_str(),backup.c_str(),REPLACEFILE_IGNORE_MERGE_ERRORS,nullptr,nullptr)!=FALSE,"Atomic checkpoint replacement failed");
    else require(MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE,"Atomic checkpoint creation failed");
#else
    if(std::filesystem::exists(path))std::filesystem::copy_file(path,backup,std::filesystem::copy_options::overwrite_existing);
    std::filesystem::rename(temporary,path);
#endif
    // A reporting failure must never roll back a committed wallet exchange.
    try { export_reports(path); }
    catch(const std::exception& e){std::cerr<<"NPC report retained for retry: "<<e.what()<<std::endl;}
}
bool World::load_checkpoint(const std::filesystem::path& path, bool allow_backup){
    auto backup=path;backup+=".bak";auto live=path;live+=".live";
    if(!std::filesystem::exists(path)&&!std::filesystem::exists(backup)){require(!std::filesystem::exists(live),"Live checkpoints are missing; refusing to reset persistent stock");return false;}
    for(const auto& candidate:{path,backup})try{if(candidate==backup&&(!allow_backup||std::filesystem::exists(live)))throw std::runtime_error("Live NPC checkpoint needs receipt-aware recovery; refusing older stock");auto envelope=read_json(candidate);auto& payload=envelope.at("payload");require(candidate!=backup||!payload.value("npcAuthorityActive",false),"Live authority cannot roll back settled receipts");require(envelope.at("schema")==1&&envelope.at("checksum")==digest(payload.dump()),"Checkpoint checksum/schema mismatch");compact_holds(payload);repair_local_transit(payload,catalog_);restore(std::move(payload));return true;}catch(const std::exception&){}
    throw std::runtime_error("No valid economy checkpoint; refusing to reset persistent stock");
}
}
