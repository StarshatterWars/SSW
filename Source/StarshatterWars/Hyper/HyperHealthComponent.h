#pragma once

#include "Components/ActorComponent.h"
#include "HyperHealthComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FHyperHealthChanged, float, PreviousHealth, float, CurrentHealth);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FHyperHealthDepleted);

UCLASS(ClassGroup=(Hyper), meta=(BlueprintSpawnableComponent))
class STARSHATTERWARS_API UHyperHealthComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UHyperHealthComponent();
    virtual void InitializeComponent() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UFUNCTION(BlueprintPure, Category="Hyper|Health")
    float GetHealthFraction() const { return CurrentHealth / MaxHealth; }

    UFUNCTION(BlueprintPure, Category="Hyper|Health")
    float GetCurrentHealth() const { return CurrentHealth; }

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Hyper|Health")
    float Heal(float Amount);

    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Hyper|Health")
    void SetHealthFraction(float Fraction);

    UPROPERTY(BlueprintAssignable, Category="Hyper|Health")
    FHyperHealthChanged OnHealthChanged;

    UPROPERTY(BlueprintAssignable, Category="Hyper|Health")
    FHyperHealthDepleted OnHealthDepleted;

    float ApplyDamage(float Amount);
    float GetRecentDamage() const;

protected:
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UPROPERTY(EditDefaultsOnly, Replicated, Category="Hyper|Health", meta=(ClampMin="1"))
    float MaxHealth = 100.f;

    UPROPERTY(ReplicatedUsing=OnRep_Health)
    float CurrentHealth = 100.f;

    UFUNCTION()
    void OnRep_Health(float PreviousHealth);

    void SetCurrentHealth(float Health);
    void Regenerate();
    FTimerHandle RecoveryTimer;
    double LastDamageTime = -1000.0;
    float LastDamage = 0.f;
};
