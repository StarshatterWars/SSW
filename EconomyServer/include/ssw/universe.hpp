#pragma once
#include "economy.hpp"

namespace ssw {
// The catalog is immutable after startup. There is no second simulation writer.
class Universe {
    std::map<std::string,json> systems_;
    json summary_, gates_;
    std::map<std::string, std::size_t> belt_sizes_;
    std::string version_;
public:
    Universe(const std::filesystem::path& file, const Catalog& economy);
    json clock(std::int64_t utc) const;
    const json& gates() const { return gates_; }
    json index() const { return summary_; }
    bool has(const std::string& name) const { return systems_.contains(name); }
    std::size_t belt_size(const std::string& id) const { return belt_sizes_.at(id); }
    json sample(const std::string& name, std::int64_t utc) const;
};
}
