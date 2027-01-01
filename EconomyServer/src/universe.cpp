#include "ssw/universe.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <numbers>
#include <set>
#include <stdexcept>

namespace ssw {
namespace {
constexpr double tau = 2.0 * std::numbers::pi;
constexpr double gravity = 6.673e-11;
// Fixed correspondence with the existing December 2026 FractalVerse clock.
// Unlike adding 200 calendar years on each boot this survives leap days and year rollover.
constexpr std::int64_t epoch = 8141644800LL; // 2228-01-01 UTC
constexpr std::int64_t offset = 8172057600LL - 1797552000LL;
constexpr double orbitEpoch = 500000000.0;
double gap(double radii) { return radii + std::max(1000., radii*.01); }

struct Body {
    const json* source;
    std::string name;
    double radius, reach, axis, eccentricity;
    std::vector<Body> children;
    explicit Body(const json& row):source(&row),name(row.at("name")),radius(row.at("radius")),
        reach(radius),axis(row.value("orbit",0.)),eccentricity(std::clamp(row.value("eccentricity",0.),0.,.75)) {
        for (auto key : {"planet","moon"}) if(row.contains(key))
            for(const auto& item : row.at(key)) children.emplace_back(item);
        std::sort(children.begin(),children.end(),[](const Body& a,const Body& b){
            return a.axis==b.axis ? a.name<b.name : a.axis<b.axis;
        });
        // Match StarSystem::RecalculateRadius and Orbital::BoundOrbit, moons first.
        const Body* last=nullptr;
        for(auto& c:children) {
            c.axis=std::max(c.axis,gap(radius+c.reach));
            if(last) c.axis=std::max(c.axis,last->axis+gap(last->reach+c.reach));
            last=&c;
        }
        for(auto& c:children) {
            c.eccentricity=std::min(c.eccentricity,std::max(0.,1.-gap(radius+c.reach)/c.axis));
            for(const auto& other:children) if(&other!=&c)
                c.eccentricity=std::min(c.eccentricity,.45*std::max(0.,std::abs(c.axis-other.axis)-gap(c.reach+other.reach))/c.axis);
            reach=std::max(reach,c.axis*(1+c.eccentricity)+c.radius);
        }
    }
    void append(json& out, int parent, double primaryMass) const {
        const auto& row=*source;
        const double mass=row.at("mass");
        const double mu=gravity*(primaryMass+std::max(0.,mass));
        const double period=parent>=0 && axis>0 && mu>0 ? tau*axis/std::sqrt(mu/axis) : 0;
        const int id=static_cast<int>(out.size());
        json body={{"name",name},{"parent",parent},{"radiusM",radius},{"axisM",axis},
            {"periodSeconds",period},{"eccentricity",eccentricity},
            {"inclinationDeg",std::clamp(row.value("inclination",0.),-180.,180.)},
            {"retrograde",row.value("retro",false)},{"rotationSeconds",row.value("rot",0.)*3600.},
            {"tiltRad",row.value("tilt",0.)},{"regions",json::array()}};
        if(row.contains("region")) for(const auto& region:row.at("region")) {
            body["regions"].push_back({{"name",region.at("name")},{"parent",name},{"type",region.at("type")},
                {"orbitM",region.at("orbit")},{"inclinationRad",region.at("inclination")},
                {"asteroidCount",region.at("asteroids")},{"asteroidType",region.at("asteroidType")},
                {"gateDestinations",region.value("link",std::vector<std::string>{})}});
            const double orbit=region.at("orbit");
            body["regions"].back()["periodSeconds"]=orbit>0 && mass>0 ? tau*orbit/std::sqrt(gravity*mass/orbit) : 0.;
            if (region.contains("trainingCarrier")) {
                const auto& carrier=region.at("trainingCarrier");
                if (carrier.at("offsetM").get<std::vector<double>>().size()!=3 || !carrier.at("permanent").get<bool>())
                    throw std::runtime_error("Invalid training carrier location");
                body["regions"].back()["trainingCarrier"]=carrier;
            }
        }
        out.push_back(std::move(body));
        for(const auto& c:children) c.append(out,id,mass);
    }
};
}
Universe::Universe(const std::filesystem::path& file,const Catalog& economy) {
    std::ifstream input(file,std::ios::binary);
    if(!input) throw std::runtime_error("Missing universe catalog");
    const json catalog=json::parse(input);
    summary_=json::array();
    for(const auto& row:catalog.at("systems")) {
        const std::string name=row.at("name");
        if(name.empty() || systems_.contains(name) || !economy.links.contains(name))
            throw std::runtime_error("Universe and freight routes disagree: "+name);
        json bodies=json::array();
        for(const auto& star:row.at("stellar")) Body(star).append(bodies,-1,0);
        for(auto& body:bodies) for(auto& region:body.at("regions"))
            region["effectiveAsteroidType"]=region.at("asteroidType")==""
                ? row.value("asteroidType",std::string()) : region.at("asteroidType").get<std::string>();
        if(bodies.empty()) throw std::runtime_error("Missing star: "+name);
        json system={{"name",name},{"locationPc",row.at("location")},{"links",economy.links.at(name)},
                     {"catalogEmpire",row.value("empire","")},{"bodyCount",bodies.size()}};
        std::size_t facilities=0,mines=0;
        for(const auto& pair:economy.facilities) if(pair.second.system==name) ++facilities;
        for(const auto& mine:economy.mines) if(mine.system==name) ++mines;
        system["facilities"]=facilities;
        system["mines"]=mines;
        summary_.push_back(system);
        system["bodies"]=std::move(bodies);
        systems_.emplace(name,std::move(system));
    }
    if(systems_.size()!=economy.links.size() || systems_.empty()) throw std::runtime_error("Incomplete universe");
    for(const auto& pair:economy.links) for(const auto& link:pair.second)
        if(!has(link)) throw std::runtime_error("Missing linked system: "+link);
    // Immutable offsets in region space. The index within each field is the rock ID.
    std::ifstream rocks(file.parent_path()/"asteroid_fields.json",std::ios::binary);
    if(!rocks) throw std::runtime_error("Missing asteroid catalog");
    const json fields=json::parse(rocks);
    std::set<std::string> ids;
    if(!fields.is_object()) throw std::runtime_error("Invalid asteroid catalog");
    for(auto& entry:systems_) for(auto& body:entry.second.at("bodies")) for(auto& region:body.at("regions")) {
        const auto& count=region.at("asteroidCount");
        if(!count.is_number_integer() || count<0) throw std::runtime_error("Invalid asteroid count");
        if(count==0) continue;
        const std::string key=region.at("name");
        const auto& field=fields.at(key);
        const std::string id=field.at("id");
        const auto& rows=field.at("rocks");
        if(!field.at("seed").is_number_unsigned() || field.at("seed")>4294967295ULL ||
           id.empty() || !ids.insert(id).second || field.at("layoutVersion")!=1 ||
           !rows.is_array() || count!=rows.size() || field.at("centerM")!=json::array({0,0,0}) ||
           field.at("halfExtentM")!=json::array({491520,49152,491520}))
            throw std::runtime_error("Invalid asteroid field: "+key);
        for(const auto& rock:rows) {
            if(!rock.is_array() || rock.size()!=4 || !rock[3].is_number() || rock[3]<=0)
                throw std::runtime_error("Invalid asteroid mass: "+key);
            for(int i=0;i<3;++i)
                if(!rock[i].is_number() || std::abs(rock[i].get<double>())>field.at("halfExtentM")[i].get<double>())
                    throw std::runtime_error("Invalid asteroid offset: "+key);
        }
        belt_sizes_.emplace(id,rows.size());
        fields_[id]=field;
        // The label belongs to the region. The original rock indices belong
        // to the field and may not be reassigned by a catalog edit.
        fields_[id]["region"]=key;
        fields_[id]["system"]=entry.first;
        fields_[id]["layoutDigest"]=digest(field.dump());
        std::set<std::string> products;
        for(const auto& mine:economy.mines)
            if(mine.system==entry.first && mine.region==key)products.insert(mine.item);
        fields_[id]["products"]=products;
        region["asteroidField"]=field;
    }
    if(ids.size()!=fields.size()) throw std::runtime_error("Unassigned asteroid field");
    // Physical gates are shared by all pilots. Resolve the topology once per catalog version.
    using Edge = std::pair<std::string,std::string>;
    std::map<std::string,std::string> owners;
    std::set<Edge> required, installed;
    for(auto& [name,system]:systems_) {
        system["farcasters"]=json::array();
        for(const auto& body:system.at("bodies")) for(const auto& region:body.at("regions")) {
            const std::string from=region.at("name");
            if(!owners.emplace(from,name).second) throw std::runtime_error("Duplicate gate sector: "+from);
            for(const auto& to:region.at("gateDestinations")) required.emplace(from,to.get<std::string>());
        }
    }
    std::ifstream stream(file.parent_path()/"farcasters.json",std::ios::binary);
    if(!stream) throw std::runtime_error("Missing Farcaster catalog");
    gates_=json::parse(stream);
    if(!gates_.is_array()) throw std::runtime_error("Invalid Farcaster catalog");
    for(const auto& gate:gates_) {
        const std::string from=gate.at("region"), to=gate.at("destination"), system=gate.at("system");
        const auto& location=gate.at("mapM");
        if(from==to || owners.at(from)!=system || !installed.emplace(from,to).second ||
           (owners.at(to)!=system && !required.contains({from,to})) ||
           (gate.at("design")!="Farcaster" && gate.at("design")!="Farcaster2") ||
           !gate.at("iff").is_number_integer() || !location.is_array() || location.size()!=3 ||
           !std::all_of(location.begin(),location.end(),[](const json& v){return v.is_number() && std::abs(v.get<double>())<=1.e9;}))
            throw std::runtime_error("Invalid Farcaster: "+from+" -> "+to);
        systems_.at(system)["farcasters"].push_back(gate);
    }
    for(const auto& [a,b]:installed)
        if(!installed.contains({b,a})) throw std::runtime_error("Unpaired Farcaster: "+a+" -> "+b);
    for(const auto& link:required)
        if(!installed.contains(link)) throw std::runtime_error("Missing Farcaster: "+link.first+" -> "+link.second);
    // Reciprocal edges make a single traversal sufficient to prove every return path.
    if(owners.empty()) throw std::runtime_error("No orbital regions");
    std::set<std::string> visited;
    std::vector<std::string> todo{owners.begin()->first};
    while(!todo.empty()) {
        auto current=todo.back();
        todo.pop_back();
        if(!visited.insert(current).second) continue;
        for(auto it=installed.lower_bound({current,""});it!=installed.end() && it->first==current;++it)
            todo.push_back(it->second);
    }
    for(const auto& [region,owner]:owners)
        if(!visited.contains(region)) throw std::runtime_error("Unreachable Farcaster region: "+owner+"/"+region);
    // Walk inward from authored intersystem gateways, following only local edges.
    std::map<std::string,std::size_t> distance;
    std::vector<std::string> frontier;
    for(const auto& [a,b]:required)
        if(owners.at(a)!=owners.at(b) && distance.emplace(a,0).second) frontier.push_back(a);
    for(std::size_t i=0;i<frontier.size();++i) {
        const auto current=frontier[i];
        for(auto it=installed.lower_bound({current,""});it!=installed.end() && it->first==current;++it) {
            const auto& next=it->second;
            if(owners.at(next)==owners.at(current) && distance.emplace(next,distance.at(current)+1).second)
                frontier.push_back(next);
        }
    }
    for(auto& [system,data]:systems_) for(auto& body:data.at("bodies")) for(auto& region:body.at("regions")) {
        const std::string name=region.at("name");
        if(!distance.contains(name)) throw std::runtime_error("No local path to a system gate: "+system+"/"+name);
        region["hopsToSystemGate"]=distance.at(name);
        region["towardSystemGates"]=json::array();
        for(auto it=installed.lower_bound({name,""});it!=installed.end() && it->first==name;++it)
            if(owners.at(it->second)==system && distance.at(it->second)+1==distance.at(name))
                region["towardSystemGates"].push_back(it->second);
    }
    // Stable cache validator over the projected data, not an authentication mechanism.
    std::uint64_t hash=14695981039346656037ULL;
    // Fleet assignments do not change orbital topology or invalidate existing rock claims.
    for(const auto& entry:systems_) {
        auto topology=entry.second;
        // Preserve the v1 topology hash for saved timelines and mining claims.
        // Only this disposable hash input uses the old mislabelled keys.
        for(auto& body:topology.at("bodies")) {
            body["tiltDeg"]=body.at("tiltRad");
            body.erase("tiltRad");
            for(auto& region:body.at("regions")) {
                region["inclinationDeg"]=region.at("inclinationRad");
                region.erase("inclinationRad");
                region.erase("trainingCarrier");
                region.erase("periodSeconds");
            }
        }
        for(unsigned char byte:topology.dump()) hash=(hash^byte)*1099511628211ULL;
    }
    version_="fv1-"+std::to_string(hash);
    // Normalize once after hashing the historical topology projection. A unit
    // correction must not orphan campaign timelines or existing mining claims.
    for(auto& entry:systems_) for(auto& body:entry.second.at("bodies")) {
        body["inclinationRad"]=body.at("inclinationDeg").get<double>()*(tau/360.);
        body.erase("inclinationDeg");
        // Body tilt and legacy region inclinations are already radians.
        for(auto& region:body.at("regions"))
            region["inclinationRad"]=std::clamp(region.at("inclinationRad").get<double>(),-tau/2,tau/2);
    }
    // Weather is versioned separately. Never change persistent world identity for a climate rebake.
    std::ifstream climateFile(file.parent_path()/"planet_biomes.json",std::ios::binary);
    if(!climateFile) throw std::runtime_error("Missing planetary climate catalog");
    const json climates=json::parse(climateFile);
    std::map<std::pair<std::string,std::string>,const json*> byBody;
    for(const auto& profile:climates.at("bodies")) {
        auto key=std::make_pair(profile.at("system").get<std::string>(),profile.at("body").get<std::string>());
        if(!byBody.emplace(key,&profile).second) throw std::runtime_error("Duplicate climate profile");
    }
    for(auto& [system,data]:systems_) {
        std::uint64_t revision=14695981039346656037ULL;
        for(auto& body:data.at("bodies")) {
            if(body.at("parent").get<int>()<0) continue;
            const auto name=body.at("name").get<std::string>();
            const auto it=byBody.find({system,name});
            if(it==byBody.end()) throw std::runtime_error("Missing climate for "+system+"/"+name);
            const auto& profile=*it->second;
            const auto& air=profile.at("atmosphere");
            const double pressure=air.at("datumHpa"), hour=air.at("meanSolarHourSeconds");
            const bool vacuum=air.at("type")=="Airless";
            if(pressure<0 || (pressure==0)!=vacuum || hour<=0 || air.at("radiusMetres")!=body.at("radiusM") ||
                air.at("gravityMps2").get<double>()<=0 || (!vacuum && air.at("specificGasConstant").get<double>()<=0))
                throw std::runtime_error("Invalid atmosphere for "+system+"/"+name);
            body["atmosphere"]=air;
            auto& weather=body["weather"];
            weather["surfaceEnabled"]=!vacuum && air.at("type")!="GasGiant";
            for(const auto* k:{"weatherSeed","planetClass","temperatureCelsius","humidity","equilibriumK","thermalResponse","relativeFlux"})
                weather[k]=profile.at(k);
            for(unsigned char byte:profile.dump()) revision=(revision^byte)*1099511628211ULL;
        }
        data["weatherVersion"]="atmos1-"+std::to_string(revision);
    }
    regions_=std::move(owners);
    register_sites(file.parent_path().parent_path(),catalog,economy);
    register_fleets(file.parent_path().parent_path());
    auto& planets=directory_["Planets"]=json::array();
    for(const auto& [system,data]:systems_) {
        const auto& bodies=data.at("bodies");
        for(const auto& body:bodies) {
            const int parent=body.at("parent");
            if(parent<0) continue;
            const auto& primary=bodies.at(static_cast<std::size_t>(parent));
            const auto& air=body.at("atmosphere");
            const auto& weather=body.at("weather");
            planets.push_back({body.at("name"),system,primary.at("parent")==-1?"Planet":"Moon",
                primary.at("name"),weather.at("planetClass"),air.at("type"),air.at("datumHpa"),
                weather.at("temperatureCelsius"),air,weather,body.at("tiltRad"),body.at("rotationSeconds"),
                body.at("periodSeconds"),data.at("weatherVersion")});
        }
    }
}
json Universe::clock(std::int64_t utc) const {
    return {{"protocol",1},{"siteVersion",site_version_},{"catalogVersion",version_},{"systemCount",systems_.size()},{"gateCount",gates_.size()},
            {"asteroidDay",utc/86400},{"serverUtc",utc},{"baseUtc",epoch},{"elapsedSeconds",utc+offset-epoch},
            {"stardateSeconds",double(utc+offset)+orbitEpoch}};
}
json Universe::sample(const std::string& name,std::int64_t utc) const {
    json result=systems_.at(name);
    const double time=double(utc+offset)+orbitEpoch;
    std::vector<std::array<double,3>> positions;
    for(auto& body:result.at("bodies")) {
        const int parent=body.at("parent");
        const double period=body.at("periodSeconds");
        std::array<double,3> p{};
        if(parent>=0 && period>0) {
            p=positions.at(parent);
            const double a=body.at("axisM"), e=body.at("eccentricity");
            const double i=body.at("inclinationRad");
            const double mean=std::fmod((body.at("retrograde").get<bool>()?tau:-tau)*time/period,tau);
            double anomaly=mean;
            for(int j=0;j<16;++j) {
                const double step=(anomaly-e*std::sin(anomaly)-mean)/(1.-e*std::cos(anomaly));
                anomaly-=step;
                if(std::abs(step)<1.e-12) break;
            }
            const double y=a*std::sqrt(1.-e*e)*std::sin(anomaly);
            p[0]+=a*(std::cos(anomaly)-e);
            p[1]+=y*std::cos(i);
            p[2]+=y*std::sin(i);
        }
        body["systemPositionM"]=p;
        for(auto& region:body.at("regions")) {
            const double periodSeconds=region.at("periodSeconds");
            auto point=p;
            if(periodSeconds>0.) {
                const double phase=std::fmod(-tau*time/periodSeconds,tau);
                const double radius=region.at("orbitM"), inc=region.at("inclinationRad");
                const double y=radius*std::sin(phase);
                point[0]+=radius*std::cos(phase);
                point[1]+=y*std::cos(inc);
                point[2]+=y*std::sin(inc);
            }
            region["systemPositionM"]=point;
        }
        positions.push_back(p);
    }
    locate(result,time);
    return result;
}
}
