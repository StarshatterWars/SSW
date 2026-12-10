#include "OrionRangeScore.h"

#include "OrionRangeTarget.h"

#include "../AIAgent/TransactionAI.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Engine/GameInstance.h"

void AOrionRangeScore::ResetScore()
{
    RoundReceipt.Invalidate();
    Shots = 0;
    Hits = 0;
    Score = 0;
    OnScoreChanged.Broadcast(Shots, Hits, Score);
}

void AOrionRangeScore::RecordShot(const FHitResult& Impact)
{
    if (Shots >= ShotsPerRound)
    {
        return;
    }

    if (!RoundReceipt.IsValid())
    {
        RoundReceipt = FGuid::NewGuid();
    }

    ++Shots;

    if (LaneTarget && Impact.bBlockingHit && Impact.GetActor() == LaneTarget)
    {
        const int32 Points = LaneTarget->GetHitPoints(Impact);
        if (Points > 0)
        {
            ++Hits;
            Score += Points;
        }
    }

    OnScoreChanged.Broadcast(Shots, Hits, Score);
}

int32 AOrionRangeScore::GetRedeemableCredits() const
{
    return Shots == ShotsPerRound && RoundReceipt.IsValid() ? Score / PointsPerCredit : 0;
}

bool AOrionRangeScore::RedeemRound()
{
    const int32 Credits = GetRedeemableCredits();
    UGameInstance* Game = GetGameInstance();
    auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (Credits <= 0 || GetNetMode() != NM_Standalone || !Players || !Players->HasLoaded())
    {
        return false;
    }

    FEconomyState& Ledger = Players->GetEconomy();
    const int64 Balance = TransactionAI::Balance(Ledger);
    if (Ledger.CommittedTransactions.Contains(RoundReceipt) || Balance < 0 || Balance > MAX_int64 - Credits)
    {
        return false;
    }

    FEconomyState Before = Ledger;
    if (!TransactionAI::ReconcileExternalBalance(Ledger, FEconomyLedger::Pilot(), Balance + Credits,
        TEXT("Orion range qualification"), TEXT("Orion training range"), EWalletTransactionCategory::MissionReward,
        RoundReceipt, RoundReceipt))
    {
        return false;
    }

    if (!Players->SavePlayer(true))
    {
        Ledger = MoveTemp(Before);
        return false;
    }

    RoundReceipt.Invalidate();
    OnScoreChanged.Broadcast(Shots, Hits, Score);
    return true;
}
