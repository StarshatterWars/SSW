#pragma once
#include "ssw/timelines.hpp"

namespace ssw::sets {
using Failure=TimelineRegistry::Error;
struct Gate { const char* id; const char* name; const char* objective; const char* fact; };
constexpr Gate gates[]={
    {"3003","Defend Titan","Resolve the carrier defence at Borova","titan"},
    {"4005","Tarsus Screen","Complete a Zolon patrol at Tarsus","tarsus"},
    {"4009","Road to Kolchev","Reduce Marakan Fleet 3 below 10,000","kolchev"},
    {"5009","Garrison","Reduce Marakan Battalion 4 below 2,000","garrison"},
    {"5012","Endgame","Reduce Marakan Battalion 12 below 2,000","trocanther"},
    {"5012","Endgame","Reduce Marakan Fleet 9 below 4,000","endgame"}
};
inline json gate(const std::string& id,const json& meta){
    json info=json::object();
    const auto facts=meta.value("operations",json::object());
    for(const auto& g:gates)if(id==g.id){
        info["operation"]=g.name;
        info["objectives"].push_back(g.objective);
        if(facts.contains(g.fact))info["completedObjectives"].push_back(g.objective);
        else info["blocked"]=true;
    }
    return info;
}

inline json report(const json& meta,const json& plan,const std::string& mission,const json& result){
    if(!result.is_object() || !meta.contains("sortie") || !plan.is_object())
        throw Failure{409,"A regional sortie is required"};
    const auto& ids=plan.at("ids");
    auto facts=meta.value("operations",json::object());
    auto flown=[&](const std::string& key){
        for(const auto& row:meta.at("missions")){
            const auto id=row.at("missionId").get<std::string>();
            if(ids.value(id,id)==key)return true;
        }
        return false;
    };
    auto require=[](bool ok){if(!ok)throw Failure{409,"Assignment does not match the active operation"};};
    auto success=[&](){
        require(result.contains("success") && result.at("success").is_boolean());
        return result.at("success").get<bool>();
    };
    if(ids.contains("3003") && (mission=="IS_Defend_Titan.json" || mission=="FS_Defend_Titan.json")){
        require(flown("3002") && !flown("3003") && !facts.contains("titan") &&
                result.contains("titanAlive") && result.at("titanAlive").is_boolean());
        const bool defended=success();
        facts["titan"]=result.at("titanAlive")==false ? "destroyed" : defended ? "saved" : "withdrew";
    }else if(ids.contains("3013") && (mission=="IS_Patrol_Iron.json" || mission=="FS_Patrol_Iron.json")){
        require(flown("3013"));
        if(success())facts["vesta"]="secured";
    }else if(ids.contains("4005") && (mission=="Zolon_IS_Patrol.json" || mission=="Zolon_FS_Patrol.json" ||
             mission=="Zolon_AS_Patrol.json" || mission=="Zolon_Asher_Patrol.json" ||
             mission=="Zolon_BG_Patrol.json" || mission=="Zolon_CVBG_Patrol.json")){
        require(flown("4004") && !flown("4005"));
        if(success())facts["tarsus"]="patrolled";
    }else{
        // A regional battle reports the surviving value of the actual opposing formation.
        require(!ids.contains(mission) && result.value("faction","")=="Marakan Hegemony" &&
                result.contains("remaining") && result.at("remaining").is_number_integer() &&
                result.at("remaining")>=0 && result.at("remaining")<=2147483647);
        const auto value=result.at("remaining").get<int>();
        auto group=[&](int type,int number){return result.contains("groupType") && result.contains("groupId") &&
            result.at("groupType")==type && result.at("groupId")==number;};
        auto credit=[&](const char* key,int limit){
            if(value<limit && (!facts.contains(key) || facts.at(key)>value))facts[key]=value;
        };
        if(ids.contains("4009") && flown("4005") && group(7,3))credit("kolchev",10000);
        else if(ids.contains("4009") && flown("4005") && group(7,5))credit("korius",9000);
        else if(ids.contains("5012") && flown("5008") && group(11,4))credit("garrison",2000);
        else if(ids.contains("5012") && flown("5009") && group(11,12))credit("trocanther",2000);
        else if(ids.contains("5012") && flown("5009") && group(7,9)){
            credit("endgame",4000);
            credit("victoryMarker",3000);
        }else throw Failure{409,"Unexpected campaign target"};
    }
    return facts;
}
}
