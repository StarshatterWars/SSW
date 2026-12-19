#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SSWLadder.generated.h"

// Distances in world cm. +X points from the climber into the rungs.
struct FSSWLadderRoute
{
    FTransform Foot;
    FVector Landing;
    FVector Exit;
    double Rake;
    bool IsValid() const;
    FVector Position(double Phase) const;
};

// Place at the bottom rung of a collision-clear service shaft. The hatch
// retains ownership of its existing rank, assignment and room-ready checks.
UCLASS(Blueprintable)
class STARSHATTERWARS_API ASSWMaintenanceLadder : public AActor
{
    GENERATED_BODY()
public:
    ASSWMaintenanceLadder();
    UPROPERTY(EditInstanceOnly, Category="Ladder")
    TObjectPtr<class APersonnelSlidingDoor> Hatch;
    UPROPERTY(EditAnywhere, Category="Ladder", meta=(MakeEditWidget=true))
    FVector UpperLanding = FVector(85,0,350);
    UPROPERTY(VisibleAnywhere, Category="Ladder")
    TObjectPtr<class UStaticMeshComponent> Rails;
    virtual void OnConstruction(const FTransform& Transform) override;
    FSSWLadderRoute Route() const;
    bool NearEnd(const class ACharacter& Pawn, bool& Down, double& Distance) const;
    bool CanTraverse(const class ACharacter& Pawn, bool Down, FText& Reason) const;
    FVector BottomExit() const;
};
