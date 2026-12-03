#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PersonnelSlidingDoor.generated.h"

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
    void ConfigureDoubleDoor();
    void FitLeaf(UStaticMesh* Mesh);
    virtual void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category = "Orion|Door")
    void SetDeckStripeMaterial(UMaterialInterface* Material);

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorMoving;

    UPROPERTY(BlueprintAssignable, Category = "Orion|Door")
    FOrionDoorEvent OnDoorFinished;

protected:
    virtual void BeginPlay() override;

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

    void UpdateTarget();

    FVector ClosedPosition;
    FVector TargetPosition;
};
