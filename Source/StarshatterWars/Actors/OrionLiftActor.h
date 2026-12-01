#pragma once

#include "OrionIslandElevator.h"
#include "OrionLiftActor.generated.h"

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionLiftActor : public AOrionIslandElevator
{
    GENERATED_BODY()

public:
    bool CallFromLanding(const ACharacter& Character) override;

    UPROPERTY(EditAnywhere, Category = "Elevator")
    TArray<FOrionLiftStop> Stops;

protected:
    void BeginPlay() override;
    float GetDestinationHeight() const override;
    void UpdateLandingGates() override;
    bool UsesAutomaticBoarding() const override { return Stops.IsEmpty(); }

private:
    FVector GetButtonPosition(int32 Index) const;
    UTextRenderComponent* AddLabel(USceneComponent* Parent, FVector Position, FRotator Rotation,
                  const FText& Caption, float Size);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> IntermediateGates;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UTextRenderComponent>> BoardingSigns;

    int32 DestinationIndex = 0;
};
