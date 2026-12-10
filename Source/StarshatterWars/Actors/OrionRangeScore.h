#pragma once

#include "CoreMinimal.h"
#include "Engine/HitResult.h"
#include "GameFramework/Actor.h"
#include "OrionRangeScore.generated.h"

class AOrionRangeTarget;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOrionRangeScoreChanged, int32, Shots, int32, Hits, int32, Score);

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionRangeScore : public AActor
{
    GENERATED_BODY()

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

private:
    static constexpr int32 ShotsPerRound = 10;
    static constexpr int32 PointsPerCredit = 10;
    FGuid RoundReceipt;
};
