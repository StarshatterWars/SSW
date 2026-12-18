#include "ssw/universe.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <numbers>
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
            {"tiltDeg",row.value("tilt",0.)},{"regions",json::array()}};
        if(row.contains("region")) for(const auto& region:row.at("region"))
            body["regions"].push_back({{"name",region.at("name")},{"gateDestinations",region.value("link",std::vector<std::string>{})}});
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
    // Stable cache validator over the projected data, not an authentication mechanism.
    std::uint64_t hash=14695981039346656037ULL;
    for(const auto& entry:systems_) for(unsigned char byte:entry.second.dump()) hash=(hash^byte)*1099511628211ULL;
    version_="fv1-"+std::to_string(hash);
}
json Universe::clock(std::int64_t utc) const {
    return {{"protocol",1},{"catalogVersion",version_},{"systemCount",systems_.size()},
            {"serverUtc",utc},{"baseUtc",epoch},{"elapsedSeconds",utc+offset-epoch},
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
            const double i=body.at("inclinationDeg").get<double>()*tau/360.;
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
        positions.push_back(p);
    }
    return result;
}
}
