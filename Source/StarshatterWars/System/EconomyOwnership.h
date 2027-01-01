#pragma once
#include "CoreMinimal.h"
struct FEconomyState;
namespace SSWEconomyOwnership
{
    // Deliberate allowlist. Unrecognized owners stay in their existing domain.
    bool IsNpcOwner(const FEconomyState&,FName Owner);
    bool MatchesNpc(const FEconomyState&,const FEconomyState&);
    // Only on a detached save copy. LocalGameState keeps the full economy checkpoint.
    void RemoveRemoteSnapshot(FEconomyState& Copy);
    FEconomyState ExtractNpc(const FEconomyState&);
    // Plain identities only. Quantities, receipts and player transactions remain live.
    struct FInventoryIndex
    {
        struct FIdentity { FName Key,Owner,TradingOwner,System; };
        TArray<FIdentity> Rows;
        TSet<FName> Accounts,Projected;
        TArray<FName> Retained;
        bool bIndustryOwned=false;
        explicit FInventoryIndex(const FEconomyState& Local);
        void Classify();
        bool Matches(const FEconomyState& Local) const;
    };
    // Replaces only the explicitly NPC-owned projection. Player assets/receipts are retained.
    // Only accepts the output of ExtractNpc, prepared on a worker.
    void ApplyFilteredNpc(FEconomyState& PlayerView,FEconomyState&& Filtered,const FInventoryIndex& Index);
    void ApplyNpcProjection(FEconomyState& PlayerView,const FEconomyState& NpcView);
}
