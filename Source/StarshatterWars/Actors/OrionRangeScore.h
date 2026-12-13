#pragma once

#include "CoreMinimal.h"
#include "Engine/HitResult.h"
#include "GameFramework/Actor.h"
#include "OrionRangeScore.generated.h"

class AOrionRangeTarget;
class UTextRenderComponent;
class UStaticMeshComponent;
class UStarshatterPlayerSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOrionRangeScoreChanged, int32, Shots, int32, Hits, int32, Score);

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionRangeScore : public AActor
{
    GENERATED_BODY()

public:
    AOrionRangeScore();
    bool IsComplete() const { return Shots >= ShotsPerRound; }
    bool HasUnclaimedScore() const { return IsComplete() && Score > 0 && RoundReceipt.IsValid(); }
    bool AcceptsAim(FVector Direction) const;
    static AOrionRangeScore* FindFiringLane(const APawn& Pilot);

protected:
    virtual void BeginPlay() override;

public:
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Orion|Range")
    TObjectPtr<AOrionRangeTarget> LaneTarget;

    UPROPERTY(BlueprintReadOnly, Category = "Orion|Range")
    int32 Shots = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Orion|Range")
    int32 Hits = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Orion|Range")
    int32 Score = 0;

    UPROPERTY(BlueprintAssignable, Category = "Orion|Range")
    FOrionRangeScoreChanged OnScoreChanged;

    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    void ResetScore();

    /** Call once per resolved shot. A default hit result counts as a miss. */
    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    void RecordShot(const FHitResult& Impact);

    UFUNCTION(BlueprintPure, Category = "Orion|Range")
    int32 GetRedeemableCredits() const;

    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    bool RedeemRound();
    bool RedeemRoundFor(UStarshatterPlayerSubsystem& Players);

private:
    static constexpr int32 ShotsPerRound = 10;
    static constexpr int32 PointsPerCredit = 10;
    void PublishScore();

    UPROPERTY(VisibleAnywhere, Category = "Orion|Range")
    TObjectPtr<UTextRenderComponent> Scoreboard;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Range")
    TObjectPtr<UStaticMeshComponent> ScoreboardHousing;

    FGuid RoundReceipt;
    bool bRedeemed = false;
};
