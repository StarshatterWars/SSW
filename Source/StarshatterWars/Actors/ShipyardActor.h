#pragma once
#include "ProductionActor.h"
#include "ShipyardActor.generated.h"
UCLASS(Blueprintable)
class STARSHATTERWARS_API AShipyardActor : public AProductionActor
{
    GENERATED_BODY()
public:
    AShipyardActor();
    virtual void BindRuntimeShip(Ship* InShip) override;
    static FString YardVariant(const FString& Name);
    UPROPERTY(VisibleAnywhere, Category="Shipyard")
    TObjectPtr<class UInstancedStaticMeshComponent> CargoPods;
    UPROPERTY(VisibleAnywhere, Category="Shipyard")
    TObjectPtr<UInstancedStaticMeshComponent> MaintenanceBots;
    void ApplyYardVisual(const FString& Name);
};
