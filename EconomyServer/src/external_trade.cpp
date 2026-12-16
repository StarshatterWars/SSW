#include "ssw/external_trade.hpp"
#include "ssw/game_bridge.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <limits>
#include <stdexcept>
namespace ssw {
namespace {
constexpr double epsilon=1.e-7;
void require(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
std::int64_t amount(double value){require(std::isfinite(value)&&value>=0&&value<9.e15,"Trade credit amount outside its safe range");return static_cast<std::int64_t>(std::ceil(value));}
void credit(json& wallets,const std::string& owner,std::int64_t value){const auto old=wallets.value(owner,std::int64_t{0});require(value>=0&&old>=0&&old<=std::numeric_limits<std::int64_t>::max()-value,"Wallet credit overflow");wallets[owner]=old+value;}
double used(const json& inv,const Catalog& catalog){double mass=0;for(const auto& [item,count]:inv.at("stock").items()){
        const auto masses=inv.find("unitMass");
        const auto authored=catalog.goods.at(item).tonnes;
        mass+=count.get<double>()*(masses==inv.end()?authored:masses->value(item,authored));
    }return mass;}
json reply(const json& trade){auto result=trade;result["ok"]=true;return result;}
}
std::int64_t external_unit_price(const json& world,const Catalog& catalog,const std::string& market,const std::string& item){
    const auto& inv=world.at("inventories").at(market);const double stock=inv.at("stock").value(item,0.0)-inv.at("reservedPickup").value(item,0.0);
    const double target=inv.value("desired",json::object()).value(item,1.0);double trend=1;
    const auto key=inv.at("system").get<std::string>()+"/"+item;
    if(world.at("history").contains(key)){const auto& h=world.at("history").at(key);if(h.size()>1){double sum=0;std::size_t n=0;for(std::size_t i=h.size()>12?h.size()-12:0;i+1<h.size();++i){const double price=h[i].at("price");if(price>0){sum+=price;++n;}}if(n>0)trend=std::clamp(h.back().at("price").get<double>()/(sum/double(n)),.8,1.2);}}
    return std::max(std::int64_t{1},amount(double(catalog.goods.at(item).credits)*std::clamp(.8+std::max(1.0,target)/std::max(1.0,stock),.85,3.0)*trend));
}
json quote_external_trade(const json& world,const Catalog& catalog,const json& command){
    const std::string market=command.at("market"),side=command.at("side"),item=catalog.item(command.at("item"));
    require(side=="Buy"||side=="Sell","Trade side must be Buy or Sell");
    require(!item.ends_with(" assembled hull"),"Assembled hulls require a serial-specific transaction");
    require(world.at("inventories").contains(market),"Unknown NPC inventory");const auto& inv=world.at("inventories").at(market);
    const std::string owner=inv.at("owner");require(owner.starts_with("NPC/")&&inv.at("active").get<bool>(),"An operational NPC market is required");
    const auto& good=catalog.goods.at(item);const double count=command.at("quantity");
    require(good.credits>0&&good.tonnes>0&&std::isfinite(count)&&count>0&&count<=1.e6&&(!good.whole||std::floor(count)==count),"Invalid item quantity or cargo type");
    const double stock=inv.at("stock").value(item,0.0),reserved=inv.at("reservedPickup").value(item,0.0);
    const auto unit=external_unit_price(world,catalog,market,item),total=amount(double(unit)*count);
    const std::int64_t denominator=10000+catalog.gst_basis_points;
    const auto tax=(total/denominator)*catalog.gst_basis_points+((total%denominator)*catalog.gst_basis_points)/denominator;
    return {{"ok",true},{"market",market},{"owner",owner},{"side",side},{"item",item},{"quantity",count},{"unitTonnes",good.tonnes},{"unitPrice",unit},{"totalCredits",total},{"baseCredits",total-tax},{"taxCredits",tax},{"availableQuantity",std::max(0.0,stock-reserved)},{"revision",world.at("revision")}};
}
namespace {
bool reserve_trade(json& world, const Catalog& catalog, json& trade)
{
    const auto market = trade.at("market").get<std::string>();
    const auto owner = trade.at("owner").get<std::string>();
    const auto item = trade.at("item").get<std::string>();
    auto& inventory = world.at("inventories").at(market);
    if (!inventory.at("active").get<bool>() || inventory.at("owner") != owner) return false;
    const double quantity = trade.at("quantity");
    const double mass = quantity * trade.at("unitTonnes").get<double>();
    if (trade.at("side") == "Buy") {
        const double reserved = inventory.at("reservedPickup").value(item, 0.0);
        if (inventory.at("stock").value(item, 0.0) - reserved + epsilon < quantity) return false;
        inventory["reservedPickup"][item] = reserved + quantity;
    } else {
        const double reserved = inventory.at("reservedOutput");
        const auto total = trade.at("totalCredits").get<std::int64_t>();
        const auto balance = world.at("wallets").at(owner).get<std::int64_t>();
        if (balance < total || used(inventory, catalog) + reserved + mass > inventory.at("capacity").get<double>() + epsilon)
            return false;
        world["wallets"][owner] = balance - total;
        inventory["reservedOutput"] = reserved + mass;
    }
    trade["state"] = "Prepared";
    return true;
}

std::string normalized_hull(std::string value)
{
    require(value.size()==32 && std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isxdigit(c)!=0;}),
        "A specific hull identifier is required");
    for (auto& c:value) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

auto find_hull(json& world, const std::string& serial)
{
    auto& stock=world.at("hullStock");
    return std::find_if(stock.begin(),stock.end(),[&](const auto& row) {
        return normalized_hull(projected_hull_id(world,row))==serial;
    });
}

double appraised_hull(const json& payload)
{
    const auto condition=payload.value("bHasCondition",false)?payload.at("hullCondition").get<double>():1.0;
    require(std::isfinite(condition)&&condition>=0&&condition<=1,"Invalid hull condition");
    const auto hullValue=payload.at("hullValue").get<std::int64_t>();
    require(hullValue>=0&&hullValue<=1000000000000000LL,"Invalid hull value");
    double parts=0;
    const auto components=payload.value("components",json::array());
    require(components.is_array()&&components.size()<=256,"Invalid hull components");
    for(const auto& part:components) {
        const double conditionPercent=part.value("bHasCondition",false)?part.at("conditionPercent").get<double>():100.0;
        require(std::isfinite(conditionPercent)&&conditionPercent>=0&&conditionPercent<=100,"Invalid component condition");
        const auto value=std::clamp(part.at("installedValue").get<std::int64_t>(),std::int64_t{0},std::int64_t{1000000000000000});
        parts=std::min(1.e15,parts+double(value)*(conditionPercent/100.0));
    }
    if(components.empty())parts=double(std::max(std::int64_t{0},payload.value("installedComponentValue",std::int64_t{0})))*condition;
    const auto total=double(hullValue)*condition+parts;
    require(std::isfinite(total)&&total<=2.e15,"Invalid hull appraisal");
    return total;
}

json hull_terms(json& world,const Catalog& catalog,const json& command)
{
    require(world.value("npcAuthorityActive",false),"Live NPC authority is required");
    const auto serial=normalized_hull(command.at("hullId"));
    const auto design=command.at("design").get<std::string>();
    const auto market=command.at("market").get<std::string>();
    const auto side=command.at("side").get<std::string>();
    require(side=="Buy"||side=="Sell","Invalid hull trade side");
    if(command.contains("carrierId")) {
        const auto carrier=normalized_hull(command.at("carrierId"));
        require(side=="Buy" && market=="Fleet/"+carrier+"/Squadron Sales/"+design,"Invalid carrier purchase source");
        auto price=catalog.hull_prices.at(design);
        const auto training_price=catalog.carrier_training_prices.find(design);
        if(command.value("trainingPilot",false)&&training_price!=catalog.carrier_training_prices.end())
            price=std::min(price,training_price->second);
        require(price>0&&command.at("expectedTotal").is_number_integer()&&command.at("expectedTotal")==price,"Carrier hull quote changed");
        for(const auto& previous:world.at("externalTrades")) {
            if(previous.contains("carrierId")&&previous.at("hullId")==serial)
                require(previous.at("state")=="Cancelled","Carrier hull is already reserved or sold");
        }
        return {{"market",market},{"owner","NPC/Carrier/"+carrier},{"side",side},{"quantity",1},
            {"hullId",serial},{"design",design},{"carrierId",carrier}};
    }
    const auto& inventory=world.at("inventories").at(market);
    const bool authoredYard=std::any_of(catalog.facilities.begin(),catalog.facilities.end(),[&](const auto& entry){
        const auto& facility=entry.second;
        return facility.kind=="Shipyard" && market==facility.system+"/"+facility.name+"/Output";
    });
    const auto oldProjection=inventory.value("ue",json::object());
    const bool hullStorage=inventory.value("hullStorage",false)||oldProjection.value("bHullStorage",false)||authoredYard;
    require(hullStorage&&inventory.at("active").get<bool>(),"An operational shipyard is required");
    const auto owner=inventory.at("owner").get<std::string>();
    require(owner.starts_with("NPC/"),"NPC dealer required");
    const auto item=catalog.item(design+" assembled hull");
    const auto base=catalog.hull_prices.at(design);
    auto price=base;
    json payload;
    const auto hull=find_hull(world,serial);
    if (side=="Buy") {
        require(hull!=world.at("hullStock").end() && hull->at("inventory")==market && hull->at("design")==design &&
            !hull->contains("escrow"),"Specific hull is not available from this dealer");
        const auto used=hull->find("used");
        if(used!=hull->end())price=std::max(std::int64_t{1},static_cast<std::int64_t>(std::floor(appraised_hull(*used))));
    } else {
        require(hull==world.at("hullStock").end(),"Hull is already held by a dealer");
        // The local gameplay authority supplies condition from its saved pilot record.
        const double condition=command.at("condition");
        require(std::isfinite(condition)&&condition>0&&condition<=1,"Invalid hull condition");
        double appraisal=double(base)*condition;
        if (command.contains("hullData")) {
            payload=command.at("hullData");
            require(payload.is_object()&&payload.dump().size()<=65536&&payload.at("design")==design&&
                normalized_hull(payload.at("hullId"))==serial,"Hull appraisal does not match the offered serial");
            appraisal=appraised_hull(payload);
        }
        price=static_cast<std::int64_t>(std::floor(appraisal*catalog.hull_buyback_percent/100.0));
    }
    require(price>0&&command.at("expectedTotal").is_number_integer()&&command.at("expectedTotal")==price,"Hull quote changed");
    const auto masses=inventory.find("unitMass");
    const auto authored=catalog.goods.at(item).tonnes;
    const auto mass=masses==inventory.end()?authored:masses->value(item,authored);
    json trade={{"market",market},{"owner",owner},{"side",side},{"item",item},{"quantity",1},{"unitTonnes",mass},
        {"hullId",serial},{"design",design}};
    if(side=="Sell") {trade["condition"]=command.at("condition");if(!payload.is_null())trade["hullData"]=std::move(payload);}
    return trade;
}

void set_trade_price(json& trade, std::int64_t unit, int gst)
{
    const auto total = amount(double(unit) * trade.at("quantity").get<double>());
    const std::int64_t denominator = 10000 + gst;
    const auto tax = (total / denominator) * gst + ((total % denominator) * gst) / denominator;
    trade["unitPrice"] = unit;
    trade["totalCredits"] = total;
    trade["baseCredits"] = total - tax;
    trade["taxCredits"] = tax;
}
}
json external_trade(json& world,const Catalog& catalog,const json& command){
    const std::string action=command.at("action"),actor=command.at("actor");
    require(actor.starts_with("Pilot/")&&actor.size()<=128,"Trusted player principal required");
    if(!world.contains("externalTrades"))world["externalTrades"]=json::object();
    auto& trades=world["externalTrades"];
    if(action=="prepare_external_trade" || action=="queue_external_order" || action=="prepare_hull_trade"){
        const std::string id=command.at("tradeId");
        require(!id.empty()&&id.size()<=128&&!trades.contains(id)&&trades.size()<100000,"Invalid, reused or exhausted trade identifier");
        const bool hull=action=="prepare_hull_trade";
        auto trade=hull?hull_terms(world,catalog,command):quote_external_trade(world,catalog,command);
        const auto quote=trade;
        trade.erase("ok");trade.erase("revision");trade.erase("availableQuantity");
        trade["worldId"]=world.value("worldId",std::string());
        trade["tradeId"]=id;
        trade["actor"]=actor;
        if(hull) {
            set_trade_price(trade,command.at("expectedTotal").get<std::int64_t>(),catalog.gst_basis_points);
            if(trade.contains("carrierId")) trade["state"]="Prepared";
            else {
                require(reserve_trade(world,catalog,trade),"NPC hull, budget or storage unavailable");
                auto& stock=world.at("hullStock");
                if(trade.at("side")=="Buy") (*find_hull(world,trade.at("hullId")))["escrow"]=id;
                else stock.push_back({{"id",trade.at("hullId")},{"design",trade.at("design")},{"inventory",trade.at("market")},
                    {"escrow",id},{"pendingSale",true},{"ue",{{"hullId",trade.at("hullId")}}}});
            }
            trade["expiresAt"]=world.at("clock").get<double>()+300;
        } else if (action=="queue_external_order") {
            const auto& limit=command.at("limitPrice");
            std::int64_t unit=0;
            if (limit.is_number_integer()) unit=limit.get<std::int64_t>();
            else if (limit.is_string()) {
                const auto digits=limit.get<std::string>();
                require(!digits.empty()&&digits.size()<=16&&std::all_of(digits.begin(),digits.end(),
                    [](char digit){return digit>='0'&&digit<='9';}),"Order limit must be whole credits");
                unit=std::stoll(digits);
            } else require(false,"Order limit must be whole credits");
            require(unit>0&&unit<9000000000000000LL,"Invalid order limit");
            set_trade_price(trade,unit,catalog.gst_basis_points);
            trade["state"]="Queued";
            trade["escrowConfirmed"]=false;
            trade["expiresAt"]=world.at("clock").get<double>()+86400;
        } else {
            const auto& expected=command.at("expectedTotal");
            std::int64_t expected_total=-1;
            if(expected.is_number_integer())expected_total=expected.get<std::int64_t>();
            else if(expected.is_string()){const auto text=expected.get<std::string>();require(!text.empty()&&text.size()<=16&&std::all_of(text.begin(),text.end(),[](char c){return c>='0'&&c<='9';}),"Invalid whole-credit quote");expected_total=std::stoll(text);}
            require(expected_total==quote.at("totalCredits"),"Price changed; refresh the quote before paying");
            require(reserve_trade(world,catalog,trade),"NPC stock, budget or storage unavailable");
            trade["expiresAt"]=world.at("clock").get<double>()+300;
        }
        trades[id]=std::move(trade);
        return reply(trades[id]);
    }
    const std::string id=command.at("tradeId");require(trades.contains(id),"Unknown trade receipt");auto& trade=trades[id];
    require(trade.at("actor")==actor,"Trade belongs to another player");
    if(action!="cancel_external_trade"&&trade.at("state")=="Prepared"&&trade.value("expiresAt",std::numeric_limits<double>::max())<=world.at("clock").get<double>()){
        auto cancel=command;cancel["action"]="cancel_external_trade";
        return external_trade(world,catalog,cancel);
    }
    if(action=="external_trade_status")return reply(trade);
    if (action=="arm_external_order") {
        require(trade.at("state")=="Queued","Order is no longer waiting for confirmation");
        require(command.at("playerEscrowId")==id,"Durable player escrow reference required before matching");
        trade["escrowConfirmed"]=true;
        return reply(trade);
    }
    require(action=="settle_external_trade"||action=="cancel_external_trade","Unsupported external trade action");
    if (trade.at("state")=="Queued") {
        require(action=="cancel_external_trade","Queued order has not matched yet");
        trade["state"]="Cancelled";
        trade["cancellationReason"]="Queued order cancelled";
        return reply(trade);
    }
    if(trade.at("state")!="Prepared")return reply(trade); // Terminal receipts never exchange twice.
    if(trade.contains("carrierId")) {
        if(action=="cancel_external_trade") {
            trade["state"]="Cancelled";
            return reply(trade);
        }
        require(command.at("playerEscrowId")==id,"Durable carrier purchase escrow required");
        credit(world["wallets"],trade.at("owner"),trade.at("baseCredits"));
        credit(world["wallets"],"Treasury",trade.at("taxCredits"));
        trade["state"]="Committed";
        world["events"].push_back({{"type","ExternalTradeCommitted"},{"tradeId",id},{"actor",actor},{"at",world.at("clock")}});
        return reply(trade);
    }
    auto& inv=world["inventories"][trade.at("market").get<std::string>()];const std::string item=trade.at("item"),owner=trade.at("owner");
    const double count=trade.at("quantity"),mass=count*trade.at("unitTonnes").get<double>();const bool buy=trade.at("side")=="Buy";
    const bool hullTrade=trade.contains("hullId");
    if(hullTrade) {
        const auto row=find_hull(world,trade.at("hullId"));
        require(row!=world.at("hullStock").end() && row->value("escrow",std::string())==id,"Hull reservation changed");
    }
    if(action=="cancel_external_trade"){
        if(hullTrade) {
            auto row=find_hull(world,trade.at("hullId"));
            if(buy) row->erase("escrow"); else world["hullStock"].erase(row);
        }
        if(buy)inv["reservedPickup"][item]=std::max(0.0,inv["reservedPickup"].value(item,0.0)-count);
        else{inv["reservedOutput"]=std::max(0.0,inv["reservedOutput"].get<double>()-mass);credit(world["wallets"],owner,trade.at("totalCredits"));}
        trade["state"]="Cancelled";trade["cancellationReason"]=trade.value("expiresAt",std::numeric_limits<double>::max())<=world.at("clock").get<double>()?"Expired":"Cancelled by player";return reply(trade);
    }
    require(command.at("playerEscrowId")==id,"Durable player escrow reference required before settlement");
    require(inv.at("active").get<bool>(),"NPC inventory unavailable; trade remains prepared for recovery");
    if(buy){
        require(inv["stock"].value(item,0.0)+epsilon>=count&&inv["reservedPickup"].value(item,0.0)+epsilon>=count,"Reserved NPC stock changed");
        inv["stock"][item]=std::max(0.0,inv["stock"].value(item,0.0)-count);inv["reservedPickup"][item]=std::max(0.0,inv["reservedPickup"].value(item,0.0)-count);
        credit(world["wallets"],owner,trade.at("baseCredits"));
    }else{
        require(used(inv,catalog)+count*trade.at("unitTonnes").get<double>()<=inv["capacity"].get<double>()+epsilon,"NPC output capacity changed");
        inv["reservedOutput"]=std::max(0.0,inv["reservedOutput"].get<double>()-mass);inv["stock"][item]=inv["stock"].value(item,0.0)+count;
    }
    if(hullTrade) {
        auto row=find_hull(world,trade.at("hullId"));
        if(buy) world["hullStock"].erase(row);
        else {
            row->erase("escrow");row->erase("pendingSale");
            (*row)["condition"]=trade.at("condition");
            if(trade.contains("hullData"))(*row)["used"]=trade.at("hullData");
        }
    }
    credit(world["wallets"],"Treasury",trade.at("taxCredits"));trade["state"]="Committed";
    world["events"].push_back({{"type","ExternalTradeCommitted"},{"tradeId",id},{"actor",actor},{"at",world.at("clock")}});
    return reply(trade);
}
void expire_external_trades(json& world,const Catalog& catalog){
    if(!world.contains("externalTrades"))return;
    const double now=world.at("clock");
    for (auto& [id,trade] : world["externalTrades"].items()) {
        const auto state=trade.at("state");
        if (state!="Prepared" && state!="Queued") continue;
        if (trade.value("expiresAt",std::numeric_limits<double>::max())<=now) {
            external_trade(world,catalog,{{"action","cancel_external_trade"},{"tradeId",id},{"actor",trade.at("actor")}});
            continue;
        }
        if (state!="Queued" || !trade.value("escrowConfirmed",false)) continue;
        const auto market=trade.at("market").get<std::string>(), item=trade.at("item").get<std::string>();
        const auto price=external_unit_price(world,catalog,market,item);
        const auto limit=trade.at("unitPrice").get<std::int64_t>();
        const bool crosses=trade.at("side")=="Buy" ? price<=limit : price>=limit;
        if (crosses) reserve_trade(world,catalog,trade);
    }
}
}
