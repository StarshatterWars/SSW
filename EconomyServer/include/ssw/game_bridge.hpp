#pragma once
#include "economy.hpp"
namespace ssw {
json import_game(Catalog&,const json& seed,const json& payload);
std::string projected_hull_id(const json& state, const json& hull);
json freight_page(const Catalog&,const json& state,const json& query);
json project_game(const Catalog&,const json& state);
void register_game_sites(Catalog&,json&,const json&);
void restore_game_facilities(Catalog&,const json& state);
}
