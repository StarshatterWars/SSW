#pragma once
#include "economy.hpp"

namespace ssw {
// The catalog is immutable after startup. There is no second simulation writer.
class Universe {
    std::map<std::string,json> systems_;
    json directory_=json::object();
    json summary_, gates_;
    std::map<std::string, std::size_t> belt_sizes_;
    std::string version_, site_version_;
    json sites_=json::object(), formations_=json::object(), wrecks_=json::object(), fields_=json::object();
    std::map<std::string,std::string> regions_;
    void register_sites(const std::filesystem::path&,const json&,const Catalog&);
    void register_fleets(const std::filesystem::path&);
    void locate(json&,double) const;
public:
    Universe(const std::filesystem::path& file, const Catalog& economy);
    void seed(json& state) const;
    json roster(const json& state,std::int64_t utc) const;
    json fleets(const json&,const json&,double) const;
    void record_extraction(json&,const json&,json&) const;
    json change(json&,const json&,double) const;
    void project(json&,const json&) const;
    json clock(std::int64_t utc) const;
    const json& gates() const { return gates_; }
    json index() const { return summary_; }
    json counts() const {
        return {{"systems",systems_.size()},{"regions",regions_.size()},{"farcasters",gates_.size()},
                {"sites",sites_.size()},{"formations",formations_.size()},{"asteroidFields",fields_.size()}};
    }
    bool has(const std::string& name) const { return systems_.contains(name); }
    std::size_t belt_size(const std::string& id) const { return belt_sizes_.at(id); }
    json sample(const std::string& name, std::int64_t utc) const;
};
}
