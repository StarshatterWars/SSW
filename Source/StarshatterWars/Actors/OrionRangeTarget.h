#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionRangeTarget.generated.h"

struct FHitResult;
class UCurveFloat;
class UBoxComponent;
class UStaticMeshComponent;

/** A rail-mounted training target. The actor origin is the retrieval end of the rail. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionRangeTarget : public AActor
{
    GENERATED_BODY()

public:
    AOrionRangeTarget();
    virtual void Tick(float DeltaSeconds) override;
    int32 GetHitPoints(const FHitResult& Impact) const;

    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    void SetTargetDeployed(bool bDeployed);

    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    void ToggleTargetRetrieval();

protected:
    virtual void BeginPlay() override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Orion|Range")
    TObjectPtr<UStaticMeshComponent> TargetMesh;

    UPROPERTY(EditAnywhere, Category = "Orion|Range", meta = (MakeEditWidget = true))
    FVector DeployedOffset = FVector(1000.0, 0.0, 0.0);

    UPROPERTY(EditAnywhere, Category = "Orion|Range", meta = (ClampMin = "0.01", Units = "s"))
    float TravelSeconds = 3.0f;

    /** Optional normalized position over normalized travel time. */
    UPROPERTY(EditAnywhere, Category = "Orion|Range")
    TObjectPtr<UCurveFloat> TravelCurve;

    UPROPERTY(EditAnywhere, Category = "Orion|Range")
    bool bStartsDeployed = true;

    /** Bullseye center in target mesh space. The target face lies in its local Y/Z plane. */
    UPROPERTY(EditAnywhere, Category = "Orion|Range", meta = (Units = "cm"))
    FVector Bullseye = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category = "Orion|Range", meta = (ClampMin = "1.0", Units = "cm"))
    float OuterRingRadius = 30.0f;

private:
    void UpdateTargetPosition();

    UPROPERTY(VisibleAnywhere, Category = "Orion|Range")
    TObjectPtr<UBoxComponent> TargetPlate;

    FVector RetrievedLocation = FVector::ZeroVector;
    float TravelProgress = 0.0f;
    bool bDeployRequested = false;
};

/** Place at a firing lane and assign its target directly in the editor. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionRangeRetrievalButton : public AActor
{
    GENERATED_BODY()

public:
    AOrionRangeRetrievalButton();

    UFUNCTION(BlueprintCallable, Category = "Orion|Range")
    bool Press();

    bool CanPress() const;

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Orion|Range")
    TObjectPtr<UStaticMeshComponent> ButtonMesh;

    UPROPERTY(EditInstanceOnly, Category = "Orion|Range")
    TObjectPtr<AOrionRangeTarget> LaneTarget;
};
