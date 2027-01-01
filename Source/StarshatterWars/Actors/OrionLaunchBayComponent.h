#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/DataAsset.h"
#include "OrionCorridorSectionActor.h"
#include "OrionCabinetDoorActor.h"
#include "OrionIslandElevator.h"
#include "OrionReadyRoomTerminal.h"
#include "OrionOfficerQuarters.h"
#include "OrionDutyCrew.h"
#include "OrionLaunchBayComponent.generated.h"

class AFlightDeckShield;
class ULevelStreamingDynamic;
struct FStreamableHandle;
class AOrionPoseAnchorActor;
class AOrionCorridorPanel;
class AZodiacShipActor;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UPointLightComponent;
class USpotLightComponent;
class APersonnelSlidingDoor;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API UArchonAnnouncementBank : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "Announcements")
    TArray<TObjectPtr<USoundBase>> Clips;
};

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

UCLASS(BlueprintType)
class STARSHATTERWARS_API UOrionRoomSection : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "Orion")
    TArray<FOrionQuartersPlacement> Rooms;
};

USTRUCT(BlueprintType)
struct FOrionRoomSectionReference
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Orion")
    FIntVector Cell = FIntVector::ZeroValue;

    UPROPERTY(EditAnywhere, Category = "Orion")
    TSoftObjectPtr<UOrionRoomSection> Asset;
};

USTRUCT(BlueprintType)
struct FOrionRoomFrameSlice
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Orion")
    int32 HeightIndex = 0;

    UPROPERTY(EditAnywhere, Category = "Orion")
    TArray<double> FrameBoundaries;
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
    bool bNormallyOpen = false;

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

    UPROPERTY(EditAnywhere, Category = "Aircraft Parking")
    TArray<TObjectPtr<UStaticMesh>> FalconParkingGear;


    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<FOrionLaunchLight> Lights;

    UPROPERTY(EditAnywhere, Category = "Orion|Announcements")
    TArray<TObjectPtr<USoundBase>> AmbientAnnouncements;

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

    UPROPERTY(EditAnywhere, Category = "Orion")
    TArray<FOrionRoomSectionReference> InteriorSections;

    // Ordered port, starboard. Empty until the compatible corridor openings are baked.
    UPROPERTY(EditAnywhere, Category = "Launch Bay")
    TArray<TSoftObjectPtr<UWorld>> Deck07GroposMaps;

    UPROPERTY(EditAnywhere, Category = "Orion")
    TArray<FOrionRoomFrameSlice> InteriorFrameSlices;
};

UCLASS(ClassGroup = (Carrier), Blueprintable, meta = (BlueprintSpawnableComponent))
class STARSHATTERWARS_API UOrionLaunchBayComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    bool LoadLayout(UStaticMeshComponent& SourceHull);
    void RegisterDeckBelt(class AOrionMovingWalkway& Belt);
    FVector DeckCarryAt(const FVector& WorldPosition, float Seconds) const;
    bool IsDoorInteriorReady(const FVector& WorldSill, const FVector& WorldWalker) const;
    bool ResolveReadyRoomSpawn(FTransform& Spawn) const;
    class AOrionBedActor* ResolvePlayerBerthBed();
    void SetLaunchAlert(bool bActive);

    UFUNCTION(BlueprintCallable, Category = "Orion|Corridor")
    void SetCorridorAlert(EOrionCorridorAlert Alert);

    EOrionCorridorAlert GetEffectiveCorridorAlert() const;

    UFUNCTION(BlueprintCallable, Category = "Orion|Corridor")
    bool SetCorridorSectionAlert(FName SectionId, EOrionCorridorAlert Alert);
    void SetTransferDoorOpening(float Opening, struct FShutterGear* Gear = nullptr);
    TOptional<FVector> WatchEye;
    void RefreshLightScale();
    void AlignBlastDeflector(int32 DeckIndex, const FVector& LaunchPoint, const UStaticMeshComponent* FighterHull = nullptr);
    bool GetLaunchPointCamera(const FVector& LaunchPoint, FVector& Eye, FVector& LookAt, double Turn = 0.0) const;
    void UpdateBlastDeflectors(uint8 PoweredLanes, float DeltaSeconds);
    AFlightDeckShield* FindLaunchShield(const FVector& LaunchStart);

protected:
    void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void RefreshAircraftBerths();
    FTimerHandle AircraftBerthTimer;
    friend class FOrionWeldTest;
    void LoadWeldingTools();
    void UpdateWelder(UStaticMeshComponent* Candidate);
    void AnimateWelder();
    FTimerHandle WeldingTimer;
    TArray<FVector> WeldingObservers;
    TWeakObjectPtr<UStaticMeshComponent> WeldingTarget;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> WeldingParts;
    FVector WeldContact = FVector::ZeroVector;
    double WeldStarted = 0.;
    UPROPERTY(Transient)
    TObjectPtr<UStaticMesh> ServiceBot;
    UPROPERTY(Transient)
    TObjectPtr<UStaticMesh> ToolStock;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> ArcFinish;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> SparkFinish;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> ToolFinish;

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<UStaticMeshComponent>> ParkedAircraft;

    void AdvanceChase();
    void RefreshCorridorAlerts();
    void InstallTransferDoorFloodlights(UInstancedStaticMeshComponent& Door, const TArray<FTransform>& Instances);
    void RefreshTransferDoorFloodlights();
    void UpdateDeflectorScissorLinks(int32 Lane);
    void InstallReadyRoomBeacons(UInstancedStaticMeshComponent& Housing, const TArray<FTransform>& Instances);
    void RefreshReadyRoomBeacons();
    void AdvanceReadyRoomBeacons();

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<AOrionCorridorSectionActor>> Corridors;

    TMap<FName, EOrionCorridorAlert> CorridorOverrides;
    EOrionCorridorAlert CorridorAlert = EOrionCorridorAlert::Normal;
    void RefreshTerminalDisplays();
    void RefreshPlayerBerth();
    void UpdateInteriorRooms();
    void RefreshFixtureVisibility();
    void RefreshSpineLighting(const FVector* Eye, bool bRecRoom = false, bool bDenseInterior = false);
    bool bRecLighting = false;
    bool bRecInteriorView = false;
    TArray<TWeakObjectPtr<class ULocalLightComponent>> SpineLightCache;
    TSet<TWeakObjectPtr<class ULocalLightComponent>> SuppressedLights;
    double NextLightDiscovery = 0.;
    bool bSpineLighting = false;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> InteriorLumenMeshes;
    bool bCullingInteriorLumen = false;
    void RefreshWalkCollision();
    UPointLightComponent* AcquireFixtureLight(int32 Index);
    void UpdateDeck07Gropos(bool bNearby);

    UPROPERTY(Transient)
    TMap<int32, TObjectPtr<ULevelStreamingDynamic>> Deck07GroposStreams;
    TSet<int32> AttachedDeck07Gropos;
    AOrionOfficerQuarters* InstallInteriorRoom(const FOrionQuartersPlacement& Placement);
    TMap<FIntPoint, TArray<int32>> InteriorRoomCells;
    TMap<int32, TWeakObjectPtr<AOrionOfficerQuarters>> StreamedInteriorRooms;
    struct FActiveRoomSection
    {
        TSharedPtr<FStreamableHandle> Handle;
        TArray<TWeakObjectPtr<AOrionOfficerQuarters>> Rooms;
        TArray<int32> Pending;
        bool bQueued = false;
    };
    void ReleaseInteriorSection(FActiveRoomSection& Section);
    TMap<FIntVector, TSoftObjectPtr<UOrionRoomSection>> InteriorSections;
    TMap<FIntVector, FActiveRoomSection> ActiveInteriorSections;
    // Keep successful stream handles only. Actors, timers, lights and collisions
    // still leave the world when a section leaves the active neighborhood.
    struct FWarmSection
    {
        FIntVector Key;
        TSharedPtr<FStreamableHandle> Handle;
        double Expires;
    };
    TArray<FWarmSection> WarmSections;
    FTimerHandle InteriorRoomTimer;
    TArray<OrionDutyCrew::FPost> WatchPosts;
    void SetPlayerBerth(int32 Rank, const FText& Name, const FText& Callsign);
    friend class FOrionCommandReview;
    friend class FOrionPlayerBerthTest;

    UPROPERTY(Transient)
    TObjectPtr<class AOrionDoorIdentificationPanel> PlayerBerthPlate;

    TWeakObjectPtr<AOrionOfficerQuarters> PlayerAwardsRoom;

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<AOrionDoorIdentificationPanel>> OfficerBerthPlates;

    FName PlayerBerthNumber;
    TWeakObjectPtr<AOrionOfficerQuarters> PlayerSafeRoom;
    AOrionOfficerQuarters* ResolvePlayerSidearmSafeRoom() const;
    void InstallBerthKeypad(APersonnelSlidingDoor& Door, const FString& Number, const FTransform& LocalMount);

    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<AOrionDoorIdentificationPanel>> BerthKeypads;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> AlertLenses;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> TransferDoors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> TransferDoorFloodlightLenses;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USpotLightComponent>> TransferDoorFloodlights;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> ReadyRoomBeaconLenses;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USpotLightComponent>> ReadyRoomBeaconSpots;

    TArray<FQuat> ReadyRoomBeaconOrientations;
    FTimerHandle ReadyRoomBeaconTimer;
    TWeakObjectPtr<AZodiacShipActor> InspectionZodiac;
    void InstallInspectionZodiac();
    float ReadyRoomBeaconYaw = 0.f;
    float TransferDoorOpening = 0.f;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> BayLights;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> WalkCollisionParts;
    UPROPERTY(Transient)
    TObjectPtr<USceneComponent> WalkInteriorAnchor;
    UPROPERTY(Transient)
    TObjectPtr<USceneComponent> RoomInteriorAnchor;
    bool bWalkCollisionEnabled = true;
    struct FSuspendedRoomActor
    {
        TWeakObjectPtr<AActor> Actor;
        bool bCollisionEnabled;
        bool bHidden;
        bool bTickEnabled;
    };
    TArray<FSuspendedRoomActor> SuspendedRoomActors;

    TArray<double> FixtureKeepUntil;
    TMap<int32, TWeakObjectPtr<AOrionOfficerQuarters>> FixtureCabins;
    float FixtureDutyScale = 1.f;
    bool bReportedFixtureVisibility = false;

    void UpdateDutyLighting(uint64 UniverseSeconds);
    void PlayAmbientAnnouncement();
    UPROPERTY(Transient)
    TObjectPtr<UArchonAnnouncementBank> ArchonAnnouncementBank;

    FTimerHandle AnnouncementTimer;
    TArray<int32> AnnouncementOrder;
    int32 LastAnnouncement = INDEX_NONE;

    TArray<float> AuthoredLightRadii;
    TArray<FVector> ParkingThresholds;
    TArray<TWeakObjectPtr<USceneComponent>> ParkingKit;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> ParkingCaution;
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

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> BlastDeflectorScissorLinks;

    TArray<float> BlastDeflectorProgress;
    struct FGraviticRail
    {
        TWeakObjectPtr<USceneComponent> Bed, Perimeter;
        TWeakObjectPtr<UStaticMeshComponent> Track, Shuttle, Bar;
        TWeakObjectPtr<UInstancedStaticMeshComponent> Approach;
        double Start = 0.;
        TWeakObjectPtr<UInstancedStaticMeshComponent> Runners;
        double HookX = 0.;
        double Release = 0.;
        TWeakObjectPtr<const UStaticMeshComponent> LockedHull;
        double Stroke = 0.;
        bool bReturning = false;
    };
    FGraviticRail Catapults[2];

    UPROPERTY(Transient)
    TObjectPtr<const UOrionLaunchBayLayout> ActiveLayout;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionOfficerQuarters>> OfficerRooms;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AOrionReadyRoomTerminal>> Terminals;

    UPROPERTY(Transient)
    TArray<TObjectPtr<APersonnelSlidingDoor>> CrewDoors;

    UPROPERTY(Transient)
    TArray<TObjectPtr<class AOrionMovingWalkway>> Deck11MovingWalkways;
    TMap<int32, TWeakObjectPtr<AOrionMovingWalkway>> SpineWalkways;
    TMultiMap<FIntVector, TWeakObjectPtr<AOrionMovingWalkway>> DeckBeltCells;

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
};
