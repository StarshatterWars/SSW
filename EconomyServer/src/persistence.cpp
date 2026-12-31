#include "ssw/universe.hpp"
#include <algorithm>
#include <array>
#include <cmath>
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
    return navy+"/"+g.at("Type").get<S>()+"/"+g.at("Id").dump()+"/"+digest(g.at("Row"));
}
V surface(V p,double radius){
    double len=std::hypot(p[0],p[1],p[2]);
    check(len>0 && radius>0,"Invalid ground anchor");
    for(auto& x:p)x=x/len*radius;
    return p;
}
}
void Universe::register_sites(const std::filesystem::path& root,const json& catalog,const Catalog& economy){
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
void Universe::project(json& frame,const json& state)const{
    if(state.contains("siteChanges"))for(auto& site:frame.at("system").at("sites")){
        const auto& changes=state.at("siteChanges");
        const S id=site.at("id");
        if(changes.contains(id))site.update(changes.at(id));
    }
}
json Universe::change(json& state,const json& cmd,double now)const{
    const S op=cmd.at("action");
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
    throw std::runtime_error("Unsupported persistent operation");
}
void Universe::register_fleets(const std::filesystem::path&){}
void Universe::seed(json&)const{}
json Universe::fleets(const json&,const json&,double)const{return {};}
}

