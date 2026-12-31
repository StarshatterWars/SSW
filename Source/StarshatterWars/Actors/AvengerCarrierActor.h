#pragma once
#include "CarrierActor.h"
#include "AvengerCarrierActor.generated.h"

/** Straight-through light carrier with two side turnouts and powered transfer shutters. */
UCLASS(Abstract)
class STARSHATTERWARS_API AThroughDeckCarrierActor : public ACarrierActor
{
    GENERATED_BODY()
public:
    AThroughDeckCarrierActor();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void BindRuntimeShip(Ship* InShip) override;
    virtual void Tick(float DeltaTime) override;
protected:
    virtual bool ShouldFitMainEnginePortsToHull() const override { return false; }
    void FitDoors(bool bWide);
private:
    friend class FFlightFacilityGeometryTest;
    void InstallPassageFields();
    void SetRegistryText(const FString& Registry);
    UPROPERTY()
    TObjectPtr<class UTextRenderComponent> SternRegistry;
    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> Leaves;
    FVector Closed[6]{};
    FVector Slide[6]{};
    float Open[6]{};
    float Hold[6]{};
    UPROPERTY()
    TArray<TObjectPtr<class AFlightDeckShield>> Fields;
    UPROPERTY()
    TObjectPtr<UStaticMesh> FieldPlane;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> PassageMaterial;
    struct FLaneGear
    {
        UStaticMeshComponent* Track=nullptr;
        UStaticMeshComponent* Sled=nullptr;
        UStaticMeshComponent* Shield=nullptr;
        TWeakObjectPtr<AShipActor> Aircraft;
        FVector Home{};
        TWeakObjectPtr<AShipActor> RollThrough;
        FVector PreviousPoint{};
        float Rise=0;
        double Stroke=0;
        double Travel=0;
    };
    FLaneGear Gear[2];
    bool bWideHull=false;
    void UpdateLaunchGear(int32 Lane, FlightDeck* Out, bool Recovering, float Seconds);
};

UCLASS()
class STARSHATTERWARS_API AAvengerCarrierActor : public AThroughDeckCarrierActor
{
    GENERATED_BODY()
public:
    AAvengerCarrierActor();
};
