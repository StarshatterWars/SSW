#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "RecoveryBayLighting.generated.h"

class APointLight;
class AStaticMeshActor;
class UMaterialInterface;

USTRUCT()
struct FRecoveryGuidanceRow
{
    GENERATED_BODY()

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<TObjectPtr<AStaticMeshActor>> Markers;
};

UCLASS()
class STARSHATTERWARS_API ARecoveryBayLighting : public AActor
{
    GENERATED_BODY()

public:
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintCallable, Category = "Recovery Lighting")
    void SetRecoveryActive(bool bActive);

    bool IsRecoveryActive() const { return bRecoveryActive; }

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void UpdateGuidance();
    void AdvanceGuidance();
    void SetGuidanceRowMaterial(int32 Row, UMaterialInterface* Material);

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<TObjectPtr<APointLight>> BayLights;

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<TObjectPtr<AStaticMeshActor>> FixtureLenses;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> NormalLensMaterial;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> RecoveryLensMaterial;

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<FRecoveryGuidanceRow> GuidanceRows;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> IdleGuidanceMaterial;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> PulseGuidanceMaterial;

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    bool bRecoveryActive = false;

    FTimerHandle GuidanceTimer;
    int32 ActiveGuidanceRow = INDEX_NONE;
};
