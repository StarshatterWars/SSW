/*  Project Starshatter 4.5
    Destroyer Studios LLC
    Copyright © 1997-2004. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         Ship.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Starship (or space/ground station) class

    UE PORT NOTES
    =============
    - Plain C++ class (notxa UObject)
    - Keeps Starshatter core types (Text, List, Color, etc.)
    - Replaces Bitmap with UTexture2D* (forward-declared)
    - Uses forward declarations aggressively to keep header light
    - Converts Vec3 and Point to FVector (requires minimal UE include)
*/

#pragma once

#include "Types.h"
#include "SimObject.h"
#include "FreightManifest.h"
#include "List.h"
#include "DetailSet.h"

#include "Math/Vector.h" // FVector
#include "Math/Color.h"
#include "GameStructs.h"
#include "ShipExplosion.h"
#include "GameStructs_System.h"

// +--------------------------------------------------------------------+

class SimShot;
class Drone;

class UTexture2D;

class CombatUnit;
class Computer;
class SimContact;
class Drive;
class SimElement;
class SimSystem;
class FShipEquipment;
class SimObject;
class SimDirector;
class Farcaster;
class FlightComputer;
class FlightDeck;
class LandingGear;
class Hangar;
class HardPoint;
class InboundSlot;
class Instruction;
class LandingGear;
class MotionController;
class NavLight;
class NavSystem;
class PowerSource;
class QuantumDrive;
class RadioMessage;
class Shield;
class ShieldRep;
class ShipDesign;
class ShipKiller;
class Solid;
class AShipActor;
class Skin;
class USound;
class Sensor;

class Thruster;
class Weapon;
class WeaponDesign;
class WeaponGroup;

class SimScene;
class SimRegion;
class Sim;

// +--------------------------------------------------------------------+

class Ship : public SimObject, public SimObserver
{
public:
    Ship* AsShip() override { return this; }
    static const char* TYPENAME() { return "Ship"; }

    enum TRAN_TYPE {
        TRANSITION_NONE,
        TRANSITION_DROP_CAM,
        TRANSITION_DROP_ORBIT,
        TRANSITION_MAKE_ORBIT,
        TRANSITION_TIME_SKIP,
        TRANSITION_DEATH_SPIRAL,
        TRANSITION_DEAD
    };

    enum FLIGHT_MODEL { FM_STANDARD, FM_RELAXED, FM_ARCADE };
    enum LANDING_MODEL { LM_STANDARD, LM_EASIER };

    // CONSTRUCTORS:
    Ship(const char* ship_name, const char* reg_num, ShipDesign* design, int IFF = 0, int cmd_ai = 0, const int* loadout = 0);
    
    Ship(
        const char* ship_name,
        const char* reg_num,
        const FShipDesign* unreal_design,
        int IFF = 0,
        int cmd_ai = 0,
        const int* loadout = nullptr
    );

    Ship(
        const char* ship_name,
        const char* reg_num,
        ShipDesign* design,
        int IFF,
        int cmd_ai,
        const int* loadout,
        bool bCreateAI, FGuid InHullId = FGuid());

    virtual ~Ship();
    const FGuid& GetHullId() const { return PermanentHullId; }
    FShipEquipment* GetEquipment() const {return Equipment.Get();}

    int operator==(const Ship& s) const { return id == s.id; }

    static void       Initialize();
    static void       Close();

    virtual void      ExecFrame(double seconds);
    virtual void      AeroFrame(double seconds);
    virtual void      StatFrame(double seconds);
    virtual void      DockFrame(double seconds);
    virtual void      LinearFrame(double seconds);
    virtual void      ExecSensors(double seconds);

    void              ExecNavFrame(double seconds);
    void              ExecPhysics(double seconds);
    void              ExecThrottle(double seconds);
    void              ExecSystems(double seconds);

    virtual void      Activate(SimScene& scene);
    virtual void      Deactivate(SimScene& scene);
    virtual void      SelectDetail(double seconds);
    virtual void      SetRegion(SimRegion* rgn);

    void              InitializeRuntimeSystemsFromDesign();
    void              InitializeRuntimeWeaponsFromDesign();
    void              InitializeRuntimeLandingGearFromDesign();
    void              InitializeRuntimeFlightDecksFromDesign();
    void              InitializeRuntimeHangarFromDesign();
    void              InitializeRuntimeDeathSpiralFromDesign();
    
    // NOTE: Bitmap replaced by UTexture2D*
    virtual int       GetTextureList(List<UTexture2D*>& textures);

    // DIRECTION:
    virtual void      SetControls(MotionController* m);
    
    void              SetDirectorInfo(const char* msg) { director_info = msg; }
    const char*       GetDirectorInfo() const { return director_info; }
    void              SetAIMode(int n) { ai_mode = (BYTE)n; }
    int               GetAIMode() const { return (int)ai_mode; }
    void              SetCommandAILevel(int n) { command_ai_level = (BYTE)n; }
    int               GetCommandAILevel() const { return command_ai_level; }
    virtual EOPSMode  GetFlightPhase() const { return flight_phase; }
    virtual void      SetFlightPhase(EOPSMode phase);
    bool              IsNetObserver() const { return net_observer_mode; }
    void              SetNetObserver(bool n) { net_observer_mode = n; }

    bool              IsInvulnerable() const { return invulnerable; }
    void              SetInvulnerable(bool n) { invulnerable = n; }

    double            GetHelmHeading() const { return helm_heading; }
    double            GetHelmPitch() const { return helm_pitch; }
    void              SetHelmHeading(double h);
    void              SetHelmPitch(double p);
    virtual void      ApplyHelmYaw(double y);
    virtual void      ApplyHelmPitch(double p);
    virtual void      ApplyPitch(double pitch_acc); // override for G limiter

    void              ArcadeStop() { arcade_velocity *= 0; }

    virtual void      SetDirector(SimDirector* d) { dir = d; }
    SimDirector*      GetDirector() const { return dir; }

    virtual void      SetNetworkControl(SimDirector* net_ctrl = 0);
    SimDirector*      GetNetworkControl() const { return net_control; }

    // CAMERA:
    FVector           GetBridgeLocation() const { return bridge_vec; }
    FVector           GetChaseLocation() const { return chase_vec; }
    FVector           GetTransitionLocation() const { return transition_loc; }
    int               GetTransitionType() const { return transition_type; }
    float             GetTransitionTimeRemaining() const { return transition_time; }

    // FLIGHT DECK:
    Ship*             GetController() const;
    int               NumInbound() const;
    int               NumFlightDecks() const;
    FlightDeck*       GetFlightDeck(int i = 0) const;
    Ship*             GetCarrier() const { return carrier; }
    void              BeginCarrierLaunchClearance() { bClearingLaunchCarrier = true; }
    bool              IsClearingLaunchCarrier(const Ship* Other);
    FlightDeck*       GetDock() const { return dock; }
    static bool       IsTransferStationName(const FString& Name);
    bool              IsTransferStation() const;
    bool              GetTransferBerth(int32 Index, double FreighterRadius, FVector& OutPosition) const;
    bool              GetExternalBerthGuidance(int32 Index, double CraftRadius, struct FExternalBerthGuidance& Out) const;
    void              SetCarrier(Ship* c, FlightDeck* d);
    void              Stow();
    InboundSlot*      GetInbound() const { return inbound; }
    void              SetInbound(InboundSlot* s);

    // DRIVE SYSTEMS:
    PowerSource*      GetPrimaryFuelSource() const;
    int               GetFuelLevel() const; // (0-100) percent of full tank
    void              SetAugmenter(bool enable);
    double            GetThrust(double seconds) const;
    double            GetVelocityLimit() const { return vlimit; }
    Drive*            GetMainDrive() const { return main_drive; }

    double            GetThrottle() const { return throttle; }
    void              SetThrottle(double percent);

    double            GetThrottleRequest() const { return throttle_request; }
	void              SetThrottleRequest(double t) { if (!HasManualThrottle()) throttle_request = t; }
    void SetManualThrottle(double percent);
    void SetNetworkPilot(bool bAssigned);
    bool HasNetworkPilot() const { return bNetworkPilot; }
    bool CanUseManualFlight() const;
    bool HasManualThrottle() const;
    void SetManualRotationAxis(int32 Axis, double Value);
    void ClearManualRotationInput();
    void ExecManualRotation(double Seconds);
    void EnableManualFlight();
    void SetManualTranslationAxis(int32 Axis, double Value);
    void SetManualAugmenter(bool Enabled);
    void StopManualFlight();


    bool              GetAugmenter() const { return augmenter; }
    QuantumDrive*     GetQuantumDrive() const { return quantum_drive; }
    Farcaster*        GetFarcaster() const { return farcaster; }
    bool              IsAirborne() const;
    bool              IsDropCam() const { return transition_type == TRANSITION_DROP_CAM; }
    bool              IsDropping() const { return transition_type == TRANSITION_DROP_ORBIT; }
    bool              IsAttaining() const { return transition_type == TRANSITION_MAKE_ORBIT; }
    bool              IsSkipping() const { return transition_type == TRANSITION_TIME_SKIP; }
    bool              IsDying() const { return transition_type == TRANSITION_DEATH_SPIRAL; }
    bool              IsDead() const { return transition_type == TRANSITION_DEAD; }
    bool              InTransition() const { return transition_type != TRANSITION_NONE; }
    void              DropOrbit();
    void              MakeOrbit();
    bool              CanTimeSkip();
    bool              IsInCombat();
    void              TimeSkip();
    void              DropCam(double time = 10, double range = 0);
    void              DeathSpiral();
    void              CompleteTransition();
    void              SetTransition(double trans_time, int trans_type, const FVector& trans_loc);

    double            GetCompassHeading() const;
    double            GetCompassPitch() const;
    double            GetAltitudeMSL() const;
    double            GetAltitudeAGL() const;
    double            GetGForce() const;
    double            GetVLimit() const;

    virtual void      SetupAgility();

    // FLIGHT CONTROL SYSTEM (FLCS):
    void              ExecFLCSFrame();
    void              CycleFLCSMode();
    void              SetFLCSMode(EFLCSMode mode);
    EFLCSMode         GetFLCSMode() const;

	void              SetFLCS(FlightComputer* c) { flcs = c; }  
    FlightComputer*   GetFLCS();

    void              SetTransX(double t);
    void              SetTransY(double t);
    void              SetTransZ(double t);

    bool              IsGearDown();
    void              LowerGear();
    bool              CanRaiseGear() const;
    void              RaiseGear();
    void              ToggleGear();
    void              ToggleNavlights();

    // WEAPON SYSTEMS:
    virtual void      CheckFriendlyFire();
    virtual void      CheckFire(bool c) { check_fire = c; }
    virtual bool      CheckFire() const { return (check_fire || net_observer_mode) ? true : false; }
    virtual void      SelectWeapon(int n, int w);
    virtual bool      FireWeapon(int n);
    virtual bool      FirePrimary() { return FireWeapon(primary); }
    virtual bool      FireSecondary() { return FireWeapon(secondary); }
    virtual bool      FireDecoy();
    virtual void      CyclePrimary();
    virtual void      CycleSecondary();
    virtual Weapon*    GetPrimary() const;
    virtual Weapon*    GetSecondary() const;
    virtual Weapon*    GetWeaponByIndex(int n);
    virtual WeaponGroup* GetPrimaryGroup() const;
    virtual WeaponGroup* GetSecondaryGroup() const;
    virtual Weapon*    GetDecoy() const;
    virtual List<SimShot>& GetActiveDecoys();
    virtual void      AddActiveDecoy(Drone* d);
    virtual int* GetLoadout() { return loadout; }
    bool ApplyDockedLoadout(const TArray<int32>& Stations);

    List<SimShot>& GetThreatList();
    void              AddThreat(SimShot* s);
    void              DropThreat(SimShot* s);

    virtual bool         Update(SimObject* obj);
    virtual const char* GetObserverName() const { return name; }

    virtual int       GetMissileEta(int index) const;
    virtual void      SetMissileEta(int id, int eta);

    virtual WeaponDesign* GetPrimaryDesign() const;
    virtual WeaponDesign* GetSecondaryDesign() const;

    virtual void      SetTarget(SimObject* t, SimSystem* sub = 0, bool from_net = false);
    virtual SimObject* GetTarget() const { return target; }
    virtual SimSystem* GetSubTarget() const { return subtarget; }
    virtual void      CycleSubTarget(int dir = 1);
    virtual void      DropTarget();
    virtual void      LockTarget(ESimObject type = ESimObject::SHIP, bool closest = false, bool hostile = false);
    virtual void      LockTarget(SimObject* candidate);
    virtual bool      IsTracking(SimObject* tgt);
    virtual bool      GetTrigger(int i) const;
    virtual void      SetTrigger(int i);

    Ship*             GetWard() const { return ward; }
    void              SetWard(Ship* s);

    // SHIELD SYSTEMS:
    using Physical::InflictDamage;
    void InflictDamage(double Damage,int Type) override { Physical::InflictDamage(Damage,Type); }
    virtual double    InflictDamage(double damage, SimShot* shot = 0, int hit_type = 3, FVector hull_impact = FVector(0, 0, 0));
    virtual double    InflictSystemDamage(double damage, SimShot* shot, FVector impact);

    virtual void      InflictNetDamage(double damage, SimShot* shot = 0);
    virtual void      InflictNetSystemDamage(SimSystem* system, double damage, BYTE type);
    virtual void      SetNetSystemStatus(SimSystem* system, SYSTEM_STATUS status, int power, int reactor, double avail);
    virtual void      SetIntegrity(float n) { integrity = n; }

    virtual void      Destroy();
    virtual int       GetShieldStrength() const;
    virtual int       GetHullStrength() const;
    virtual int       HitBy(SimShot* shot, FVector& impact);
    virtual int       CollidesWith(Physical& o);

    // SENSORS AND VISIBILITY:
    virtual int       GetContactID() const { return contact_id; }
    virtual int       GetIFF() const { return IFF_code; }
    virtual void      SetIFF(int iff);
    virtual FColor    MarkerColor() const;
    static FColor     IFFColor(int iff);
    virtual void      DoEMCON();
    virtual double    PCS() const;
    virtual double    ACS() const;
    int               GetNumContacts() const;   // actual sensor contacts
    bool CanShareTracks() const;
    List<SimContact>& GetContactList();

    virtual ESensorMode GetSensorMode() const;
    virtual void        SetSensorMode(ESensorMode mode);

    virtual void      LaunchProbe();
    virtual Weapon*    GetProbeLauncher() const { return probe; }
    virtual Drone*     GetProbe() const { return sensor_drone; }
    virtual void       SetProbe(Drone* d);
    virtual int        GetEMCON() const { return emcon; }
    virtual void       SetEMCON(int e, bool from_net = false);
    virtual SimContact* FindContact(SimObject* s) const;
    virtual bool       IsHostileTo(const SimObject* o) const;

    // GENERAL ACCESSORS:
    const char*       Registry() const { return regnum; }
    void              SetName(const char* ident) { strcpy_s(name, ident); }
    const ShipDesign* Design() const { return design; }
    void AssignMilitaryCargo();
    void SetSimulatedCargo(SSWFreightManifest::FLoad Load);
    void SetNpcCargoProjection(FName Inventory,SSWFreightManifest::FLoad Load);
    FName CargoProjectionInventory;
    FName GetCargoInventoryKey() const;
    void SyncCargoInventory();
    void SyncCargoInventory(FEconomyState&);
    void ApplyCargoInventoryToManifest();
    void ApplyCargoInventoryToManifest(const FEconomyState&);
    void BindCargoInventory(FGuid Hull);
    bool RestoreSavedCargoInventory(FGuid Id);
    bool RepairAtStation();
    double LoadMinedOre(const FString& Mineral, double Tonnes, bool bRecordInventory = true);
    double UnloadMinedOre(double Tonnes, bool bRecordInventory = true);
    double GetMinedOreTonnes() const;
    struct FSealedCourierPackage
    {
        FName ContractId;
        double Tonnes = 0.0;
    };
    double GetCargoUsedTonnes() const;
    bool LoadCourierPackage(FName ContractId, double Tonnes);
    bool HasCourierPackage(FName ContractId) const;
    void RemoveCourierPackage(FName ContractId);
    const FSealedCourierPackage* GetCourierPackage() const { return CourierPackage.GetPtrOrNull(); }

    int32 GetDockedCargoTransferQuantity() const;
    int32 TransferCargoToDock();
    EFreighterLoadStatus GetFreighterLoadStatus() const;
    const TOptional<SSWFreightManifest::FLoad>& GetCargoManifest() const { return CargoManifest; }
    const char*       Abbreviation() const;
    FString GetContactLabel() const;
    const char*        DesignName() const;
    const char*        DesignFileName() const;
    static const char* GetShipClassName(int c);
    static int         ClassForName(const char* name);
    const char*        GetShipClassName() const;

    // Add this:
    static const char* GetShipClassName(CLASSIFICATION classification) { return GetShipClassName(static_cast<int>(classification)); }
    CLASSIFICATION    GetClassification() const;
    bool              IsGroundUnit() const;
    bool              IsStarship() const;
    FVector GetCombatAllocation() const;
    void SetCombatAllocation(FVector Shares);
    void ResetCombatAllocation();
    bool HasManualCombatAllocation() const { return !CombatAllocation.IsNearlyZero(); }
    bool              IsDropship() const;
    bool              IsStatic() const;
    bool              IsPlayer() const { return player_ship; }
    bool              IsRogue() const;
    void              SetRogue(bool r = true);
    int               GetFriendlyFire() const { return ff_count; }
    void              SetFriendlyFire(int f);
    void              IncFriendlyFire(int f = 1);
    double            Agility() const { return agility; }
    double            GetMissionClock() const;
    int32             GetMissionClockMS() const;
    Graphic*          GetCockpit() const;
    void              ShowCockpit();
    void              HideCockpit();
    int               Value() const;
    double            AIValue() const;
    static int        Value(int type);

    const Skin*         GetSkin() const { return skin; }
    void                UseSkin(const Skin* s) { skin = s; }
    void                ShowRep();
    void                HideRep();
    void                EnableShadows(bool enable);

    void SetPlayerShip(bool bPlayer) { player_ship = bPlayer; }

    int                 GetRespawnCount() const { return respawns; }
    void                SetRespawnCount(int r) { respawns = r; }
    const FVector&      GetRespawnLoc() const { return respawn_loc; }
    void                SetRespawnLoc(const FVector& rl) { respawn_loc = rl; }

    double              GetWarpFactor() const { return warp_fov; }
    void                SetWarp(double w) { warp_fov = (float)w; }

    void                MatchOrientation(const Ship& s);

    // ORDERS AND NAVIGATION:
    void                    ExecEvalFrame(double seconds);
    void                    SetLaunchPoint(Instruction* pt);
    void                    AddNavPoint(Instruction* pt, Instruction* afterPoint = 0);
    void                    DelNavPoint(Instruction* pt);
    void                    ClearFlightPlan();
    Instruction*            GetNextNavPoint();
    int                     GetNavIndex(const Instruction* n);
    double                  RangeToNavPoint(const Instruction* n);
    void                    SetNavptStatus(Instruction* n, INSTRUCTION_STATUS status);
    List<Instruction>&      GetFlightPlan();
    int                     FlightPlanLength();
    CombatUnit*             GetCombatUnit() const { return combat_unit; }
    SimElement*             GetElement() const { return element; }

    Ship*                   GetLeader() const;
    void                    SetLeader(Ship* Leader);

    int                     GetElementIndex() const;
    int                     GetOrigElementIndex() const;
    void                    SetElement(SimElement* e);

    Instruction*            GetRadioOrders() const;
    void                    ClearRadioOrders();
    void                    HandleRadioMessage(RadioMessage* msg);
    // Navigation uses actual BP hull geometry when the data-table design has
    // only an import scale in its radius field. Simulation coordinates remain legacy.
    double GetNavigationHullRadius() const { return navigation_hull_radius > 0.0 ? navigation_hull_radius : GetRadius(); }
    double GetContactSpeed() const { return ScriptedContactSpeed.Get(GetVelocity().Size()); }
    void SetScriptedContactSpeed(double Speed)
    {
        ScriptedContactSpeed = Speed;
        bScriptedMotionLastFrame = true;
    }
    // End/hold a scripted industrial movement task without leaving arcade drift
    // or an old angular/throttle request for the ordinary controller to resume.
    void StopScriptedMotion()
    {
        velocity=FVector::ZeroVector;arcade_velocity=FVector::ZeroVector;
        SetAngularVelocity(FVector::ZeroVector);SetThrottleRequest(0);
        SetScriptedContactSpeed(0);
    }
    void SetNativeCockpitRequested(bool Requested) {bNativeCockpitRequested=Requested;}
    bool IsNativeCockpitRequested() const {return bNativeCockpitRequested;}
    void BindNativePresentation(AShipActor* Actor);
    AShipActor* GetNativePresentation() const;
    void ExpandNativeCollisionRadius(double Value) {if(FMath::IsFinite(Value)&&Value>radius) radius=Value;}
    bool GetNativeWeaponMuzzle(const Weapon* W,int32 Index,FVector& Position,Camera& Frame) const;
    void SetNavigationHullRadius(double value) { if (FMath::IsFinite(value) && value > 0.0) navigation_hull_radius = value; }
private:
    double navigation_hull_radius = 0.0;
    TOptional<double> ScriptedContactSpeed;
    bool bScriptedMotionLastFrame = false;
public:
    bool                    IsAutoNavEngaged();
    bool                    IsAutoTrackEngaged() const { return bAutoTrack; }
    bool                    SetAutoTrack(bool engage);
    Ship*                   GetAutoTrackTarget() const;
    const FVector*          GetFixedAutoTrackPoint() const;
    bool                    SetFixedAutoTrackPoint(const FVector& Point, const FString& ContactName);
    const FString&          GetFixedAutoTrackName() const { return FixedTrackName; }
    void                    SetAutoNav(bool engage = true);
    bool                    CanAutoLand() const;
    bool                    CanRequestAutoLand() const;
    Instruction*            GetPendingRTBWaypoint() const;
    bool                    IsAutoLandEngaged() const;
    bool                    CanBeginRecovery() const;
    bool                    SetAutoLand(bool engage = true);
    void                    CommandMode();

    void                    ClearTrack();
    void                    UpdateTrack();
    int                     TrackLength() const { return ntrack; }
    FVector                 TrackPoint(int i) const;

    // DAMAGE CONTROL AND ENGINEERING:
    List<SimSystem>&        RepairQueue() { return repair_queue; }
    double                  RepairSpeed() const;
    int                     RepairTeams() const;
    void                    RepairSystem(SimSystem* sys);
    void                    IncreaseRepairPriority(int task_index);
    void                    DecreaseRepairPriority(int task_index);
    void                    ExecMaintFrame(double seconds);
    bool                    AutoRepair() const { return auto_repair; }
    void                    EnableRepair(bool e) { auto_repair = e; }
    bool                    MasterCaution() const { return master_caution; }
    void                    ClearCaution() { master_caution = 0; }

    // SYSTEM ACCESSORS:
    List<SimSystem>&        GetSystems() { return systems; }
    List<WeaponGroup>&      GetWeapons() { return weapons; }
    bool HasMagazineIssue() const {return bMagazineIssue;}
    void SetMagazineIssue(bool Issued) {bMagazineIssue=Issued;}
    List<Drive>&            GetDrives() { return drives; }
    List<Computer>&         GetComputers() { return computers; }
    List<FlightDeck>&       GetFlightDecks() { return flight_decks; }
    List<PowerSource>&      GetReactors() { return reactors; }
    List<NavLight>&         GetNavLights() { return navlights; }
    Shield*                 GetShield() { return shield; }
    Solid*                  GetShieldRep() { return (Solid*)shieldRep; }
    Sensor*                 GetSensor() const { return sensor; }
    NavSystem*              GetNavSystem() { return navsys; }
    Thruster*               GetThruster() const { return thruster; }
    Hangar*                 GetHangar() { return hangar; }
    LandingGear*            GetGear() { return gear; }

    SimSystem*              GetSystem(int sys_id);

    static int              GetControlModel() { return control_model; }
    static void             SetControlModel(int n) { control_model = n; }
    static int              GetFlightModel() { return flight_model; }
    static void             SetFlightModel(int f) { flight_model = f; }
    static int              GetLandingModel() { return landing_model; }
    static void             SetLandingModel(int f) { landing_model = f; }
    static double           GetFriendlyFireLevel() { return friendly_fire_level; }
    static void             SetFriendlyFireLevel(double f) { friendly_fire_level = f; }

    List<NavLight>    navlights;
    List<FlightDeck>  flight_decks;
    List<LandingGear>  landing_gear;

protected:
    bool RestoreCourierPackageFromInventory(const FEconomyState& State);
    int               CheckShotIntersection(SimShot* shot, FVector& ipt, FVector& hpt, Weapon** wep = 0);
    WeaponGroup* FindWeaponGroup(const char* name);

    char              regnum[64];
    ShipDesign*       design;
    FGuid CargoInventoryId = FGuid::NewGuid();
    TOptional<SSWFreightManifest::FLoad> CargoManifest;
    TOptional<FSealedCourierPackage> CourierPackage;
    double FractionalMinedOre = 0.0;
    FVector CombatAllocation = FVector::ZeroVector;
    ShipKiller*       killer;
    DetailSet         detail;
    int               detail_level;
    Sim* sim;
    double            vlimit;
    double            agility;
    double            throttle;
    double            throttle_request;
    bool bManualThrottle = false;
    bool bMagazineIssue = false;
    bool bManualRotation = false;
    FVector ManualRotationInput = FVector::ZeroVector;
    FVector SmoothedManualRotation = FVector::ZeroVector;
    FVector ManualTranslationInput = FVector::ZeroVector;
    double ManualFlightLogElapsed = 0;

    bool              augmenter;
    float             wep_mass;
    float             wep_resist;

    int               IFF_code;
    int               cmd_chain_index;
    int               ff_count;
    EOPSMode          flight_phase;

    float death_spiral_time;
    ShipExplosion explosion[ShipExplosion::MaxExplosions];

    SimObject* target;
    SimSystem* subtarget;
    Ship* ward;
    int               check_fire;
    int               primary;
    int               secondary;

    const Skin*         skin;
    Solid*              cockpit;
    Drive*              main_drive;
    QuantumDrive*       quantum_drive;
    Farcaster*          farcaster;
    Shield*             shield;
    ShieldRep*          shieldRep;
    NavSystem*          navsys;
    FlightComputer*     flcs;
    Sensor* sensor;
    LandingGear* gear;
    Thruster* thruster;
    Weapon* decoy;
    Weapon* probe;
    Drone* sensor_drone;
    Hangar* hangar;
    List<SimShot>  decoy_list;
    List<SimShot>  threat_list;

    List<SimSystem>   systems;
    List<PowerSource> reactors;
    List<WeaponGroup> weapons;
    List<HardPoint>   hardpoints;
    List<Drive>       drives;
    List<Computer>    computers;
    List<Thruster>    thrusters;
    List<Sensor>      sensors;
    List<Shield>      shields;

    List<QuantumDrive> quantum_drives;
    List<Farcaster> farcasters;
    List<SimSystem>   repair_queue;

    CombatUnit* combat_unit;
    SimElement* element;
    int               orig_elem_index;
    Instruction* radio_orders;
    Instruction* launch_point;

    FVector           chase_vec;
    FVector           bridge_vec;

    const char* director_info;
    BYTE              ai_mode;
    BYTE              command_ai_level;
    EFLCSMode         flcs_mode;
    bool              net_observer_mode;

    float             pcs;  // passive sensor cross section
    float             acs;  // active  sensor cross section
    BYTE              emcon;
    BYTE              old_emcon;
    bool              invulnerable;

    bool              bClearingLaunchCarrier = false;
    DWORD             launch_time;
    DWORD             friendly_fire_time;

    Ship* carrier;
    FlightDeck* dock;
    InboundSlot* inbound;
    bool bAutoLand = false;
    bool bAutoTrack = false;
    SimRegion* FixedTrackRegion = nullptr;
    FVector FixedTrackPoint = FVector::ZeroVector;
    FString FixedTrackName;

    SimDirector* net_control;

    FVector* track;
    int               ntrack;
    DWORD             track_time;

    float             helm_heading;
    float             helm_pitch;

    float             altitude_agl;
    float             g_force;

    float             warp_fov;

    float             transition_time;
    int               transition_type;
    FVector           transition_loc;
    FVector           respawn_loc;
    int               respawns;

    bool              master_caution;
    bool              auto_repair;
    DWORD             last_repair_time;
    DWORD             last_eval_time;
    DWORD             last_beam_time;
    DWORD             last_bolt_time;

    int               missile_id[4];
    BYTE              missile_eta[4];
    bool              trigger[4];
    int* loadout;

    int               contact_id;

    static int        control_model;
    static int        flight_model;
    static int        landing_model;
    static double     friendly_fire_level;

    bool bNativeCockpitRequested=false;
    TWeakObjectPtr<AShipActor> NativePresentation;
    bool bNetworkPilot = false;
    const FShipDesign* UnrealDesign = nullptr;
    bool               player_ship = false;


public:
    void SetFormationOffset(const FVector& Offset);
    FVector GetFormationOffset() const;
    void ApplyLeaderFormation(double seconds);

private:
    friend class FWeaponLoadingParityTest;
    void RebuildRuntimeLoadout(const TArray<int32>& Stations);
    FVector formation_offset = FVector::ZeroVector;
    const FGuid PermanentHullId;
    TUniquePtr<FShipEquipment> Equipment;
};
