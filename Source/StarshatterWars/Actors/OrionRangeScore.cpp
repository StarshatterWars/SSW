#include "OrionRangeScore.h"

#include "OrionRangeTarget.h"

#include "../AIAgent/TransactionAI.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Components/SceneComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"

AOrionRangeScore::AOrionRangeScore()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("LaneOrigin")));
    Scoreboard = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Scoreboard"));
    Scoreboard->SetupAttachment(GetRootComponent());
    Scoreboard->SetRelativeLocation(FVector(85, 0, 205));
    Scoreboard->SetRelativeRotation(FRotator(0, 180, 0));
    Scoreboard->SetHorizontalAlignment(EHTA_Center);
    Scoreboard->SetWorldSize(12.f);
    Scoreboard->SetTextRenderColor(FColor(125, 225, 245));
}

void AOrionRangeScore::BeginPlay()
{
    Super::BeginPlay();
    PublishScore();
}

AOrionRangeScore* AOrionRangeScore::FindFiringLane(const APawn& Pilot)
{
    AOrionRangeScore* Closest = nullptr;
    double ClosestDistance = FMath::Square(110.0);
    for (TActorIterator<AOrionRangeScore> It(Pilot.GetWorld()); It; ++It)
    {
        const double Distance = FVector::DistSquaredXY(Pilot.GetActorLocation(), It->GetActorLocation());
        if (It->LaneTarget && Distance < ClosestDistance && FMath::Abs(Pilot.GetActorLocation().Z - It->GetActorLocation().Z) < 175.0)
        {
            Closest = *It;
            ClosestDistance = Distance;
        }
    }
    return Closest;
}

bool AOrionRangeScore::AcceptsAim(FVector Direction) const
{
    return LaneTarget && !IsComplete() && HasAuthority()
        && FVector::DotProduct(Direction, GetActorForwardVector()) >= 0.7;
}
void AOrionRangeScore::PublishScore()
{
    const FText Hint = !IsComplete() ? INVTEXT("LMB  TRAINING SHOT")
        : GetRedeemableCredits() > 0 ? INVTEXT("E  CLAIM CREDITS")
        : bRedeemed ? INVTEXT("PAID  |  E  NEW ROUND") : INVTEXT("E  NEW ROUND");
    Scoreboard->SetText(FText::Format(INVTEXT("GROPOS RANGE\nSHOTS {0}/{1}   HITS {2}   SCORE {3}\n{4}"),
        FText::AsNumber(Shots), FText::AsNumber(ShotsPerRound), FText::AsNumber(Hits), FText::AsNumber(Score), Hint));
    OnScoreChanged.Broadcast(Shots, Hits, Score);
}

void AOrionRangeScore::ResetScore()
{
    RoundReceipt.Invalidate();
    bRedeemed = false;
    Shots = 0;
    Hits = 0;
    Score = 0;
    PublishScore();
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
    PublishScore();
}

int32 AOrionRangeScore::GetRedeemableCredits() const
{
    return Shots == ShotsPerRound && RoundReceipt.IsValid() ? Score / PointsPerCredit : 0;
}

bool AOrionRangeScore::RedeemRound()
{
    UGameInstance* Game = GetGameInstance();
    auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    return GetNetMode() == NM_Standalone && Players && RedeemRoundFor(*Players);
}

bool AOrionRangeScore::RedeemRoundFor(UStarshatterPlayerSubsystem& Players)
{
    const int32 Credits = GetRedeemableCredits();
    if (Credits <= 0 || !Players.HasLoaded())
    {
        return false;
    }

    FEconomyState& Ledger = Players.GetEconomy();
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

    if (!Players.SaveActivePlayerProgress())
    {
        Ledger = MoveTemp(Before);
        return false;
    }

    RoundReceipt.Invalidate();
    bRedeemed = true;
    PublishScore();
    return true;
}
