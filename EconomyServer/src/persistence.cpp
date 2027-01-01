#include "ssw/universe.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <numbers>
#include <set>

namespace ssw {
namespace {
using V=std::array<double,3>;
using S=std::string;
void check(bool ok,const S& msg){if(!ok)throw std::runtime_error(msg);}
V vector3(const json& p){
    check(p.is_array() && p.size()==3,"Expected three metres coordinates");
    V v=p.get<V>();
    for(double x:v)check(std::isfinite(x)&&std::abs(x)<1.e9,"Bad coordinate");
    return v;
}
V offset(const json& g,const json& u){
    const auto& a=u.at("UnitLoc");
    const auto& p=a.at("X")==1000000000?g.at("Location"):a;
    return vector3(json::array({p.at("X"),p.at("Y"),p.at("Z")}));
}
S group_id(const S& navy,const json& g){
    // Existing checkpoints and site IDs use the original ordinal and row label.
    const S label=g.value("PersistentRow",g.at("Row").get<S>());
    const S ordinal=g.contains("PersistentRow")?label.substr(0,label.find_first_not_of("0123456789")):g.at("Id").dump();
    check(!ordinal.empty(),"Missing persistent ordinal");
    return navy+"/"+g.at("Type").get<S>()+"/"+ordinal+"/"+digest(label);
}
V surface(V p,double radius){
    double len=std::hypot(p[0],p[1],p[2]);
    check(len>0 && radius>0,"Invalid ground anchor");
    for(auto& x:p)x=x/len*radius;
    return p;
}
}
void Universe::register_sites(const std::filesystem::path& root,const json& catalog,const Catalog& economy){
    auto& agents=directory_["Agents"]=json::array();
    if(std::filesystem::exists(root/"Agents/agents.json")){
        const auto catalogAgents=read_json(root/"Agents/agents.json");
        for(const auto& a:catalogAgents)
            agents.push_back({a.at("DisplayName"),a.at("Division"),a.at("Empire"),a.at("System"),
                a.at("Region"),a.at("Station"),a.at("Level"),a.at("MissionIds").size(),a.at("Name")});
    }
    std::map<S,V> anchors;
    std::map<S,double> radii;
    std::map<S,S> terrain;
    auto put=[&](const S& id,const S& name,const S& type,const S& region,V point,bool ground,const S& owner){
        check(!sites_.contains(id) && regions_.contains(region),"Duplicate or unplaced site "+id+" "+region);
        auto& obj=sites_[id];
        obj={{"id",id},{"name",name},{"kind",type},{"region",region},{"system",regions_.at(region)},{"owner",owner}};
        obj[ground?"bodyFixedM":"offsetM"]=point;
    };
    for(auto& [system,data]:systems_)for(auto& b:data["bodies"])radii[b.at("name")]=b.at("radiusM");
    auto visit=[&](auto&& self,const json& b,const S& owner)->void{
        const S body=b.at("name");
        if(b.contains("locations"))for(const auto& l:b.at("locations")){
            const auto& p=l.at("position");
            const S name=l.at("name");
            V fixed=surface({p.at("y"),-p.at("x").get<double>(),p.at("z")},radii.at(body));
            anchors[name]=fixed;
            put("ground/"+body+"/"+name,name,l.at("type"),body,fixed,true,owner);
        }
        for(auto k:{"planet","moon"})if(b.contains(k))for(const auto& c:b.at(k))self(self,c,owner);
    };
    for(const auto& sys:catalog.at("systems"))for(const auto& b:sys.at("stellar"))visit(visit,b,sys.value("empire",""));
    const auto terrains=read_json(root/"Galaxy/terrain_regions.json");
    for(const auto& row:terrains.at("regions")){
        const S name=row.at("name"),body=row.at("parent");
        terrain[name]=body;
        if(!anchors.contains(name))anchors[name]={0,0,radii.at(body)};
        if(name.ends_with(" Mining Site"))put("outpost/"+body,name,"MiningOutpost",body,anchors.at(name),true,"");
    }
    for(const auto& gate:gates_){
        const S a=gate.at("region"),b=gate.at("destination");
        const S id="gate/"+a+"/"+b;
        put(id,a+" to "+b,"Farcaster",a,vector3(gate.at("mapM")),false,gate.at("iff").dump());
        sites_[id]["peerId"]="gate/"+b+"/"+a;
    }
    for(const auto& [id,f]:economy.facilities){
        put("facility/"+id,f.name,f.kind,f.region,{},false,"");
        auto& site=sites_["facility/"+id];
        site["warehouseIds"]={f.system+"/"+f.name+"/Input",f.system+"/"+f.name+"/Output"};
        site["anchorSource"]="regionCenter";
    }
    for(const auto& mine:economy.mines){
        for(const auto& place:{mine.region,mine.surface,mine.planet_warehouse}){
            if(place.empty())continue;
            const auto id="warehouse/"+mine.system+"/"+place+"/Ore";
            if(sites_.contains(id))continue;
            bool ground=terrain.contains(place);
            S region=ground?terrain.at(place):place;
            for(S suffix:{" Mining Transfer Station"," Orbital Warehouse"})
                if(region.ends_with(suffix))region.resize(region.size()-suffix.size());
            put(id,place+" ore warehouse","Warehouse",region,
                ground?anchors.at(place):V{},ground,"");
        }
    }
    for(const auto& file:std::filesystem::directory_iterator(root/"Campaigns/OOB")){
        if(file.path().extension()!=".json")continue;
        const auto groups=read_json(file.path());
        for(const auto& g:groups)if(g.contains("Unit")){
            std::map<S,int> ordinal;
            for(const auto& unit:g.at("Unit")){
                const S kind=unit.at("UnitClass"),name=unit.at("UnitName");
                static const std::set<S> fixed={"Station","Starbase","DEFSAT","Factory","Building","SAM","Outpost"};
                if(!fixed.contains(kind))continue;
                const S id="oob/"+group_id(file.path().stem().string(),g)+"/"+kind+"/"+std::to_string(++ordinal[kind]);
                S r=unit.at("UnitRegion");if(r.empty())r=g.at("Region");
                const auto p=offset(g,unit);
                const S owner=g.at("EmpireId");
                if(!terrain.contains(r))put(id,name,kind,r,p,false,owner);
                else{
                    const S parent=terrain.at(r);
                    auto anchor=anchors.at(r);
                    if(kind=="Starbase" && sites_.contains("ground/"+parent+"/"+r)){
                        auto& existing=sites_["ground/"+parent+"/"+r];
                        existing["oobId"]=id;
                        existing["owner"]=owner;
                        continue;
                    }
                    for(int i=0;i<3;++i)anchor[i]+=p[i];
                    put(id,name,kind,parent,surface(anchor,radii.at(parent)),true,owner);
                    sites_[id]["terrainRegion"]=r;
                    sites_[id]["terrainOffsetM"]=p;
                    sites_[id]["anchorSource"]="terrain";
                }
            }
        }
    }
    for(auto& [system,data]:systems_){
        data["sites"]=json::array();
        for(const auto& site:sites_)if(site["system"]==system)data["sites"].push_back(site);
    }
    site_version_=digest(sites_.dump());
}

void Universe::locate(json& system,double time)const{
    std::map<S,const json*> bodies,regions;
    for(const auto& b:system.at("bodies")){
        bodies[b.at("name")]=&b;
        for(const auto& r:b.at("regions"))regions[r.at("name")]=&r;
    }
    for(auto& site:system["sites"]){
        const S region=site.at("region");
        const auto& r=*regions.at(region);
        V v,base;
        if(site.contains("bodyFixedM")){
            const auto& b=*bodies.at(r.at("parent"));
            base=b.at("systemPositionM").get<V>();
            const double spin=b.at("rotationSeconds"),tilt=b.at("tiltRad");
            const double t=spin==0?0:std::remainder(time,spin)*2*std::numbers::pi/spin;
            auto [x,y,z]=site.at("bodyFixedM").get<V>();
            double q=x*std::sin(t)+y*std::cos(t);
            v={x*std::cos(t)-y*std::sin(t),q*std::cos(tilt)-z*std::sin(tilt),q*std::sin(tilt)+z*std::cos(tilt)};
        }else{
            base=r.at("systemPositionM").get<V>();v=site.at("offsetM").get<V>();
        }
        for(int i=0;i<3;++i)v[i]+=base[i];
        site["systemPositionM"]=v;
    }
}
namespace {
// All day boundaries are derived from the authoritative clock for this timeline.
json pressure(const json& state,const S& id,std::int64_t today){
    json current={{"day",today},{"used",0.},{"stress",0}};
    if(!state.contains("beltPressure") || !state.at("beltPressure").contains(id))return current;
    const auto& last=state.at("beltPressure").at(id);
    const auto days=today-last.at("day").get<std::int64_t>();
    check(days>=0,"Mining clock regressed");
    if(!days)return last;
    // Last mining day has already been charged. Only complete idle days count.
    current["stress"]=std::max<std::int64_t>(0,last.at("stress").get<int>()-(days-1));
    return current;
}
S grade(const json& field,std::size_t index,int stress){
    const auto hash=digest(field.at("seed").dump()+"/"+std::to_string(index));
    const int draw=static_cast<int>(std::stoull(hash,nullptr,16)%100);
    const int baseline=draw<10?2:draw<40?1:0;
    const int effective=baseline-(stress>=7?2:stress>=4?1:0);
    return effective>=2?"rare":effective==1?"uncommon":"common";
}
}
void Universe::record_extraction(json& state,const json& cmd,json& reply)const{
    const S id=cmd.at("fieldId");
    const auto index=cmd.at("rock").get<std::size_t>();
    const auto& field=fields_.at(id);
    const auto& rock=field.at("rocks").at(index);
    const auto& products=field.at("products");
    const double fraction=cmd.at("fraction");
    auto row=pressure(state,id,cmd.at("asteroidDay"));
    const double used=row.at("used");
    const double threshold=std::max(1.,belt_size(id)*.1);
    row["used"]=used+fraction;
    reply["grade"]=grade(field,index,row.at("stress"));
    if(used<threshold && used+fraction>=threshold)row["stress"]=std::min(7,row.at("stress").get<int>()+1);
    state["beltPressure"][id]=row;
    reply["radiusScale"]=std::cbrt(reply.at("remaining").get<double>());
    if(!products.empty() && !cmd.value("actor","").empty()){
        reply["mineral"]=products.at(index%products.size());
        reply["rawMass"]=rock.at(3).get<double>()*fraction;
    }
}
void Universe::project(json& frame,const json& state)const{
    auto& status=frame["beltStatus"]=json::object();
    const auto day=frame.at("asteroidDay").get<std::int64_t>();
    for(const auto& body:frame.at("system").at("bodies"))for(const auto& region:body.at("regions")){
        if(!region.contains("asteroidField"))continue;
        const S id=region.at("asteroidField").at("id");
        auto& info=status[id]=pressure(state,id,day);
        const auto& field=fields_.at(id);
        auto& scales=info["radiusScale"]=json::object();
        if(state.contains("beltDay") && state.at("beltDay")==day && state.at("beltRemaining").contains(id))
            for(const auto& [index,left]:state.at("beltRemaining").at(id).items())
                scales[index]=std::cbrt(left.get<double>());
        auto& grades=info["grades"]=json::array();
        for(std::size_t i=0;i<belt_size(id);++i)grades.push_back(grade(field,i,info.at("stress")));
    }
    if(state.contains("siteChanges"))for(auto& site:frame.at("system").at("sites")){
        const auto& changes=state.at("siteChanges");
        const S id=site.at("id");
        if(changes.contains(id))site.update(changes.at(id));
    }
}
namespace {
bool warship(const S& type){
    return type=="Carrier"||type=="Cruiser"||type=="Destroyer"||type=="Frigate";
}
double separation(const V& a,const V& b){
    return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
}
// Absolute route timestamps avoid accumulated integration error and offline ticks.
void evaluate(json& row,double now){
    if(row.at("owner")!="universe" || row.at("order")!="transit")return;
    const auto start=row.at("startM").get<V>(),end=row.at("endM").get<V>();
    const double t=row.at("depart"),dt=row.at("arrive").get<double>()-t;
    const double fraction=std::clamp((now-t)/dt,0.,1.);
    V pos{},velocity{};
    // Smooth acceleration and braking at both ends.
    const double s=fraction*fraction*fraction*(10.+fraction*(-15.+fraction*6.));
    for(int i=0;i<3;++i){
        pos[i]=std::lerp(start[i],end[i],s);
        velocity[i]=(end[i]-start[i])*30.*fraction*fraction*(1.-fraction)*(1.-fraction)/dt;
    }
    row["positionM"]=pos;row["velocityMps"]=velocity;
    if(fraction==1.)row["order"]="hold";
}
}
void Universe::register_fleets(const std::filesystem::path& root){
    std::set<S> ids;
    for(const auto& file:std::filesystem::directory_iterator(root/"Campaigns/OOB")){
        if(file.path().extension()!=".json")continue;
        const auto groups=read_json(file.path());
        const S navy=file.path().stem().string();
        for(const auto& g:groups)if(g.contains("Unit")){
            const auto group=group_id(navy,g);
            S region=g.at("Region");
            // Legacy system-only deployment. Use the gateway region, not an arbitrary body.
            if(region=="Trocanther")region="Path";
            if(region.empty() && g.at("ParentType")=="FLEET"){
                for(const auto& peer:groups)
                    if(peer.at("Type")=="CARRIER_GROUP" && peer.at("ParentId")==g.at("ParentId")
                       && regions_.contains(peer.at("Region")))region=peer.at("Region");
            }
            for(const auto& u:g.at("Unit")){
                const S name=u.at("UnitName"),design=u.at("UnitDesign"),reg=u.at("UnitRegnum");
                if(design.starts_with("Hulk-")){
                    const S key="wreck/"+navy+"/"+reg;
                    check(regions_.contains(region) && !wrecks_.contains(key),"Invalid wreck "+key);
                    wrecks_[key]={{"id",key},{"region",region},{"system",regions_.at(region)},{"positionM",offset(g,u)},
                                  {"design",design},{"name",name},{"registry",reg},{"status","hulk"},{"source","oob"}};
                    continue;
                }
                if(!warship(u.at("UnitClass")) || name.empty() || name=="Unknown")continue;
                check(regions_.contains(region),"Missing fleet home for "+name);
                const S id=navy+"/"+reg+((navy=="Pirates" || navy=="Zolons" || reg.empty())?"/"+name:"");
                check(ids.insert(id).second,"Duplicate hull "+id);
                auto& f=formations_[group];
                const V location=offset(g,u);
                if(f.is_null()){
                    f={{"id",group},{"name",g.at("Name")},{"empire",g.at("EmpireId")},{"region",region},
                       {"system",regions_.at(region)},{"positionM",location},{"velocityMps",V{}},{"version",0},
                       {"fixed",design=="Mentor"||design=="Varkesh"},{"reserve",g.at("Intel")=="RESERVE"},
                       {"owner","universe"},{"order","hold"},{"hulls",json::object()}};
                }
                auto& hulls=f.at("hulls");
                const int slot=static_cast<int>(hulls.size());
                V delta=location;
                for(int i=0;i<3;++i)delta[i]-=f["positionM"][i].get<double>();
                if(slot && delta==V{})delta={-1500.*((slot+1)/2),slot%2?2000.:-2000.,0};
                hulls[id]={{"name",name},{"registry",reg},{"design",design},{"slot",slot},{"offsetM",delta},
                    {"damage",0.},{"fuel",1.},{"ammo",json::object()},{"cargo",json::object()},{"repairs",0.}};
            }
        }
    }
}
void Universe::seed(json& state)const{
    if(!state.contains("beltLayouts"))state["beltLayouts"]=json::object();
    auto& layouts=state.at("beltLayouts");
    check(layouts.is_object(),"Invalid field register");
    for(const auto& [id,stamp]:layouts.items())
        check(fields_.contains(id) && fields_.at(id).at("layoutDigest")==stamp,
              "Asteroid field requires explicit migration: "+id);
    for(const auto& [id,field]:fields_.items())layouts[id]=field.at("layoutDigest");
    if(!state.contains("losses"))state["losses"]=wrecks_;
    if(!state.contains("formations"))state["formations"]=formations_;
    else for(auto& [id,formation]:state.at("formations").items()){
        // Refresh labels only. Never seed lost hulls back into an existing campaign.
        if(formations_.contains(id))formation["name"]=formations_.at(id).at("name");
    }
}
json Universe::roster(const json& state,std::int64_t utc)const{
    json result=directory_;
    for(auto key:{"Systems","Regions","Groups","Ships","Fields","Sites","Farcasters"})result[key]=json::array();
    for(const auto& s:summary_)
        result["Systems"].push_back({s.at("name"),s.at("catalogEmpire"),s.at("bodyCount"),s.at("facilities"),s.at("mines")});
    for(const auto& [r,s]:regions_)result["Regions"].push_back({r,s});
    for(const auto& g:gates_)result["Farcasters"].push_back({g.at("region"),g.at("destination"),g.at("system"),g.at("design")});
    for(const auto& [id,s]:sites_.items()){
        auto owner=s.at("owner");
        if(state.contains("siteChanges") && state.at("siteChanges").contains(id)){
            const auto& delta=state.at("siteChanges").at(id);
            if(delta.contains("owner"))owner=delta.at("owner");
        }
        result["Sites"].push_back({s.at("name"),s.at("kind"),s.at("system"),s.at("region"),owner});
    }
    const auto day=clock(utc).at("asteroidDay").get<std::int64_t>();
    auto& rocks=result["Rocks"]=json::array();
    for(const auto& [id,f]:fields_.items()){
        const auto p=pressure(state,id,day);
        const auto* changes=state.contains("beltDay") && state.at("beltDay")==day &&
            state.at("beltRemaining").contains(id)?&state.at("beltRemaining").at(id):nullptr;
        for(std::size_t i=0;i<belt_size(id);++i){
            const double left=changes?changes->value(std::to_string(i),1.):1.;
            const auto& rock=f.at("rocks").at(i);
            rocks.push_back({i,id,f.at("region"),left==0.?"Depleted":left==1.?"Full":"Partial",
                grade(f,i,p.at("stress")),left,std::cbrt(left),rock.at(3).get<double>()*left,
                rock.at(0),rock.at(1),rock.at(2),day});
        }
        result["Fields"].push_back({id,f.at("system"),f.at("region"),belt_size(id),p.at("stress"),p.at("used"),f.at("products")});
    }
    if(state.contains("formations"))for(const auto& [id,f]:state.at("formations").items()){
        const auto& hulls=f.at("hulls");
        if(hulls.empty())continue;
        result["Groups"].push_back({f.at("name"),id,f.at("empire"),f.at("system"),f.at("region"),
            hulls.size(),f.at("reserve")?"Reserve":"Active",f.at("order"),f.at("owner")});
        for(const auto& h:hulls)
            result["Ships"].push_back({h.at("name"),h.at("registry"),h.at("design"),f.at("name"),id,
                f.at("system"),f.at("region"),h.at("damage"),h.at("fuel")});
    }
    return result;
}

json Universe::fleets(const json& state,const json& request,double now)const{
    const S local=request.value("region","");
    const S system=local.empty()?request.value("system",""):regions_.at(local);
    check(system.empty()||has(system),"Unknown system");
    json response={{"worldId",state.at("worldId")},{"at",now},{"near",json::array()},
                   {"traffic",json::array()},{"summary",json::object()}};
    auto& hulks=response["hulks"]=json::array();
    if(!local.empty())for(const auto& loss:state.at("losses"))
        if(loss.at("status")=="hulk" && loss.at("region")==local)hulks.push_back(loss);
    for(const auto& row:state.at("formations")){
        if(row.at("hulls").empty())continue;
        const S home=row.at("system");
        if(home!=system){
            auto& count=response["summary"][home];
            if(count.is_null())count=0;
            count=count.get<int>()+1;
            continue;
        }
        if(row.at("region")==local){
            auto detail=row;
            evaluate(detail,now);
            response["near"].push_back(std::move(detail));
        }else{
            json traffic;
            for(auto key:{"id","region","positionM","velocityMps","order","version","owner","depart","arrive","startM","endM"})
                if(row.contains(key))traffic[key]=row.at(key);
            evaluate(traffic,now);
            traffic["count"]=row.at("hulls").size();
            response["traffic"].push_back(std::move(traffic));
        }
    }
    return response;
}
json Universe::change(json& state,const json& cmd,double now)const{
    const S op=cmd.at("action");
    if(op=="mine_to_hold"){
        // Trusted regional workers supply the result of the UE assay and
        // available capacity. Never turn the whole asteroid mass into ore.
        const S actor=cmd.at("actor"),ship=cmd.at("hold"),item=cmd.at("mineral");
        const S id=cmd.at("fieldId"),receipt=cmd.at("id");
        const auto& field=fields_.at(id);
        const auto& index=cmd.at("rock");
        check(!actor.empty() && actor.size()<=128 && ship.starts_with("Ship/") && ship.size()>5 && ship.size()<=128 &&
              !item.empty() && item.size()<=96 && cmd.at("region")==field.at("region") &&
              cmd.at("system")==field.at("system") && index.is_number_unsigned() && index<field.at("rocks").size(),
              "Invalid mining contact");
        const auto stamp=clock(static_cast<std::int64_t>(now));
        const auto day=stamp.at("asteroidDay").get<std::int64_t>();
        check(cmd.at("catalogVersion")==version_ && cmd.at("asteroidDay")==day &&
              day>=state.value("beltDay",std::int64_t{-1}),"Stale survey");
        const auto rock=index.get<std::size_t>();
        const auto key=std::to_string(rock);
        const double capacity=cmd.at("capacityTonnes"),survey=cmd.at("surveyTonnes"),requested=cmd.at("tonnes");
        const double kg=field.at("rocks").at(rock).at(3);
        check(std::isfinite(capacity) && capacity>0 && capacity<=1.e9 && std::isfinite(requested) &&
              requested>0 && survey>0 && survey<=kg*.001,"Invalid ore quantity");
        auto& assay=state["rockSurveys"][id][key];
        if(assay.is_null())assay={{"mineral",item},{"tonnes",survey}};
        check(assay.at("mineral")==item && std::abs(assay.at("tonnes").get<double>()-survey)<1.e-6,
              "Survey changed");
        auto& hold=state["shipOreHolds"][ship];
        if(hold.is_null())hold={{"actor",actor},{"hold",ship},{"tonnes",0.},{"mineral",item},{"version",0}};
        check(hold.at("actor")==actor && hold.at("mineral")==item &&
              hold.at("version")==cmd.at("holdVersion"),"Wrong or stale ship inventory");
        const double loaded=hold.at("tonnes");
        if(state.value("beltDay",std::int64_t{-1})!=day){
            state["beltDay"]=day;
            state["beltRemaining"]=json::object();
        }
        auto& belt=state["beltRemaining"][id];
        if(belt.is_null())belt=json::object();
        const double left=belt.value(key,1.);
        const double expected=cmd.at("expectedRemaining");
        check(std::abs(expected-left)<1.e-10,"Stale asteroid quantity");
        const double accepted=std::min({requested,capacity-loaded,survey*left});
        const double remaining=accepted>=survey*left?0.:left-accepted/survey;
        check(accepted>0 && loaded+accepted>loaded && remaining>=0 && remaining<left,"Full hold or empty deposit");
        belt[key]=remaining;
        json result={{"remaining",remaining}};
        auto extraction=cmd;
        extraction["fraction"]=left-remaining;
        record_extraction(state,extraction,result);
        result.erase("rawMass");
        result["mineral"]=item;
        hold["tonnes"]=loaded+accepted;
        hold["version"]=hold.at("version").get<std::uint64_t>()+1;
        hold["lastReceipt"]=receipt;
        result["acceptedTonnes"]=accepted;
        result["inventory"]=hold;
        return result;
    }
    if(op=="redeem_ore"){
        const S extraction=cmd.at("extractionId"),cargo=cmd.at("cargoReceipt"),actor=cmd.at("actor");
        const auto& receipt=state.at("receipts").at(extraction);
        const auto& request=state.at("commandRequests").at(extraction);
        check(receipt.at("action")=="extract_asteroid" && receipt.at("worldId")==state.at("worldId") &&
              request.at("actor")==actor && !actor.empty() && !cargo.empty() && cargo.size()<=128 &&
              !state["oreAwards"].contains(extraction) && !state["cargoClaims"].contains(cargo),
              "Invalid or duplicate delivery");
        const double mass=receipt.at("rawMass");
        check(mass>0 && std::isfinite(mass) && cmd.at("acceptedMass")==mass &&
              cmd.at("mineral")==receipt.at("mineral"),"Cargo mismatch");
        // Only regional authorities attest transfer. No client-supplied yield or credit grant.
        json award={{"actor",actor},{"extractionId",extraction},{"cargoReceipt",cargo},{"rawMass",mass},
                    {"mineral",receipt.at("mineral")},{"grade",receipt.at("grade")}};
        state["oreAwards"][extraction]=award;
        state["cargoClaims"][cargo]=extraction;
        return {{"award",award}};
    }
    if(op=="update_site"){
        const S id=cmd.at("siteId");
        check(sites_.contains(id) && cmd.at("siteVersion")==site_version_,"Unknown site or stale catalog");
        auto& row=state["siteChanges"][id];
        if(row.is_null())row={{"version",0},{"damage",0.},{"owner",sites_.at(id).at("owner")},{"repaired",0.}};
        const auto version=row.at("version").get<std::uint64_t>();
        check(cmd.at("version")==version,"Stale site version");
        if(cmd.contains("owner")){
            const S owner=cmd.at("owner");
            check(!owner.empty() && owner.size()<80,"Invalid owner");
            row["owner"]=owner;
        }
        double change=cmd.value("damageDelta",0.);
        double damage=row.at("damage");
        check(std::isfinite(change) && damage+change>=0. && damage+change<=1.,"Damage outside 0..1");
        row["damage"]=damage+change;
        if(change<0)row["repaired"]=row.at("repaired").get<double>()-change;
        row["version"]=version+1;
        row["updatedUtc"]=now;
        return {{"siteId",id},{"condition",row}};
    }
    auto& f=state.at("formations").at(cmd.at("formationId").get<S>());
    const auto version=f.at("version").get<std::uint64_t>();
    check(cmd.at("version")==version,"Stale fleet version");
    check(!f.at("reserve").get<bool>(),"Reserve formation");
    check(!f.at("hulls").empty(),"Formation lost");
    evaluate(f,now);
    const S region=f.at("region");
    // A disconnected worker must expire even if the last campaign pilot
    // leaves and campaign simulation time stops advancing.
    const double leaseTime=state.contains("campaign")
        ?std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count():now;
    if(op=="salvage_hulk"){
        // A regional worker attests capacity and contact. Move cargo exactly
        // once into a surviving hull and retain the casualty as a tombstone.
        check(f.at("owner")=="regional" && cmd.at("worker")==f.at("worker") &&
              leaseTime<f.at("expires").get<double>() && cmd.at("region")==region,"Wrong salvage authority");
        const S wreck=cmd.at("wreckId"),recipient=cmd.at("recipient");
        auto& loss=state.at("losses").at(wreck);
        check(loss.at("status")=="hulk" && loss.contains("formationId") && loss.at("region")==region &&
              loss.at("system")==f.at("system") && !f.at("hulls").contains(wreck),"Unavailable hulk");
        const auto contact=vector3(cmd.at("positionM"));
        check(separation(contact,vector3(loss.at("positionM")))<=1000.,"Hulk out of reach");
        auto& cargo=f.at("hulls").at(recipient).at("cargo");
        check(cmd.at("acceptedCargo")==loss.at("cargo"),"Incomplete salvage manifest");
        auto merged=cargo;
        for(const auto& [item,qty]:loss.at("cargo").items()){
            const auto total=merged.value(item,std::uint64_t{})+qty.get<std::uint64_t>();
            check(total<=1000000000,"Cargo overflow");
            merged[item]=total;
        }
        check(merged.size()<=128,"Too many cargo types");
        cargo=std::move(merged);
        loss["status"]="salvaged";loss["salvagedAt"]=now;loss["recipient"]=recipient;
        loss.erase("ammo");loss.erase("cargo");
        f["version"]=version+1;
        return {{"formation",f},{"wreckId",wreck},{"recipient",recipient}};
    }
    if(op=="fleet_order"){
        check(f.at("owner")=="universe" && !f.at("fixed").get<bool>(),"Formation unavailable");
        const S order=cmd.at("order");
        const V p=f.at("positionM").get<V>();
        if(order=="transit"){
            const V target=vector3(cmd.at("endM"));
            const double speed=cmd.at("maxSpeedMps");
            check(speed>0 && speed<=10000 && separation(p,target)>0,"Invalid route");
            const double duration=1.875*separation(p,target)/speed;
            check(std::isfinite(duration) && duration>=.001 && duration<31557600,"Invalid transit duration");
            f["startM"]=p;f["endM"]=target;f["depart"]=now;f["arrive"]=now+duration;
            f["order"]="transit";evaluate(f,now);
        }else if(order=="gate"){
            const S to=cmd.at("destination");
            const auto& gate=sites_.at("gate/"+region+"/"+to);
            const auto& peer=sites_.at(gate.at("peerId").get<S>());
            check(peer.at("region")==to && gate.at("region")==region && f.at("order")=="hold" &&
                separation(p,gate.at("offsetM").get<V>())<=1000.,"Gate out of reach");
            f["region"]=to;f["system"]=regions_.at(to);f["positionM"]=peer.at("offsetM");
            f["velocityMps"]=V{};
        }else check(false,"Unsupported order");
    }else if(op=="handoff"){
        const S worker=cmd.at("worker");
        // Compare-and-swap the expired lease without a window for a third
        // worker to move the ship between cancellation and the next offer.
        const bool recovery=cmd.value("recover",false);
        const bool available=recovery ? f.at("owner")!="universe" &&
            leaseTime>=f.at("expires").get<double>() && f.at("worker")!=worker : f.at("owner")=="universe";
        check(available && !worker.empty() && worker.size()<=96 && cmd.at("region")==region &&
              f.at("order")=="hold","Cannot hand off");
        f["owner"]="pending";f["worker"]=worker;f["expires"]=leaseTime+30.;
    }else if(op=="accept_handoff"){
        check(f.at("owner")=="pending" && cmd.at("worker")==f.at("worker") &&
              leaseTime<f.at("expires").get<double>(),"Transfer expired or wrong owner");
        f["owner"]="regional";f["expires"]=leaseTime+120.;
    }else if(op=="cancel_handoff"){
        check(f.at("owner")!="universe" && leaseTime>=f.at("expires").get<double>(),"Lease still active");
        f["owner"]="universe";f.erase("expires");f.erase("worker");
    }else if(op=="return_fleet" || op=="combat_checkpoint"){
        check(f.at("owner")=="regional" && cmd.at("worker")==f.at("worker") &&
            leaseTime<f.at("expires").get<double>() && cmd.at("region")==region,"Wrong regional authority");
        const auto& hulls=cmd.at("hulls");
        check(hulls.is_object() && hulls.size()==f.at("hulls").size(),"Missing hulls");
        json casualties=json::object();
        for(auto& [id,hull]:f.at("hulls").items()){
            const auto& incoming=hulls.at(id);
            for(auto key:{"damage","fuel","repairs"}){
                double n=incoming.at(key);
                check(n>=0 && n<=1,"Bad condition");
                hull[key]=n;
            }
            for(auto key:{"ammo","cargo"}){
                const auto& entries=incoming.at(key);
                check(entries.is_object() && entries.size()<=128,"Invalid manifest");
                for(const auto& [item,qty]:entries.items())
                    check(!item.empty() && item.size()<=128 && qty.is_number_unsigned() && qty<=1000000000,"Bad quantity");
                hull[key]=entries;
            }
            const bool fatal=hull.at("damage")==1.;
            const S status=incoming.value("status",fatal?"destroyed":"active");
            if(!fatal){check(status=="active","Loss requires fatal damage");continue;}
            check((status=="destroyed"||status=="hulk") && !state.at("losses").contains(id),"Invalid loss");
            auto& loss=casualties[id];
            loss={{"id",id},{"status",status},{"formationId",f.at("id")},{"system",f.at("system")},
                  {"region",region},{"time",now},{"name",hull.at("name")},{"registry",hull.at("registry")},
                  {"design",hull.at("design")},{"positionM",vector3(incoming.at("positionM"))}};
            if(status=="hulk"){
                loss["cargo"]=hull.at("cargo");
                loss["ammo"]=hull.at("ammo");
            }
        }
        const auto pos=vector3(cmd.at("positionM"));
        check(!f.at("fixed").get<bool>() || pos==f.at("positionM").get<V>(),"Fixed training station");
        for(const auto& [id,loss]:casualties.items()){
            state["losses"][id]=loss;
            f["hulls"].erase(id);
        }
        f["positionM"]=pos;
        if(f.at("hulls").empty() || op=="return_fleet"){
            f["owner"]="universe";f.erase("worker");f.erase("expires");
        }else f["expires"]=leaseTime+120.;
        f["version"]=version+1;
        return {{"formation",f},{"losses",casualties}};
    }else throw std::runtime_error("Unsupported persistent operation");
    f["version"]=version+1;
    return {{"formation",f}};
}
}
