#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PersonnelSlidingDoor.generated.h"

class ACharacter;
class UBoxComponent;
class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrionDoorEvent, bool, bOpen);

UCLASS(Blueprintable)
class STARSHATTERWARS_API APersonnelSlidingDoor : public AActor
{
    GENERATED_BODY()

public:
    APersonnelSlidingDoor();
    FText EntryFeedback(const APawn& Pawn) const;
    bool DebugEntry(APawn& Pawn);
    void ConfigureDoubleDoor();
    void FitLeaf(UStaticMesh* Mesh);
    void ConfigureBerthAccess(const AActor& Keypad);
    void AllowBerthEntry();
    bool HasAuthorizedBerthEntry() const { return bBerthEntryAuthorized; }
    bool CanInteract(const ACharacter& Character, double& DistanceSquared) const;

    UFUNCTION(BlueprintCallable, Category = "Orion|Door")
    void ToggleDoor();
    bool IsOpeningOrOpen() const { return !TargetPosition.Equals(ClosedPosition, .1); }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion|Door")
    bool bOpenOnApproach = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion|Door")
    bool bStartOpen = false;
    virtual void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category = "Orion|Door")
    void SetDeckStripeMaterial(UMaterialInterface* Material);

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorMoving;

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorFinished;

protected:
    virtual void BeginPlay() override;
    void ConfigureHatchMotion(UStaticMesh* Right, UStaticMesh* Left, double LeafCenter, double InTravelDistance);
    void SetHatchLeafVectorParameter(FName Parameter, const FVector& Color);

private:
    UPROPERTY(VisibleAnywhere, Category = "Door")
    TObjectPtr<UBoxComponent> Approach;

    UPROPERTY(VisibleAnywhere, Category = "Door")
    TObjectPtr<UBoxComponent> LeafCollision;

    UPROPERTY(VisibleAnywhere, Category = "Door")
    TObjectPtr<UStaticMeshComponent> LeafMesh;

    UPROPERTY()
    TObjectPtr<UBoxComponent> LeftLeafCollision;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> LeftLeafMesh;

    UPROPERTY(EditAnywhere, Category = "Orion|Door")
    TObjectPtr<UMaterialInterface> DeckStripeMaterial;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> DeckStripes;

    UFUNCTION()
    void OnApproachBegin(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
        UPrimitiveComponent* OtherComponent, int32 BodyIndex, bool bFromSweep, const FHitResult& Sweep);

    UFUNCTION()
    void OnApproachEnd(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
        UPrimitiveComponent* OtherComponent, int32 BodyIndex);

    const struct FOrionDoorRule* EntryRule(const APawn& Pawn) const;
    TWeakObjectPtr<APawn> DebugVisitor;
    bool UpdateTarget();
    void ExpireBerthEntry();
    TWeakObjectPtr<const AActor> BerthKeypad;
    FTimerHandle BerthEntryTimer;
    FTimerHandle InteriorRetryTimer;
    bool bBerthEntryAuthorized = false;
    void SetDoorTarget(bool bOpen);

    double TravelDistance = 205.0;
    bool bHatchThreshold = false;

    FVector ClosedPosition;
    FVector TargetPosition;
};
