#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NpcPilotActor.generated.h"

UENUM(BlueprintType)
enum class ENpcPilotRating : uint8
{
    Green,
    Regular,
    Veteran,
    Ace
};

/** Runtime representation of an Orion roster pilot assigned to a fighter. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API ANpcPilotActor : public AActor
{
    GENERATED_BODY()

public:
    ANpcPilotActor();
    void Initialize(FName InCallsign);

    UFUNCTION(BlueprintPure, Category = "Pilot")
    FName GetCallsign() const { return Callsign; }

    UFUNCTION(BlueprintPure, Category = "Pilot")
    int32 GetRecordedSorties() const;

    UFUNCTION(BlueprintPure, Category = "Pilot")
    TSoftClassPtr<class ANpcPilotCharacter> GetOnFootCharacterClass() const;

    UFUNCTION(BlueprintPure, Category = "Pilot")
    ENpcPilotRating GetCombatRating() const;

    static ENpcPilotRating CombatRatingForSorties(int32 Sorties);

private:
    UPROPERTY(Transient)
    FName Callsign;
};
