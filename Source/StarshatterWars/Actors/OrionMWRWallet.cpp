#include "OrionMWRWallet.h"
#include "../AIAgent/TransactionAI.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

bool FOrionMWRWallet::Bind(UWorld* World,FName Label)
{
    Owner.Reset();
    if (!World || World->GetNetMode()!=NM_Standalone || !World->GetGameInstance() ||
        World->GetMapName().EndsWith(TEXT("Entry"))) return false;
    auto* Users=World->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!Users || !Users->HasLoaded()) return false;
    Owner=Users;
    Slot=Users->GetActiveSavedPlayerSlot();
    Game=Label;
    Receipt=FGuid::NewGuid();
    return Balance()>=0;
}

int64 FOrionMWRWallet::Balance() const
{
    auto* Users=Owner.Get();
    if (!Users || !Users->HasLoaded() || Users->GetActiveSavedPlayerSlot()!=Slot) return -1;
    return TransactionAI::Balance(Users->GetEconomy());
}

bool FOrionMWRWallet::Apply(FEconomyState& State,FName Label,int64 Delta,FGuid Id,TFunctionRef<bool()> Save)
{
    const int64 Before=TransactionAI::Balance(State);
    if (!Id.IsValid() || Label.IsNone() || Before<0) return false;
    if (!Delta || State.CommittedTransactions.Contains(Id)) return true;
    if (Delta < -Before || Delta>MAX_int64-Before) return false;
    FEconomyState Previous=State;
    if (TransactionAI::ReconcileExternalBalance(State,FEconomyLedger::Pilot(),Before+Delta,
        Label,TEXT("Alliance MWR"),EWalletTransactionCategory::General,Id,Id) && Save()) return true;
    State=MoveTemp(Previous);
    return false;
}

bool FOrionMWRWallet::Post(int64 Delta)
{
    if (Balance()<0) return false;
    auto* Users=Owner.Get();
    if (!Apply(Users->GetEconomy(),Game,Delta,Receipt,[Users]{return Users->SaveActivePlayerProgress();})) return false;
    Receipt=FGuid::NewGuid();
    return true;
}
