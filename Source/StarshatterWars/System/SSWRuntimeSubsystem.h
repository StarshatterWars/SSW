/*
    Project Starshatter Wars
    Fractal Dev Studios

    FILE:         SSWRuntimeSubsystem.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Owns the Starshatter game loop under Unreal Engine.

    BootSubsystem:
        Loads assets and tables

    GameInitSubsystem:
        Calls Init / InitGame / StartRuntime

    RuntimeSubsystem (this class):
        Owns GameLoop execution every frame
*/

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Containers/Ticker.h"
#include "GameStructs.h"

#include "KeyMap.h"
#include "SSWRuntimeSubsystem.generated.h"

class Starshatter;
class SimUniverse;
class Sim;
class Mission;
class CameraManager;
class MultiController;

class AExplosionActor;
class SimShot; class SimRegion; class AWaypointActor;
class UStaticMesh;
class Ship;
class ShipDesign;
class AActor;

class ASSWCameraManager;
class AShipActor;
class ANativeTerrainActor;
struct FPlanetClimateSample;
class ASystemSceneBuilder;


UCLASS()
class STARSHATTERWARS_API USSWRuntimeSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

public:
    bool Init();
    bool InitGame();

    void CreateWorld();

    void GameLoop();
    void OnSensorRangeUp();
    void OnSensorRangeDown();

    void UpdateWorld();
    void GameState();
    void UpdateScreen();
    void CollectStats();

public:
    void StartRuntime();
    void StopRuntime();

    void StartOrResumeGame();

    void SetGameMode(EGameMode NewMode);
    EGameMode GetGameMode() const;

    void SetPaused(bool bInPaused);
    bool IsPaused() const;

    uint32 GetTimeCompression() const;
    void SetTimeCompression(uint32 Comp);
    bool CanAccelerateTravel() const;
    const FPlanetClimateSample* GetActiveGroundClimate() const;
    static bool HasTravelThreats(Ship* Pilot);

    KeyMap& GetKeyMap() { return KeyCfg; }
    void MapKeys();

    void GetPlayerCam(int32 Mode);

    int32 GetLoadProgress() const { return LoadProgress; }
    const char* GetLoadActivity() const { return TCHAR_TO_ANSI(*LoadActivity); }

    void SetLoadProgress(int32 NewProgress) { LoadProgress = NewProgress; }
    void SetLoadActivity(const FString& NewActivity) { LoadActivity = NewActivity; }

    bool IsRuntimeInitialized() const { return bRuntimeInitialized; }
    bool IsRuntimeRunning() const { return bRuntimeRunning; }

    AShipActor* SpawnVisualForRuntimeShip(Ship* RuntimeShip);

private:
    bool TickRuntime(float DeltaSeconds);
    void HandleMissionUnloading();
    void RefreshShipPresentationRegion();

private:
    void InitMouse();

    void MapKeys(KeyMap* Mapping, int32 NumKeys);
    void MapKey(int32 Action, int32 Key, int32 Alt);

    void SetupSplash();

private:
    void HandleMenuState();
    void HandleLoadState();
    void HandlePlanState();
    void HandleCampaignState();
    void HandleExitState();

private:
    AActor* FindRegionActorForRuntimeShip(Ship* RuntimeShip) const;
public:
    FVector GetVisualSpawnLocationForRuntimeShip(Ship* RuntimeShip) const;
    FVector GetVisualLocationForRegion(SimRegion* Region, const FVector& SimPoint) const;
    double GetPresentationUnitsPerMeter(SimRegion* Region) const;
    bool GetCarrierVisualPoint(const Ship* Carrier, const FVector& SimPoint, FVector& OutPoint) const;
    void BeginMissionPresentation(ASystemSceneBuilder* Builder, Mission* Scenario = nullptr);
    void QueueFighterVisualWarmup(Mission& Scenario);
    void AdvanceFighterVisualWarmup();
    TOptional<float> GetFighterVisualWarmupProgress() const;
    void EndMissionPresentation();
    void SetSelectedJumpRoute(const TArray<FString>& Route) { SelectedJumpRoute = Route; }
    const TArray<FString>& GetSelectedJumpRoute() const { return SelectedJumpRoute; }
    void RefreshTravelPresentation(ASystemSceneBuilder* Builder = nullptr, bool bSnapShipPose = false);
    // Publish a prepared cinematic camera without advancing simulation time.
    void PrepareCutsceneView() { SyncLegacyCameraView(); }
    void PresentCutsceneCombatFrame(const Sim& CutsceneSim, double Seconds);
    void ClearCutsceneCombat(const Sim& CutsceneSim);
private:
    void SyncLegacyCameraView();
    TWeakObjectPtr<class AZodiacShipActor> CinematicZodiac;
    void UpdateMissionWaypoints();
    void ClearMissionWaypoints();
    TArray<FString> SelectedJumpRoute;
    double WaypointRefreshSeconds = 0;
    bool bSurfaceFlightPlanPrepared = false;
    void PrepareSurfaceFlightPlan(SimRegion* Region);
    bool bWaypointClassResolved = false;
    UPROPERTY(Transient) TSubclassOf<AWaypointActor> WaypointClass;
    TMap<FString, TWeakObjectPtr<AWaypointActor>> MissionWaypoints;
    void UpdateCombatVisuals(double Seconds, bool bPresentationPaused);
    void UpdateExplosionVisuals(double Seconds, bool bPresentationPaused);
    void SyncExplosionClock();
    SimRegion* ExplosionVisualRegion=nullptr;
    void ClearExplosionVisuals();
    TMap<uint64,TWeakObjectPtr<AExplosionActor>> ExplosionVisuals;
    void SyncBeamPresentationClock();
    void UpdateDebrisVisuals();
    TMap<class Debris*, TWeakObjectPtr<class ADebrisActor>> DebrisVisuals;
    void UpdateAsteroidVisuals();
    TWeakObjectPtr<AWaypointActor> AsteroidFieldContact;
    TMap<class Asteroid*,TWeakObjectPtr<AActor>> AsteroidVisuals;
    UPROPERTY(Transient) TMap<int32, TObjectPtr<UStaticMesh>> AsteroidVariantMeshes;
    void PreloadMissionWeaponPresentation(Mission& Scenario);
    void UpdateProjectileVisuals(double Seconds, bool bPresentationPaused);
    void ClearProjectileVisuals();
    struct FReleasePose
    {
        FVector Offset = FVector::ZeroVector;
        FQuat Rotation = FQuat::Identity;
        double Weight = 1.;
    };
    TMap<SimShot*, FReleasePose> ReleasePoses;
    TMap<SimShot*, TWeakObjectPtr<AActor>> ProjectileVisuals;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UObject>> MissionWeaponPresentationAssets;
    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<UClass>> MissionShipPresentationClasses;
    struct FFighterVisualRequest
    {
        const ShipDesign* Design = nullptr;
        FName ClassKey;
        double HullScale = 1.0;
    };
    struct FSuspendedFighterActor
    {
        TWeakObjectPtr<AActor> Actor;
        TArray<TWeakObjectPtr<UActorComponent>> TickingComponents;
        bool bHidden = false;
        bool bCollision = false;
        bool bTicking = false;
    };
    struct FPreparedFighterVisual
    {
        TWeakObjectPtr<AShipActor> Actor;
        const ShipDesign* Design = nullptr;
        double UnitsPerMeter = 0.0;
        TArray<FSuspendedFighterActor> SuspendedActors;
    };
    TArray<FFighterVisualRequest> FighterVisualRequests;
    TArray<FPreparedFighterVisual> PreparedFighterVisuals;
    int32 FighterVisualRequestsCompleted = 0;
    UPROPERTY(Transient) TObjectPtr<UStaticMesh> ProjectileFallbackMesh;
    UPROPERTY(Transient) TMap<FString,TObjectPtr<UStaticMesh>> ProjectileMeshes;
    TWeakObjectPtr<ASystemSceneBuilder> MissionPresentationBuilder;
    TWeakObjectPtr<ANativeTerrainActor> NativeTerrain;
    TArray<TWeakObjectPtr<AShipActor>> MissionPresentationShips;
    SimRegion* PresentedShipRegion = nullptr;
    Ship* PresentedPilot = nullptr;
    // Presentation only: fixed spawn offsets preserve legacy movement and navigation.
    TMap<Ship*, FVector> MissionPresentationOffsets;
    TMap<Ship*, double> MissionPresentationRadii;
    uint32 MissionPresentationSeed = 0;

    void EnsureMfdPanels();
    //UPROPERTY(Transient) TArray<TObjectPtr<class UMfdPanel>> MfdPanels;
    FVector ConvertLegacyShipLocationToUE(const FVector& LegacyLoc) const;
    FVector GetRegionVisualLocationForRuntimeShip(Ship* RuntimeShip) const;

private:
    bool bRuntimeInitialized = false;
    bool bRuntimeRunning = false;
    bool bRuntimeActive = true;
    bool bPaused = true;
    bool bNoSplash = true;

    float LastDeltaSeconds = 0.0f;

    double TimeMark = 0.0;
    int32 Minutes = 0;

    uint32 TimeCompression = 1;

    EGameMode GameMode = EGameMode::INIT;

    int32 LoadProgress = 0;
    FString LoadActivity;

    Starshatter* LegacyGame = nullptr;
    CameraManager* CamDir = nullptr;
	Sim* SimInstance = nullptr;
    MultiController* RuntimeInput = nullptr;

    KeyMap KeyCfg;

    int32 KeyMapArray[256] = {};
    int32 KeyAltArray[256] = {};

    FTSTicker::FDelegateHandle RuntimeTickerHandle;
};
