#pragma once
#include "universe.hpp"
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>

namespace ssw {
// Only the trusted gameplay adapter may create runs or attest a pilot at join.
class TimelineRegistry {
public:
    using Clock = std::chrono::steady_clock;
    using Token = std::function<std::string()>;
    struct Error { int status; const char* message; };
    TimelineRegistry(std::filesystem::path root, Catalog seed, const Universe& universe, Token token);
    json request(const std::string& operation, const json& input, const std::string& session, const std::string& graduate);
    std::function<bool(const std::string&)> unavailable;
    std::vector<std::string> occupied_pilots(const std::string& except);
    std::function<json(const std::string&,const std::string&)> mission_reward;
    std::function<json(const std::string&)> mission_schedule;
    json manage(const json& command);
    void mission_roster(json& roster);
    void flush(bool closing);
private:
    struct Run;
    std::filesystem::path root_;
    const Catalog seed_;
    const Universe& universe_;
    Token token_;
    std::mutex registry_;
    std::mutex newsMutex_;
    bool newsIndexed_=false;
    std::map<std::string,json> announcements_;
    std::map<std::string,std::shared_ptr<Run>> runs_;
    std::shared_ptr<Run> resolve(const std::string& id, bool joining);
};
}
