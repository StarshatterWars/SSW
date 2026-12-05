#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCabinetDoorActor.h"
#include "OrionOfficerQuarters.generated.h"

class AOrionReadyRoomTerminal;
class AOrionSeatActor;
class UStaticMesh;
class UPointLightComponent;
class UStaticMeshComponent;
class Ship;

USTRUCT(BlueprintType)
struct FOrionQuarterProp
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TObjectPtr<UStaticMesh> Mesh;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    FTransform Transform;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TArray<TObjectPtr<UMaterialInterface>> Materials;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    bool bCollision = true;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionOfficerQuarters : public AActor
{
    GENERATED_BODY()

public:
    AOrionOfficerQuarters();
    void RefreshDisplays(Ship* Pilot);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> CabinPointLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TArray<FOrionQuarterProp> Furnishings;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    bool bJunior = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    bool bHasMonitor = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TArray<FOrionCabinetDoorPlacement> InteriorDoors;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    FTransform MapConsole;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TArray<FTransform> SeatAnchors;

    UFUNCTION(BlueprintCallable, Category = "Quarters")
    void RebuildFurnishings();

protected:
    void OnConstruction(const FTransform& Transform) override;
    void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> FurnishingComponents;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionReadyRoomTerminal>> Displays;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionCabinetDoorActor>> Doors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionSeatActor>> Seats;

    UPROPERTY(Transient)
    TArray<TObjectPtr<class AOrionCabinControl>> HeadFixtures;
};
