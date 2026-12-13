#pragma once
#include "CoreMinimal.h"

class UStarshatterPlayerSubsystem;
struct FEconomyState;

// One receipt per settlement. Practice and editor reviews never acquire a wallet.
struct FOrionMWRWallet
{
    TWeakObjectPtr<UStarshatterPlayerSubsystem> Owner;
    FString Slot;
    FName Game;
    FGuid Receipt;
    int64 Balance() const;
    bool Bind(UWorld* World, FName Label);
    bool Post(int64 Delta);
    static bool Apply(FEconomyState& State,FName Label,int64 Delta,FGuid Id,TFunctionRef<bool()> Save);
};
