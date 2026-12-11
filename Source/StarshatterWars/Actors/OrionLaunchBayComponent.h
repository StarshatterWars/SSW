#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/DataAsset.h"
#include "OrionCorridorSectionActor.h"
#include "OrionCabinetDoorActor.h"
#include "OrionIslandElevator.h"
#include "OrionReadyRoomTerminal.h"
#include "OrionOfficerQuarters.h"
#include "OrionLaunchBayComponent.generated.h"

class AFlightDeckShield;
class AOrionPoseAnchorActor;
class AOrionCorridorPanel;
class AZodiacShipActor;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UPointLightComponent;
class APersonnelSlidingDoor;
class UStaticMesh;
class UStaticMeshComponent;

USTRUCT()
struct FOrionAircraftBerth
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    FName BerthId;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    FName Squadron;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    FName Design;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    int32 Slot = INDEX_NONE;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    FTransform Transform;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    TObjectPtr<UStaticMesh> Mesh;
};

USTRUCT(BlueprintType)
struct FOrionLaunchMeshGroup
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TObjectPtr<UStaticMesh> Mesh;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<TObjectPtr<UMaterialInterface>> Materials;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FTransform> Transforms;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    float LocalYawDegreesPerSecond = 0.f;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    int32 ChaseRow = INDEX_NONE;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    bool bAlertLens = false;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    bool bWalkCollision = false;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    bool bHidden = false;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    bool bTransferDoor = false;
};

USTRUCT(BlueprintType)
struct FOrionLaunchLight
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    FVector Position = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    float Intensity = 0.f;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    float Radius = 0.f;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    bool bAlertLight = false;
};

USTRUCT(BlueprintType)
struct FOrionLaunchDecal
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    FTransform Transform;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    FVector Size = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TObjectPtr<UMaterialInterface> Material;
};

USTRUCT(BlueprintType)
struct FOrionTerminalPlacement
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FTransform Transform;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    EOrionReadyRoomScreen Screen = EOrionReadyRoomScreen::Loadout;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    bool bDisplayOnly = false;

    UPROPERTY(EditAnywhere, Category = "Ready Room", meta = (ClampMin = "0"))
    float DisplayRange = 0.f;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FTransform> PopupSeats;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FText> WayfindingPages;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FName PanelId;
};

USTRUCT(BlueprintType)
struct FOrionInteriorSign
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FTransform Transform;
    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FText Text;
    UPROPERTY(EditAnywhere, Category = "Ready Room")
    float Size = 20.f;
};

class AOrionOfficerQuarters;

USTRUCT()
struct FOrionQuartersPlacement
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Quarters")
    TSubclassOf<AOrionOfficerQuarters> RoomClass;

    UPROPERTY(EditAnywhere, Category = "Quarters")
    FTransform Transform;

    UPROPERTY(EditAnywhere, Category = "Quarters")
    TArray<FOrionQuarterProp> Furnishings;

    UPROPERTY(EditAnywhere, Category = "Quarters")
    bool bUnfurnished = false;
};

USTRUCT(BlueprintType)
struct FOrionDoorPanelPlacement
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Corridor")
    TSubclassOf<AOrionCorridorPanel> PanelClass;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    FTransform Transform;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    TSubclassOf<AActor> DoorType;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    FTransform DoorMount;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    FText DoorLabel;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    TObjectPtr<UMaterialInterface> StripeMaterial;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    TObjectPtr<UStaticMesh> PictureType;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    FText DeckIndicatorText;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    bool bHasWindow = false;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    bool bHasDoubleDoor = false;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    bool bHasPicture = false;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    bool bShowDeckIndicator = false;
};

UCLASS(BlueprintType)
class STARSHATTERWARS_API UOrionLaunchBayLayout : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionLaunchMeshGroup> MeshGroups;

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    TArray<FOrionAircraftBerth> AircraftBerths;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionLaunchLight> Lights;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionLaunchDecal> Decals;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FTransform> ShieldOpenings;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FOrionTerminalPlacement> Terminals;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionCorridorSection> CorridorSections;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FTransform> CrewBulkheadDoors;

    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionDoorPanelPlacement> DoorPanels;

    UPROPERTY(EditAnywhere, Category = "Personnel")
    TArray<FOrionCabinetDoorPlacement> CabinetDoors;

    UPROPERTY(EditAnywhere, Category = "Personnel")
    TArray<FTransform> Beds;

    UPROPERTY(EditAnywhere, Category = "Personnel")
    TArray<FTransform> Seats;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FOrionInteriorSign> InteriorSigns;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FTransform ReadyRoomSpawn;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FVector> FighterLiftPositions;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    FOrionLiftPlacement PilotLift;

    UPROPERTY(EditAnywhere, Category = "Ready Room")
    TArray<FOrionLiftPlacement> PersonnelLifts;

    UPROPERTY(EditAnywhere, Category = "Quarters")
    TArray<FOrionQuartersPlacement> OfficerQuarters;
};

UCLASS(ClassGroup = (Carrier), Blueprintable, meta = (BlueprintSpawnableComponent))
class STARSHATTERWARS_API UOrionLaunchBayComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    bool LoadLayout(UStaticMeshComponent& SourceHull);
    bool ResolveReadyRoomSpawn(FTransform& Spawn) const;
    class AOrionBedActor* ResolvePlayerBerthBed();
    void SetLaunchAlert(bool bActive);

    UFUNCTION(BlueprintCallable, Category = "Orion|Corridor")
    void SetCorridorAlert(EOrionCorridorAlert Alert);

    UFUNCTION(BlueprintCallable, Category = "Orion|Corridor")
    bool SetCorridorSectionAlert(FName SectionId, EOrionCorridorAlert Alert);
    void SetTransferDoorOpening(float Opening);
    void RefreshLightScale();
    void AlignBlastDeflector(int32 DeckIndex, const FVector& LaunchPoint);
    bool GetLaunchPointCamera(const FVector& LaunchPoint, FVector& Eye, FVector& LookAt, double Turn = 0.0) const;
    void UpdateBlastDeflectors(uint8 PoweredLanes, float DeltaSeconds);
    AFlightDeckShield* FindLaunchShield(const FVector& LaunchStart);

protected:
    void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void RefreshAircraftBerths();
    FTimerHandle AircraftBerthTimer;

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<UStaticMeshComponent>> ParkedAircraft;

    void AdvanceChase();
    void RefreshCorridorAlerts();

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<AOrionCorridorSectionActor>> Corridors;

    TMap<FName, EOrionCorridorAlert> CorridorOverrides;
    EOrionCorridorAlert CorridorAlert = EOrionCorridorAlert::Normal;
    void RefreshTerminalDisplays();
    void RefreshPlayerBerth();
    void SetPlayerBerth(int32 Rank, const FText& Name, const FText& Callsign);
    friend class FOrionPlayerBerthTest;

    UPROPERTY(Transient)
    TObjectPtr<class AOrionDoorIdentificationPanel> PlayerBerthPlate;

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<AOrionDoorIdentificationPanel>> OfficerBerthPlates;

    FName PlayerBerthNumber;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> AlertLenses;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> TransferDoors;

    float TransferDoorOpening = 0.f;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> AlertLights;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> BayLights;

    TArray<float> AuthoredLightRadii;
    double LastLightScale = 0.0;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> ChaseRows;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> WhiteLens;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> RedLens;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> IdleMarker;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> PulseMarker;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AFlightDeckShield>> LaunchShields;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USceneComponent>> BlastDeflectors;

    TArray<float> BlastDeflectorProgress;

    UPROPERTY(Transient)
    TObjectPtr<const UOrionLaunchBayLayout> ActiveLayout;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionOfficerQuarters>> OfficerRooms;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionReadyRoomTerminal>> Terminals;

    UPROPERTY(Transient)
    TArray<TObjectPtr<APersonnelSlidingDoor>> CrewDoors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionCorridorPanel>> InstalledDoorPanels;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionCabinetDoorActor>> InstalledCabinetDoors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionPoseAnchorActor>> InstalledPoseAnchors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionIslandElevator>> InstalledLifts;

    FVector2D ShieldExtent = FVector2D::ZeroVector;
    FTimerHandle ChaseTimer;
    FTimerHandle TerminalTimer;
    int32 ActiveRow = INDEX_NONE;
    bool bAlert = false;
    bool bInstalled = false;
    TWeakObjectPtr<AZodiacShipActor> InspectionZodiac;
    void InstallInspectionZodiac();
};
