#include "EconomyOwnership.h"
#include "GameStructs_economy.h"
#include "EconomyRuntime.h"
#include "EconomyAI.h"
namespace SSWEconomyOwnership
{
bool IsNpcOwner(const FEconomyState& State,FName Owner)
{return Owner==FEconomyRuntime::IndustryOwner()&&!FEconomyLedger::IsPlayerOwner(State,Owner);}
namespace
{
bool IsProjectedKey(FName Key)
{
    // The gameplay fleet owns the physical squadron slots. The economy server settles their sale.
    const auto Name=Key.ToString();
    return
        !Name.StartsWith(TEXT("Fuel/Service/")) &&
        !(Name.StartsWith(TEXT("Fleet/"))&&Name.Contains(TEXT("/Squadron Sales/")));
}
bool IsProjectedInventory(const FEconomyState& State,FName Key,const FEconomyInventory& Inventory)
{
    return IsNpcOwner(State,Inventory.Owner)&&IsProjectedKey(Key);
}
TSet<FName> Accounts(const FEconomyState& State)
{
    TSet<FName> Result;
    for(const auto& Pair:State.Inventories)if(IsProjectedInventory(State,Pair.Key,Pair.Value))
    {
        Result.Add(Pair.Value.Owner);
        Result.Add(Pair.Value.TradingOwner.IsNone()?EconomyAI::NPCAccount(Pair.Key):Pair.Value.TradingOwner);
        Result.Add(FName(*(TEXT("Residents/")+Pair.Value.System.ToString())));
    }
    for(auto It=Result.CreateIterator();It;++It)if(FEconomyLedger::IsPlayerOwner(State,*It))It.RemoveCurrent();
    return Result;
}
}
FEconomyState ExtractNpc(const FEconomyState& Source)
{
    FEconomyState Out;const auto OwnedAccounts=Accounts(Source);
    for(const auto& P:Source.Inventories)if(IsProjectedInventory(Source,P.Key,P.Value))Out.Inventories.Add(P.Key,P.Value);
    for(const auto& P:Source.Wallets)if(OwnedAccounts.Contains(P.Key))Out.Wallets.Add(P.Key,P.Value);
    for(const auto& P:Source.Reservations)if(IsNpcOwner(Source,P.Value.Owner)&&Out.Inventories.Contains(P.Value.Inventory))Out.Reservations.Add(P.Key,P.Value);
    for(const auto& Job:Source.Jobs)if(IsNpcOwner(Source,Job.Owner))Out.Jobs.Add(Job);
    for(const auto& P:Source.Blueprints)if(IsNpcOwner(Source,P.Value.Owner))Out.Blueprints.Add(P.Key,P.Value);
    for(const auto& P:Source.MarketOrders)if(IsNpcOwner(Source,P.Value.Owner))Out.MarketOrders.Add(P.Key,P.Value);
    for(const auto& P:Source.SerializedHulls)if(!P.Value.bWithdrawn&&Out.Inventories.Contains(P.Value.Inventory))
    {Out.SerializedHulls.Add(P.Key,P.Value);if(const auto* Used=Source.UsedHullStock.Find(P.Key))Out.UsedHullStock.Add(P.Key,*Used);}
    Out.IndustryPolicies=Source.IndustryPolicies;Out.RecipeActivities=Source.RecipeActivities;
    Out.BackgroundOreRemaining=Source.BackgroundOreRemaining;Out.BackgroundMineDeadlines=Source.BackgroundMineDeadlines;Out.BackgroundMineLastCycle=Source.BackgroundMineLastCycle;
    Out.NextBackgroundMineAt=Source.NextBackgroundMineAt;Out.LastBackgroundMineAt=Source.LastBackgroundMineAt;
    Out.NextRegionalPriceAt=Source.NextRegionalPriceAt;Out.LastRegionalPriceAt=Source.LastRegionalPriceAt;
    Out.RegionalMarkets=Source.RegionalMarkets;Out.EconomyClockSeconds=Source.EconomyClockSeconds;
    Out.EconomyStepSeconds=Source.EconomyStepSeconds;Out.NPCIncomeSeconds=Source.NPCIncomeSeconds;
    Out.OfflineFacilities=Source.OfflineFacilities;Out.GroundFactories=Source.GroundFactories;
    // Pilot contracts, journal/receipts, licenses, equipment, repairs and hull ownership are not imported.
    return Out;
}
bool MatchesNpc(const FEconomyState& A,const FEconomyState& B)
{
    const auto Left=ExtractNpc(A),Right=ExtractNpc(B);
    return FEconomyState::StaticStruct()->CompareScriptStruct(&Left,&Right,0);
}
FInventoryIndex::FInventoryIndex(const FEconomyState& Local)
{
    bIndustryOwned=IsNpcOwner(Local,FEconomyRuntime::IndustryOwner());
    Rows.Reserve(Local.Inventories.Num());
    for(const auto& P:Local.Inventories)
        Rows.Add(FIdentity{P.Key,P.Value.Owner,P.Value.TradingOwner,P.Value.System});
}
void FInventoryIndex::Classify()
{
    const FName Industry=FEconomyRuntime::IndustryOwner();
    Projected.Reserve(Rows.Num());
    TSet<FName> Systems;
    for(const auto& Row:Rows)
    {
        if(!bIndustryOwned||Row.Owner!=Industry||!IsProjectedKey(Row.Key))
        {
            Retained.Add(Row.Key);
            continue;
        }
        Projected.Add(Row.Key);
        Accounts.Add(Industry);
        Accounts.Add(Row.TradingOwner.IsNone()?EconomyAI::NPCAccount(Row.Key):Row.TradingOwner);
        Systems.Add(Row.System);
    }
    for(FName System:Systems)Accounts.Add(FName(*(TEXT("Residents/")+System.ToString())));
}
bool FInventoryIndex::Matches(const FEconomyState& Local) const
{
    if(Rows.Num()!=Local.Inventories.Num()||bIndustryOwned!=IsNpcOwner(Local,FEconomyRuntime::IndustryOwner()))return false;
    int32 I=0;
    for(const auto& P:Local.Inventories)
    {
        const auto& R=Rows[I++];
        if(R.Key!=P.Key||R.Owner!=P.Value.Owner||R.TradingOwner!=P.Value.TradingOwner||R.System!=P.Value.System)return false;
    }
    return true;
}
void RemoveRemoteSnapshot(FEconomyState& Copy)
{
    // An offline economy has no other authority and must remain self-contained.
    if (Copy.NpcAuthorityWorldId.IsEmpty()) return;
    const auto Mine=[&](FName Account){return FEconomyLedger::IsPlayerOwner(Copy,Account);};
    const auto Filter=[](auto& Map,auto Keep)
    {
        for(auto It=Map.CreateIterator();It;++It)
            if(!Keep(It.Key(),It.Value())) It.RemoveCurrent();
        Map.Compact();
    };
    const auto Owned=[&](const auto&,const auto& Value){return Mine(Value.Owner);};
    Filter(Copy.Inventories,Owned);
    Filter(Copy.Wallets,[&](FName Key,int64){return Mine(Key);});
    Filter(Copy.Reservations,Owned);
    Filter(Copy.Blueprints,Owned);
    Filter(Copy.BlueprintReceipts,[&](FGuid Key,FGuid){return Copy.Blueprints.Contains(Key);});
    Filter(Copy.MarketOrders,Owned);
    Filter(Copy.MiningLeases,[&](FName,const auto& Lease){return Mine(Lease.Claimant);});
    Filter(Copy.MiningDrones,[&](FName Key,const auto&){return Copy.Inventories.Contains(Key);});
    Filter(Copy.MiningOptics,[&](FName Key,const auto&){
        FString Hold;
        return Copy.Inventories.Contains(Key) || (Key.ToString().Split(TEXT("/Optics/"),&Hold,nullptr) &&
            Copy.Inventories.Contains(FName(*Hold)));
    });
    Filter(Copy.Contracts,[&](FName,const auto& C){
        return Mine(C.Issuer)||Mine(C.Acceptor)||Mine(C.HighBidder)||Mine(C.Terms.AssignedToId);
    });
    Filter(Copy.SerializedHulls,[&](FGuid,const auto& Hull){
        return Copy.Inventories.Contains(Hull.Inventory) || (Hull.bWithdrawn && Copy.HullPurchaseReceipts.Contains(Hull.SoldReceipt));
    });
    Filter(Copy.UsedHullStock,[&](FGuid Id,const auto&){return Copy.SerializedHulls.Contains(Id);});
    Copy.Jobs.RemoveAll([&](const auto& Job){return !Mine(Job.Owner);});
    Copy.Journal.RemoveAll([&](const FEconomyTransaction& T){
        if(Mine(T.From)||Mine(T.To)) return false;
        for(const auto& Pair:T.WalletDeltas) if(Mine(Pair.Key)) return false;
        return true;
    });
    for(auto& T:Copy.Journal)
    {
        const auto Personal=[&](FName Key,int64){return Mine(Key);};
        Filter(T.WalletBalancesAfter,Personal);
        Filter(T.WalletDeltas,Personal);
    }
    // Preserve outstanding trade/repair obligations and replay protection with
    // the balance. The service supplies the shared economy on reconnect.
    Copy.RegionalMarkets.Reset(); Copy.IndustryPolicies.Reset(); Copy.RecipeActivities.Reset();
    Copy.BackgroundOreRemaining.Reset(); Copy.BackgroundMineDeadlines.Reset(); Copy.BackgroundMineLastCycle.Reset();
    Copy.OfflineFacilities.Reset(); Copy.GroundFactories.Reset();
    for(auto It=Copy.InitializedMarkets.CreateIterator();It;++It) if(*It!=FName(TEXT("Career starting grant"))) It.RemoveCurrent();
}
void ApplyNpcProjection(FEconomyState& Local,const FEconomyState& Remote)
{
    FInventoryIndex Index(Local);
    Index.Classify();
    ApplyFilteredNpc(Local,ExtractNpc(Remote),Index);
}
void ApplyFilteredNpc(FEconomyState& Local,FEconomyState&& Incoming,const FInventoryIndex& Index)
{
    const auto& PriorNpcInventories=Index.Projected;
    for(FName Key:Index.Retained)
        Incoming.Inventories.Add(Key,MoveTemp(Local.Inventories.FindChecked(Key)));
    Swap(Local.Inventories,Incoming.Inventories);
    Incoming.Wallets.Remove(FEconomyLedger::Pilot());
    for(FName Id:Local.PlayerAccounts)Incoming.Wallets.Remove(Id);
    for(const auto& P:Local.Wallets)
        if(FEconomyLedger::IsPlayerOwner(Local,P.Key)||(!Index.Accounts.Contains(P.Key)&&!Incoming.Wallets.Contains(P.Key)))
            Incoming.Wallets.Add(P.Key,P.Value);
    Swap(Local.Wallets,Incoming.Wallets);
    for(auto& P:Local.Reservations)
        if(!PriorNpcInventories.Contains(P.Value.Inventory)||!IsNpcOwner(Local,P.Value.Owner))
            Incoming.Reservations.Add(P.Key,MoveTemp(P.Value));
    Swap(Local.Reservations,Incoming.Reservations);
    Local.Jobs.RemoveAll([&](const auto& Job){return IsNpcOwner(Local,Job.Owner);});
    TSet<FGuid> JobIds;
    JobIds.Reserve(Local.Jobs.Num()+Incoming.Jobs.Num());
    for(const auto& Job:Local.Jobs)JobIds.Add(Job.Id);
    for(auto& Job:Incoming.Jobs)
    {
        bool bDuplicate=false;
        JobIds.Add(Job.Id,&bDuplicate);
        if(!bDuplicate)Local.Jobs.Add(MoveTemp(Job));
    }
    for(auto& P:Local.Blueprints)
        if(!IsNpcOwner(Local,P.Value.Owner))Incoming.Blueprints.Add(P.Key,MoveTemp(P.Value));
    for(auto& P:Local.MarketOrders)
        if(!IsNpcOwner(Local,P.Value.Owner))Incoming.MarketOrders.Add(P.Key,MoveTemp(P.Value));
    for(auto& P:Local.UsedHullStock)
    {
        const auto* Hull=Local.SerializedHulls.Find(P.Key);
        if(!Hull||Hull->bWithdrawn||!PriorNpcInventories.Contains(Hull->Inventory))
            Incoming.UsedHullStock.Add(P.Key,MoveTemp(P.Value));
    }
    for(auto& P:Local.SerializedHulls)
        if(P.Value.bWithdrawn||!PriorNpcInventories.Contains(P.Value.Inventory))
            Incoming.SerializedHulls.Add(P.Key,MoveTemp(P.Value));
    Swap(Local.Blueprints,Incoming.Blueprints);
    Swap(Local.MarketOrders,Incoming.MarketOrders);
    Swap(Local.SerializedHulls,Incoming.SerializedHulls);
    Swap(Local.UsedHullStock,Incoming.UsedHullStock);
    Swap(Local.IndustryPolicies,Incoming.IndustryPolicies);
    Swap(Local.RecipeActivities,Incoming.RecipeActivities);
    Swap(Local.OfflineFacilities,Incoming.OfflineFacilities);
    Swap(Local.GroundFactories,Incoming.GroundFactories);
    Local.EconomyClockSeconds=Incoming.EconomyClockSeconds;
    Swap(Local.RegionalMarkets,Incoming.RegionalMarkets);
    Swap(Local.BackgroundOreRemaining,Incoming.BackgroundOreRemaining);
    Swap(Local.BackgroundMineDeadlines,Incoming.BackgroundMineDeadlines);
    Swap(Local.BackgroundMineLastCycle,Incoming.BackgroundMineLastCycle);
    Local.NextBackgroundMineAt=Incoming.NextBackgroundMineAt;Local.LastBackgroundMineAt=Incoming.LastBackgroundMineAt;
    Local.NextRegionalPriceAt=Incoming.NextRegionalPriceAt;Local.LastRegionalPriceAt=Incoming.LastRegionalPriceAt;
    // Clock, policy and facility lifecycle activation belong to the verified connection/handoff, not a display merge.
}
}
