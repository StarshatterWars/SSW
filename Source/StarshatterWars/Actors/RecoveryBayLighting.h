#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RecoveryBayLighting.generated.h"

class APointLight;
class AStaticMeshActor;
class UMaterialInterface;

UCLASS()
class STARSHATTERWARS_API ARecoveryBayLighting : public AActor
{
    GENERATED_BODY()

public:
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintCallable, Category = "Recovery Lighting")
    void SetRecoveryActive(bool bActive);

    bool IsRecoveryActive() const { return bRecoveryActive; }

private:
    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<TObjectPtr<APointLight>> BayLights;

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    TArray<TObjectPtr<AStaticMeshActor>> FixtureLenses;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> NormalLensMaterial;

    UPROPERTY(EditAnywhere, Category = "Recovery Lighting")
    TObjectPtr<UMaterialInterface> RecoveryLensMaterial;

    UPROPERTY(EditInstanceOnly, Category = "Recovery Lighting")
    bool bRecoveryActive = false;
};
