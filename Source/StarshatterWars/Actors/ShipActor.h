#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NavLightComponent.h"

#include "Components/AudioComponent.h"
#include "Sound/SoundCue.h"
#include "TimerManager.h"
#include "ShipActor.generated.h"

class UChildActorComponent;

class USceneComponent;
class Skin;
class UTexture2D;
class UStaticMesh;
class UStaticMeshComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UPointLightComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class FNativeShipGeometry;
class Camera;
class Ship;
class SimRegion;
class Drive;
class Thruster;
class ShipDesign;
class Weapon;
class UShipWeaponMountComponent;
class UShipProbeComponent;
class USpaceDustComponent;
class UShipDecoyComponent;

UENUM(BlueprintType)
enum class EShipFuelService : uint8
{
    Aviation,
    Propulsion
};

USTRUCT(BlueprintType)
struct FShipPointDef
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector LocalOffset = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FRotator LocalRotation = FRotator::ZeroRotator;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FName PointName = NAME_None;
};

//-------------------------------------------------------------
// Runtime Thruster FX
//-------------------------------------------------------------

USTRUCT()
struct FRuntimeThrusterFX
{
    GENERATED_BODY()

    UPROPERTY()
    FName PointName = NAME_None;

    UPROPERTY()
    EThrusterPortDir Direction = EThrusterPortDir::AFT;

    UPROPERTY()
    UNiagaraComponent* Flare = nullptr;

    UPROPERTY()
    UNiagaraComponent* Trail = nullptr;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Nozzle;

    UPROPERTY()
    int32 RuntimePortIndex = INDEX_NONE;

    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;

    float PortScale = 1.0f;
    float FlareScale = 1.0f;
    float TrailScale = 1.0f;
    float AudioMultiplier = 1.0f;
    float PresentedBurn = -1.0f;
    float PresentedPortScale = -1.0f;
};

UCLASS()
class STARSHATTERWARS_API AShipActor : public AActor
{
    GENERATED_BODY()

public:
    AShipActor();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Probe")
    TObjectPtr<UShipProbeComponent> ProbeComponent;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Decoy")
    TObjectPtr<UShipDecoyComponent> DecoyComponent;

    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaTime) override;

    virtual void BindRuntimeShip(Ship* InShip);
    void PrepareLaunchVisual(const ShipDesign& Design);
    void RefreshRuntimePresentationRegion(SimRegion* ActiveRegion, Ship* Pilot);
    int32 QueryNativeHullRay(const Camera& Frame,const FVector& Origin,const FVector& Direction,double Length,FVector& Hit,Weapon*& HitWeapon);
    int32 QueryNativeHullOverlap(const Camera& Frame,AShipActor& Other,const Camera& OtherFrame);
    bool GetSimulationWeaponMuzzle(const Camera& Frame,const Weapon* InWeapon,int32 Index,FVector& Position,Camera& MuzzleFrame);
    void SetPresentationUnitsPerMeter(double UnitsPerMeter);
    double GetPresentationUnitsPerMeter() const { return PresentationUnitsPerMeter; }
    FTransform GetSimulationPartTransform(const USceneComponent& Part) const;
    bool GetCargoPort(const Camera& Frame, int32 Index, double CraftRadius, FVector& Berth, FVector& Outward) const;
    bool GetFuelPort(EShipFuelService Service, const Camera& Frame, FVector& Connection, FVector& Outward) const;
    static FName FuelPortCargoItem(EShipFuelService Service);
private:
    bool bFinishForPlayer = false;
    double PresentationUnitsPerMeter = 1.0;
    TSharedPtr<FNativeShipGeometry> NativeGeometry;
public:
    void UpdateFromRuntimeShip(float DeltaTime);
    void FitFleetShuttleBayDoor(UStaticMeshComponent& Facilities, UStaticMeshComponent& Panel, double OpeningHeight);
    void UpdateFleetShuttleBayDoor(float DeltaTime);
    void HoldRecoveryPresentation();
    void ReleaseRecoveryPresentation() { bRecoveryPresentationHeld = false; }
    bool bRecoveryPresentationHeld = false;
    FTransform RecoveryPresentationPose = FTransform::Identity;

    void SyncCarriedMissiles();
    void SyncSurfaceDamage();
    float PresentedHullDamage=-1.f;
    UPROPERTY(VisibleAnywhere, Category="Ship|Space") TObjectPtr<USpaceDustComponent> SpaceDust;
    UFUNCTION(BlueprintCallable, Category="Ship|Skin") void RefreshHullSkin();
    // Alias an imported native material slot to the exact legacy material name.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Skin") TMap<FName,FName> HullSkinSlotAliases;
    // Keys are SkinName.MaterialName (for example Blue.Hull).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Skin") TMap<FName,TObjectPtr<UMaterialInterface>> HullSkinMaterialOverrides;
    // Legacy texture name -> imported UE texture, useful when assets were renamed.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Skin") TMap<FName,TObjectPtr<UTexture2D>> HullSkinTextureOverrides;
private:
    friend class FNativeHullSkinTest;
    void SyncHullSkin();
    void ApplyHullSkin(const Skin* Selected);
    void RestoreHullSkin();
    UTexture2D* ResolveHullSkinTexture(const FString& TextureName,const FString& SourceFile);
    const Skin* PresentedHullSkin = nullptr;
    TWeakObjectPtr<UStaticMesh> PresentedSkinMesh;
    UPROPERTY(Transient) TMap<int32,TObjectPtr<UMaterialInterface>> OriginalHullSkinMaterials;
public:
    void BindRuntimeWeaponsToMounts();
    UClass* GetRuntimeWeaponProjectileClass(const Weapon* InWeapon) const;
    bool GetRuntimeWeaponMuzzleTransform(const Weapon* InWeapon, int32 MuzzleIndex, FTransform& OutTransform) const;

    void BuildNavLightsFromRuntime();
    bool HasRuntimeShip() const { return RuntimeShip != nullptr; }
    Ship* GetRuntimeShip() const { return RuntimeShip; }


public:

    /*
     * Core hierarchy
     */

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    USceneComponent* ShipRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    USceneComponent* VisualRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    USceneComponent* PointRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    USceneComponent* LightRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    UStaticMeshComponent* HullMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship")
    TObjectPtr<USceneComponent> VFXRoot;

    /*
     * Optional spawned Blueprint visual actor
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Visual")
    TSubclassOf<AActor> ShipVisualBP;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Visual")
    AActor* VisualActor;

    /*
     * Camera / cutscene points
     */

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* FocusPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* BridgePoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* ChasePoint;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector FocusPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector BridgePointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector ChasePointOffset;

    FVector InitialRuntimeLocationLegacy = FVector::ZeroVector;
    FVector InitialActorLocationUE = FVector::ZeroVector;

    /*
     * Fixed system marker points
     */

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* DriveCenterPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* QuantumPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* ShieldPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* SensorPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* NavPoint;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* ComputerPointA;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* ComputerPointB;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Points")
    USceneComponent* ReactorPoint;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector DriveCenterPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector QuantumPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector ShieldPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector SensorPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector NavPointOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector ComputerPointAOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector ComputerPointBOffset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Points")
    FVector ReactorPointOffset;

    /*
     * Build control
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Build")
    bool bAutoRebuildGeneratedComponents;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Build")
    bool bRebuildOnConstruction;

    /*
     * Legacy fallback generation controls
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumMainEnginePoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumThrusterPoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumWeaponMountPoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumTurretBasePoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumDockPoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    int32 NumLandingPoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    float MainEngineSpread;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    float ThrusterSpread;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    float MainEngineX;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    float ThrusterX;

    /*
     * Editable point definition arrays
     * If these arrays are populated, they take priority over
     * the count/spread fallback generation logic.
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> MainEnginePointDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> ThrusterPointDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> WeaponMountPointDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> TurretBasePointDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Turrets")
    TArray<FShipPointDef> TurretMountDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Turrets")
    bool bEnableTurretActors = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Turrets")
    TArray<TSubclassOf<AActor>> TurretClassOverrides;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> DockPointDefs;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Generated")
    TArray<FShipPointDef> LandingPointDefs;

    /*
     * Generated component arrays
     */

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> MainEnginePoints;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> ThrusterPoints;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> WeaponMountPoints;

    // Carried-missile meshes, one per mount, shown/hidden from weapon ammo.
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> CarriedMissileMeshes;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> TurretBasePoints;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Turrets")
    TObjectPtr<USceneComponent> TurretMountRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Weapons")
    TObjectPtr<USceneComponent> WeaponHardpointRoot;

    /** Fighter fixed weapons, separate from selectable loadout stations. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Hull Weapons")
    TObjectPtr<USceneComponent> HullWeaponRoot;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Hull Weapons")
    TArray<TObjectPtr<USceneComponent>> HullWeaponMounts;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Loadout Hardpoints")
    TArray<TObjectPtr<USceneComponent>> LoadoutHardpoints;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Hull Weapons")
    TArray<TSubclassOf<AActor>> HullWeaponBlueprintClasses;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Loadout Hardpoints")
    TArray<TSubclassOf<AActor>> LoadoutHardpointBlueprintClasses;

    /** Inherited native DEF-authored point components; one per authored entry. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Authored Points")
    TArray<TObjectPtr<USceneComponent>> AuthoredWeaponPointComponents;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ship|Authored Points")
    TArray<TObjectPtr<USceneComponent>> AuthoredTurretPointComponents;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Turrets")
    TArray<TObjectPtr<USceneComponent>> NativeTurretMounts;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Weapons")
    TArray<TObjectPtr<USceneComponent>> NativeWeaponHardpoints;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AActor>> TurretComponents;

    UPROPERTY(Transient)
    TArray<TSubclassOf<AActor>> SpawnedTurretTypes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USceneComponent>> TurretVisuals;

    UPROPERTY(Transient)
    TArray<TSubclassOf<AActor>> NativeTurretBPSlots;


    /** Blueprint actor classes, indexed by .def weapon/hardpoint order. Empty entries = no visual actor. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Blueprint Attachments")
    TArray<TSubclassOf<AActor>> WeaponBlueprintClasses;

    /** Blueprint actor classes, indexed by .def turret order. Empty entries = no visual actor. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ship|Blueprint Attachments")
    TArray<TSubclassOf<AActor>> TurretBlueprintClasses;

    /** Apply assigned classes to the authored weapon and turret child-actor mount components. */
    UFUNCTION(BlueprintCallable, Category="Ship|Blueprint Attachments")
    void SyncBlueprintActorSlots();

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> DockPoints;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|Generated")
    TArray<USceneComponent*> LandingPoints;

    /*
     * Main engine emitters
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    bool bEnableMainEngineEmitters = true;

    UPROPERTY(Transient)
    float MainEngineVisualPower = 0.0f;
    float NozzleIntensity = 0.f;
    bool bReducedVisualRate = false;
    float NormalVisualInterval = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    TObjectPtr<UNiagaraSystem> MainEngineEmitterSystem = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    FVector MainEngineEmitterRelativeScale = FVector(1.0f, 1.0f, 1.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    FRotator MainEngineEmitterRelativeRotation = FRotator::ZeroRotator;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|FX")
    TArray<TObjectPtr<UNiagaraComponent>> MainEngineEmitters;




    /*
     * Thruster emitters
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    bool bEnableThrusterEmitters = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    TObjectPtr<UNiagaraSystem> ThrusterEmitterSystem = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    FVector ThrusterEmitterRelativeScale = FVector(1.0f, 1.0f, 1.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|FX")
    FRotator ThrusterEmitterRelativeRotation = FRotator::ZeroRotator;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|FX")
    TArray<TObjectPtr<UNiagaraComponent>> ThrusterEmitters;

    /*
     * Nav lights
     */

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|NavLights")
    TArray<FShipNavLightDef> NavLightDefs;

    UPROPERTY(EditAnywhere, BlueprintSetter = SetNavLightsEnabled, Category = "Ship|NavLights")
    bool bEnableNavLights = true;

    UFUNCTION(BlueprintSetter)
    void SetNavLightsEnabled(bool bEnabled);

    UPROPERTY(EditAnywhere, BlueprintSetter = SetNavLightIntensityMultiplier, Category = "Ship|NavLights")
    float NavLightIntensityMultiplier = 1.0f;

    UFUNCTION(BlueprintSetter)
    void SetNavLightIntensityMultiplier(float Multiplier);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|NavLights")
    float NavLightRadiusMultiplier = 1.0f;

    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Ship|NavLights")
    TArray<UNavLightComponent*> NavLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|NavLights")
    UStaticMesh* NavLightBulbMesh = nullptr;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> NavLightBulbMeshes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> MainEngineLights;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|NavLights")
    UMaterialInterface* NavLightBulbMaterial = nullptr;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> NavLightBulbMIDs;


    /*
     * Engine Audio
     */

    UPROPERTY(EditAnywhere, Category = "Ship|Main Engines")
    float MainEngineIntensityScale = 1.0f;

    UPROPERTY(EditAnywhere, Category = "Ship|Engine Audio")
    TObjectPtr<USoundCue> EngineSoundCue;

    UPROPERTY(EditAnywhere, Category = "Ship|Engine Audio")
    TObjectPtr<USoundCue> BurnerSoundCue;

    UPROPERTY(EditAnywhere, Category = "Ship|Engine Audio")
    TObjectPtr<USoundCue> RumbleSoundCue;

    UPROPERTY(Transient)
    TArray<TObjectPtr<USceneComponent>> RuntimeMainEnginePoints;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UNiagaraComponent>> RuntimeMainEngineEmitters;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> RuntimeIdleEngineLights;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> RuntimeEngineCoreGlows;

    // Parallel to successful emitter creations; retained across throttle updates.
    TArray<FVector> RuntimeMainEngineBaseScales;

    // Exact values last uploaded to the owned Niagara instances.
    float PresentedEnginePower = -1.f;
    float PresentedEngineEmissiveBoost = -1.f;
    float PresentedEngineThrottleRequest = -1.f;
    float PresentedEngineThrottle = -1.f;

    UPROPERTY(Transient)
    TObjectPtr<UAudioComponent> EngineAudioComponent;

    UPROPERTY(Transient)
    TObjectPtr<UAudioComponent> BurnerAudioComponent;

    UPROPERTY(Transient)
    TObjectPtr<UAudioComponent> RumbleAudioComponent;

    // Some unconverted DEFs retain local X=right, Y=up, Z=forward for FX ports.
    UPROPERTY(EditDefaultsOnly, Category="Ship|FX")
    bool bLegacyEmitterCoordinates = false;
    // Some gate FBXs preserve DEF coordinates in the imported hull basis.
    bool bLegacyEmitterUsesHullAxes = false;

    bool bPropulsionPortsInModelUnits = false;
    FName ThrusterPortHullName;
    TArray<FVector> HullThrusterPortPositions;
    FVector FitEmitterToHull(const FVector& LocalPosition, const FVector& LocalOutward);
    virtual bool ShouldFitMainEnginePortsToHull() const { return true; }
    FVector FitNavLightToHull(const FVector& LocalPosition, const USceneComponent& Parent, const UStaticMesh* BulbMesh);
    FVector RuntimeEmitterLocalPosition(const FVector& ImportedPosition, bool bInModelUnits = false) const;
    void BuildMainEnginesFromRuntime();
    void BuildMainEngineEffects(const Drive* MainDrive);
    void PresentMainEngineEffects(float DeltaTime, float RawPower, float ThrottleRequest, float Throttle, bool bAlive);
    void ConfigurePropulsionAssets(const Drive* MainDrive);
    const ShipDesign* SnapshotVisualDesign = nullptr;
    const ShipDesign* PreparedLaunchDesign = nullptr;
    TArray<FName> SnapshotCarriedStores;
    bool bSnapshotStoresInitialized = false;
    uint32 SnapshotNavLights = 0;
    void ClearRuntimeMainEngines();
    void UpdateMainEnginesFromRuntime(float DeltaTime);

    void CreateEngineAudioComponents();
    void UpdateEngineAudioFromRuntime(float DeltaTime);

    //-------------------------------------------------------------
    // Runtime Thruster Niagara
    //-------------------------------------------------------------

    UPROPERTY(EditAnywhere, Category = "Thrusters")
    UNiagaraSystem* ThrusterFlareSystem = nullptr;

    UPROPERTY(EditAnywhere, Category = "Thrusters")
    UNiagaraSystem* ThrusterTrailSystem = nullptr;

    UPROPERTY()
    TArray<FRuntimeThrusterFX> RuntimeThrusterFX;

    void BuildThrustersFromRuntime();
    void BuildThrusterEffects(const Thruster* Ports);
    void PresentThrusterEffects(float DriveBurn, const Thruster* RuntimeThruster, TConstArrayView<uint8> PortBurns, bool bCullManeuveringJets);
    void ClearRuntimeThrusters();
    void UpdateThrusterVFXFromRuntime();

    UFUNCTION(BlueprintCallable)
    void DebugFireAllThrusters(float BurnValue = 1.0f);

    UPROPERTY()
    TArray<TObjectPtr<UNiagaraComponent>> RuntimeThrusterEmitters;

public:

    /*
     * Setup
     */

    UFUNCTION(BlueprintCallable, Category = "Ship")
    void ConfigureForCutscene();

    UFUNCTION(BlueprintCallable, Category = "Ship")
    void EnsureHullAttachmentHierarchy();
    UFUNCTION(BlueprintCallable, Category = "Ship")
    void SpawnVisualActor();

    UFUNCTION(BlueprintCallable, Category = "Ship")
    void DestroyVisualActor();

    UFUNCTION(BlueprintCallable, Category = "Ship")
    void SetHullMesh(UStaticMesh* Mesh);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildAllGeneratedComponents();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildMainEnginePoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildThrusterPoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildWeaponMountPoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildTurretBasePoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Turrets")
    void ConfigureTurretsFromShipDef(const FString& ShipName);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Turrets")
    void ClearTurretActors();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Turrets")
    void RebuildTurretActors();
    void ConfigureRuntimeTurretBases();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Turrets")
    void UpdateTurretActors();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Weapons")
    void ConfigureWeaponHardpointsFromShipDef(const FString& ShipName);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildDockPoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildLandingPoints();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|FX")
    void RebuildMainEngineEmitters();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|NavLights")
    void RefreshNavLights();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|NavLights")
    void RebuildNavLights();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Ship|Build")
    void RebuildThrusterEmitters();



    /*
     * Accessors
     */

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetMainEnginePoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetThrusterPoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetWeaponMountPoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetTurretBasePoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetDockPoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* GetLandingPoint(int32 Index) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* FindWeaponMountPointByName(FName PointName) const;

    UFUNCTION(BlueprintPure, Category = "Ship|Points")
    USceneComponent* FindTurretBasePointByName(FName PointName) const;

 public:
    UFUNCTION(BlueprintCallable, Category = "Ship|FX")
    void SetMainEnginesActive(bool bActive);

    UFUNCTION(BlueprintPure, Category = "Ship|FX")
    bool AreMainEnginesActive() const;

    UFUNCTION(BlueprintCallable, Category = "Ship|FX")
    void SetThrustersActive(bool bActive);

    void InitializeSnapshotPropulsion(const ShipDesign* Design);
    void GetCarriedStoreTypes(TArray<FName>& OutTypes) const;
    void UpdateSnapshotStores(const TArray<FName>& CarriedStores);
    void UpdateSnapshotPropulsion(float DeltaTime, float DrivePower, float Throttle,
        TConstArrayView<uint8> PortBurns, uint32 EnabledNavLights = 0, bool bDriveOnline = true);

    UFUNCTION(BlueprintPure, Category = "Ship|FX")
    bool AreThrustersActive() const;

    /*
     * Legacy transform helpers
     */

    UFUNCTION(BlueprintCallable, Category = "Ship|Legacy")
    void ApplyLegacyTransform(const FVector& Loc, const FVector& Rot);

    UFUNCTION(BlueprintPure, Category = "Ship|Legacy")
    static FVector ConvertLegacyLocation(const FVector& V);

    UFUNCTION(BlueprintPure, Category = "Ship|Legacy")
    static FRotator ConvertLegacyRotation(const FVector& V);

protected:

    /*
     * Internal helpers
     */

    /** Base ShipActor creates and owns native authored hardpoint/turret components. */
    USceneComponent* CreateNativeWeaponPoint(const FName& Name);
    USceneComponent* CreateNativeTurretPoint(const FName& Name);
    void SyncNativeAuthoredPoints();
    void InitializeNativeAuthoredAttachments(FName FighterDef = NAME_None);
    virtual void ApplyAuthoredAttachmentDefaults() {}

    /** Shared attachment builder. Ship-specific definitions determine the exact slot count. */
    void SyncShipAttachmentCounts();

    void UpdateDerivedPointsFromHull();
    void RequestNavLightUpdate();
    void UpdateNavLights();

    void CreateMainEnginePoints();
    void CreateThrusterPoints();
    void CreateWeaponMountPoints();
    void CreateTurretBasePoints();
    void CreateDockPoints();
    void CreateLandingPoints();

    USceneComponent* CreateGeneratedPoint(
        const FString& BaseName,
        int32 Index,
        const FVector& LocalOffset,
        const FRotator& LocalRotation);

    void ClearSceneComponentArray(TArray<USceneComponent*>& Components);
    void ClearNavLightArray(TArray<UNavLightComponent*>& Components);
    void ClearNavLightVisuals();

protected:
    void ClearRuntimeNavLights();
    void AddRuntimeNavLightComponent(const FShipNavLightDef& Def, int32 SystemIndex);
    TArray<int32> RuntimeNavLightSystemIndices;
    FTimerHandle NavLightUpdateTimer;
    double NavLightSequenceStarted = 0.0;
    float PresentedNavLightIntensity = 1.0f;
    bool bNavLightRefreshQueued = false;

protected:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship|FX")
    bool bMainEnginesActive = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ship|FX")
    bool bThrustersActive = false;

    public:
        UFUNCTION(BlueprintCallable, Category = "Ship|Cutscene")
        void SetCutsceneNavMovement(
            const FVector& InStartLegacy,
            const FVector& InTargetLegacy,
            float InSpeed);

        UFUNCTION(BlueprintCallable, Category = "Ship|Cutscene")
        void SetCutsceneLocalMovement(
            const FVector& InStartLocal,
            const FVector& InTargetLocal,
            float InSpeed);

        UFUNCTION(BlueprintCallable, Category = "Ship|Legacy")
        FVector ConvertLegacyRegionLocToUELocal(const FVector& LegacyLoc) const;

private:
    void UpdateCutsceneNavMovement(float DeltaTime);

private:
    UPROPERTY(Transient)
    bool bUseCutsceneNavMovement = false;

    UPROPERTY(Transient)
    FVector CutsceneStartLocal = FVector::ZeroVector;

    UPROPERTY(Transient)
    FVector CutsceneTargetLocal = FVector::ZeroVector;

    UPROPERTY(Transient)
    float CutsceneMoveSpeed = 0.0f;

    protected:
        UPROPERTY(Transient)
        bool bUseRuntimeShipTransform = true;

private:
    bool bRuntimeVisualInitialized = false;
    bool bRuntimePresentationDormant = false;
    bool bHiddenByRegionPresentation = false;
    bool bWasTickingBeforeRegionSuspended = false;
    void SetRuntimePresentationDormant(bool bDormant);
    void RefreshFuelPort();
    TMap<EShipFuelService, TWeakObjectPtr<class UProceduralMeshComponent>> FuelPortMeshes;
    TMap<EShipFuelService, FTransform> FuelPortPoses;
    TWeakObjectPtr<UStaticMeshComponent> ShuttleBayDoor;
    FVector ShuttleDoorCenter = FVector::ZeroVector;
    FVector ShuttleDoorScale = FVector::OneVector;
    FQuat ShuttleDoorRotation = FQuat::Identity;
    float ShuttleDoorOpen = 0.f;
    float ShuttleDoorHold = 0.f;
    TMap<USceneComponent*,FQuat> RuntimeTurretBaseRestRotations;
    Ship* RuntimeShip = nullptr;

    protected:
        UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Runtime")
        float RuntimeLocationInterpSpeed = 8.0f;

        UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Runtime")
        float RuntimeRotationInterpSpeed = 6.0f;

        UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Runtime")
        float RuntimeVelocityVisibleThreshold = 5.0f;

        UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ship|Runtime")
        bool bRuntimeUseVelocityForYaw = true;

private:
    FVector LastRuntimeLocation = FVector::ZeroVector;
    FVector LastRuntimeVelocity = FVector::ZeroVector;
    bool bHasRuntimeTransform = false;
private:
    double SteeringProbeTime = -1.0;
    FVector SteeringProbePosition = FVector::ZeroVector;
    FVector SteeringProbeForward = FVector::ZeroVector;
    int32 SteeringProbeSamples = 0;
};
