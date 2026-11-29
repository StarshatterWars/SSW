/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright © 2025–2026. All Rights Reserved.

    ORIGINAL WORK:
    Starshatter 4.5
    Copyright © 1997–2004 Destroyer Studios LLC
    Original Author: John DiCamillo

    SUBSYSTEM:    StarshatterWars
    FILE:         Sim.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Simulation Universe (UE-compliant, non-UObject)
    NOTE: SimRegion is defined in SimRegion.h / SimRegion.cpp
*/

#pragma once
#include "PreparedSceneGate.h"
#include "HullRegistry.h"

#include "GameStructs_products.h"
#include "GameStructs_economy.h"
#include "ContractAI.h"
#include "ContractTransactions.h"
#include "MiningAI.h"
#include "Types.h"
#include "Delegates/Delegate.h"
#include "Containers/Array.h"
#include "SimUniverse.h"
#include "SimScene.h"
#include "Physical.h"
#include "List.h"
#include "Text.h"

#include "SimRegion.h"     // MOVED OUT: SimRegion now lives here

// Minimal Unreal includes required for FVector / FColor:
#include "Math/Vector.h"
#include "Math/Color.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "GameStructs_System.h"

// +--------------------------------------------------------------------+

class UWorld;
class SimObject;
class SimObserver;
class SimHyper;
class SimSplash;
class SimElement;
class SimSystem;

class SimContact;
class SimShot;

class StarSystem;
class Orbital;
class OrbitalRegion;
class Asteroid;

class CameraManager;

class Ship;
class ShipDesign;
struct FS_PlayerGameInfo;

class Drone;
class Explosion;
class Debris;
class WeaponDesign;
class MotionController;
class Dust;
class Grid;
class Mission;
class MissionElement;
class MissionEvent;
class Hangar;
class FlightDeck;

class Terrain;
class TerrainPatch;

class SimModel;

// +--------------------------------------------------------------------+

class Sim : public SimUniverse
{
    friend class FLocalWorldStateCodec;
    friend class FLiveWorldResumeTest;
    friend class FCampaignFleetLiveTest;
    friend class FAutolandTargetSelectionTest;
    friend class FIndependentSurveyFlowTest;
    friend class FIndependentObjectiveFlowTest;
public:
    // NOTE: Keep only if Sim uses these directly.
    // Otherwise, prefer SimRegion::REAL_SPACE / SimRegion::AIR_SPACE.
    enum { REAL_SPACE, AIR_SPACE };

    Sim(MotionController* ctrl);
    virtual ~Sim();

    static Sim* GetSim() { return sim; }

    virtual void ExecFrame(double seconds);
    void SetNetworkWorld(UWorld* World);
    int32 CountPendingArenaRespawns(int32 Iff);
    bool HasSimulationAuthority() const;
    bool IsUnloadingMission() const { return bUnloadingMission; }
    bool IsNetworked() const;
    FEconomyState& GetEconomy();
    const FEconomyState& ReadEconomy() const;
    void AssignNetworkObjectId(SimObject& Object);

    void LoadMission(Mission* msn, bool preload_textures = false);
    void ExecMission();
    // Player-controlled carrier launch; no launch queue advances until requested.
    bool BoardOwnedTrainingFighter(FS_PlayerGameInfo& Profile, FGuid Hull, TFunctionRef<bool()> Persist, FText& Reason);
    bool CanRequestPlayerCarrierLaunch();
    bool RequestPlayerCarrierLaunch();
    bool IsTrainingLaunchLeaderPending();
    void CommitMission();
    void UnloadMission();

    void NextView();
    void ShowGrid(int show = true);
    bool GridShown() const;

    List<StarSystem>& GetSystemList();

    const char* FindAvailCallsign(int IFF);
    SimElement* CreateElement(const char* callsign, int IFF, int type = 0);
    void DestroyElement(SimElement* elem);

    Ship* CreateShip(
        const char* name,
        const char* reg_num,
        ShipDesign* design,
        const char* rgn_name,
        const FVector& loc,
        int IFF = 0,
        int cmd_ai = 0,
        const int* loadout = nullptr,
        FGuid PersistentHullId = FGuid()
    );

    Ship* FindShip(const char* name, const char* rgn_name = nullptr);
    Ship* FindShipByHullId(FGuid HullId);

    SimShot* CreateShot(
        const FVector& pos,
        const Camera& shot_cam,
        WeaponDesign* d,
        const Ship* ship = nullptr,
        SimRegion* rgn = nullptr
    );

    Explosion* CreateExplosion(
        const FVector& pos,
        const FVector& vel,
        EExplosionType type,
        float exp_scale,
        float part_scale,
        SimRegion* rgn = nullptr,
        SimObject* source = nullptr,
        SimSystem* sys = nullptr
    );

    Debris* CreateDebris(const FVector& pos, const FVector& vel, SimModel* model, double mass, SimRegion* rgn = nullptr);
    Asteroid* CreateAsteroid(const FVector& pos, int type, double mass, SimRegion* rgn = nullptr);

    void CreateSplashDamage(Ship* ship);
    void CreateSplashDamage(SimShot* shot);

    void DestroyShip(Ship* ship);

    // NETWORKING REMOVED: you will add UE networking later.
    // void NetDockShip(Ship* ship, Ship* carrier, FlightDeck* deck);

    virtual Ship* FindShipByObjID(uint32 objid);
    virtual SimShot* FindShotByObjID(uint32 objid);

    // Native subscribers release UI, input, actors and timers before deletion.
    FSimpleMulticastDelegate OnMissionUnloading;
    FHullRegistry HullRegistry;

    // Server-side hooks for an Unreal replication consumer. References are
    // borrowed for the duration of the broadcast.
    DECLARE_MULTICAST_DELEGATE_OneParam(FShipStateChanged, const Ship&);
    FShipStateChanged OnShipTargetChanged;
    FShipStateChanged OnShipEmconChanged;
    FShipStateChanged OnShipDamageApplied;

    // Simulation lifecycle notifications for presentation and future UE networking.
    // Subscribers receive borrowed objects synchronously and must not mutate region lists.
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FShipTransferred, const Ship&, const SimRegion&, const SimRegion&);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FProjectileAdded, const SimShot&, const SimRegion&);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FShipRetired, const Ship&, const SimRegion&);
    FShipTransferred OnShipTransferred;
    FProjectileAdded OnProjectileAdded;
    FShipRetired OnShipRetired;
    Mission* GetMission() { return mission; }
    void ResolveAgentAssignment(bool bSucceeded);
    const FSSWProductionStock* GetProductionStock(const FSSWProductionFacility& Facility);
    struct FActiveHaul
    {
        FGuid Id;
        FSSWContractTerms Terms;
        int32 Jumps = INDEX_NONE;
        bool bDelivering = false;
    };
    TArray<FActiveHaul> GetActiveHauls();
    enum class ETrainingContractAction : uint8 { Accept, Bid, Deliver, Claim, Abandon };
    const TMap<FName, FContractTransaction>& GetTrainingContracts();
    int64 GetTrainingContractBalance() const;
    FText ExecuteTrainingContract(FName ContractId, ETrainingContractAction Action, int64 Bid);
    bool RequestTrainingContract(FName,ETrainingContractAction,int64,TFunction<void(bool,const FText&,FGuid)>&&,FText&);
    static const FName TrainingContractPilot;
    static constexpr double TrainingDeliveryRange = 2000.0;


    List<MissionEvent>& GetEvents() { return events; }
    List<SimRegion>& GetRegions() { return regions; }

    SimRegion* FindRegion(const char* name);
    SimRegion* FindRegion(OrbitalRegion* rgn);
    SimRegion* FindRegion(const FString& Name); 

    SimRegion* FindNearestSpaceRegion(SimObject* object);
    SimRegion* FindNearestTerrainRegion(SimObject* object);
    SimRegion* FindNearestRegion(SimObject* object, int type);
    SimRegion* FindNearestSpaceRegion(const Orbital* orb);
    SimRegion* FindNearestSpaceRegionAt(const FVector& loc);

    bool ActivateRegion(SimRegion* rgn);

    void RequestHyperJump(
        Ship* obj,
        SimRegion* rgn,
        const FVector& loc,
        int type = 0,
        Ship* fc_src = nullptr,
        Ship* fc_dst = nullptr,
        bool bStopOnArrival = false
    );

    SimRegion* GetActiveRegion() { return active_region; }
    StarSystem* GetStarSystem() { return star_system; }
    SimScene* GetScene() { return scene; }

    Ship* GetPlayerShip();
    SimElement* GetPlayerElement();
    Orbital* FindOrbitalBody(const char* name);

    void SetSelection(Ship* s);
    bool IsSelected(Ship* s);
    ListIter<Ship> GetSelection();
    void ClearSelection();
    void AddSelection(Ship* s);

    void SetTestMode(bool t = true);

    bool IsTestMode() const { return test_mode; }
    bool IsActive()   const;
    bool IsComplete() const;
    /** Recovery ends the player flight without changing mission outcome. */
    bool HasPlayerDocked() const { return bPlayerDocked; }
    void NotifyPlayerDocked() { bPlayerDocked = true; }

    MotionController* GetControls() const { return ctrl; }

    SimElement* FindElement(const char* name);
    int GetAssignedElements(SimElement* elem, List<SimElement>& assigned);
    List<SimElement>& GetElements() { return elements; }
    ListIter<MissionElement> GetMissionElements();

    MissionElement* CreateMissionElement(SimElement* elem);

    Hangar* FindSquadron(const char* name, int& index);

    void ResolveInstructionTargets();
    void SpawnMissionElement(const char* Name);

    void SkipCutscene();
    void ResolveTimeSkip(double seconds);

    void ResolveHyperList();
    void ResolveSplashList();

    void ExecEvents(double seconds);
    void ProcessEventTrigger(int type, int event_id = 0, const char* ship = nullptr, int param = 0);

    double MissionClock() const;
    void PrepareCutscenePlayback(const Mission* PreparedMission);
    void BeginPreparedCutscenePlayback(const Mission* PreparedMission);
    bool NeedsTrainingLaunchClearance() const;
    // Ground lessons remain accepted while the pilot physically travels to Janek.
    bool BeginSurfaceTrainingTransit(int32 MissionId,FText& Reason);
    bool AtSurfaceTrainingDestination() const;
    bool HasSurfaceTrainingClearance() const;
    void EnsureTrainingSurfaceBase();
    uint32 StartTime() const { return start_time; }
    class FNativeSimulationWorker& GetSimulationWorker();
    uint64 GetSimulationEpoch()const{return SimulationEpoch;}
    uint64 NextSimulationRequest(){return ++SimulationRequest;}

protected:
    bool FindReadyPlayerLaunchSlot(Ship* Player, Hangar*& CarrierHangar, int& Squadron, int& Slot);
    FPreparedSceneGate PreparedSceneGate;
    TWeakObjectPtr<UWorld> NetworkWorld;
    uint32 NextNetworkObjectId = 1;
    friend class TrafficAI;
    void TickIndustry(double Seconds);
    void TickIndustrialActors(double Seconds);
    void TickLegacyJanusActors(double DeltaSeconds);
    void CreateRegions();
    void CreateElements(const char* SpawnName = nullptr);
    void CopyEvents();
    void BuildLinks();

    static Sim* sim;

    SimRegion* active_region = nullptr;
    StarSystem* star_system = nullptr;
    SimScene* scene = nullptr;
    Dust* dust = nullptr;
    CameraManager* cam_dir = nullptr;

    List<SimRegion>      regions;
    List<SimRegion>      rgn_queue;
    List<SimHyper>       jumplist;
    List<SimSplash>      splashlist;
    List<SimElement>     elements;
    List<SimElement>     finished;
    List<MissionEvent>   events;
    List<MissionElement> mission_elements;

    MotionController* ctrl = nullptr;

    bool bPlayerDocked = false;
    bool bUnloadingMission = false;
    bool        test_mode = false;
    bool        grid_shown = false;
    Mission* mission = nullptr;
    uint32      start_time = 0;
    bool bResolvingTimeSkip = true;

    // Non-owning pointers to staged AI wingmen of the current player flight.
    // Cleared before mission ships are destroyed.
    TArray<Ship*> DeferredPlayerWingmen;
    struct FMiningRun
    {
        double Time = 0.0;
        double NextPulse = 0.0;
        double TransferAt=0;
        bool bWaitingForInventory=false;
        uint64 InventoryRevision=0;
        bool bDelivering = false;
        double LoadedTonnes = 0;
        ContractAI Contract;
        MiningAI::ScanResult AsteroidScan;
        double NextScan = 0.0;
        TOptional<int> DepositId;
        TOptional<FVector> MiningOffset;
        TOptional<FVector> AsteroidDetour;
    };
    TMap<int32, FMiningRun> JanekMiningRuns;
    FName AssignedAgentPilot;
    int32 AssignedAgentMissionId = INDEX_NONE;
    FContractAccounts TrainingContractAccounts;
    bool bContractWorkerPending=false,bMarketWorkerPending=false,bContractDirty=true;
    int64 NextContractMaintenanceUtc=0;
    TMap<FName, FContractTransaction> TrainingContracts;
    TMap<FName, FSSWProductionStock> ProductionViews;
    TUniquePtr<class EconomyAI> EconomyController;
    double IndustrySeconds = 0;
    double MarketSeconds = 0;
    bool bMarketDirty=true;
    uint64 EconomyRevision=0;
    int64 NextMarketExpiryUtc=0;
    FDelegateHandle MarketChangeHandle;
    FEconomyState LocalEconomy;
    TUniquePtr<class FNativeSimulationWorker> SimulationWorker;
    uint64 SimulationEpoch=1,SimulationRequest=0;
    FSSWProductionStock JanekRefinery;
    Ship* DeferredLaunchPlayer = nullptr;
    Ship* PendingLaunchPlayer = nullptr; // staged player, awaiting click / timeout
    bool bPlayerLaunchRequested = false;
    double OrionTrainingLeaderHoldSeconds = 0.0;

};
