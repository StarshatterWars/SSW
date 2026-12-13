#include "OrionRangeScore.h"

#include "OrionRangeTarget.h"

#include "../AIAgent/TransactionAI.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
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
    ScoreboardHousing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ScoreboardHousing"));
    ScoreboardHousing->SetupAttachment(GetRootComponent());
    ScoreboardHousing->SetRelativeLocation(FVector(85, 0, 183));
    ScoreboardHousing->SetRelativeScale3D(FVector(.08, 1.25, .68));
    ScoreboardHousing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ScoreboardHousing->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    ScoreboardHousing->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Models/Orion/Bridge/M_OrionCommandGunmetal.M_OrionCommandGunmetal")));
    Scoreboard->SetRelativeLocation(FVector(80, 0, 211));
    Scoreboard->SetRelativeRotation(FRotator(0, 180, 0));
    Scoreboard->SetHorizontalAlignment(EHTA_Center);
    Scoreboard->SetWorldSize(7.f);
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
        : HasUnclaimedScore() ? INVTEXT("E  RECORD ROUND")
        : bRedeemed ? INVTEXT("RECORDED  |  E  NEW ROUND") : INVTEXT("E  NEW ROUND");

    TArray<FString> TopScores;
    if (const UGameInstance* Game = GetGameInstance())
        if (const auto* Players = Game->GetSubsystem<UStarshatterPlayerSubsystem>(); Players && Players->HasLoaded())
            for (const int32 Entry : Players->GetPlayerInfo().OrionGroposTopScores)
                TopScores.Add(FText::AsNumber(Entry).ToString());
    const FText Best = TopScores.IsEmpty() ? INVTEXT("NO RECORDED ROUNDS")
        : FText::FromString(FString::Join(TopScores, TEXT("  /  ")));

    Scoreboard->SetText(FText::Format(INVTEXT("GROPOS RANGE\nSHOTS {0}/{1}   HITS {2}   SCORE {3}\nPERSONAL TOP SCORES\n{4}\n{5}"),
        FText::AsNumber(Shots), FText::AsNumber(ShotsPerRound), FText::AsNumber(Hits), FText::AsNumber(Score), Best, Hint));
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
    if (!HasUnclaimedScore() || !Players.HasLoaded())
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
    if (Credits > 0 && !TransactionAI::ReconcileExternalBalance(Ledger, FEconomyLedger::Pilot(), Balance + Credits,
        TEXT("Orion range qualification"), TEXT("Orion training range"), EWalletTransactionCategory::MissionReward,
        RoundReceipt, RoundReceipt))
    {
        return false;
    }

    auto& TopScores = Players.GetMutablePlayerInfo().OrionGroposTopScores;
    const TArray<int32> PreviousScores = TopScores;
    TopScores.Add(Score);
    TopScores.Sort(TGreater<int32>());
    if (TopScores.Num() > 5)
        TopScores.SetNum(5);

    if (!Players.SaveActivePlayerProgress())
    {
        Ledger = MoveTemp(Before);
        TopScores = PreviousScores;
        return false;
    }

    RoundReceipt.Invalidate();
    bRedeemed = true;
    for (TActorIterator<AOrionRangeScore> It(GetWorld()); It; ++It)
        It->PublishScore();
    return true;
}
