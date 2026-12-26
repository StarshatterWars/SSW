#pragma once
#include "CoreMinimal.h"
#include "SSWElementDoctrine.generated.h"

// Per-mission settings. Do not mutate global designs or difficulty defaults.
USTRUCT(BlueprintType)
struct FSSWElementDoctrine
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 DetectionMs = -1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 TargetingMs = -1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 EvasionMs = -1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 InitialEMCON = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 FighterReleasePercent = -1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 CapitalReleasePercent = -1;

    static uint32 Delay(int32 Setting, uint32 DefaultMs)
    {
        return Setting < 0 ? DefaultMs : uint32(FMath::Min(Setting,60000));
    }
    bool AllowsRelease(bool Capital, double DistanceSquared, double MaxRange) const
    {
        const int32 Percent=Capital ? CapitalReleasePercent : FighterReleasePercent;
        if (Percent < 0) return true;
        return Percent>0 && MaxRange>0. && DistanceSquared<=FMath::Square(MaxRange*(.01*FMath::Min(Percent,100)));
    }
};
