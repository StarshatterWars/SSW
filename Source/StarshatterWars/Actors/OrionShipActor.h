#pragma once

#include "CoreMinimal.h"
#include "CarrierActor.h"
#include "ShutterGear.h"
#include "OrionShipActor.generated.h"

class UCarrierInteriorBuilderComponent;
class UOrionLaunchBayComponent;
class Mission;
class UAudioComponent;
class USoundCue;
class UStaticMesh;
class UStaticMeshComponent;

USTRUCT()
struct FOrionRecoveryBay
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Mesh;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> TransferDoor;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> ShutterFrame;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> PersonnelDoors;

    FVector ClosedDoorLocation = FVector::ZeroVector;
    float DoorOpening = 0.f;
    bool bTransferDoorClosing = false;

    UPROPERTY()
    TArray<TObjectPtr<class UPointLightComponent>> Lights;

    UPROPERTY(Transient)
    TObjectPtr<class AFlightDeckShield> Shield;

    TArray<int32> LensSlots;
    FVector2D ShieldOpening = FVector2D::ZeroVector;
    bool bActive = false;
};

// Structural/model defaults from Orion.def. Simulation remains data-driven.
UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionShipActor : public ACarrierActor
{
    GENERATED_BODY()
public:
    AOrionShipActor();
    UPROPERTY() FShutterGear HangarGear;
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void Tick(float DeltaTime) override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Carrier|Interior")
    TObjectPtr<UCarrierInteriorBuilderComponent> InteriorBuilder;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Carrier|Interior")
    bool bUseExperimentalLaunchLift = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Carrier|Bulkhead")
    TObjectPtr<USceneComponent> BulkheadDoorActor;

    /** Slide one door down until its upper edge meets the hangar threshold. */
    UFUNCTION(BlueprintCallable, Category="Carrier|Bulkhead")
    void SetBulkheadDoorOpening(bool bPositiveX, float Fraction);

    /** Set a fighter lift from the lower staging deck (0) to the readying deck (1). */
    UFUNCTION(BlueprintCallable, Category="Carrier|Interior")
    void SetFighterElevatorHeight(bool bPositiveX, float Fraction);

    FVector FitLaunchCameraToReadyingRoom(const FVector& Target, const FVector& ChaseEye,
        bool bOverheadTaxi = false) const;
    bool GetLaunchPointCamera(const FlightDeck& Deck, FVector& Eye, FVector& LookAt, double Turn = 0.0) const;
    static bool IsFighterAtLaunchPoint(const FlightDeck& Deck, const Ship& Fighter);
    bool ResolveReadyRoomSpawn(FTransform& Spawn) const;
    class AOrionBedActor* ResolvePlayerBerthBed() const;
    void SpawnReadyingCrew(UClass& CharacterClass, TArray<TWeakObjectPtr<APawn>>& Crew) const;
    FTransform GetSquadronBriefingRoomTransform(bool bStarboard = false) const;
    UStaticMeshComponent* GetReadyingRoomWalkDeck() const { return ReadyingRearDeck; }
    bool UpdateLaunchTransfer(bool bPositiveX, double Elapsed, FVector& LiftPoint, FVector& DoorPoint);
    void PlayLaunchBayKlaxon();
    bool IsFighterTransferInProgress() const { return bFighterTransferInProgress; }
    bool IsAwaitingFighterBoarding(Ship& Fighter) const;
    bool TryBoardFighter(Ship& Fighter, const FVector& WalkerPosition, bool bExecute = true);
    bool IsFixedWalkSurface(const AActor* Surface) const;
    bool HoldsBoardingLaunch(Ship& Fighter) const;
    bool HasRecoveryBay(int32 DeckIndex) const override;
    FVector GetRecoveryDoorStop(int32 DeckIndex) const override;
    FVector GetRecoveryElevatorStop(int32 DeckIndex) const override;
    bool GetTowCamera(int32 Lane, const AShipActor* Fighter, FVector& Eye, FVector& Target) const;
    bool GetRecoveryCamera(int32 DeckIndex, FVector& Eye, FVector& LookAt, FVector& Up) const;
    void SetRecoveryTransferDoors(int32 DeckIndex, float Fraction) override;
    void CloseRecoveryTransferDoor(int32 DeckIndex) override;

protected:
    virtual void BeginPlay() override;
    void ApplyOrionDefaults();
    void ApplyOrionFixedPoints();

private:
    void ConfigureBulkhead();
    void UpdateFighterTransfer(float DeltaTime);
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void UpdateDeckSignals();
    friend class FFalconOrionScaleTrial;
    void RefreshDeckTugs();
    UPROPERTY()
    TObjectPtr<UStaticMesh> TowTractorMesh;
    TMap<TWeakObjectPtr<USceneComponent>, TWeakObjectPtr<UStaticMeshComponent>> ActiveTugs;
    FTimerHandle SignalTimer;
    TWeakObjectPtr<class UMaterialInstanceDynamic> SternMarkers;
    int32 LastSternSignal = INDEX_NONE;
    struct FMarshaller
    {
        TWeakObjectPtr<class USkeletalMeshComponent> Driver;
        FName Signal;
        double RetryAt = 0;
        double ClearUntil = 0;
        void Release();
    };
    FMarshaller Marshals[4];
    const Mission* FighterTransferMission = nullptr;
    bool bPreparingLaunch = false;
    bool bPlayerLaunchAlert = false;
    bool bFighterTransferInProgress = false;
    bool bPilotBoarded = false;
    float BoardingCloseElapsed = 0.f;
    TArray<TWeakObjectPtr<class AFighterActor>> BoardingFighters;
    float FighterTransferElapsed = 0.f;
    void CreateReadyingRoom();

    UPROPERTY(VisibleAnywhere, Category="Carrier|Launch")
    TObjectPtr<UOrionLaunchBayComponent> LaunchBayPresentation;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Launch")
    TObjectPtr<UAudioComponent> LaunchBayKlaxon;

    UPROPERTY(EditAnywhere, Category="Carrier|Launch")
    TObjectPtr<USoundCue> LaunchBayKlaxonCue;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Bulkhead")
    TObjectPtr<UStaticMeshComponent> PositiveBulkheadDoor;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Bulkhead")
    TObjectPtr<UStaticMeshComponent> NegativeBulkheadDoor;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<USceneComponent> FighterReadyingRoom;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> ReadyingRearDeck;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<UStaticMeshComponent> PositiveFighterElevator;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<UStaticMeshComponent> NegativeFighterElevator;

    UPROPERTY()
    TObjectPtr<UStaticMesh> OriginalOrionHull;

    UPROPERTY()
    TObjectPtr<UStaticMesh> CutOrionHull;

    UPROPERTY()
    TObjectPtr<UStaticMesh> RecoveryCutHull;

    UPROPERTY()
    TObjectPtr<UStaticMesh> StarboardCutHull;

    UPROPERTY()
    FOrionRecoveryBay RecoveryBays[2];

    UPROPERTY()
    TObjectPtr<UMaterialInterface> RecoveryShieldMaterial;

    UPROPERTY()
    TObjectPtr<UStaticMesh> RecoveryShieldPlane;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> RecoveryWhiteLens;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> RecoveryRedLens;
};
