#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FlightDeckShield.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API AFlightDeckShield : public AActor
{
    GENERATED_BODY()

public:
    AFlightDeckShield();
    virtual void Tick(float DeltaSeconds) override;
    void ResizeOpening(FVector2D Extent);
    void ConfigureOpening(UStaticMesh* Mesh, UMaterialInterface* Material, FVector2D Extent);

    UFUNCTION(BlueprintCallable, Category = "Flight Deck Shield")
    bool CheckPassage(FVector PreviousLocal, FVector CurrentLocal);

private:
    UPROPERTY(VisibleAnywhere, Category = "Flight Deck Shield")
    TObjectPtr<UStaticMeshComponent> Surface;

    UPROPERTY(EditAnywhere, Category = "Flight Deck Shield")
    FVector2D HalfOpening = FVector2D(6000.0, 1600.0);

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> RippleMaterial;

    float TimeSincePassage = 0.0f;
};
