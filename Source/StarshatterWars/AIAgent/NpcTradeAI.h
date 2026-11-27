#pragma once
#include "GameStructs_economy.h"
struct FS_PlayerGameInfo;
namespace NpcTradeAI
{
    // Persist must save this exact live player state; failure rolls back the entire local change.
    bool Stage(FEconomyState&,const FNpcTradeReceipt&,TFunctionRef<bool()> Persist,FText&,int64 OrderLimit=0);
    bool Resolve(FEconomyState&,FGuid Receipt,bool bServerCommitted,TFunctionRef<bool()> Persist,FText&);
    bool StageHull(FS_PlayerGameInfo&,const FNpcTradeReceipt&,TFunctionRef<bool()> Persist,FText&);
    bool ResolveHull(FS_PlayerGameInfo&,FGuid,bool Committed,TFunctionRef<bool()> Persist,FText&);
    bool StageIndustry(FEconomyState&,const FIndustryJob&,FName System,double Capacity,TFunctionRef<bool()> Persist,FText&);
    bool ResolveIndustry(FEconomyState&,FGuid,bool Completed,TFunctionRef<bool()> Persist,FText&);
    bool HasPending(const FEconomyState&);
    FName Escrow(FGuid);
}
