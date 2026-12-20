#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCabinetDoorActor.h"
#include "OrionOfficerQuarters.generated.h"

class AOrionReadyRoomTerminal;
class AOrionPoseAnchorActor;
class UStaticMesh;
class UCanvas;
class UCanvasRenderTarget2D;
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
    void ShowPlayerAwards(uint32 Mask);
    void HidePlayerAwards();
    void ShowPlayerSidearmSafe(FName BerthNumber);
    void HidePlayerSidearmSafe();

    UPROPERTY(EditAnywhere, Category="Orion|Climate")
    float RoomTemperatureCelsius = 21.f;

    UPROPERTY(EditAnywhere, Category="Orion|Climate")
    FVector ClimateCenter = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category="Orion|Climate")
    FVector ClimateHalfExtent = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category="Orion|Climate")
    float RoomWetness = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters|Awards")
    FTransform AwardsCaseMount = FTransform(FRotator(0, 90, 0), FVector(270, 12, 153));

private:
    UFUNCTION()
    void DrawAwardsCase(UCanvas* Canvas, int32 Width, int32 Height);

    UFUNCTION()
    void DrawGrandOrder(UCanvas* Canvas, int32 Width, int32 Height);

    UPROPERTY(Transient)
    TObjectPtr<UCanvasRenderTarget2D> AwardsDisplay;

    UPROPERTY(Transient)
    TObjectPtr<UCanvasRenderTarget2D> GrandOrderDisplay;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> AwardsFixtures;

    UPROPERTY(Transient)
    TObjectPtr<UStaticMeshComponent> PlayerSidearmSafe;

    UPROPERTY(Transient)
    TObjectPtr<class AOrionDoorIdentificationPanel> SidearmSafeKeypad;

    uint32 DisplayedAwards = 0;

public:

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> CabinPointLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters")
    TArray<FOrionQuarterProp> Furnishings;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters|Bedding")
    TObjectPtr<UMaterialInterface> MattressMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quarters|Bedding")
    TObjectPtr<UMaterialInterface> PillowMaterial;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Quarters|Bedding")
    TObjectPtr<UStaticMesh> QuartersBedFrame;

private:
    UPROPERTY()
    TObjectPtr<UStaticMesh> SeatMountStock;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> SeatMountFinish;
    void BuildSeatMounts();

public:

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
    TArray<FVector> DutySeats;

    UFUNCTION(BlueprintCallable, Category = "Quarters")
    void RebuildFurnishings();

protected:
    void OnConstruction(const FTransform& Transform) override;
    void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type Reason) override;

public:
    bool HasPlacedFurnishings() const;
    void InstallClubBand();

private:
    void UpdateClubBand();
    void StopClubBand();
    FTimerHandle BandTimer;
    TSharedPtr<struct FStreamableHandle> BandAssets;
    TWeakObjectPtr<AActor> BandMembers[3];
    TWeakObjectPtr<class UAudioComponent> ClubMusic;
    double NextPerformance = 0.;

private:
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> FurnishingComponents;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionReadyRoomTerminal>> Displays;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionCabinetDoorActor>> Doors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionPoseAnchorActor>> PoseAnchors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<class AOrionCabinControl>> HeadFixtures;

    TArray<TWeakObjectPtr<UPointLightComponent>> SuppressedCabinLights;
};
