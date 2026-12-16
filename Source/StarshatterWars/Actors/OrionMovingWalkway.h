#pragma once

#include "GameFramework/Actor.h"
#include "OrionMovingWalkway.generated.h"

class UBoxComponent;
class UInstancedStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API AOrionMovingWalkway : public AActor
{
    GENERATED_BODY()

public:
    AOrionMovingWalkway();
    void SetDeckNumber(int32 Deck);
    static void RefreshSpines(USceneComponent& Bay, const TArray<FVector>& Walkers,
        TMap<int32, TWeakObjectPtr<AOrionMovingWalkway>>& Active);
    virtual void Tick(float DeltaSeconds) override;
    FVector GetRiderOffset(const FVector& WorldLocation, float DeltaSeconds) const;

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UBoxComponent> RiderZone;

    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UInstancedStaticMeshComponent> Treads;

    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UInstancedStaticMeshComponent> RailTrim;

    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UInstancedStaticMeshComponent> ReturnTreads;
    void UpdateTreads();

    UPROPERTY(EditAnywhere, Category="Walkway", meta=(ClampMin="0"))
    float BeltSpeed = 180.f;
};
