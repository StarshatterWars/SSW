#pragma once

#include "PersonnelSlidingDoor.h"
#include "OrionCabinetDoorActor.generated.h"

class ACharacter;
class UBoxComponent;
class UWidgetComponent;

USTRUCT(BlueprintType)
struct FOrionCabinetDoorPlacement
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Door")
    FTransform Hinge;

    UPROPERTY(EditAnywhere, Category = "Door")
    FTransform Leaf;

    UPROPERTY(EditAnywhere, Category = "Door")
    TObjectPtr<UStaticMesh> Mesh;

    UPROPERTY(EditAnywhere, Category = "Door")
    float SwingDegrees = 95.f;

    UPROPERTY(EditAnywhere, Category = "Door")
    FVector ClosedCollisionExtent = FVector::ZeroVector;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionCabinetDoorActor : public AActor
{
    GENERATED_BODY()

public:
    AOrionCabinetDoorActor();
    void Configure(const FOrionCabinetDoorPlacement& Placement);
    void Tick(float DeltaSeconds) override;
    bool CanInteract(const ACharacter& Character, double& DistanceSquared) const;
    void ToggleDoor();
    bool IsWardrobe() const;
    void SetWardrobeIdentity(const FText& Name, const FText& Rank, const FText& Squadron);
    bool IsOpeningOrOpen() const { return bWantsOpen; }

    UPROPERTY(EditAnywhere, Category = "Door")
    float SwingDegrees = 95.f;

    UPROPERTY(EditAnywhere, Category = "Door")
    FVector ClosedCollisionExtent = FVector::ZeroVector;

    UFUNCTION(BlueprintCallable, Category = "Orion|Door")
    void SetDoorOpen(bool bOpen);

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorMoving;

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorFinished;

protected:
    void BeginPlay() override;

private:
    UPROPERTY()
    TObjectPtr<UBoxComponent> ClosedBarrier;

    UPROPERTY(VisibleAnywhere, Category = "Door")
    TObjectPtr<USceneComponent> Pivot;

    UPROPERTY(VisibleAnywhere, Category = "Door")
    TObjectPtr<UStaticMeshComponent> Leaf;

    UPROPERTY()
    TObjectPtr<UWidgetComponent> WardrobePlate;

    FVector ClosedCenter = FVector::ZeroVector;
    bool bWantsOpen = false;
    float Angle = 0.f;
};
