#pragma once
#include "economy.hpp"

namespace ssw {
// The catalog is immutable after startup. There is no second simulation writer.
class Universe {
    std::map<std::string,json> systems_;
    json summary_;
    std::string version_;
public:
    Universe(const std::filesystem::path& file, const Catalog& economy);
    json clock(std::int64_t utc) const;
    json index() const { return summary_; }
    bool has(const std::string& name) const { return systems_.contains(name); }
    json sample(const std::string& name, std::int64_t utc) const;
};
}
