#pragma once
#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "OrionTowComponent.generated.h"

// Only exists during a transfer. Wheel travel is measured in the carrier frame.
UCLASS(Transient)
class UOrionTowComponent final : public UStaticMeshComponent
{
    GENERATED_BODY()
public:
    UOrionTowComponent();
    void Couple(USceneComponent* Deck, const TArray<UStaticMeshComponent*>& Gear);
    bool IsCoupled() const { return !bLeaving && Age >= 1.f; }
    void Release();
    void Advance(float Seconds);
    virtual void TickComponent(float Seconds, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void OnComponentDestroyed(bool bHierarchy) override;
private:
    struct FWheel
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        FVector Last;
        double Radius;
        bool bAircraft;
    };
    TArray<FWheel> Wheels;
    TWeakObjectPtr<UStaticMeshComponent> Handler;
    UPROPERTY() TArray<TObjectPtr<UStaticMesh>> Parts;
    UPROPERTY() TArray<TObjectPtr<UStaticMesh>> Originals;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Struts;
    TWeakObjectPtr<USceneComponent> CarrierFrame;
    FVector Base, Outward;
    float Age = 0.f;
    bool bLeaving = false;
    void RestoreGear();
};
