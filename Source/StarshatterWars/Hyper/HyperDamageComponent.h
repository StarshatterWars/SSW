#pragma once

#include "Components/ActorComponent.h"
#include "HyperDamageComponent.generated.h"

class UDamageType;
class UHyperHealthComponent;

UCLASS(ClassGroup=(Hyper), meta=(BlueprintSpawnableComponent))
class STARSHATTERWARS_API UHyperDamageComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    void ApplyLandingImpact(double FallingSpeed);
    void ApplyEnvironmentalDamage(float Amount);

protected:
    virtual void OnRegister() override;
    virtual void OnUnregister() override;

private:
    UFUNCTION()
    void HandleDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType,
        AController* Instigator, AActor* DamageCauser);

};
